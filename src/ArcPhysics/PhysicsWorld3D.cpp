#include <Arc/Physics/PhysicsWorld3D.h>
#include <Arc/Physics/PhysicsAttachment.h>

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Geometry/ConvexHullBuilder.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollidePointResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <tuple>
#include <climits>

namespace Arc::Physics
{
namespace
{
std::mutex runtimeMutex;
unsigned runtimeReferences = 0;
std::atomic<unsigned> activeWorlds{0}, activeWorkers{0};
void joltTrace(const char* format,...)
{
    va_list arguments;va_start(arguments,format);std::fputs("Jolt: ",stderr);
    std::vfprintf(stderr,format,arguments);std::fputc('\n',stderr);va_end(arguments);std::fflush(stderr);
}
#ifdef JPH_ENABLE_ASSERTS
bool joltAssert(const char* expression,const char* message,const char* file,JPH::uint line)
{
    std::fprintf(stderr,"Jolt assertion failed at %s:%u: %s (%s)\n",file,line,expression,message?message:"");
    std::fflush(stderr);
    // Keep assertions fatal, including on worker threads. Avoid an unattended
    // Windows breakpoint dialog that would leave builds/tests waiting forever.
    std::_Exit(3);
}
#endif
struct JoltRuntime final
{
    JoltRuntime()
    {
        std::lock_guard lock(runtimeMutex);
        if (runtimeReferences == 0) {
            JPH::Trace = joltTrace;
#ifdef JPH_ENABLE_ASSERTS
            JPH::AssertFailed = joltAssert;
#endif
            JPH::RegisterDefaultAllocator();
            JPH::Factory::sInstance = new JPH::Factory();
            JPH::RegisterTypes();
        }
        ++runtimeReferences;
    }
    ~JoltRuntime()
    {
        std::lock_guard lock(runtimeMutex);
        if (--runtimeReferences == 0) {
            JPH::UnregisterTypes();
            delete JPH::Factory::sInstance;
            JPH::Factory::sInstance = nullptr;
        }
    }
};
struct BroadPhase final : JPH::BroadPhaseLayerInterface
{
    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override
    { return JPH::BroadPhaseLayer(static_cast<JPH::uint8>(layer)); }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override
    { return layer.GetValue() == 0 ? "Static" : "Moving"; }
#endif
};
struct BroadPhaseFilter final : JPH::ObjectVsBroadPhaseLayerFilter
{
    bool ShouldCollide(JPH::ObjectLayer a, JPH::BroadPhaseLayer b) const override
    { return a != 0 || b.GetValue() != 0; }
};
struct PairFilter final : JPH::ObjectLayerPairFilter
{
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override { return a != 0 || b != 0; }
};
struct CharacterSolidFilter final : JPH::BodyFilter
{
    bool ShouldCollideLocked(const JPH::Body& body) const override { return !body.IsSensor(); }
};
JPH::Vec3 vector(glm::vec3 v) { return {v.x, v.y, v.z}; }
JPH::Vec3 characterVector(const Scene::CharacterControllerComponent& c,JPH::Vec3Arg v)
{
    return c.mode==1?v-vector(c.planeNormal)*v.Dot(vector(c.planeNormal)):v;
}
JPH::Quat rotation(glm::quat q) { q = Scene::canonicalRotation(q); return {q.x, q.y, q.z, q.w}; }
}

class PhysicsWorld3D::Impl final : public JPH::ContactListener, public JPH::CharacterContactListener
{
public:
    struct Part {
        Core::Uuid entity;
        Scene::Collider3DComponent collider;
        glm::vec3 position{0};
        glm::quat orientation{1,0,0,0};
        float scale=1;
        std::shared_ptr<const TriangleMesh> mesh;
        JPH::RefConst<JPH::Shape> shape;
        bool operator==(const Part& other) const {
            return entity==other.entity&&collider==other.collider&&position==other.position
                &&orientation==other.orientation&&scale==other.scale&&mesh==other.mesh;
        }
    };
    struct Operation {
        Scene::Entity entity;
        Scene::TransformComponent transform;
        Scene::RigidBody3DComponent body;
        Scene::Collider3DComponent collider;
        std::shared_ptr<const TriangleMesh> mesh;
        JPH::RefConst<JPH::Shape> shape;
        std::vector<Part> parts;
    };
    struct Body {
        JPH::BodyID id;
        Scene::RigidBody3DComponent config;
        Scene::Collider3DComponent collider;
        float scale;
        std::shared_ptr<const TriangleMesh> mesh;
        JPH::RefConst<JPH::Shape> shape;
        std::vector<Part> parts;
    };
    using TouchKey=std::tuple<Core::Uuid,Core::Uuid,Core::Uuid,Core::Uuid>;
    using NativeContact=std::tuple<JPH::uint32,JPH::uint32,JPH::uint32,JPH::uint32>;
    struct Contact { TouchKey entities; bool trigger=false; };
    // Leaf geometry is reused for pure previews as well as running bodies.
    explicit Impl(Scene::Scene& value, glm::vec3 g, MeshProvider m, bool replay)
        : target(&value), gravity(g), meshes(std::move(m)), deterministic(replay) {}
    ~Impl()
    {
        // Update is synchronous and waits for its barrier. Join workers before
        // destroying listeners, allocators, body storage and global registration.
        characters.clear();
        jobs.reset();
        activeWorkers.fetch_sub(workerCount);
        if (system) system->SetContactListener(nullptr);
        system.reset();
        if(countedWorld)activeWorlds.fetch_sub(1);
    }

