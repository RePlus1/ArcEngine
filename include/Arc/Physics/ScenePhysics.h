#pragma once

#include <Arc/Scene/Scene.h>
#include <Arc/Physics/PhysicsTypes.h>
#include <functional>
#include <memory>

namespace Arc::Physics
{
struct CollisionEvent final
{
    Scene::Entity first, second;
    bool trigger = false;
    bool began = false;
    Scene::PhysicsBackend backend = Scene::PhysicsBackend::Box2D;
    Core::Uuid session;
    Core::Uuid firstCollider, secondCollider;
};

class ScenePhysics final
{
public:
    struct PreflightResult {bool succeeded=false;Core::Uuid entity;std::string error;explicit operator bool()const noexcept{return succeeded;}};
    [[nodiscard]] static PreflightResult preflightDetailed(Scene::Scene& candidate,MeshProvider meshes={});
    struct WorldUsage { bool box2D = false, jolt = false; };
    [[nodiscard]] static WorldUsage usedWorlds(const Scene::Scene& scene);
    [[nodiscard]] static std::string saveContract(const Scene::Scene& scene);
    explicit ScenePhysics(Scene::Scene& scene, MeshProvider meshes = {});
    ~ScenePhysics();
    ScenePhysics(const ScenePhysics&) = delete;
    ScenePhysics& operator=(const ScenePhysics&) = delete;
    [[nodiscard]] static bool preflight(Scene::Scene& candidate, std::string& error, MeshProvider meshes = {});
    // Transactional replacement: failed start leaves the running worlds intact.
    [[nodiscard]] bool start(std::string& error, bool deterministic = false);
    // Rebind after moving a prepared scene's contents to the host's stable address.
    void rebindScene(Scene::Scene& scene) noexcept;
    [[nodiscard]] bool step(double seconds, std::string& error);
    void stop();
    [[nodiscard]] bool running() const noexcept;
    [[nodiscard]] bool hasWorld(Scene::PhysicsBackend backend) const noexcept;
    [[nodiscard]] std::size_t bodyCount(Scene::PhysicsBackend backend) const noexcept;
    [[nodiscard]] Core::Uuid session() const noexcept;
    [[nodiscard]] const std::vector<CollisionEvent>& events() const noexcept;
    // Callbacks run on the caller thread after both worlds have written back.
    void dispatchEvents(const std::function<void(const CollisionEvent&)>& callback);
    using SceneEdit = std::function<bool(Scene::Scene&, std::string&)>;
    // Edits from callbacks are applied to a candidate at the next fixed boundary.
    [[nodiscard]] bool defer(SceneEdit edit);
    [[nodiscard]] static Capabilities capabilities(Scene::PhysicsBackend backend);
    [[nodiscard]] std::vector<QueryHit> raycast(Scene::PhysicsBackend backend, glm::vec3 origin, glm::vec3 delta, QueryFilter filter = {}) const;
    [[nodiscard]] std::vector<QueryHit> overlapPoint(Scene::PhysicsBackend backend, glm::vec3 point, QueryFilter filter = {}) const;
    [[nodiscard]] std::vector<QueryHit> raycastFor(Scene::Entity entity, glm::vec3 origin, glm::vec3 delta, QueryFilter filter = {}) const;
    [[nodiscard]] bool setVelocity(Scene::Entity entity, glm::vec3 velocity, bool planarOnly, std::string& error);
    [[nodiscard]] glm::vec3 velocity(Scene::Entity entity) const;
    [[nodiscard]] bool setBodyType(Scene::Entity entity, int type, bool planarOnly, std::string& error);
    [[nodiscard]] bool setGravityScale(Scene::Entity entity, float scale, std::string& error);
    [[nodiscard]] bool setSensor(Scene::Entity entity, bool sensor, std::string& error);
    [[nodiscard]] bool setFilter(Scene::Entity entity, int category, int mask, std::string& error);
    [[nodiscard]] std::vector<DebugLine> debugLines() const;
    [[nodiscard]] bool moveCharacter(Scene::Entity entity, glm::vec3 intent, bool jump, std::string& error);
    [[nodiscard]] CharacterState characterState(Scene::Entity entity) const;
    [[nodiscard]] bool moveCharacterPlanar(Scene::Entity entity, glm::vec2 intent, bool jump, std::string& error);
    [[nodiscard]] bool jumpCharacter(Scene::Entity entity, std::string& error);
    [[nodiscard]] bool teleportCharacter(Scene::Entity entity, glm::vec3 position, std::string& error);
private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
}
