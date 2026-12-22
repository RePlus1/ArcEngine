#include <Arc/Physics/ScenePhysics.h>
#include <Arc/Physics/PhysicsAttachment.h>
#include <Arc/Physics/PhysicsWorld2D.h>
#include <Arc/Physics/PhysicsWorld3D.h>
#include <cmath>
#include <map>
#include <set>
#include <utility>
#include <sstream>
#include <iomanip>
#include <locale>
#include <nlohmann/json.hpp>

namespace Arc::Physics
{
namespace {
bool preflightScene(Scene::Scene& scene, std::string& error, MeshProvider meshes,Core::Uuid* entity)
{
    const auto& settings = scene.physicsSettings();
    if (!Scene::validPhysicsSettings(settings)) { error = "Invalid scene physics settings"; return false; }
    for (auto e : scene.borrowEntities()) {
        const bool box2D = scene.hasComponent<Scene::RigidBody2DComponent>(e) || scene.hasComponent<Scene::BoxCollider2DComponent>(e);
        const bool jolt = scene.hasComponent<Scene::RigidBody3DComponent>(e) || scene.hasComponent<Scene::Collider3DComponent>(e) || scene.hasComponent<Scene::CharacterControllerComponent>(e);
        if (box2D && jolt) {
            if(entity)*entity=e.id;
            error = "Physics backend conflict for entity '" + std::string(scene.entityName(e))
                + "': Box2D and Jolt components cannot share one entity";
            return false;
        }

    }
    const auto used = ScenePhysics::usedWorlds(scene);
    if (used.box2D) {
        PhysicsWorld2D world(scene, glm::vec2(settings.box2DGravity));
        if (!world.prepare(error)) return false;
    }
    if (used.jolt) {
        PhysicsWorld3D world(scene, settings.joltGravity, std::move(meshes));
        if (!world.prepare(error)) return false;
    }
    error.clear();
    return true;
}
}
bool ScenePhysics::preflight(Scene::Scene& scene,std::string& error,MeshProvider meshes)
{return preflightScene(scene,error,std::move(meshes),nullptr);}
ScenePhysics::PreflightResult ScenePhysics::preflightDetailed(Scene::Scene& scene,MeshProvider meshes) {
    PreflightResult result;result.succeeded=preflightScene(scene,result.error,std::move(meshes),&result.entity);return result;
}

class ScenePhysics::Impl final
{
public:
    explicit Impl(Scene::Scene& value, MeshProvider m) : target(&value), meshes(std::move(m)) {}
    MeshProvider meshes;
    Scene::Scene* target;
    Scene::Scene& scene() const { return *target; }
    Scene::PhysicsSettings settings;
    std::unique_ptr<PhysicsWorld2D> box2D;
    std::unique_ptr<PhysicsWorld3D> jolt;
    Core::Uuid session;
    bool running = false;
    bool deterministic = false;
    std::map<Core::Uuid,std::pair<glm::vec3,bool>> pendingCharacterMoves;
    std::set<Core::Uuid> pendingCharacterJumps;
    bool dispatching = false;
    bool stopRequested = false;
    std::vector<CollisionEvent> events;
    std::vector<SceneEdit> deferred;
    std::map<Core::Uuid, Scene::PhysicsBackend> ownership;
    bool validateOwnership(Scene::Scene& candidate, std::string& error) const
    {
        for (auto e : candidate.borrowEntities()) {
            const bool a = candidate.hasComponent<Scene::RigidBody2DComponent>(e) || candidate.hasComponent<Scene::BoxCollider2DComponent>(e);
            const bool b = candidate.hasComponent<Scene::RigidBody3DComponent>(e) || candidate.hasComponent<Scene::Collider3DComponent>(e) || candidate.hasComponent<Scene::CharacterControllerComponent>(e);
            if (a && b) {
                error = "Physics backend conflict or disabled world for entity '" + std::string(candidate.entityName(e)) + "'"; return false;
            }
            if (a || b) {
                const auto backend = a ? Scene::PhysicsBackend::Box2D : Scene::PhysicsBackend::Jolt;
                const auto previous = ownership.find(e.id);
                if (previous != ownership.end() && previous->second != backend) {
                    error = "Entity physics backend cannot change while running; Stop before conversion"; return false;
                }
            }
        }
        return true;
    }
};
ScenePhysics::ScenePhysics(Scene::Scene& scene, MeshProvider meshes) : impl_(std::make_unique<Impl>(scene,std::move(meshes))) {}
ScenePhysics::~ScenePhysics() = default;
bool ScenePhysics::start(std::string& error, bool deterministic)
{
    if (impl_->dispatching) { error = "Cannot start physics during event dispatch; defer the change"; return false; }
    if (impl_->running) { error = "Scene physics is already running; Stop before restarting or changing backends"; return false; }
    if (!preflight(impl_->scene(), error, impl_->meshes)) return false;
    const auto settings = impl_->scene().physicsSettings();
    const auto used = usedWorlds(impl_->scene());
    std::unique_ptr<PhysicsWorld2D> box2D;
    std::unique_ptr<PhysicsWorld3D> jolt;
    std::map<Core::Uuid, Scene::PhysicsBackend> ownership;
    try {
        for (auto e : impl_->scene().borrowEntities()) {
            if (impl_->scene().hasComponent<Scene::RigidBody2DComponent>(e)||impl_->scene().hasComponent<Scene::BoxCollider2DComponent>(e)) ownership[e.id] = Scene::PhysicsBackend::Box2D;
            if (impl_->scene().hasComponent<Scene::RigidBody3DComponent>(e)||impl_->scene().hasComponent<Scene::Collider3DComponent>(e) || impl_->scene().hasComponent<Scene::CharacterControllerComponent>(e)) ownership[e.id] = Scene::PhysicsBackend::Jolt;
        }
        if (used.box2D) {
            box2D = std::make_unique<PhysicsWorld2D>(impl_->scene(), glm::vec2(settings.box2DGravity));
            if (!box2D->start(error)) return false;
        }
        if (used.jolt) {
            jolt = std::make_unique<PhysicsWorld3D>(impl_->scene(), settings.joltGravity, impl_->meshes, deterministic);
            if (!jolt->start(error)) return false;
        }
    } catch (const std::exception& e) { error = std::string("Unable to initialize scene physics: ") + e.what(); return false; }
    const auto session = Core::Uuid::generate();
    impl_->box2D = std::move(box2D);
    impl_->jolt = std::move(jolt);
    impl_->settings = settings;
    impl_->deterministic = deterministic;
    impl_->session = session;
    impl_->running = true;
    impl_->stopRequested = false;
    impl_->events.clear();
    impl_->deferred.clear();
    impl_->ownership = std::move(ownership);
    error.clear();
    return true;
}
bool ScenePhysics::step(double seconds, std::string& error)
{
    if (!impl_->running || impl_->dispatching) { error = "Scene physics is stopped or dispatching events"; return false; }
    impl_->events.clear();
    if (!std::isfinite(seconds) || seconds <= 0 || seconds > 0.1) {
        error = "Physics fixed step must be in (0, 0.1] seconds"; return false;
    }
    if (impl_->scene().physicsSettings() != impl_->settings) {
        error = "Physics world settings cannot change while running; Stop before reconfiguring"; return false;
    }
    if (!impl_->deferred.empty()) {
        auto edits = std::exchange(impl_->deferred, {});
        Scene::Scene candidate = impl_->scene();
        for (auto& edit : edits) if (!edit(candidate, error)) return false;
        if (candidate.physicsSettings() != impl_->settings) {
            error = "Deferred edits cannot change active physics worlds"; return false;
        }
        if (!preflight(candidate, error, impl_->meshes) || !impl_->validateOwnership(candidate, error)) return false;
        impl_->scene() = std::move(candidate);
    }
    // Collect and validate BOTH inputs before applying to either native world.
    // No Scene or Lua callbacks run until every job and Transform writeback finishes.
    if (!impl_->validateOwnership(impl_->scene(), error)) return false;
    // A newly spawned backend activates lazily, without advancing either existing world.
    std::unique_ptr<PhysicsWorld2D> newBox;
    std::unique_ptr<PhysicsWorld3D> newJolt;
    const auto used = usedWorlds(impl_->scene());
    try {
        if (used.box2D && !impl_->box2D) {
            newBox = std::make_unique<PhysicsWorld2D>(impl_->scene(),glm::vec2(impl_->settings.box2DGravity));
            if (!newBox->start(error)) return false;
        }
        if (used.jolt && !impl_->jolt) {
            newJolt = std::make_unique<PhysicsWorld3D>(
                impl_->scene(), impl_->settings.joltGravity, impl_->meshes, impl_->deterministic);
            if (!newJolt->start(error)) return false;
        }
    } catch (const std::exception& e) { error=e.what();return false; }
    if (impl_->box2D && !impl_->box2D->prepare(error)) return false;
    if (impl_->jolt && !impl_->jolt->prepare(error)) return false;
    if (newBox) impl_->box2D=std::move(newBox);
    if (newJolt) impl_->jolt=std::move(newJolt);
    if(impl_->jolt) {
        for(const auto& [id,input]:impl_->pendingCharacterMoves)if(impl_->scene().hasComponent<Scene::CharacterControllerComponent>({id}))
            if(!impl_->jolt->moveCharacter({id},input.first,input.second,error))return false;
        for(auto id:impl_->pendingCharacterJumps)if(impl_->scene().hasComponent<Scene::CharacterControllerComponent>({id}))
            if(!impl_->jolt->jumpCharacter({id},error))return false;
        impl_->pendingCharacterMoves.clear();impl_->pendingCharacterJumps.clear();
    }
    for (auto e : impl_->scene().borrowEntities()) {
        if (impl_->scene().hasComponent<Scene::RigidBody2DComponent>(e)||impl_->scene().hasComponent<Scene::BoxCollider2DComponent>(e)) impl_->ownership[e.id] = Scene::PhysicsBackend::Box2D;
        if (impl_->scene().hasComponent<Scene::RigidBody3DComponent>(e)||impl_->scene().hasComponent<Scene::Collider3DComponent>(e) || impl_->scene().hasComponent<Scene::CharacterControllerComponent>(e)) impl_->ownership[e.id] = Scene::PhysicsBackend::Jolt;
    }
    if (impl_->box2D) impl_->box2D->advance(seconds);
    if (impl_->jolt && !impl_->jolt->advance(seconds, error)) return false;
    if (impl_->box2D) impl_->box2D->writeBack();
    if (impl_->jolt) impl_->jolt->writeBack();
    if (impl_->box2D) for (const auto& e : impl_->box2D->events())
        impl_->events.push_back({e.first,e.second,e.trigger,e.began,Scene::PhysicsBackend::Box2D,impl_->session,e.firstCollider,e.secondCollider});
    if (impl_->jolt) for (const auto& e : impl_->jolt->events())
        impl_->events.push_back({e.first,e.second,e.trigger,e.began,Scene::PhysicsBackend::Jolt,impl_->session,e.firstCollider,e.secondCollider});
    if (impl_->deterministic) {
        std::ranges::sort(impl_->events, {}, [](const CollisionEvent& event) {
            return std::tie(event.backend, event.first.id, event.second.id, event.firstCollider,
                event.secondCollider, event.trigger, event.began);
        });
    }
    error.clear();
    return true;
}
void ScenePhysics::stop()
{
    if (impl_->dispatching) { impl_->stopRequested = true; return; }
    impl_->running = false;
    impl_->events.clear();
    impl_->deferred.clear();
    impl_->ownership.clear();
    impl_->pendingCharacterMoves.clear();impl_->pendingCharacterJumps.clear();
    impl_->session = {};
    impl_->box2D.reset();
    impl_->jolt.reset();
}
bool ScenePhysics::running() const noexcept { return impl_->running; }
bool ScenePhysics::hasWorld(Scene::PhysicsBackend backend) const noexcept
{ return backend == Scene::PhysicsBackend::Box2D ? bool(impl_->box2D) : bool(impl_->jolt); }
std::size_t ScenePhysics::bodyCount(Scene::PhysicsBackend backend) const noexcept
{
    return backend == Scene::PhysicsBackend::Box2D
        ? (impl_->box2D ? impl_->box2D->bodyCount() : 0) : (impl_->jolt ? impl_->jolt->bodyCount() : 0);
}
Core::Uuid ScenePhysics::session() const noexcept { return impl_->session; }
const std::vector<CollisionEvent>& ScenePhysics::events() const noexcept { return impl_->events; }
bool ScenePhysics::defer(SceneEdit edit)
{
    if (!impl_->running || !edit || impl_->deferred.size() >= 128) return false;
    impl_->deferred.push_back(std::move(edit)); return true;
}
void ScenePhysics::dispatchEvents(const std::function<void(const CollisionEvent&)>& callback)
{
    if (!impl_->running || impl_->dispatching || !callback) return;
    impl_->dispatching = true;
    try {
        const auto view = impl_->scene().borrowEntities();
        for (const auto& event : impl_->events) {
            if (impl_->stopRequested) break;
            if (event.session == impl_->session) callback(event);
        }
    } catch (...) {
        impl_->dispatching = false;
        if (impl_->stopRequested) stop();
        throw;
    }
    impl_->dispatching = false;
    if (impl_->stopRequested) stop();
}
}