    bool prepare(std::string& error)
    {
        operations.clear();
        if (!std::isfinite(gravity.x) || !std::isfinite(gravity.y) || !std::isfinite(gravity.z)
            || glm::any(glm::greaterThan(glm::abs(gravity), glm::vec3(1000))))
        { error = "Invalid Jolt gravity"; return false; }
        characterInputs.clear();
        for (auto e : scene().borrowEntities()) {
            if(scene().hasComponent<Scene::CharacterControllerComponent>(e)) {
                const auto& c=scene().getComponent<Scene::CharacterControllerComponent>(e);
                const auto& t=scene().getComponent<Scene::TransformComponent>(e);
                if(!Scene::validCharacterController(c)||!Scene::validTransform(t)||t.parent||t.scale!=glm::vec3(1)
                    ||gravity.x!=0||gravity.z!=0||gravity.y>0
                    ||(c.mode==1&&std::abs(glm::dot(t.translation-c.planeOrigin,c.planeNormal))>1e-5F)
                    ||glm::any(glm::greaterThan(glm::abs(t.translation),glm::vec3(1e6F)))
                    ||scene().hasComponent<Scene::RigidBody3DComponent>(e)||scene().hasComponent<Scene::Collider3DComponent>(e)
                    ||scene().hasComponent<Scene::RigidBody2DComponent>(e)||scene().hasComponent<Scene::BoxCollider2DComponent>(e)) {
                    error="CharacterController requires Y-down gravity, a finite root Transform, unit scale and exclusive physics ownership";return false;
                }
                characterInputs.push_back({e,c,t});
            }

            const bool body=scene().hasComponent<Scene::RigidBody3DComponent>(e);
            const bool collider=scene().hasComponent<Scene::Collider3DComponent>(e);
            if(!body&&!collider)continue;
            auto t=scene().getComponent<Scene::TransformComponent>(e);
            if(t.parent&&!body) {
                auto attached=resolveColliderAttachment(scene(),e,Scene::PhysicsBackend::Jolt,error);if(!attached)return false;
                if(!attached->implicitStatic)continue;
                const auto world=scene().worldTransform(e);
                const glm::vec3 scale{glm::length(glm::vec3(world[0])),glm::length(glm::vec3(world[1])),glm::length(glm::vec3(world[2]))};
                if(!finiteVector(scale)||scale.x<=0||std::abs(scale.x-scale.y)>1e-5F||std::abs(scale.x-scale.z)>1e-5F){error="Invalid Jolt static collider world scale";return false;}
                t.translation=glm::vec3(world[3]);t.rotation=Scene::canonicalRotation(glm::quat_cast(glm::mat3(world)/scale.x));t.scale=scale;t.parent.reset();
            }
            Scene::RigidBody3DComponent config;config.bodyType=0;
            if(body)config=scene().getComponent<Scene::RigidBody3DComponent>(e);
            if(t.parent||!Scene::validTransform(t)||!Scene::validRigidBody3D(config)
                ||t.scale.x<=0||std::abs(t.scale.x-t.scale.y)>1e-5F||std::abs(t.scale.x-t.scale.z)>1e-5F
                ||glm::any(glm::greaterThan(glm::abs(t.translation),glm::vec3(1e6F)))) {
                error="Invalid Jolt physics entity '"+std::string(scene().entityName(e))+"': rigid body requires a finite root Transform and positive uniform scale";return false;
            }
            if(config.planar&&(!t.planar()||std::abs(t.translation.z-config.planeDepth)>1e-5F)) {
                error="Jolt planar bodies require Z-only rotation and their declared depth";return false;
            }
            operations.push_back({e,t,config,{},{},{},{}});
        }
        std::map<Core::Uuid,Part> nextParts;
        for(auto e:scene().borrowEntities())if(scene().hasComponent<Scene::Collider3DComponent>(e)) {
            auto attachment=resolveColliderAttachment(scene(),e,Scene::PhysicsBackend::Jolt,error);
            if(!attachment)return false;
            auto op=std::lower_bound(operations.begin(),operations.end(),attachment->body.id,
                [](const Operation& value,Core::Uuid id){return value.entity.id<id;});
            if(op==operations.end()||op->entity!=attachment->body){error="Missing Jolt attachment owner";return false;}
            Part part;part.entity=e.id;part.collider=scene().getComponent<Scene::Collider3DComponent>(e);
            const auto& c=part.collider;
            const auto& local=attachment->local;
            const glm::vec3 scales{glm::length(glm::vec3(local[0])),glm::length(glm::vec3(local[1])),glm::length(glm::vec3(local[2]))};
            if(!finiteVector(scales)||scales.x<=0||std::abs(scales.x-scales.y)>1e-5F||std::abs(scales.x-scales.z)>1e-5F
                ||!Scene::validCollider3D(c)) {
                error="Invalid Jolt child collider transform or shape";return false;
            }
            part.position=glm::vec3(local*glm::vec4(c.offset,1));
            part.orientation=Scene::canonicalRotation(glm::quat_cast(glm::mat3(local)/scales.x)*Scene::colliderLocalRotation(c));
            part.position*=op->transform.scale.x;part.scale=scales.x*op->transform.scale.x;
            if(!finiteVector(part.position)||!std::isfinite(part.scale)||part.scale<=0
                ||glm::any(glm::greaterThan(glm::abs(part.position),glm::vec3(1e6F)))) {
                error="Scaled Jolt collider dimensions are outside physics bounds";return false;
            }
            if(c.shape==0) {
                const auto size=c.size*part.scale;
                if(glm::any(glm::lessThan(size,glm::vec3(0.01F)))||glm::any(glm::greaterThan(size,glm::vec3(10000)))) {
                    error="Scaled Jolt collider dimensions are outside physics bounds";return false;
                }
            }
            if(c.shape==4&&op->body.bodyType!=0){error="Jolt mesh colliders must be static, including compound children";return false;}
            if((c.shape==1||c.shape==2)&&(c.radius*part.scale<0.005F||c.radius*part.scale>5000
                ||(c.shape==2&&c.halfHeight*part.scale>5000))){error="Scaled sphere/capsule dimensions are outside physics bounds";return false;}
            if(c.shape==3)for(auto point:c.points)if(glm::any(glm::greaterThan(glm::abs(point*part.scale),glm::vec3(10000)))){
                error="Scaled convex hull dimensions exceed physics bounds";return false;
            }
            if(!runtime)runtime=std::make_unique<JoltRuntime>();
            if(c.shape==4){if(!meshes){error="No collision mesh provider for explicit resource";return false;}
                part.mesh=meshes(c.meshAsset,error);if(!part.mesh)return false;}
            const auto old=preparedParts.find(e.id);
            // Translation and rotation do not affect leaf geometry.
            bool sameGeometry=false;
            if(old!=preparedParts.end()) {
                if(old->second.collider.offset==c.offset&&old->second.collider.rotation==c.rotation)sameGeometry=old->second.collider==c;
                else {
                    auto previous=old->second.collider;previous.offset=c.offset;previous.rotation=c.rotation;
                    sameGeometry=previous==c;
                }
            }
            if(old!=preparedParts.end()&&sameGeometry&&old->second.scale==part.scale&&old->second.mesh==part.mesh)
                part.shape=old->second.shape;
            else if(!cook(c,part.scale,part.mesh,part.shape,error))return false;
            if(!op->parts.empty()) {
                const auto& first=op->parts.front().collider;
                if(first.trigger!=c.trigger||first.category!=c.category||first.mask!=c.mask
                    ||first.friction!=c.friction||first.restitution!=c.restitution) {
                    error="Jolt compound children must share sensor, filter, friction and restitution settings";return false;
                }
            }
            nextParts.emplace(e.id,part);op->parts.push_back(std::move(part));
            if(op->parts.size()>256){error="Jolt compound is limited to 256 colliders per body";return false;}
        }
        for(auto& op:operations) {
            if(op.parts.empty()) {
                if(!runtime)runtime=std::make_unique<JoltRuntime>();
                if(!emptyShape)emptyShape=new JPH::EmptyShape();
                op.shape=emptyShape;continue;
            }
            op.collider=op.parts.front().collider;op.mesh=op.parts.front().mesh;
            const auto existing=bodies.find(op.entity.id);
            if(existing!=bodies.end()&&existing->second.parts==op.parts)op.shape=existing->second.shape;
            else if(op.parts.size()==1&&op.parts.front().position==glm::vec3(0)
                &&op.parts.front().orientation==glm::quat(1,0,0,0))op.shape=op.parts.front().shape;
            else {
                JPH::StaticCompoundShapeSettings settings;
                for(const auto& part:op.parts)settings.AddShape(vector(part.position),rotation(part.orientation),part.shape.GetPtr());
                const auto result=settings.Create();
                if(result.HasError()){error=result.GetError().c_str();return false;}op.shape=result.Get();
            }
        }
        preparedParts.swap(nextParts);
        if (operations.size() > 10000 || characterInputs.size() > 128) { error = "Jolt body (10000) or virtual character (128) limit exceeded"; return false; }
        error.clear();
        return true;
    }

