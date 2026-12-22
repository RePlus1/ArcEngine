#include <catch2/catch_approx.hpp>

TEST_CASE("Box2D preserves display Z rejects tilted or parented bodies and ignores visual children", "[physics][spatial]")
{
    using namespace Arc;
    Scene::Scene scene;const auto root=scene.createEntity(), child=scene.createEntity();
    auto& t=scene.getComponent<Scene::TransformComponent>(root);t.translation={0,0,17};t.scale={-2,3,4};
    auto& body=scene.addComponent<Scene::RigidBody2DComponent>(root);body.bodyType=1;body.linearVelocity={1,0};body.fixedRotation=false;
    scene.addComponent<Scene::BoxCollider2DComponent>(root);
    REQUIRE(scene.setParent(child,root));scene.addComponent<Scene::SpriteComponent>(child);
    scene.getComponent<Scene::TransformComponent>(child).rotation=glm::angleAxis(1.0F,glm::vec3(1,0,0));
    Physics::PhysicsWorld2D physics(scene);std::string error;REQUIRE(physics.start(error));
    REQUIRE(physics.step(1.0/60,error));CHECK(t.translation.x>0);CHECK(t.translation.z==17);CHECK(t.scale==glm::vec3(-2,3,4));
    const auto valid=t;t.rotation=glm::angleAxis(0.5F,glm::vec3(1,0,0));
    REQUIRE_FALSE(physics.start(error));CHECK(physics.bodyCount()==1);CHECK_FALSE(error.empty());
    t=valid;REQUIRE(physics.start(error));
    const auto parent=scene.createEntity();REQUIRE(scene.setParent(root,parent));
    REQUIRE_FALSE(physics.start(error));CHECK(physics.bodyCount()==1);
    REQUIRE(scene.setParent(root,{}));REQUIRE(physics.step(1.0/60,error));
    CHECK(scene.getComponent<Scene::TransformComponent>(root).translation.z==17);
}

TEST_CASE("Physics planning rejects late invalid input without retiring or teleporting bodies", "[physics][scene]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto make = [&](std::uint64_t id, float x) {
        auto entity = scene.createEntityWithId({0x9900, id});
        scene.getComponent<Scene::TransformComponent>(entity).translation = {x, 0, 0};
        scene.addComponent<Scene::BoxCollider2DComponent>(entity);
        auto& config = scene.addComponent<Scene::RigidBody2DComponent>(entity);
        config.bodyType = 1; config.linearVelocity = {1, 0};
        return entity;
    };
    const auto kept = make(1, 0), removed = make(2, 10), invalid = make(9, 90);
    Physics::PhysicsWorld2D physics(scene);
    std::string error;
    REQUIRE(physics.start(error));
    scene.getComponent<Scene::TransformComponent>(kept).translation.x = 100;
    REQUIRE(scene.removeComponent<Scene::RigidBody2DComponent>(removed));
    REQUIRE(scene.removeComponent<Scene::BoxCollider2DComponent>(removed));
    const auto added = make(3, 30);
    scene.getComponent<Scene::BoxCollider2DComponent>(invalid).size.x = 0;
    Physics::PhysicsSyncTimings timings;
    REQUIRE_FALSE(physics.start(error, &timings));
    REQUIRE(error.find(scene.entityName(invalid)) != std::string::npos);
    REQUIRE(timings.applicationMicroseconds == 0);
    REQUIRE(physics.bodyCount() == 3);
    // Cancel pending edits. A premature teleport would now survive the position comparison.
    scene.getComponent<Scene::TransformComponent>(kept).translation.x = 0;
    scene.addComponent<Scene::BoxCollider2DComponent>(removed);
    auto& restored = scene.addComponent<Scene::RigidBody2DComponent>(removed);
    restored.bodyType = 1; restored.linearVelocity = {1, 0};
    REQUIRE(scene.destroyEntity(added));
    scene.getComponent<Scene::BoxCollider2DComponent>(invalid).size.x = 1;
    REQUIRE(physics.step(1.0 / 60, error));
    REQUIRE(scene.getComponent<Scene::TransformComponent>(kept).translation.x == Catch::Approx(1.0F / 60));
    // A successful next plan must apply membership and changed collider/static-body defaults.
    REQUIRE(scene.removeComponent<Scene::BoxCollider2DComponent>(removed));
    REQUIRE(scene.removeComponent<Scene::RigidBody2DComponent>(removed));
    REQUIRE(scene.removeComponent<Scene::RigidBody2DComponent>(invalid));
    scene.getComponent<Scene::BoxCollider2DComponent>(invalid).size = {2, 3};
    const auto replacement = make(4, 40);
    REQUIRE(physics.start(error)); REQUIRE(physics.bodyCount() == 3);
    REQUIRE(physics.step(1.0 / 60, error));
    REQUIRE(scene.getComponent<Scene::TransformComponent>(invalid).translation.x < 91);
    REQUIRE(scene.getComponent<Scene::TransformComponent>(replacement).translation.x > 40);
}