void Arc::Physics::ScenePhysics::rebindScene(Scene::Scene& scene) noexcept
{
    impl_->target = &scene;
    if (impl_->box2D) impl_->box2D->rebindScene(scene);
    if (impl_->jolt) impl_->jolt->rebindScene(scene);
}

namespace Arc::Physics
{
Capabilities ScenePhysics::capabilities(Scene::PhysicsBackend backend)
{
    if(backend==Scene::PhysicsBackend::Box2D)return {true,false,false,true,true,false,false};
    if(backend==Scene::PhysicsBackend::Jolt)return {true,true,true,true,true,false,true};
    throw std::invalid_argument("Unknown physics backend");
}
std::vector<QueryHit> ScenePhysics::raycast(Scene::PhysicsBackend backend,glm::vec3 origin,glm::vec3 delta,QueryFilter filter) const
{
    if(!impl_->running)throw std::invalid_argument("Physics query world is stopped");
    if(backend!=Scene::PhysicsBackend::Box2D&&backend!=Scene::PhysicsBackend::Jolt)throw std::invalid_argument("Unknown physics backend");
    if(!finiteVector(origin)||!finiteVector(delta)||filter.mask<0||filter.mask>65535)throw std::invalid_argument("Invalid physics query coordinates or filter");
    std::vector<QueryHit> hits;
    if(backend==Scene::PhysicsBackend::Box2D){if(origin.z!=0||delta.z!=0)throw std::invalid_argument("Box2D query is XY-only");if(impl_->box2D)hits=impl_->box2D->raycast(glm::vec2(origin),glm::vec2(delta),filter);}
    else if(backend==Scene::PhysicsBackend::Jolt) {if(impl_->jolt)hits=impl_->jolt->raycast(origin,delta,filter);}
    else throw std::invalid_argument("Unknown physics backend");
    for(auto& hit:hits)hit.session=impl_->session;return hits;
}
std::vector<QueryHit> ScenePhysics::overlapPoint(Scene::PhysicsBackend backend,glm::vec3 point,QueryFilter filter) const
{
    if(!impl_->running)throw std::invalid_argument("Physics query world is stopped");
    if(backend!=Scene::PhysicsBackend::Box2D&&backend!=Scene::PhysicsBackend::Jolt)throw std::invalid_argument("Unknown physics backend");
    if(!finiteVector(point)||filter.mask<0||filter.mask>65535)throw std::invalid_argument("Invalid physics query coordinates or filter");
    std::vector<QueryHit> hits;
    if(backend==Scene::PhysicsBackend::Box2D){if(point.z!=0)throw std::invalid_argument("Box2D query is XY-only");if(impl_->box2D)hits=impl_->box2D->overlapPoint(glm::vec2(point),filter);}
    else if(backend==Scene::PhysicsBackend::Jolt) {if(impl_->jolt)hits=impl_->jolt->overlapPoint(point,filter);}
    else throw std::invalid_argument("Unknown physics backend");
    for(auto& hit:hits)hit.session=impl_->session;return hits;
}
std::vector<QueryHit> ScenePhysics::raycastFor(Scene::Entity entity,glm::vec3 origin,glm::vec3 delta,QueryFilter filter) const
{
    if(impl_->scene().hasComponent<Scene::RigidBody3DComponent>(entity)||impl_->scene().hasComponent<Scene::Collider3DComponent>(entity)||impl_->scene().hasComponent<Scene::CharacterControllerComponent>(entity))return raycast(Scene::PhysicsBackend::Jolt,origin,delta,filter);
    if(impl_->scene().hasComponent<Scene::RigidBody2DComponent>(entity)||impl_->scene().hasComponent<Scene::BoxCollider2DComponent>(entity))return raycast(Scene::PhysicsBackend::Box2D,origin,delta,filter);
    throw std::invalid_argument("Query entity has no physics backend");
}
glm::vec3 ScenePhysics::velocity(Scene::Entity entity) const
{
    if(impl_->scene().hasComponent<Scene::RigidBody3DComponent>(entity))return impl_->scene().getComponent<Scene::RigidBody3DComponent>(entity).linearVelocity;
    if(impl_->scene().hasComponent<Scene::RigidBody2DComponent>(entity))return {impl_->scene().getComponent<Scene::RigidBody2DComponent>(entity).linearVelocity,0};
    throw std::invalid_argument("Entity has no rigid body");
}
bool ScenePhysics::setVelocity(Scene::Entity e,glm::vec3 v,bool planarOnly,std::string& error)
{
    if(impl_->scene().hasComponent<Scene::RigidBody2DComponent>(e)){
        auto b=impl_->scene().getComponent<Scene::RigidBody2DComponent>(e);b.linearVelocity=glm::vec2(v);
        if(v.z!=0||b.bodyType==0||!Scene::validRigidBody2D(b)){error="Box2D velocity requires a non-static body and finite XY velocity";return false;}
        impl_->scene().getComponent<Scene::RigidBody2DComponent>(e)=b;
    }else if(impl_->scene().hasComponent<Scene::RigidBody3DComponent>(e)){
        auto b=impl_->scene().getComponent<Scene::RigidBody3DComponent>(e);b.linearVelocity=v;
        if((planarOnly&&!b.planar)||b.bodyType==0||!Scene::validRigidBody3D(b)){error="Planar API requires a planar non-static Jolt body; constrained velocity components must be zero";return false;}
        impl_->scene().getComponent<Scene::RigidBody3DComponent>(e)=b;
    }else{error="Entity has no rigid body";return false;}
    error.clear();return true;
}
bool ScenePhysics::setBodyType(Scene::Entity e,int type,bool planarOnly,std::string& error)
{
    if(type<0||type>2){error="Unsupported rigid body type";return false;}
    if(impl_->scene().hasComponent<Scene::RigidBody2DComponent>(e))impl_->scene().getComponent<Scene::RigidBody2DComponent>(e).bodyType=type;
    else if(impl_->scene().hasComponent<Scene::RigidBody3DComponent>(e)){
        auto& b=impl_->scene().getComponent<Scene::RigidBody3DComponent>(e);
        if((planarOnly&&!b.planar)||(type!=0&&impl_->scene().hasComponent<Scene::Collider3DComponent>(e)&&impl_->scene().getComponent<Scene::Collider3DComponent>(e).shape==4)){
            error="Unsupported planar body or dynamic concave mesh";return false;}
        b.bodyType=type;
    }else{error="Entity has no rigid body";return false;}
    error.clear();return true;
}
bool ScenePhysics::setGravityScale(Scene::Entity e,float scale,std::string& error)
{
    if(!std::isfinite(scale)||std::abs(scale)>100){error="Invalid gravity scale";return false;}
    if(impl_->scene().hasComponent<Scene::RigidBody2DComponent>(e))impl_->scene().getComponent<Scene::RigidBody2DComponent>(e).gravityScale=scale;
    else if(impl_->scene().hasComponent<Scene::RigidBody3DComponent>(e))impl_->scene().getComponent<Scene::RigidBody3DComponent>(e).gravityScale=scale;
    else{error="Entity has no rigid body";return false;}
    error.clear();return true;
}
bool ScenePhysics::setSensor(Scene::Entity e,bool sensor,std::string& error)
{
    if(impl_->scene().hasComponent<Scene::BoxCollider2DComponent>(e))impl_->scene().getComponent<Scene::BoxCollider2DComponent>(e).trigger=sensor;
    else if(impl_->scene().hasComponent<Scene::Collider3DComponent>(e))impl_->scene().getComponent<Scene::Collider3DComponent>(e).trigger=sensor;
    else{error="Entity has no collider";return false;}
    error.clear();return true;
}
bool ScenePhysics::setFilter(Scene::Entity e,int category,int mask,std::string& error)
{
    if(category<=0||category>65535||mask<0||mask>65535){error="Collision filter requires category [1,65535] and mask [0,65535]";return false;}
    if(impl_->scene().hasComponent<Scene::BoxCollider2DComponent>(e)){auto& c=impl_->scene().getComponent<Scene::BoxCollider2DComponent>(e);c.category=category;c.mask=mask;}
    else if(impl_->scene().hasComponent<Scene::Collider3DComponent>(e)){auto& c=impl_->scene().getComponent<Scene::Collider3DComponent>(e);c.category=category;c.mask=mask;}
    else{error="Entity has no collider";return false;}
    error.clear();return true;
}
std::vector<DebugLine> ScenePhysics::debugLines() const {
    auto lines=impl_->jolt?impl_->jolt->debugLines():std::vector<DebugLine>{};
    if(impl_->box2D){auto planar=impl_->box2D->debugLines();lines.insert(lines.end(),planar.begin(),planar.end());}return lines;
}
}