    bool cook(const Scene::Collider3DComponent& c,float scale,const std::shared_ptr<const TriangleMesh>& mesh,
        JPH::RefConst<JPH::Shape>& result,std::string& error)
    {
        JPH::ShapeSettings::ShapeResult shape;
        if(c.shape==0){const auto half=c.size*(scale*0.5F);JPH::BoxShapeSettings settings(vector(half),std::min(0.05F,std::min({half.x,half.y,half.z})*0.5F));settings.mDensity=c.density;shape=settings.Create();}
        if(c.shape==1||(c.shape==2&&c.halfHeight==0)){JPH::SphereShapeSettings settings(c.radius*scale);settings.mDensity=c.density;shape=settings.Create();}
        if(c.shape==2&&c.halfHeight>0){JPH::CapsuleShapeSettings settings(c.halfHeight*scale,c.radius*scale);settings.mDensity=c.density;shape=settings.Create();}
        if(c.shape==3){JPH::Array<JPH::Vec3> points;for(auto v:c.points)points.push_back(vector(v*scale));
            JPH::ConvexHullShapeSettings settings(points,0.005F);settings.mDensity=c.density;shape=settings.Create();}
        if(c.shape==4){
            if(!mesh||mesh->version!=1||mesh->id!=c.meshAsset||mesh->vertices.empty()||mesh->vertices.size()>2000000
                ||mesh->indices.empty()||mesh->indices.size()%3||mesh->indices.size()>6000000){error="Invalid or unsupported collision mesh resource";return false;}
            for(auto v:mesh->vertices)if(!finiteVector(v)||glm::any(glm::greaterThan(glm::abs(v*scale),glm::vec3(1e6F)))){error="Collision mesh position is out of bounds";return false;}
            JPH::TriangleList triangles;
            for(std::size_t i=0;i<mesh->indices.size();i+=3){
                auto a=mesh->indices[i],b=mesh->indices[i+1],d=mesh->indices[i+2];
                if(a>=mesh->vertices.size()||b>=mesh->vertices.size()||d>=mesh->vertices.size()){error="Collision mesh index is out of bounds";return false;}
                auto p=mesh->vertices[a]*scale,q=mesh->vertices[b]*scale,r=mesh->vertices[d]*scale;
                if(glm::length(glm::cross(q-p,r-p))>1e-10F)triangles.emplace_back(vector(p),vector(q),vector(r));
            }
            if(triangles.empty()){error="Collision mesh contains no non-degenerate triangles";return false;}
            shape=JPH::MeshShapeSettings(triangles).Create();
        }
        if(shape.HasError()){error=shape.GetError().c_str();return false;}
        if(!shape.IsValid()){error="Unsupported collision shape";return false;}
        if(c.shape!=4) {
            const auto mass=shape.Get()->GetMassProperties().mMass;
            if(!std::isfinite(mass)||mass<1e-9F){error="Convex collision requires finite positive volume and mass; coplanar hulls are unsupported";return false;}
        }
        shape.Get()->SetUserData(++nextLeafToken);result=shape.Get();return true;
    }

