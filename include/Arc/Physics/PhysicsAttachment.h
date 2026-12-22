#pragma once
#include <Arc/Scene/Scene.h>

namespace Arc::Physics
{
struct ColliderAttachment final
{
    Scene::Entity body;
    glm::mat4 local{1}; // Collider coordinates -> body coordinates, excluding body scale.
    bool implicitStatic=false; // No rigid body in the path; body identifies the collider itself.
};

// Read-only ownership resolution, shared by runtime and editor diagnostics.
// A parented independent rigid body is deliberately outside this first contract.
inline std::optional<ColliderAttachment> resolveColliderAttachment(
    const Scene::Scene& scene, Scene::Entity collider, Scene::PhysicsBackend backend, std::string& error)
{
    auto fail=[&](const char* reason)->std::optional<ColliderAttachment>{
        error="Physics attachment '"+(scene.isAlive(collider)?std::string(scene.entityName(collider)):collider.id.toString())+"': "+reason;return {};
    };
    if(!scene.isAlive(collider))return fail("missing entity");
    auto ownBody=[&](Scene::Entity e){return backend==Scene::PhysicsBackend::Jolt
        ?scene.hasComponent<Scene::RigidBody3DComponent>(e):scene.hasComponent<Scene::RigidBody2DComponent>(e);};
    auto foreign=[&](Scene::Entity e){return scene.hasComponent<Scene::CharacterControllerComponent>(e)
        ||(backend==Scene::PhysicsBackend::Jolt
            ?(scene.hasComponent<Scene::RigidBody2DComponent>(e)||(e==collider&&scene.hasComponent<Scene::BoxCollider2DComponent>(e)))
            :(scene.hasComponent<Scene::RigidBody3DComponent>(e)||(e==collider&&scene.hasComponent<Scene::Collider3DComponent>(e))));};
    ColliderAttachment result{collider};
    auto cursor=collider;
    for(std::size_t depth=0;depth<=scene.entityCount();++depth) {
        if(!scene.isAlive(cursor))return fail("missing parent");
        if(foreign(cursor))return fail("incompatible physics boundary");
        const auto& t=scene.getComponent<Scene::TransformComponent>(cursor);
        if(!Scene::validTransform(t))return fail("invalid Transform");
        if(backend==Scene::PhysicsBackend::Box2D&&!t.planar())return fail("Box2D attachment requires XY transforms and Z-only rotation");
        if(backend==Scene::PhysicsBackend::Jolt
            &&(t.scale.x<=0||std::abs(t.scale.x-t.scale.y)>1e-5F||std::abs(t.scale.x-t.scale.z)>1e-5F))
            return fail("Jolt collider transforms require positive uniform scale");
        if(ownBody(cursor)) {
            if(t.parent)return fail("independent child rigid bodies are not supported; rigid body must be a root");
            result.body=cursor;error.clear();return result;
        }
        if(!t.parent) {
            error.clear();return ColliderAttachment{collider,glm::mat4(1),true};
        }
        result.local=scene.localTransform(cursor)*result.local;
        cursor={*t.parent};
    }
    return fail("cyclic parent hierarchy");
}
}
