#include <Arc/Physics/PhysicsWorld2D.h>
#include <Arc/Physics/PhysicsAttachment.h>
#include <Arc/Physics/Collider2DGeometry.h>
#include <array>
#include <tuple>
#include <box2d/box2d.h>

#include <algorithm>
#include <cmath>
#include <chrono>
#include <map>
#include <set>

namespace Arc::Physics
{
class PhysicsWorld2D::Impl
{
public:
    struct Part {
        Core::Uuid entity;
        Scene::BoxCollider2DComponent collider;
        std::array<glm::vec2,4> vertices{};
        RoundCollider2DGeometry round;
        bool operator==(const Part&) const = default;
    };
    using TouchKey=std::tuple<Core::Uuid,Core::Uuid,Core::Uuid,Core::Uuid>;
    struct Body
    {
        b2BodyId id;
        b2ShapeId shape;
        Scene::RigidBody2DComponent config;
        Scene::BoxCollider2DComponent collider;
        glm::vec2 scale;
        glm::vec2 position;
        float angle;
        std::shared_ptr<std::vector<Part>> parts;
        std::vector<b2ShapeId> shapes;
        bool ownCollider=true;
    };
    struct Operation
    {
        Scene::Entity entity;
        Scene::TransformComponent transform;
        Scene::RigidBody2DComponent config;
        Scene::BoxCollider2DComponent collider;
        bool ownCollider=true;
        std::shared_ptr<std::vector<Part>> parts;
    };
    explicit Impl(Scene::Scene& scene, glm::vec2 gravity) : target(&scene), gravity(gravity) {}
    ~Impl() { if (b2World_IsValid(world)) b2DestroyWorld(world); }