    void initialize()
    {
        if (system) return;
        if(!runtime) runtime = std::make_unique<JoltRuntime>();
        allocator = std::make_unique<JPH::TempAllocatorImplWithMallocFallback>(8 * 1024 * 1024);
        if (deterministic) jobs = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
        else {
            const auto threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 1, 1, 4);
            jobs = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, threads);
            workerCount = static_cast<unsigned>(threads);
            activeWorkers.fetch_add(workerCount);
        }
        system = std::make_unique<JPH::PhysicsSystem>();
        system->Init(10000, 0, 65536, 10240, broadPhase, broadPhaseFilter, pairFilter);
        system->SetGravity(vector(gravity));
        system->SetContactListener(this);
        countedWorld=true;activeWorlds.fetch_add(1);
    }

    bool apply(std::string& error)
    {
        initialize();
        auto& api = system->GetBodyInterface();
        std::set<Core::Uuid> wanted;
        for (const auto& op : operations) wanted.insert(op.entity.id);
        for (auto it = bodies.begin(); it != bodies.end();) {
            if (wanted.contains(it->first)) { ++it; continue; }
            api.RemoveBody(it->second.id);
            api.DestroyBody(it->second.id);
            it = bodies.erase(it); // owner mapping survives until removed-contact delivery.
        }
        for (const auto& op : operations) {
            auto config = op.body; config.linearVelocity = {}; config.angularVelocity = {};
            auto found = bodies.find(op.entity.id);
            if (found != bodies.end() && (found->second.config != config || found->second.collider != op.collider || found->second.scale != op.transform.scale.x || found->second.mesh != op.mesh || found->second.shape != op.shape)) {
                api.RemoveBody(found->second.id); api.DestroyBody(found->second.id);
                bodies.erase(found); found = bodies.end();
            }
            if (found == bodies.end()) {
                JPH::BodyCreationSettings settings(op.shape, vector(op.transform.translation), rotation(op.transform.rotation),
                    static_cast<JPH::EMotionType>(config.bodyType), config.bodyType == 0 ? 0 : 1);
                settings.mLinearVelocity = vector(op.body.linearVelocity);
                settings.mMaxLinearVelocity = 2000; // Includes the full accepted Vec3 component range.
                settings.mMaxAngularVelocity = 200;
                settings.mGravityFactor = config.gravityScale;
                settings.mAngularVelocity=vector(op.body.angularVelocity);
                settings.mLinearDamping=config.linearDamping;settings.mAngularDamping=config.angularDamping;
                settings.mMotionQuality=config.continuous?JPH::EMotionQuality::LinearCast:JPH::EMotionQuality::Discrete;
                settings.mIsSensor=op.collider.trigger;settings.mCollideKinematicVsNonDynamic=op.collider.trigger;
                settings.mFriction=op.collider.friction;settings.mRestitution=op.collider.restitution;
                if(config.planar)settings.mAllowedDOFs=config.fixedRotation?
                    JPH::EAllowedDOFs::TranslationX|JPH::EAllowedDOFs::TranslationY:JPH::EAllowedDOFs::Plane2D;
                else if(config.fixedRotation)settings.mAllowedDOFs=JPH::EAllowedDOFs::TranslationX|JPH::EAllowedDOFs::TranslationY|JPH::EAllowedDOFs::TranslationZ;
                // Contact lifetime remains stable for the initial box contract.
                settings.mAllowSleeping = false;
                // Keep each leaf contact observable instead of merging coplanar children.
                settings.mUseManifoldReduction=op.parts.size()==1;
                const auto id = api.CreateAndAddBody(settings, config.bodyType == 0 ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
                if (id.IsInvalid()) { error = "Jolt could not allocate a body"; return false; }
                owners[id.GetIndexAndSequenceNumber()] = op.entity.id;
                found = bodies.emplace(op.entity.id, Body{id, config, op.collider, op.transform.scale.x, op.mesh, op.shape,op.parts}).first;
            }
            api.SetPositionAndRotationWhenChanged(found->second.id, vector(op.transform.translation),
                rotation(op.transform.rotation), JPH::EActivation::Activate);
            if (config.bodyType != 0) {
                api.SetLinearVelocity(found->second.id, vector(op.body.linearVelocity));
                api.SetAngularVelocity(found->second.id, vector(op.body.angularVelocity));
            }
        }
        if(!applyCharacters(error))return false;
        error.clear();
        return true;
    }

    Core::Uuid leaf(const Body& body,JPH::SubShapeID sub) const {
        const auto token=body.shape->GetSubShapeUserData(sub);
        for(const auto& part:body.parts)if(part.shape->GetUserData()==token)return part.entity;
        return {}; // Unresolvable native IDs never silently identify a different collider.
    }
    static TouchKey ordered(Core::Uuid a,Core::Uuid b,Core::Uuid ca,Core::Uuid cb) {
        return a<b?TouchKey{a,b,ca,cb}:TouchKey{b,a,cb,ca};
    }
    void contact(JPH::BodyID a,JPH::BodyID b,JPH::SubShapeID sa,JPH::SubShapeID sb,bool began) {
        std::lock_guard lock(eventMutex);
        const NativeContact key{a.GetIndexAndSequenceNumber(),b.GetIndexAndSequenceNumber(),sa.GetValue(),sb.GetValue()};
        if(!began){contacts.erase(key);return;}
        const auto aa=owners.find(a.GetIndexAndSequenceNumber()),bb=owners.find(b.GetIndexAndSequenceNumber());
        if(aa==owners.end()||bb==owners.end())return;
        const auto first=bodies.find(aa->second),second=bodies.find(bb->second);
        if(first==bodies.end()||second==bodies.end())return;
        auto ca=leaf(first->second,sa),cb=leaf(second->second,sb);
        if(!ca.isValid()||!cb.isValid())return;
        contacts[key]={ordered(aa->second,bb->second,ca,cb),first->second.collider.trigger||second->second.collider.trigger};
    }
    JPH::ValidateResult OnContactValidate(const JPH::Body& a,const JPH::Body& b,JPH::RVec3Arg,const JPH::CollideShapeResult&) override {
        const auto aa=owners.find(a.GetID().GetIndexAndSequenceNumber()),bb=owners.find(b.GetID().GetIndexAndSequenceNumber());
        if(aa==owners.end()||bb==owners.end())return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
        const auto& ca=bodies.at(aa->second).collider;const auto& cb=bodies.at(bb->second).collider;
        return (ca.category&cb.mask)&&(cb.category&ca.mask)?JPH::ValidateResult::AcceptAllContactsForThisBodyPair:JPH::ValidateResult::RejectAllContactsForThisBodyPair;
    }
    void OnContactAdded(const JPH::Body& a,const JPH::Body& b,const JPH::ContactManifold& m,JPH::ContactSettings&) override
    {contact(a.GetID(),b.GetID(),m.mSubShapeID1,m.mSubShapeID2,true);}
    void OnContactRemoved(const JPH::SubShapeIDPair& pair) override
    {contact(pair.GetBody1ID(),pair.GetBody2ID(),pair.GetSubShapeID1(),pair.GetSubShapeID2(),false);}

    struct CharacterInput { Scene::Entity entity; Scene::CharacterControllerComponent config; Scene::TransformComponent transform; };
    struct Character {
        Scene::CharacterControllerComponent config;
        std::unique_ptr<JPH::CharacterVirtual> native;
        glm::vec3 written{0}, intent{0}, horizontal{0};
        bool jump=false, refreshContacts=true;
        CharacterState state;
    };
    std::vector<CharacterInput> characterInputs;
    JPH::CharacterVsCharacterCollisionSimple characterCollision;
    std::map<Core::Uuid,Character> characters;
    std::map<Core::Uuid,std::pair<glm::vec3,bool>> pendingMoves;
    std::set<Core::Uuid> pendingJumps;
    bool applyCharacters(std::string& error)
    {
        std::set<Core::Uuid> wanted;
        for(const auto& input:characterInputs)wanted.insert(input.entity.id);
        for(auto it=characters.begin();it!=characters.end();) {
            if(wanted.contains(it->first)){++it;continue;}
            characterCollision.Remove(it->second.native.get());it=characters.erase(it);
        }
        for(const auto& input:characterInputs) {
            auto found=characters.find(input.entity.id);
            if(found!=characters.end()&&found->second.config!=input.config) {
                characterCollision.Remove(found->second.native.get());characters.erase(found);found=characters.end();
            }
            if(found==characters.end()) {
                const auto& c=input.config;
                JPH::ShapeSettings::ShapeResult shape;
                if(c.shape==0)shape=JPH::CapsuleShapeSettings(c.halfHeight,c.radius).Create();
                else {const auto half=c.size*.5F;shape=JPH::BoxShapeSettings(vector(half),std::min(.05F,std::min({half.x,half.y,half.z})*.5F)).Create();}
                if(shape.HasError()){error=shape.GetError().c_str();return false;}
                if(c.offset!=glm::vec3(0)) {
                    shape=JPH::RotatedTranslatedShapeSettings(vector(c.offset),JPH::Quat::sIdentity(),shape.Get()).Create();
                    if(shape.HasError()){error=shape.GetError().c_str();return false;}
                }
                JPH::CharacterVirtualSettings settings;
                settings.mShape=shape.Get();settings.mMaxSlopeAngle=glm::radians(c.maxSlopeDegrees);
                settings.mCharacterPadding=characterPadding;
                settings.mSupportingVolume=JPH::Plane(JPH::Vec3::sAxisY(),-(c.offset.y+(c.shape==0?c.halfHeight:0)));
                settings.mMaxStrength=c.maxPushForce;settings.mEnhancedInternalEdgeRemoval=true;
                Character character;character.config=c;character.state.mode=c.mode;character.written=input.transform.translation;
                character.native=std::make_unique<JPH::CharacterVirtual>(&settings,vector(character.written),JPH::Quat::sIdentity(),system.get());
                character.native->SetListener(this);character.native->SetCharacterVsCharacterCollision(&characterCollision);
                characterCollision.Add(character.native.get());
                found=characters.emplace(input.entity.id,std::move(character)).first;
            }
            auto& c=found->second;
            if(auto move=pendingMoves.find(input.entity.id);move!=pendingMoves.end()) {
                c.intent=move->second.first;c.jump=c.jump||move->second.second;pendingMoves.erase(move);
            }
            if(pendingJumps.erase(input.entity.id))c.jump=true;
            if(c.written!=input.transform.translation) {
                c.native->SetPosition(vector(input.transform.translation));c.native->SetLinearVelocity(JPH::Vec3::sZero());
                c.horizontal={};c.state={};c.state.mode=c.config.mode;c.written=input.transform.translation;c.refreshContacts=true;
            }
        }
        std::erase_if(pendingMoves,[&](const auto& item){return !scene().hasComponent<Scene::CharacterControllerComponent>({item.first});});
        std::erase_if(pendingJumps,[&](auto id){return !scene().hasComponent<Scene::CharacterControllerComponent>({id});});
        return true;
    }
    const Scene::CharacterControllerComponent* characterConfig(const JPH::CharacterVirtual* native) const
    {
        for(const auto& [id,c]:characters)if(c.native.get()==native)return &c.config;
        return nullptr;
    }
    bool OnContactValidate(const JPH::CharacterVirtual* native,const JPH::CharacterContact& contact) override
    {
        const auto* c=characterConfig(native);const auto owner=owners.find(contact.mBodyB.GetIndexAndSequenceNumber());
        if(!c||owner==owners.end())return false;
        const auto body=bodies.find(owner->second);if(body==bodies.end())return false;
        const auto& b=body->second.collider;return (c->category&b.mask)&&(b.category&c->mask);
    }
    bool OnCharacterContactValidate(const JPH::CharacterVirtual* a,const JPH::CharacterContact& contact) override
    {
        const auto* ca=characterConfig(a);const auto* cb=characterConfig(contact.mCharacterB);
        return ca&&cb&&(ca->category&cb->mask)&&(cb->category&ca->mask);
    }
    void OnCharacterContactAdded(const JPH::CharacterVirtual*,const JPH::CharacterContact&,JPH::CharacterContactSettings& settings) override
    { settings.mCanPushCharacter=false; }
    void OnCharacterContactPersisted(const JPH::CharacterVirtual*,const JPH::CharacterContact&,JPH::CharacterContactSettings& settings) override
    { settings.mCanPushCharacter=false; }
    void OnAdjustBodyVelocity(const JPH::CharacterVirtual* native,const JPH::Body&,JPH::Vec3& linear,JPH::Vec3& angular) override
    {
        if(const auto* c=characterConfig(native);c&&c->mode==1) {
            linear=characterVector(*c,linear);
            // Keep only angular velocity around the plane normal, so a platform
            // cannot inject a depth velocity through its supporting contact point.
            const auto normal=vector(c->planeNormal);angular=normal*angular.Dot(normal);
        }
    }
    void constrainContact(const JPH::CharacterVirtual* native,JPH::Vec3Arg normal,JPH::Vec3Arg incoming,JPH::Vec3& solved)
    {
        const auto* c=characterConfig(native);if(!c||c->mode!=1)return;
        const auto tangent=characterVector(*c,normal);
        const float length=tangent.LengthSq();
        // Retain the native contact's required normal velocity, including its
        // penetration recovery term, but solve for that velocity IN the plane.
        const float required=solved.Dot(normal);
        solved=characterVector(*c,solved);
        if(length>1e-6F)solved+=tangent*(std::max(0.0F,required-solved.Dot(normal))/length);
        else solved=characterVector(*c,incoming); // No in-plane separating direction.
    }
    void OnContactSolve(const JPH::CharacterVirtual* native,const JPH::BodyID&,const JPH::SubShapeID&,JPH::RVec3Arg,
        JPH::Vec3Arg normal,JPH::Vec3Arg,const JPH::PhysicsMaterial*,JPH::Vec3Arg incoming,JPH::Vec3& solved) override
    { constrainContact(native,normal,incoming,solved); }
    void OnCharacterContactSolve(const JPH::CharacterVirtual* native,const JPH::CharacterVirtual*,const JPH::SubShapeID&,JPH::RVec3Arg,
        JPH::Vec3Arg normal,JPH::Vec3Arg,const JPH::PhysicsMaterial*,JPH::Vec3Arg incoming,JPH::Vec3& solved) override
    { constrainContact(native,normal,incoming,solved); }
    void updateCharacters(float dt)
    {
        const auto broad=system->GetDefaultBroadPhaseLayerFilter(1);
        const auto object=system->GetDefaultLayerFilter(1);
        for(auto& [id,c]:characters) {
            auto& n=*c.native;
            const auto start=n.GetPosition();
            const bool wasGrounded=c.state.ground==CharacterGroundState::Grounded;
            // Refresh only after creation/teleport. Refreshing every frame can
            // mark sensor contacts as already handled before MoveShape sees them.
            if(c.refreshContacts) {
                n.RefreshContacts(broad,object,CharacterSolidFilter{}, {},*allocator);
                c.refreshContacts=false;
            }
            n.UpdateGroundVelocity();
            const bool grounded=n.GetGroundState()==JPH::CharacterBase::EGroundState::OnGround;
            const auto& cfg=c.config;
            const auto desired=c.intent*cfg.speed;
            const auto change=desired-c.horizontal;
            const float length=glm::length(change), amount=cfg.acceleration*(grounded?1:cfg.airControl)*dt;
            c.horizontal+=length>amount&&length>0?change*(amount/length):change;
            const auto previous=n.GetLinearVelocity();
            float vertical=previous.GetY();
            JPH::Vec3 support=JPH::Vec3::sZero();
            c.state.jumped=false;c.state.landed=false;
            if(grounded&&vertical-n.GetGroundVelocity().GetY()<0.1F) {
                vertical=0;support=characterVector(cfg,n.GetGroundVelocity());
                if(c.jump){vertical=cfg.jumpSpeed;c.state.jumped=true;}
            }
            c.jump=false;
            auto velocity=vector(c.horizontal)+JPH::Vec3(0,vertical,0)+support+vector(gravity)*(cfg.gravityScale*dt);
            n.SetLinearVelocity(characterVector(cfg,velocity));
            JPH::CharacterVirtual::ExtendedUpdateSettings settings;
            settings.mWalkStairsStepUp=JPH::Vec3(0,cfg.stepHeight,0);
            settings.mStickToFloorStepDown=JPH::Vec3(0,-cfg.stickDistance,0);
            n.ExtendedUpdate(dt,vector(gravity)*cfg.gravityScale,settings,broad,object,{}, {},*allocator);
            auto carried=characterVector(cfg,n.GetLinearVelocity());
            for(const auto& contact:n.GetActiveContacts())if(!contact.mIsSensorB&&!contact.mWasDiscarded
                &&contact.mHadCollision&&contact.mContactNormal.GetY()<-0.5F&&carried.GetY()>0)carried.SetY(0);
            n.SetLinearVelocity(carried);
            const auto v=characterVector(cfg,JPH::Vec3(n.GetPosition()-start)/dt), normal=n.GetGroundNormal(), gv=characterVector(cfg,n.GetGroundVelocity());
            c.state.velocity={v.GetX(),v.GetY(),v.GetZ()};c.state.groundNormal={normal.GetX(),normal.GetY(),normal.GetZ()};
            c.state.groundVelocity={gv.GetX(),gv.GetY(),gv.GetZ()};
            c.state.ground=static_cast<CharacterGroundState>(n.GetGroundState());c.state.mode=cfg.mode;
            c.state.landed=!wasGrounded&&c.state.ground==CharacterGroundState::Grounded;
            c.state.groundEntity={};const auto owner=owners.find(n.GetGroundBodyID().GetIndexAndSequenceNumber());
            if(owner!=owners.end())c.state.groundEntity=owner->second;
        }
    }
    void collectCharacterContacts(std::map<TouchKey,bool>& result) const
    {
        for(const auto& [id,c]:characters)for(const auto& contact:c.native->GetActiveContacts()) {
            Core::Uuid other,child;bool trigger=false;
            if(contact.mCharacterB) {
                for(const auto& [uuid,b]:characters)if(b.native->GetID()==contact.mCharacterIDB){other=uuid;break;}
            } else {
                const auto owner=owners.find(contact.mBodyB.GetIndexAndSequenceNumber());if(owner==owners.end())continue;
                const auto body=bodies.find(owner->second);if(body==bodies.end())continue;
                const auto& filter=body->second.collider;
                if(!(filter.category&c.config.mask)||!(c.config.category&filter.mask))continue;
                other=owner->second;child=leaf(body->second,contact.mSubShapeIDB);trigger=filter.trigger;
            }
            if(!other.isValid()||contact.mDistance>0.025F||(!trigger&&contact.mWasDiscarded))continue;
            result[ordered(id,other,id,child.isValid()?child:other)]=trigger;
        }
    }
    Scene::Scene* target;
    Scene::Scene& scene() const { return *target; }
    glm::vec3 gravity;
    MeshProvider meshes;
    bool deterministic;
    std::unique_ptr<JoltRuntime> runtime;
    std::map<Core::Uuid,Part> preparedParts;
    JPH::uint64 nextLeafToken=0;
    JPH::RefConst<JPH::Shape> emptyShape;
    BroadPhase broadPhase;
    BroadPhaseFilter broadPhaseFilter;
    PairFilter pairFilter;
    std::unique_ptr<JPH::TempAllocatorImplWithMallocFallback> allocator;
    std::unique_ptr<JPH::JobSystem> jobs;
    unsigned workerCount=0;
    bool countedWorld=false;
    std::unique_ptr<JPH::PhysicsSystem> system;
    std::vector<Operation> operations;
    std::map<Core::Uuid, Body> bodies;
    std::map<JPH::uint32, Core::Uuid> owners;
    std::map<NativeContact,Contact> contacts;
    std::map<TouchKey,bool> touching;
    std::mutex eventMutex;
    std::vector<CollisionEvent3D> events;
};

