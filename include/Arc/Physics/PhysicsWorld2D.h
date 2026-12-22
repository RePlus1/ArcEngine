#pragma once

#include <Arc/Scene/Scene.h>
#include <Arc/Physics/PhysicsTypes.h>
#include <memory>

namespace Arc::Physics
{
struct CollisionEvent2D final
{
    Scene::Entity first;
    Scene::Entity second;
    bool trigger = false;
    bool began = false;
    Core::Uuid firstCollider, secondCollider;
};

// Optional profiling of start()'s synchronization only; excludes Box2D stepping
// and component writeback. Timers are not sampled when no output is requested.
struct PhysicsSyncTimings final
{
    double validationMicroseconds = 0;
    double applicationMicroseconds = 0;
};

class PhysicsWorld2D final
{
public:
    explicit PhysicsWorld2D(Scene::Scene& scene, glm::vec2 gravity = {0, -9.81F});
    ~PhysicsWorld2D();
    PhysicsWorld2D(const PhysicsWorld2D&) = delete;
    PhysicsWorld2D& operator=(const PhysicsWorld2D&) = delete;
    [[nodiscard]] bool start(std::string& error, PhysicsSyncTimings* timings = nullptr);
    [[nodiscard]] bool step(double seconds, std::string& error);
    // Coordinator phases: prepare all worlds before applying inputs or stepping.
    [[nodiscard]] bool prepare(std::string& error, PhysicsSyncTimings* timings = nullptr);
    [[nodiscard]] const std::vector<CollisionEvent2D>& events() const;
    [[nodiscard]] std::size_t bodyCount() const;
    [[nodiscard]] std::vector<QueryHit> raycast(glm::vec2 origin, glm::vec2 delta, QueryFilter filter = {}) const;
    [[nodiscard]] std::vector<QueryHit> overlapPoint(glm::vec2 point, QueryFilter filter = {}) const;
    [[nodiscard]] std::vector<DebugLine> debugLines() const;
private:
    friend class ScenePhysics;
    void advance(double seconds);
    void writeBack();
    void rebindScene(Scene::Scene& scene) noexcept;
    class Impl;
    std::unique_ptr<Impl> impl_;
};
}