    bool prepare(std::string& error, PhysicsSyncTimings* timings = nullptr)
    {
        using Clock = std::chrono::steady_clock;
        if (timings) *timings = {};
        if (!std::isfinite(gravity.x) || !std::isfinite(gravity.y)
            || std::abs(gravity.x) > 1000 || std::abs(gravity.y) > 1000)
        { error = "Invalid Box2D gravity"; return false; }
        const auto begin = timings ? Clock::now() : Clock::time_point{};
        // Validate the entire scene before making Box2D calls (its API asserts on invalid data).
        // No host/script callbacks run in sync; release this borrow before event dispatch.
        const auto entities = scene().borrowEntities();
        operations.clear();
        bool attachments=false;
        for (const auto entity : entities)
        {
            const bool hasBody = scene().hasComponent<Scene::RigidBody2DComponent>(entity);
            const bool hasBox = scene().hasComponent<Scene::BoxCollider2DComponent>(entity);
            if (!hasBody && !hasBox) continue;
            auto t = scene().getComponent<Scene::TransformComponent>(entity);
            bool independentChild=false;
            if(t.parent&&!hasBody){
                attachments=true;auto attached=resolveColliderAttachment(scene(),entity,Scene::PhysicsBackend::Box2D,error);if(!attached)return false;
                if(!attached->implicitStatic)continue;
                t.translation=glm::vec3(scene().worldTransform(entity)[3]);t.rotation={1,0,0,0};t.scale={1,1,1};t.parent.reset();independentChild=true;
            }
            const bool validTransform = !t.parent && Scene::validTransform(t) && t.planar()
                && std::abs(t.translation.x) <= 1e6F && std::abs(t.translation.y) <= 1e6F;
            bool valid = validTransform;
            Scene::RigidBody2DComponent config;
            config.bodyType = 0;
            if (hasBody)
            {
                config = scene().getComponent<Scene::RigidBody2DComponent>(entity);
                valid = valid && Scene::validRigidBody2D(config);
            }
            Scene::BoxCollider2DComponent box;
            if (hasBox)
            {
                box = scene().getComponent<Scene::BoxCollider2DComponent>(entity);
                const auto size = glm::abs(glm::vec2(t.scale)) * box.size;
                valid = valid && Scene::validBoxCollider2D(box)
                    && (independentChild||((box.shape!=0||(size.x >= 0.01F && size.y >= 0.01F && size.x <= 10000 && size.y <= 10000))
                    && std::abs(box.offset.x * t.scale.x) <= 10000
                    && std::abs(box.offset.y * t.scale.y) <= 10000));
                if(valid&&!independentChild&&box.shape!=0&&!roundCollider2DGeometry(box,glm::scale(glm::mat4(1),t.scale),error))return false;
            }
            if (!valid)
            {
                if (timings) timings->validationMicroseconds =
                    std::chrono::duration<double, std::micro>(Clock::now() - begin).count();
                error = "Invalid 2D physics entity '" + std::string(scene().entityName(entity))
                    + "': Box2D requires a finite root XY Transform, Z-axis rotation and nonzero XY collider size; Z is visual only";
                return false;
            }
            // Values only: no component pointers survive a Scene edit or callback.
            // Any failure (including allocation) leaves Box2D untouched.
            operations.push_back({entity,t,config,box,hasBox,{}});
            if(!hasBox)attachments=true;
        }
        if(attachments) {
            auto makePart=[&](Scene::Entity e,const glm::mat4& matrix)->std::optional<Part>{
                Part part;part.entity=e.id;part.collider=scene().getComponent<Scene::BoxCollider2DComponent>(e);
                if(!Scene::validBoxCollider2D(part.collider)){error="Invalid child BoxCollider2D";return {};}
                if(part.collider.shape!=0) {
                    const auto geometry=roundCollider2DGeometry(part.collider,matrix,error);if(!geometry)return {};
                    part.round=*geometry;
                    if(glm::any(glm::greaterThan(glm::abs(part.round.centre),glm::vec2(10000)))){error="Box2D attached round collider exceeds local bounds";return {};}
                    return part;
                }
                b2Vec2 points[4];
                for(int i=0;i<4;++i){
                    const auto local=part.collider.offset+part.collider.size*glm::vec2((i==0||i==3)?-0.5F:0.5F,i<2?-0.5F:0.5F);
                    const auto v=glm::vec3(matrix*glm::vec4(local,0,1));
                    if(!finiteVector(v)||std::abs(v.x)>10000||std::abs(v.y)>10000){error="Box2D attached polygon exceeds local bounds";return {};}
                    part.vertices[i]=glm::vec2(v);points[i]={v.x,v.y};
                }
                for(int i=0;i<4;++i){const auto length=glm::length(part.vertices[(i+1)%4]-part.vertices[i]);
                    if(length<0.01F||length>10000){error="Box2D attached polygon edges must be in [0.01,10000] metres";return {};}}
                const auto hull=b2ComputeHull(points,4);
                if(hull.count!=4||!b2ValidateHull(&hull)){error="Box2D attached polygon is degenerate or below hull tolerance";return {};}
                return part;
            };
            for(auto e:entities)if(scene().hasComponent<Scene::BoxCollider2DComponent>(e)
                &&scene().getComponent<Scene::TransformComponent>(e).parent) {
                auto attachment=resolveColliderAttachment(scene(),e,Scene::PhysicsBackend::Box2D,error);if(!attachment)return false;
                auto op=std::lower_bound(operations.begin(),operations.end(),attachment->body.id,
                    [](const Operation& value,Core::Uuid id){return value.entity.id<id;});
                if(op==operations.end()||op->entity!=attachment->body){error="Missing Box2D attachment owner";return false;}
                const auto scaling=attachment->implicitStatic
                    ?glm::translate(glm::mat4(1),-op->transform.translation)*scene().worldTransform(e)
                    :glm::scale(glm::mat4(1),op->transform.scale)*attachment->local;
                if(!op->parts){
                    op->parts=std::make_shared<std::vector<Part>>();
                    if(op->ownCollider&&!attachment->implicitStatic){auto own=makePart(op->entity,glm::scale(glm::mat4(1),op->transform.scale));if(!own)return false;op->parts->push_back(*own);}
                }
                auto part=makePart(e,scaling);if(!part)return false;
                op->parts->push_back(*part);
                if(op->parts->size()>256){error="Box2D compound is limited to 256 colliders per body";return false;}
            }
        }
        const auto validated = timings ? Clock::now() : Clock::time_point{};
        if (timings) timings->validationMicroseconds =
            std::chrono::duration<double, std::micro>(validated - begin).count();
        error.clear();
        return true;
    }