PhysicsWorld3D::ResourceCounts PhysicsWorld3D::activeResources() noexcept
{ return {activeWorlds.load(),activeWorkers.load()}; }

PhysicsWorld3D::PhysicsWorld3D(Scene::Scene& scene, glm::vec3 gravity, MeshProvider meshes, bool deterministic)
    : impl_(std::make_unique<Impl>(scene, gravity, std::move(meshes), deterministic)) {}
PhysicsWorld3D::~PhysicsWorld3D() = default;
bool PhysicsWorld3D::prepare(std::string& error) { return impl_->prepare(error); }
bool PhysicsWorld3D::start(std::string& error) { return prepare(error) && impl_->apply(error); }
bool PhysicsWorld3D::advance(double seconds, std::string& error)
{
    impl_->events.clear();
    if (!std::isfinite(seconds) || seconds <= 0 || seconds > 0.1) {
        error = "Physics fixed step must be in (0, 0.1] seconds"; return false;
    }
    if (!impl_->apply(error)) return false;
    impl_->updateCharacters(static_cast<float>(seconds));
    for(const auto& [id,c]:impl_->characters)if(c.config.mode==1) {
        const auto p=c.native->GetPosition();
        if(std::abs((p-vector(c.config.planeOrigin)).Dot(vector(c.config.planeNormal)))>1e-4F) {
            error="Character planar solver exceeded depth tolerance";return false;
        }
    }
    const auto result = impl_->system->Update(static_cast<float>(seconds), 1, impl_->allocator.get(), impl_->jobs.get());
    if (result != JPH::EPhysicsUpdateError::None) { error = "Jolt update capacity exceeded"; return false; }
    // Reduce to entity pairs after the barrier: replacement bodies may add a
    // contact before the retired body's removal callback arrives in this Update.
    std::map<Impl::TouchKey,bool> touching;
    for (const auto& [ids,pair] : impl_->contacts) touching[pair.entities]=pair.trigger;
    impl_->collectCharacterContacts(touching);
    for (const auto& [pair,trigger] : impl_->touching) if (!touching.contains(pair)||touching.at(pair)!=trigger)
        impl_->events.push_back({{std::get<0>(pair)},{std::get<1>(pair)},trigger,false,std::get<2>(pair),std::get<3>(pair)});
    for (const auto& [pair,trigger] : touching) if (!impl_->touching.contains(pair)||impl_->touching.at(pair)!=trigger)
        impl_->events.push_back({{std::get<0>(pair)},{std::get<1>(pair)},trigger,true,std::get<2>(pair),std::get<3>(pair)});
    impl_->touching.swap(touching);
    // Retired BodyIDs must remain resolvable through this Update's removed callbacks.
    std::map<JPH::uint32, Core::Uuid> current;
    for (const auto& [uuid, body] : impl_->bodies) current.emplace(body.id.GetIndexAndSequenceNumber(), uuid);
    impl_->owners.swap(current);
    std::ranges::sort(impl_->events, [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        if (a.second != b.second) return a.second < b.second;
        if(a.firstCollider!=b.firstCollider)return a.firstCollider<b.firstCollider;
        if(a.secondCollider!=b.secondCollider)return a.secondCollider<b.secondCollider;
        return a.began < b.began;
    });
    return true;
}
void PhysicsWorld3D::writeBack()
{
    for(auto& [id,c]:impl_->characters) {
        const auto p=c.native->GetPosition();c.written={p.GetX(),p.GetY(),p.GetZ()};
        impl_->scene().getComponent<Scene::TransformComponent>({id}).translation=c.written;
    }
    auto& api = impl_->system->GetBodyInterface();
    for (const auto& [uuid, body] : impl_->bodies) {
        if(!impl_->scene().hasComponent<Scene::RigidBody3DComponent>({uuid}))continue;
        auto& t = impl_->scene().getComponent<Scene::TransformComponent>({uuid});
        JPH::RVec3 p; JPH::Quat q;
        api.GetPositionAndRotation(body.id, p, q);
        t.translation = {p.GetX(), p.GetY(), p.GetZ()};
        t.rotation = Scene::canonicalRotation(glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ()));
        if (impl_->scene().hasComponent<Scene::RigidBody3DComponent>({uuid})) {
            const auto v = api.GetLinearVelocity(body.id);
            auto& config=impl_->scene().getComponent<Scene::RigidBody3DComponent>({uuid});
            config.linearVelocity = {v.GetX(), v.GetY(), v.GetZ()};
            const auto angular=api.GetAngularVelocity(body.id);config.angularVelocity={angular.GetX(),angular.GetY(),angular.GetZ()};
        }
    }
}
bool PhysicsWorld3D::step(double seconds, std::string& error)
{
    impl_->events.clear();
    if (!std::isfinite(seconds) || seconds <= 0 || seconds > 0.1) {
        error = "Physics fixed step must be in (0, 0.1] seconds"; return false;
    }
    if (!prepare(error) || !advance(seconds, error)) return false;
    writeBack();
    return true;
}
std::size_t PhysicsWorld3D::bodyCount() const { return impl_->bodies.size(); }
const std::vector<CollisionEvent3D>& PhysicsWorld3D::events() const { return impl_->events; }
}