Arc::Physics::ScenePhysics::WorldUsage Arc::Physics::ScenePhysics::usedWorlds(const Scene::Scene& scene)
{
    WorldUsage used;
    for (auto e:scene.borrowEntities()) {
        used.box2D |= scene.hasComponent<Scene::RigidBody2DComponent>(e)||scene.hasComponent<Scene::BoxCollider2DComponent>(e);
        used.jolt |= scene.hasComponent<Scene::RigidBody3DComponent>(e)||scene.hasComponent<Scene::Collider3DComponent>(e) || scene.hasComponent<Scene::CharacterControllerComponent>(e);
    }
    return used;
}
std::string Arc::Physics::ScenePhysics::saveContract(const Scene::Scene& scene)
{
    const auto& s=scene.physicsSettings();const auto used=usedWorlds(scene);
    nlohmann::json bodies=nlohmann::json::object();
    for(auto e:scene.borrowEntities()) {
        if(scene.hasComponent<Scene::RigidBody2DComponent>(e)||scene.hasComponent<Scene::BoxCollider2DComponent>(e))bodies[e.id.toString()]="Box2D";
        if(scene.hasComponent<Scene::RigidBody3DComponent>(e)||scene.hasComponent<Scene::Collider3DComponent>(e)||scene.hasComponent<Scene::CharacterControllerComponent>(e)) {
            bool planar=scene.hasComponent<Scene::RigidBody3DComponent>(e)&&scene.getComponent<Scene::RigidBody3DComponent>(e).planar;
            bodies[e.id.toString()]=scene.hasComponent<Scene::CharacterControllerComponent>(e)?"JoltCharacter":planar?"JoltPlanar":"Jolt3D";
            if(scene.hasComponent<Scene::CharacterControllerComponent>(e)) {
                const auto& c=scene.getComponent<Scene::CharacterControllerComponent>(e);
                if(c.mode==1)bodies[e.id.toString()]={{"type","JoltCharacterPlanar"},{"origin",{c.planeOrigin.x,c.planeOrigin.y,c.planeOrigin.z}},
                    {"normal",{c.planeNormal.x,c.planeNormal.y,c.planeNormal.z}},{"axis",{c.planeAxis.x,c.planeAxis.y,c.planeAxis.z}}};
            }
        }
    }
    nlohmann::json attachments=nlohmann::json::object();
    for(auto e:scene.borrowEntities())if(scene.getComponent<Scene::TransformComponent>(e).parent) {
        const bool jolt=scene.hasComponent<Scene::Collider3DComponent>(e);
        if(jolt||scene.hasComponent<Scene::BoxCollider2DComponent>(e)) {
            std::string error;auto owner=resolveColliderAttachment(scene,e,jolt?Scene::PhysicsBackend::Jolt:Scene::PhysicsBackend::Box2D,error);
            attachments[e.id.toString()]=owner?owner->body.id.toString():"invalid";
        }
    }
    auto contract=nlohmann::json{{"version",1},{"worlds",{used.box2D,used.jolt}},
        {"gravity",{s.box2DGravity.x,s.box2DGravity.y,s.box2DGravity.z,s.joltGravity.x,s.joltGravity.y,s.joltGravity.z}},
        {"entities",bodies}};
    if(!attachments.empty())contract["attachments"]=std::move(attachments);
    return contract.dump();
}