    void apply()
    {
        // Both lists are UUID ordered. Retire absent colliders without rereading Scene.
        auto planned = operations.begin();
        for (auto it = bodies.begin(); it != bodies.end();)
        {
            while (planned != operations.end() && planned->entity.id < it->first) ++planned;
            if (planned == operations.end() || planned->entity.id != it->first)
            {
                retire(it->first, it->second);
                it = bodies.erase(it);
            }
            else ++it;
        }
        for (const auto& operation : operations)
        {
            const auto entity = operation.entity;
            const auto& box = operation.collider;
            const auto& t = operation.transform;
            auto config = operation.config;
            const auto velocity = config.linearVelocity;
            config.linearVelocity = {};
            auto found = bodies.find(entity.id);
            if (found != bodies.end() && (found->second.config != config
                || found->second.ownCollider!=operation.ownCollider || found->second.collider != box || found->second.scale != glm::vec2(t.scale) || (!found->second.parts!=!operation.parts)||(found->second.parts&&operation.parts&&*found->second.parts!=*operation.parts)))
            {
                retire(entity.id, found->second);
                bodies.erase(found);
                found = bodies.end();
            }
            if (found == bodies.end())
            {
                if (!b2World_IsValid(world))
                {
                    auto def = b2DefaultWorldDef();
                    def.gravity = {gravity.x, gravity.y};
                    world = b2CreateWorld(&def);
                }
                auto def = b2DefaultBodyDef();
                def.type = static_cast<b2BodyType>(config.bodyType);
                def.position = {t.translation.x, t.translation.y};
                def.rotation = b2MakeRot(t.rotation2D());
                def.linearVelocity = {velocity.x, velocity.y};
                def.gravityScale = config.gravityScale;
                def.linearDamping = config.linearDamping;
                def.motionLocks.angularZ = config.fixedRotation;
                def.isBullet = config.bullet;
                const auto body = b2CreateBody(world, &def);
                auto createShape=[&](const Scene::BoxCollider2DComponent& c,const b2Polygon& polygon,Core::Uuid child,const RoundCollider2DGeometry* round=nullptr){
                    auto shape=b2DefaultShapeDef();shape.density=c.density;
                    shape.material.friction=c.friction;shape.material.restitution=c.restitution;
                    shape.isSensor=c.trigger;shape.filter.categoryBits=c.category;shape.filter.maskBits=c.mask;
                    shape.enableSensorEvents=true;shape.enableContactEvents=true;
                    b2ShapeId id{};
                    if(c.shape==0)id=b2CreatePolygonShape(body,&shape,&polygon);
                    else {
                        std::string error;const auto geometry=round?*round:*roundCollider2DGeometry(c,glm::scale(glm::mat4(1),t.scale),error);
                        if(c.shape==1||c.halfHeight==0) {
                            const b2Circle circle{{geometry.centre.x,geometry.centre.y},geometry.radius};id=b2CreateCircleShape(body,&shape,&circle);
                        }else {
                            const b2Capsule capsule{{geometry.point1.x,geometry.point1.y},{geometry.point2.x,geometry.point2.y},geometry.radius};id=b2CreateCapsuleShape(body,&shape,&capsule);
                        }
                    }
                    shapeOwners[b2StoreShapeId(id)]={entity.id,child};return id;
                };
                b2ShapeId id{};std::vector<b2ShapeId> shapes;
                if(!operation.parts&&operation.ownCollider) {
                    const auto size=glm::abs(glm::vec2(t.scale))*box.size;
                    const auto offset=glm::vec2(t.scale)*box.offset;
                    b2Polygon polygon{};if(box.shape==0)polygon=b2MakeOffsetBox(size.x*0.5F,size.y*0.5F,{offset.x,offset.y},b2Rot_identity);
                    id=createShape(box,polygon,entity.id);
                }else if(operation.parts)for(const auto& part:*operation.parts) {
                    b2Polygon polygon{};
                    if(part.collider.shape==0){b2Vec2 points[4];for(int i=0;i<4;++i)points[i]={part.vertices[i].x,part.vertices[i].y};const auto hull=b2ComputeHull(points,4);polygon=b2MakePolygon(&hull,0);}
                    shapes.push_back(createShape(part.collider,polygon,part.entity,&part.round));
                }
                // Shape-free dynamic bodies otherwise retain zero inverse mass
                // in Box2D and ignore gravity. This adds mass, never geometry.
                if(!operation.ownCollider&&!operation.parts&&config.bodyType==2) {
                    b2MassData mass{};mass.mass=1;mass.rotationalInertia=1;
                    b2Body_SetMassData(body,mass);
                }
                found=bodies.emplace(entity.id,Body{body,id,config,box,glm::vec2(t.scale),
                    glm::vec2(t.translation),t.rotation2D(),operation.parts,std::move(shapes),operation.ownCollider}).first;
            }
            auto& body = found->second;
            if (body.position != glm::vec2(t.translation) || body.angle != t.rotation2D())
                b2Body_SetTransform(body.id, {t.translation.x, t.translation.y}, b2MakeRot(t.rotation2D()));
            body.position=glm::vec2(t.translation);body.angle=t.rotation2D();
            if (config.bodyType != 0)
                b2Body_SetLinearVelocity(body.id, {velocity.x, velocity.y});
        }
    }