void Arc::Physics::PhysicsWorld3D::rebindScene(Scene::Scene& scene) noexcept { impl_->target = &scene; }

namespace Arc::Physics
{
namespace {
void validateQuery(glm::vec3 p,glm::vec3 delta,QueryFilter filter) {
    if(!finiteVector(p)||!finiteVector(delta)||glm::any(glm::greaterThan(glm::abs(p),glm::vec3(1e6F)))
        ||glm::any(glm::greaterThan(glm::abs(delta),glm::vec3(1e6F)))||filter.mask<0||filter.mask>65535)
        throw std::invalid_argument("Invalid physics query coordinates or mask");
}
}
std::vector<QueryHit> PhysicsWorld3D::raycast(glm::vec3 origin,glm::vec3 delta,QueryFilter filter) const
{
    validateQuery(origin,delta,filter);std::vector<QueryHit> out;
    if(!impl_->system||glm::length(delta)<1e-8F)return out;
    JPH::AllHitCollisionCollector<JPH::CastRayCollector> collector;
    impl_->system->GetNarrowPhaseQuery().CastRay(JPH::RRayCast(vector(origin),vector(delta)),JPH::RayCastSettings{},collector);
    for(const auto& hit:collector.mHits){
        auto owner=impl_->owners.find(hit.mBodyID.GetIndexAndSequenceNumber());if(owner==impl_->owners.end())continue;
        const auto body=impl_->bodies.find(owner->second);if(body==impl_->bodies.end())continue;
        const auto child=impl_->leaf(body->second,hit.mSubShapeID2);
        const auto& c=body->second.collider;if(!child.isValid()||child==filter.ignore||owner->second==filter.ignore||!(c.category&filter.mask)||(!filter.includeSensors&&c.trigger))continue;
        const auto p=origin+delta*hit.mFraction;
        JPH::BodyLockRead lock(impl_->system->GetBodyLockInterface(),hit.mBodyID);
        if(!lock.Succeeded())continue;
        const auto n=hit.mFraction==0?-vector(glm::normalize(delta)):
            lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2,vector(p));
        out.push_back({owner->second,p,{n.GetX(),n.GetY(),n.GetZ()},hit.mFraction,Scene::PhysicsBackend::Jolt,{},child});
    }
    for(const auto& [id,c]:impl_->characters) {
        if(id==filter.ignore||!(c.config.category&filter.mask))continue;
        const auto shape=c.native->GetTransformedShape();JPH::RayCastResult hit;
        if(shape.CastRay(JPH::RRayCast(vector(origin),vector(delta)),hit)) {
            const auto p=origin+delta*hit.mFraction;const auto n=hit.mFraction==0?-vector(glm::normalize(delta)):shape.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2,vector(p));
            out.push_back({id,p,{n.GetX(),n.GetY(),n.GetZ()},hit.mFraction,Scene::PhysicsBackend::Jolt,{}});
        }
    }
    std::ranges::sort(out,[](const auto& a,const auto& b){return a.fraction!=b.fraction?a.fraction<b.fraction:a.entity<b.entity;});
    std::set<Core::Uuid> seen;std::erase_if(out,[&](const auto& h){return !seen.insert(h.collider.isValid()?h.collider:h.entity).second;});return out;
}
std::vector<QueryHit> PhysicsWorld3D::overlapPoint(glm::vec3 point,QueryFilter filter) const
{
    validateQuery(point,{},filter);std::vector<QueryHit> out;if(!impl_->system)return out;
    JPH::AllHitCollisionCollector<JPH::CollidePointCollector> collector;
    impl_->system->GetNarrowPhaseQuery().CollidePoint(vector(point),collector);
    std::set<Core::Uuid> seen;
    for(const auto& hit:collector.mHits){auto owner=impl_->owners.find(hit.mBodyID.GetIndexAndSequenceNumber());if(owner==impl_->owners.end())continue;
        const auto body=impl_->bodies.find(owner->second);if(body==impl_->bodies.end())continue;
        const auto child=impl_->leaf(body->second,hit.mSubShapeID2);
        const auto& c=body->second.collider;if(!child.isValid()||child==filter.ignore||owner->second==filter.ignore||!(c.category&filter.mask)||(!filter.includeSensors&&c.trigger)||!seen.insert(child).second)continue;
        out.push_back({owner->second,point,{},0,Scene::PhysicsBackend::Jolt,{},child});
    }
    for(const auto& [id,c]:impl_->characters) {
        if(id==filter.ignore||!(c.config.category&filter.mask))continue;
        JPH::AllHitCollisionCollector<JPH::CollidePointCollector> hits;
        c.native->GetTransformedShape().CollidePoint(vector(point),hits);
        if(!hits.mHits.empty())out.push_back({id,point,{},0,Scene::PhysicsBackend::Jolt,{}});
    }
    std::ranges::sort(out,{},&QueryHit::entity);return out;
}
std::vector<DebugLine> PhysicsWorld3D::debugLines() const
{
    std::vector<DebugLine> lines;
    for(const auto& op:impl_->operations){
        if(!op.shape)continue;
        glm::vec3 position=op.transform.translation;auto q=op.transform.rotation;
        if(impl_->system){const auto found=impl_->bodies.find(op.entity.id);if(found!=impl_->bodies.end()){
            JPH::RVec3 p;JPH::Quat r;impl_->system->GetBodyInterface().GetPositionAndRotation(found->second.id,p,r);
            position={p.GetX(),p.GetY(),p.GetZ()};q=glm::quat(r.GetW(),r.GetX(),r.GetY(),r.GetZ());}}
        // Native compound shapes deliberately reject GetTrianglesStart. Each
        // planned leaf already carries its exact transform relative to the body.
        for(const auto& part:op.parts) {
            const auto leafRotation=q*part.orientation;
            const auto com=part.shape->GetCenterOfMass();
            const auto leafPosition=position+q*part.position+leafRotation*glm::vec3(com.GetX(),com.GetY(),com.GetZ());
            JPH::Shape::GetTrianglesContext context;
            part.shape->GetTrianglesStart(context,JPH::AABox::sBiggest(),vector(leafPosition),rotation(leafRotation),JPH::Vec3::sReplicate(1));
            JPH::Float3 vertices[96];int count=0;
            const auto color=part.collider.trigger?triggerDebugColor:colliderDebugColor;
            while((count=part.shape->GetTrianglesNext(context,32,vertices))>0){
                for(int i=0;i<count;++i)for(int edge=0;edge<3;++edge){const auto& a=vertices[i*3+edge];const auto& b=vertices[i*3+(edge+1)%3];
                    lines.push_back({{a.x,a.y,a.z},{b.x,b.y,b.z},color,Scene::PhysicsBackend::Jolt,part.entity});if(lines.size()>=65536)return lines;}
            }
        }
    }
    for(const auto& [id,c]:impl_->characters) {
        const auto p=c.native->GetPosition();appendCharacterDebugLines(lines,{p.GetX(),p.GetY(),p.GetZ()},c.config,c.state,id);
    }
    // The Scene viewport prepares a preview world without starting simulation.
    for(const auto& input:impl_->characterInputs)if(!impl_->characters.contains(input.entity.id))
        appendCharacterDebugLines(lines,input.transform.translation,input.config,{},input.entity.id);
    return lines;
}
}