TEST_CASE("Physics operation storage retries allocation failure before applying any edits", "[physics][scene]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto first = scene.createEntityWithId({0x9900, 1});
    scene.addComponent<Scene::BoxCollider2DComponent>(first);
    Physics::PhysicsWorld2D physics(scene);
    std::string error;
    REQUIRE(physics.start(error));
    scene.getComponent<Scene::TransformComponent>(first).translation.x = 100;
    for (std::uint64_t i = 2; i <= 100; ++i)
    {
        auto entity = scene.createEntityWithId({0x9900, i});
        scene.addComponent<Scene::BoxCollider2DComponent>(entity);
        scene.getComponent<Scene::TransformComponent>(entity).translation.x = static_cast<float>(i * 2);
    }
    bool failed = false;
    { SceneBaselineAllocations::FailScope fail(4096);
      try { static_cast<void>(physics.start(error)); } catch (const std::bad_alloc&) { failed = true; } }
    REQUIRE(failed); REQUIRE(physics.bodyCount() == 1);
    scene.getComponent<Scene::TransformComponent>(first).translation.x = 0;
    REQUIRE(physics.start(error)); REQUIRE(physics.bodyCount() == 100);
    REQUIRE(physics.step(1.0 / 60, error));
    REQUIRE(scene.getComponent<Scene::TransformComponent>(first).translation.x == 0);
    bool success = false;
    const auto steady = SceneBaseline::measure([&] { success = physics.start(error); });
    REQUIRE(success); REQUIRE(steady.allocations == 0);
    // An empty plan retires every old body, and can later repopulate the same world.
    for (auto entity : scene.entities()) REQUIRE(scene.destroyEntity(entity));
    REQUIRE(physics.start(error)); REQUIRE(physics.bodyCount() == 0);
    const auto next = scene.createEntity(); scene.addComponent<Scene::BoxCollider2DComponent>(next);
    REQUIRE(physics.start(error)); REQUIRE(physics.bodyCount() == 1);
}

TEST_CASE("Measure Scene physics validation and application", "[.scene-physics-performance]")
{
    using namespace SceneBaseline;
    if (!std::getenv("ARC_SCENE_BASELINE_DIR")) SKIP("Run explicitly with Run-SceneBaseline.ps1");
#ifndef NDEBUG
    FAIL("Physics performance measurement requires Release");
#else
    const auto directory = outputDirectory();
    std::ofstream raw(directory / "physics-sync.csv");
    raw << "entities,physics_percent,motion_percent,round,frame,phase,total_us,validation_us,application_us,cpp_allocations,cpp_bytes\n";
    for (std::size_t count : {1000U, 10000U})
        for (int density : {10, 100})
            for (int motion : {0, 1, 100})
                for (int round = 0; round < 3; ++round)
                {
                    Scene::Scene scene;
                    const auto physicalCount = count * density / 100;
                    { auto batch = scene.batchEntityChanges(count);
                      for (std::size_t i = 0; i < count; ++i)
                      {
                          auto entity = scene.createEntityWithId(id(i));
                          scene.getComponent<Scene::TransformComponent>(entity).translation = {static_cast<float>(i * 2), 0, 0};
                          if (i < physicalCount)
                          {
                              scene.addComponent<Scene::BoxCollider2DComponent>(entity);
                              auto& body = scene.addComponent<Scene::RigidBody2DComponent>(entity);
                              body.bodyType = 1;
                          }
                      } }
                    { auto ordered = scene.borrowEntities(); } // Isolate matrix/entity index cold costs.
                    Physics::PhysicsWorld2D physics(scene);
                    Physics::PhysicsSyncTimings timings;
                    std::string error;
                    bool success = false;
                    const auto write = [&](int frame, const char* phase, const Sample& sample) {
                        raw << count << ',' << density << ',' << motion << ',' << round << ',' << frame << ',' << phase
                            << ',' << sample.us << ',' << timings.validationMicroseconds << ',' << timings.applicationMicroseconds
                            << ',' << sample.allocations << ',' << sample.bytes << '\n';
                    };
                    const auto cold = measure([&] { success = physics.start(error, &timings); });
                    REQUIRE(success); REQUIRE(physics.bodyCount() == physicalCount);
                    write(-1, "cold", cold);
                    for (int frame = -5; frame < 20; ++frame)
                    {
                        for (std::size_t i = 0; i < physicalCount * motion / 100; ++i)
                            scene.getComponent<Scene::TransformComponent>({id(i)}).translation.x += 0.01F;
                        const auto sample = measure([&] { success = physics.start(error, &timings); });
                        REQUIRE(success); REQUIRE(sample.allocations == 0);
                        if (frame >= 0) write(frame, "steady", sample);
                    }
                }
    std::cout << "Results: " << directory.string() << '\n';
#endif
}