    void retire(Core::Uuid id, const Body& body)
    {
        for (auto it = touching.begin(); it != touching.end();)
        {
            if (std::get<0>(it->first)==id||std::get<1>(it->first)==id)
            {
                events.push_back({{std::get<0>(it->first)},{std::get<1>(it->first)},it->second,false,std::get<2>(it->first),std::get<3>(it->first)});
                it = touching.erase(it);
            }
            else ++it;
        }
        b2DestroyBody(body.id);
        if(body.shapes.empty()&&body.ownCollider)retiredShapes.push_back(b2StoreShapeId(body.shape));
        else for(auto shape:body.shapes)retiredShapes.push_back(b2StoreShapeId(shape));
    }

    void contact(b2ShapeId a, b2ShapeId b, bool trigger, bool began)
    {
        const auto first = shapeOwners.find(b2StoreShapeId(a)), second = shapeOwners.find(b2StoreShapeId(b));
        if (first == shapeOwners.end() || second == shapeOwners.end() || first->second.first == second->second.first) return;
        const auto aa=first->second,bb=second->second;
        const TouchKey key=aa.first<bb.first?TouchKey{aa.first,bb.first,aa.second,bb.second}:TouchKey{bb.first,aa.first,bb.second,aa.second};
        if (began)
        {
            if (touching.emplace(key, trigger).second)
                events.push_back({{std::get<0>(key)},{std::get<1>(key)},trigger,true,std::get<2>(key),std::get<3>(key)});
        }
        else if (const auto found = touching.find(key); found != touching.end())
        {
            events.push_back({{std::get<0>(key)},{std::get<1>(key)},found->second,false,std::get<2>(key),std::get<3>(key)});
            touching.erase(found);
        }
    }