namespace Arc::Physics
{
bool PhysicsWorld3D::moveCharacter(Scene::Entity e,glm::vec3 intent,bool jump,std::string& error)
{
    const auto found=impl_->characters.find(e.id);
    if(!impl_->scene().hasComponent<Scene::CharacterControllerComponent>(e)
        ||!Scene::validCharacterController(impl_->scene().getComponent<Scene::CharacterControllerComponent>(e))||!finiteVector(intent)||glm::any(glm::greaterThan(glm::abs(intent),glm::vec3(1)))) {
        error="Character move requires a live controller and finite world intent in [-1,1]";return false;
    }
    intent.y=0;const auto planar=characterVector(impl_->scene().getComponent<Scene::CharacterControllerComponent>(e),vector(intent));
    intent={planar.GetX(),planar.GetY(),planar.GetZ()};
    const auto length=glm::length(intent);intent=length>1?intent/length:intent;
    if(found==impl_->characters.end()) {
        auto& pending=impl_->pendingMoves[e.id];pending.first=intent;pending.second=pending.second||jump;
    } else {found->second.intent=intent;found->second.jump=found->second.jump||jump;}error.clear();return true;
}
CharacterState PhysicsWorld3D::characterState(Scene::Entity e) const
{
    const auto found=impl_->characters.find(e.id);
    if(!impl_->scene().hasComponent<Scene::CharacterControllerComponent>(e))throw std::invalid_argument("Entity has no live character controller");
    if(found==impl_->characters.end()){CharacterState state;state.mode=impl_->scene().getComponent<Scene::CharacterControllerComponent>(e).mode;return state;}
    return found->second.state;
}
}