namespace Arc::Physics
{
bool ScenePhysics::moveCharacter(Scene::Entity e,glm::vec3 intent,bool jump,std::string& error)
{
    if(!impl_->running||!impl_->scene().hasComponent<Scene::CharacterControllerComponent>(e)||!finiteVector(intent)
        ||glm::any(glm::greaterThan(glm::abs(intent),glm::vec3(1)))){error="Character input requires a running world, live controller and finite intent in [-1,1]";return false;}
    if(!impl_->jolt){auto& pending=impl_->pendingCharacterMoves[e.id];pending.first=intent;pending.second=pending.second||jump;error.clear();return true;}
    return impl_->jolt->moveCharacter(e,intent,jump,error);
}
CharacterState ScenePhysics::characterState(Scene::Entity e) const
{
    if(!impl_->running||!impl_->scene().hasComponent<Scene::CharacterControllerComponent>(e))throw std::invalid_argument("Character world is stopped or entity has no controller");
    if(!impl_->jolt){CharacterState state;state.mode=impl_->scene().getComponent<Scene::CharacterControllerComponent>(e).mode;return state;}
    return impl_->jolt->characterState(e);
}
}

namespace Arc::Physics
{
bool ScenePhysics::moveCharacterPlanar(Scene::Entity e,glm::vec2 intent,bool jump,std::string& error)
{
    if(!impl_->scene().hasComponent<Scene::CharacterControllerComponent>(e)) {error="Entity has no character controller";return false;}
    const auto& c=impl_->scene().getComponent<Scene::CharacterControllerComponent>(e);
    if(c.mode!=1||!std::isfinite(intent.x)||!std::isfinite(intent.y)||std::abs(intent.x)>1||std::abs(intent.y)>1) {
        error="Planar character input requires planar mode and finite XY intent in [-1,1]";return false;
    }
    return moveCharacter(e,c.planeAxis*intent.x+glm::vec3(0,intent.y,0),jump,error);
}
bool ScenePhysics::jumpCharacter(Scene::Entity e,std::string& error)
{
    if(!impl_->running||!impl_->scene().hasComponent<Scene::CharacterControllerComponent>(e)){error="Character jump requires a running world and live controller";return false;}
    if(!impl_->jolt){impl_->pendingCharacterJumps.insert(e.id);error.clear();return true;}
    return impl_->jolt->jumpCharacter(e,error);
}
bool ScenePhysics::teleportCharacter(Scene::Entity e,glm::vec3 p,std::string& error)
{
    if(!impl_->running||!impl_->scene().hasComponent<Scene::CharacterControllerComponent>(e)
        ||!finiteVector(p)||glm::any(glm::greaterThan(glm::abs(p),glm::vec3(1e6F)))) {error="Invalid character teleport or stopped world";return false;}
    const auto& c=impl_->scene().getComponent<Scene::CharacterControllerComponent>(e);
    if(c.mode==1&&std::abs(glm::dot(p-c.planeOrigin,c.planeNormal))>1e-5F) {error="Character teleport must remain in its configured plane";return false;}
    impl_->scene().getComponent<Scene::TransformComponent>(e).translation=p;error.clear();return true;
}
}