    Scene::Scene* target;
    Scene::Scene& scene() const { return *target; }
    glm::vec2 gravity;
    b2WorldId world{};
    std::map<Core::Uuid, Body> bodies;
    std::vector<Operation> operations;
    std::map<std::uint64_t,std::pair<Core::Uuid,Core::Uuid>> shapeOwners;
    std::map<TouchKey,bool> touching;
    std::vector<std::uint64_t> retiredShapes;
    std::vector<CollisionEvent2D> events;
};

PhysicsWorld2D::PhysicsWorld2D(Scene::Scene& scene, glm::vec2 gravity) : impl_(std::make_unique<Impl>(scene, gravity)) {}
PhysicsWorld2D::~PhysicsWorld2D() = default;
bool PhysicsWorld2D::prepare(std::string& error, PhysicsSyncTimings* timings) { return impl_->prepare(error, timings); }
bool PhysicsWorld2D::start(std::string& error, PhysicsSyncTimings* timings)
{
    if (!prepare(error, timings)) return false;
    const auto begin = timings ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    impl_->apply();
    if (timings) timings->applicationMicroseconds =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin).count();
    return true;
}
bool PhysicsWorld2D::step(double seconds, std::string& error)
{
    impl_->events.clear();
    if (!std::isfinite(seconds) || seconds <= 0 || seconds > 0.1)
    {
        error = "Physics fixed step must be in (0, 0.1] seconds";
        return false;
    }
    if (!prepare(error)) return false;
    advance(seconds);
    writeBack();
    return true;
}
void PhysicsWorld2D::advance(double seconds)
{
    impl_->events.clear();
    impl_->apply();
    if (!b2World_IsValid(impl_->world)) return;
    b2World_Step(impl_->world, static_cast<float>(seconds), 4);
    const auto contacts = b2World_GetContactEvents(impl_->world);
    const auto sensors = b2World_GetSensorEvents(impl_->world);
    for (int i = 0; i < contacts.endCount; ++i)
        impl_->contact(contacts.endEvents[i].shapeIdA, contacts.endEvents[i].shapeIdB, false, false);
    for (int i = 0; i < sensors.endCount; ++i)
        impl_->contact(sensors.endEvents[i].sensorShapeId, sensors.endEvents[i].visitorShapeId, true, false);
    for (int i = 0; i < contacts.beginCount; ++i)
        impl_->contact(contacts.beginEvents[i].shapeIdA, contacts.beginEvents[i].shapeIdB, false, true);
    for (int i = 0; i < sensors.beginCount; ++i)
        impl_->contact(sensors.beginEvents[i].sensorShapeId, sensors.beginEvents[i].visitorShapeId, true, true);
    for (const auto id : impl_->retiredShapes) impl_->shapeOwners.erase(id);
    impl_->retiredShapes.clear();
}
void PhysicsWorld2D::writeBack()
{
    for (auto& [id, body] : impl_->bodies)
    {
        if(!impl_->scene().hasComponent<Scene::RigidBody2DComponent>({id}))continue;
        auto& t = impl_->scene().getComponent<Scene::TransformComponent>({id});
        const auto position = b2Body_GetPosition(body.id);
        t.translation = {static_cast<float>(position.x), static_cast<float>(position.y), t.translation.z};
        t.setRotation2D(b2Rot_GetAngle(b2Body_GetRotation(body.id)));
        body.position = glm::vec2(t.translation);
        body.angle = t.rotation2D();
        if (impl_->scene().hasComponent<Scene::RigidBody2DComponent>({id}))
        {
            const auto v = b2Body_GetLinearVelocity(body.id);
            impl_->scene().getComponent<Scene::RigidBody2DComponent>({id}).linearVelocity = {v.x, v.y};
        }
    }
}
const std::vector<CollisionEvent2D>& PhysicsWorld2D::events() const { return impl_->events; }
std::size_t PhysicsWorld2D::bodyCount() const { return impl_->bodies.size(); }
}

void Arc::Physics::PhysicsWorld2D::rebindScene(Scene::Scene& scene) noexcept { impl_->target = &scene; }

namespace Arc::Physics
{
std::vector<QueryHit> PhysicsWorld2D::raycast(glm::vec2 origin,glm::vec2 delta,QueryFilter filter) const
{
    if(!finiteVector({origin,0})||!finiteVector({delta,0})||glm::any(glm::greaterThan(glm::abs(origin),glm::vec2(1e6F)))
        ||glm::any(glm::greaterThan(glm::abs(delta),glm::vec2(1e6F)))||filter.mask<0||filter.mask>65535)throw std::invalid_argument("Invalid Box2D query");
    std::vector<QueryHit> hits;if(!b2World_IsValid(impl_->world)||glm::length(delta)<1e-8F)return hits;
    for(const auto& [uuid,body]:impl_->bodies)if(uuid!=filter.ignore){
        auto query=[&](b2ShapeId shape,const Scene::BoxCollider2DComponent& c,Core::Uuid child){
            if(child==filter.ignore||!(c.category&filter.mask)||(!filter.includeSensors&&c.trigger))return;
            if(b2Shape_TestPoint(shape,{origin.x,origin.y})) {
                const auto normal=-glm::normalize(delta);hits.push_back({uuid,{origin,0},{normal,0},0,Scene::PhysicsBackend::Box2D,{},child});return;
            }
            const auto hit=b2Shape_CastRay(shape,{origin.x,origin.y},{delta.x,delta.y});
            if(hit.hit)hits.push_back({uuid,{float(hit.point.x),float(hit.point.y),0},{hit.normal.x,hit.normal.y,0},hit.fraction,Scene::PhysicsBackend::Box2D,{},child});
        };
        if(!body.parts){if(body.ownCollider)query(body.shape,body.collider,uuid);}
        else for(std::size_t i=0;i<body.parts->size();++i)query(body.shapes[i],(*body.parts)[i].collider,(*body.parts)[i].entity);
    }
    std::ranges::sort(hits,[](const auto& a,const auto& b){return a.fraction!=b.fraction?a.fraction<b.fraction:a.entity<b.entity;});return hits;
}
std::vector<QueryHit> PhysicsWorld2D::overlapPoint(glm::vec2 point,QueryFilter filter) const
{
    if(!finiteVector({point,0})||glm::any(glm::greaterThan(glm::abs(point),glm::vec2(1e6F)))||filter.mask<0||filter.mask>65535)throw std::invalid_argument("Invalid Box2D point query");
    std::vector<QueryHit> hits;if(!b2World_IsValid(impl_->world))return hits;
    for(const auto& [uuid,body]:impl_->bodies)if(uuid!=filter.ignore){
        auto query=[&](b2ShapeId shape,const Scene::BoxCollider2DComponent& c,Core::Uuid child){
            if(child!=filter.ignore&&(c.category&filter.mask)&&(filter.includeSensors||!c.trigger)&&b2Shape_TestPoint(shape,{point.x,point.y}))
                hits.push_back({uuid,{point,0},{},0,Scene::PhysicsBackend::Box2D,{},child});
        };
        if(!body.parts){if(body.ownCollider)query(body.shape,body.collider,uuid);}
        else for(std::size_t i=0;i<body.parts->size();++i)query(body.shapes[i],(*body.parts)[i].collider,(*body.parts)[i].entity);
    }
    return hits;
}
}

