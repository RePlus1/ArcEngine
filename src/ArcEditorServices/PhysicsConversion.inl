#include <Arc/Physics/ScenePhysics.h>

namespace Arc::Editor
{
namespace
{
bool buildPhysicsConversion(EditorServices& services, const std::vector<Scene::Entity>& entities,
    PhysicsBodyMode target, Scene::Scene& candidate, std::string& description)
{
    const auto fail=[&](std::string message){description=std::move(message);return false;};
    if (!services.isEditing()) return fail("Stop Play before converting physics components.");
    if (entities.empty()) return fail("Select at least one physics entity.");
    if (target!=PhysicsBodyMode::Box2D && target!=PhysicsBodyMode::JoltPlanar && target!=PhysicsBodyMode::Jolt3D)
        return fail("Unknown target physics mode.");
    candidate=services.editScene();
    bool changed=false;
    for (auto e:entities) {
        if (!candidate.isAlive(e)) return fail("The selected entity no longer exists.");
        const bool boxCollider=candidate.hasComponent<Scene::BoxCollider2DComponent>(e);
        const bool joltCollider=candidate.hasComponent<Scene::Collider3DComponent>(e);
        const bool box=boxCollider||candidate.hasComponent<Scene::RigidBody2DComponent>(e);
        const bool jolt=joltCollider||candidate.hasComponent<Scene::RigidBody3DComponent>(e);
        if (box==jolt) return fail("Each selected entity needs exactly one physics backend.");
        const bool hasBody=candidate.hasComponent<Scene::RigidBody2DComponent>(e)
            ||candidate.hasComponent<Scene::RigidBody3DComponent>(e);
        if(!hasBody&&target==PhysicsBodyMode::JoltPlanar)
            return fail("Planar constraints belong to a rigid body. A collider alone is static; add a rigid body explicitly first.");
        auto& t=candidate.getComponent<Scene::TransformComponent>(e);
        if (t.parent) return fail("Physics entities must be scene roots; detach the physical root first.");
        // A Jolt body's motion constraints belong to the owner, independently
        // of whether its geometry is absent, local, or supplied by children.
        if(jolt&&target!=PhysicsBodyMode::Box2D) {
            if(!hasBody)continue;
            auto& body=candidate.getComponent<Scene::RigidBody3DComponent>(e);
            const bool planar=target==PhysicsBodyMode::JoltPlanar;
            if(body.planar==planar)continue;
            body.planar=planar;body.planeDepth=t.translation.z;
            changed=true;continue;
        }
        if(!boxCollider&&!joltCollider)
            return fail("Cross-backend conversion requires a collider on the selected entity.");
        if (box && target==PhysicsBodyMode::Box2D) continue;
        if (box) {
            const auto c=candidate.getComponent<Scene::BoxCollider2DComponent>(e);
            Scene::RigidBody2DComponent b;
            if (candidate.hasComponent<Scene::RigidBody2DComponent>(e)) b=candidate.getComponent<Scene::RigidBody2DComponent>(e);
            else b.bodyType=0;
            Scene::RigidBody3DComponent body;
            body.bodyType=b.bodyType;body.linearVelocity={b.linearVelocity,0};body.gravityScale=b.gravityScale;
            body.linearDamping=b.linearDamping;body.fixedRotation=b.fixedRotation;body.continuous=b.bullet;
            body.planar=target==PhysicsBodyMode::JoltPlanar;body.planeDepth=t.translation.z;
            Scene::Collider3DComponent collider;
            collider.size={c.size,1};collider.offset={c.offset,0};collider.density=c.density;collider.friction=c.friction;
            collider.shape=c.shape;collider.radius=c.radius;collider.halfHeight=c.halfHeight;
            collider.restitution=c.restitution;collider.trigger=c.trigger;collider.category=c.category;collider.mask=c.mask;
            if (candidate.hasComponent<Scene::RigidBody2DComponent>(e)) static_cast<void>(candidate.removeComponent<Scene::RigidBody2DComponent>(e));
            static_cast<void>(candidate.removeComponent<Scene::BoxCollider2DComponent>(e));
            if(hasBody)candidate.addComponent<Scene::RigidBody3DComponent>(e)=body;
            candidate.addComponent<Scene::Collider3DComponent>(e)=collider;
        } else {
            const auto c=candidate.getComponent<Scene::Collider3DComponent>(e);
            Scene::RigidBody3DComponent b;
            if (candidate.hasComponent<Scene::RigidBody3DComponent>(e)) b=candidate.getComponent<Scene::RigidBody3DComponent>(e);
            else b.bodyType=0;
            if (target==PhysicsBodyMode::Box2D) {
                if (c.shape<0||c.shape>2) return fail("Box2D supports Box, Circle and Y-axis Capsule; Convex/Mesh conversion is unsupported.");
                if (c.offset.z!=0) return fail("Box2D cannot preserve a Collider3D offset outside the local XY plane.");
                if(!Scene::validCollider3D(c))return fail("Collider3D data is invalid.");
                const auto localRotation=Scene::colliderLocalRotation(c);
                if(glm::length(glm::vec3(localRotation.x,localRotation.y,localRotation.z))>1e-6F)
                    return fail("Box2D cannot preserve an independent Collider3D rotation; clear it or keep Jolt physics.");
                if (b.linearVelocity.z!=0 || b.angularVelocity!=glm::vec3(0) || b.angularDamping!=0)
                    return fail("Box2D cannot preserve Z velocity, explicit angular velocity or angular damping.");
                Scene::RigidBody2DComponent body;
                body.bodyType=b.bodyType;body.linearVelocity=glm::vec2(b.linearVelocity);body.gravityScale=b.gravityScale;
                body.linearDamping=b.linearDamping;body.fixedRotation=b.fixedRotation;body.bullet=b.continuous;
                Scene::BoxCollider2DComponent collider;
                collider.shape=c.shape;collider.radius=c.radius;collider.halfHeight=c.halfHeight;
                collider.size=glm::vec2(c.size);collider.offset=glm::vec2(c.offset);collider.density=c.density;collider.friction=c.friction;
                collider.restitution=c.restitution;collider.trigger=c.trigger;collider.category=c.category;collider.mask=c.mask;
                if(candidate.hasComponent<Scene::RigidBody3DComponent>(e))static_cast<void>(candidate.removeComponent<Scene::RigidBody3DComponent>(e));
                static_cast<void>(candidate.removeComponent<Scene::Collider3DComponent>(e));
                if(hasBody)candidate.addComponent<Scene::RigidBody2DComponent>(e)=body;
                candidate.addComponent<Scene::BoxCollider2DComponent>(e)=collider;
            }
        }
        changed=true;
    }
    if (!changed) return fail("The selected entities already use this physics mode.");
    std::string error;
    if (!Physics::ScenePhysics::preflight(candidate,error,services.physicsMeshProvider())) return fail(error);
    description="Convert "+std::to_string(entities.size())+" entity(s) to ";
    description+=target==PhysicsBodyMode::Box2D?"Box2D":target==PhysicsBodyMode::JoltPlanar?"Jolt Planar":"Jolt 3D";
    description+=". Preserve UUID, Transform, body type, XY velocity, gravity, damping, sensor and filter.\n";
    description+=target==PhysicsBodyMode::Box2D?"Z remains visual; collider thickness and planar constraint are removed.\n"
        :"Box2D boxes receive local thickness 1; planar depth is the current Transform Z.\n";
    description+="Collider-only entities remain static colliders; no rigid-body component is added.\n";
    description+="Solver behavior may differ. Scripts and their API calls are not rewritten. Apply is undoable.";
    return true;
}
}
PhysicsConversionPreview previewPhysicsConversion(EditorServices& services,
    const std::vector<Scene::Entity>& entities, PhysicsBodyMode target)
{
    PhysicsConversionPreview preview;Scene::Scene candidate;
    preview.supported=buildPhysicsConversion(services,entities,target,candidate,preview.description);
    return preview;
}
bool ConvertPhysicsCommand::execute(EditorServices& services)
{
    if (!services.isEditing()) return false;
    if (!after_) {
        Scene::Scene candidate;std::string description;
        if(!buildPhysicsConversion(services,entities_,target_,candidate,description))return false;
        before_=services.editScene();after_=std::move(candidate);
    }
    services.editScene()=*after_;return true;
}
bool ConvertPhysicsCommand::undo(EditorServices& services)
{
    if(!services.isEditing()||!before_)return false;
    services.editScene()=*before_;return true;
}
}
