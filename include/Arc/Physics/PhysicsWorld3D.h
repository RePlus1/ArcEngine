#pragma once

#include <Arc/Scene/Scene.h>
#include <Arc/Physics/PhysicsTypes.h>
#include <memory>

namespace Arc::Physics
{
struct CollisionEvent3D final
{
    Scene::Entity first, second;
    bool trigger = false;
    bool began = false;
    Core::Uuid firstCollider, secondCollider;
};

// Owner-thread API; Jolt worker callbacks never enter Scene or Lua.
class PhysicsWorld3D final
{
public:
    struct ResourceCounts { unsigned worlds=0, workers=0; };
    [[nodiscard]] static ResourceCounts activeResources() noexcept;
    explicit PhysicsWorld3D(Scene::Scene& scene, glm::vec3 gravity = {0, -9.81F, 0},
        MeshProvider meshes = {}, bool deterministic = false);
    ~PhysicsWorld3D();
    PhysicsWorld3D(const PhysicsWorld3D&) = delete;
    PhysicsWorld3D& operator=(const PhysicsWorld3D&) = delete;
    [[nodiscard]] bool prepare(std::string& error);
    [[nodiscard]] bool start(std::string& error);
    [[nodiscard]] bool step(double seconds, std::string& error);
    [[nodiscard]] std::size_t bodyCount() const;
    [[nodiscard]] const std::vector<CollisionEvent3D>& events() const;
    [[nodiscard]] std::vector<QueryHit> raycast(glm::vec3 origin, glm::vec3 delta, QueryFilter filter = {}) const;
    [[nodiscard]] std::vector<QueryHit> overlapPoint(glm::vec3 point, QueryFilter filter = {}) const;
    [[nodiscard]] std::vector<DebugLine> debugLines() const;
    [[nodiscard]] bool moveCharacter(Scene::Entity entity, glm::vec3 intent, bool jump, std::string& error);
    [[nodiscard]] CharacterState characterState(Scene::Entity entity) const;
    [[nodiscard]] bool jumpCharacter(Scene::Entity entity, std::string& error);
private:
    friend class ScenePhysics;
    [[nodiscard]] bool advance(double seconds, std::string& error);
    void writeBack();
    void rebindScene(Scene::Scene& scene) noexcept;
    class Impl;
    std::unique_ptr<Impl> impl_;
};
}