bool Arc::Physics::PhysicsWorld3D::jumpCharacter(Scene::Entity e,std::string& error)
{
    const auto found=impl_->characters.find(e.id);
    if(!impl_->scene().hasComponent<Scene::CharacterControllerComponent>(e)) {error="Entity has no live character controller";return false;}
    if(found==impl_->characters.end())impl_->pendingJumps.insert(e.id);else found->second.jump=true;error.clear();return true;
}

std::optional<Arc::Physics::TriangleMesh> Arc::Physics::convexHullGeometry(
    const std::vector<glm::vec3>& points,std::string& error,const ConvexHullOptions& options,ConvexHullReport* report)
try {
    error.clear();
    if(report)*report={};
    if(options.maxVertices<4||options.maxVertices>256||!std::isfinite(options.tolerance)
        ||options.tolerance<=0||options.tolerance>1){error="Convex hull requires a 4..256 vertex budget and tolerance in (0,1] metres";return {};}
    if(points.size()<4||points.size()>65536){error="Convex generation requires 4..65536 input points";return {};}
    auto unique=points;
    for(auto point:unique)if(!finiteVector(point)||glm::any(glm::greaterThan(glm::abs(point),glm::vec3(10000)))){error="Convex point is nonfinite or outside 10000 metres";return {};}
    std::ranges::sort(unique,[](auto a,auto b){return std::tie(a.x,a.y,a.z)<std::tie(b.x,b.y,b.z);});
    unique.erase(std::unique(unique.begin(),unique.end()),unique.end());
    if(unique.size()<4){error="Convex generation needs four distinct noncoplanar points";return {};}
    JoltRuntime runtime;
    JPH::ConvexHullBuilder::Positions positions;for(auto point:unique)positions.push_back(JPH::Vec3(point.x,point.y,point.z));
    JPH::ConvexHullBuilder builder(positions);const char* message=nullptr;
    const auto outcome=builder.Initialize(static_cast<int>(options.maxVertices),options.tolerance,message);
    if(outcome!=JPH::ConvexHullBuilder::EResult::Success&&outcome!=JPH::ConvexHullBuilder::EResult::MaxVerticesReached){error=message?message:"Convex hull generation failed";return {};}
    JPH::Vec3 centre;float volume=0;builder.GetCenterOfMassAndVolume(centre,volume);
    if(!std::isfinite(volume)||volume<=1e-9F||builder.GetNumVerticesUsed()>static_cast<int>(options.maxVertices)){error="Convex hull must have positive volume within the requested vertex budget";return {};}
    TriangleMesh hull;std::map<int,std::uint32_t> indices;
    for(const auto* face:builder.GetFaces()) {
        if(face->mRemoved)continue;
        std::vector<std::uint32_t> polygon;const auto* first=face->mFirstEdge;const auto* edge=first;
        do {
            auto [found,inserted]=indices.emplace(edge->mStartIdx,static_cast<std::uint32_t>(hull.vertices.size()));
            if(inserted)hull.vertices.push_back(unique[edge->mStartIdx]);
            polygon.push_back(found->second);edge=edge->mNextEdge;
        }while(edge!=first);
        for(std::size_t i=1;i+1<polygon.size();++i)hull.indices.insert(hull.indices.end(),{polygon[0],polygon[i],polygon[i+1]});
    }
    JPH::ConvexHullBuilder::Face* worstFace=nullptr;float maxError=0,coplanarDistance=0;int worstPoint=-1;
    builder.DetermineMaxError(worstFace,maxError,worstPoint,coplanarDistance);
    if(!std::isfinite(maxError)){error="Convex hull approximation error is nonfinite";return {};}
    if(report)*report={unique.size(),hull.vertices.size(),options.tolerance,std::max(0.0F,maxError),
        outcome==JPH::ConvexHullBuilder::EResult::MaxVerticesReached};
    return hull;
}catch(const std::exception& exception){error=exception.what();return {};}