std::vector<Arc::Physics::DebugLine> Arc::Physics::PhysicsWorld2D::debugLines() const
{
    std::vector<DebugLine> lines;
    for(auto e:impl_->scene().borrowEntities())if(impl_->scene().hasComponent<Scene::BoxCollider2DComponent>(e)){
        const auto& c=impl_->scene().getComponent<Scene::BoxCollider2DComponent>(e);const auto& t=impl_->scene().getComponent<Scene::TransformComponent>(e);
        if(!Scene::validBoxCollider2D(c)||!Scene::validTransform(t))continue;
        std::string error;if(!resolveColliderAttachment(impl_->scene(),e,Scene::PhysicsBackend::Box2D,error))continue;
        const auto m=impl_->scene().worldTransform(e);
        const auto color=c.trigger?triggerDebugColor:colliderDebugColor;
        if(c.shape!=0) {
            const auto geometry=roundCollider2DGeometry(c,m,error);if(!geometry)continue;
            const auto emit=[&](glm::vec2 a,glm::vec2 b){lines.push_back({{a,m[3].z},{b,m[3].z},color,Scene::PhysicsBackend::Box2D,e.id});};
            constexpr float pi=3.14159265358979323846F;
            if(c.shape==1||c.halfHeight==0) {
                for(int i=0;i<32;++i){const float a=2*pi*i/32,b=2*pi*(i+1)/32;emit(geometry->centre+geometry->radius*glm::vec2(std::cos(a),std::sin(a)),geometry->centre+geometry->radius*glm::vec2(std::cos(b),std::sin(b)));}
            }else {
                const auto axis=glm::normalize(geometry->point2-geometry->point1);const auto side=glm::vec2(axis.y,-axis.x);
                for(int i=0;i<16;++i){const float a=pi*i/16,b=pi*(i+1)/16;
                    const auto from=geometry->radius*(side*std::cos(a)+axis*std::sin(a)),to=geometry->radius*(side*std::cos(b)+axis*std::sin(b));
                    emit(geometry->point2+from,geometry->point2+to);emit(geometry->point1-from,geometry->point1-to);}
                emit(geometry->point1+side*geometry->radius,geometry->point2+side*geometry->radius);emit(geometry->point1-side*geometry->radius,geometry->point2-side*geometry->radius);
            }
            continue;
        }
        glm::vec3 corners[4];
        for(int i=0;i<4;++i){const auto p=c.offset+c.size*glm::vec2((i==0||i==3)?-0.5F:0.5F,i<2?-0.5F:0.5F);corners[i]=glm::vec3(m*glm::vec4(p,0,1));}
        for(int i=0;i<4;++i)lines.push_back({corners[i],corners[(i+1)%4],color,Scene::PhysicsBackend::Box2D,e.id});
    }
    return lines;
}
