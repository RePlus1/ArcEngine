// Included by the existing SceneTests target to avoid CMake reconfiguration.
namespace
{
void requireMatrixEqual(const glm::mat4& actual, const glm::mat4& expected)
{
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            REQUIRE(glm::epsilonEqual(actual[column][row], expected[column][row], 0.0001F));
}
}

TEST_CASE("World snapshots compose parents first and freeze captured matrices", "[scene][matrix]")
{
    using namespace Arc::Scene;
    Scene scene;
    const auto root = scene.createEntityWithId({1, 30});
    const auto middle = scene.createEntityWithId({1, 20});
    const auto child = scene.createEntityWithId({1, 10});
    REQUIRE(scene.setParent(middle, root)); REQUIRE(scene.setParent(child, middle));
    auto& parentWrite = scene.getComponent<TransformComponent>(root);
    parentWrite.translation = {3, 4, 0}; parentWrite.setRotation2D(0.7F); parentWrite.scale = {2, 3, 1};
    auto& childWrite = scene.getComponent<TransformComponent>(child);
    childWrite.translation = {1, 2, 0};
    scene.getComponent<TransformComponent>(middle).translation = {-2, 1, 0};
    const auto expected = scene.localTransform(root) * scene.localTransform(middle) * scene.localTransform(child);
    {
        auto snapshot = scene.synchronizeWorldTransforms();
        REQUIRE(snapshot.entityCount() == 3); REQUIRE(snapshot.computedMatrixCount() == 3);
        requireMatrixEqual(snapshot.matrix(child), expected);
        parentWrite.translation.x += 10;
        childWrite.parent.reset();
        requireMatrixEqual(snapshot.matrix(child), expected);
        requireMatrixEqual(scene.worldTransform(child), scene.localTransform(child));
        REQUIRE_THROWS_AS(scene.synchronizeWorldTransforms(), std::logic_error);
        REQUIRE_THROWS_AS(scene.createEntity(), std::logic_error);
        REQUIRE_THROWS_AS(scene.destroyEntity(root), std::logic_error);
        REQUIRE_THROWS_AS(Scene(std::move(scene)), std::logic_error);
        Scene other;
        REQUIRE_THROWS_AS(scene = other, std::logic_error);
        REQUIRE_THROWS_AS(snapshot.matrix(Entity{{2, 1}}), std::out_of_range);
        auto moved = std::move(snapshot);
        REQUIRE(snapshot.entityCount() == 0);
        requireMatrixEqual(moved.matrix(child), expected);
    }
    auto next = scene.synchronizeWorldTransforms();
    REQUIRE(next.computedMatrixCount() == 3); REQUIRE(next.refreshSerial() == 2);
    requireMatrixEqual(next.matrix(child), scene.localTransform(child));
}

TEST_CASE("World snapshot value comparison propagates parent versions and reparenting", "[scene][matrix]")
{
    using namespace Arc::Scene;
    Scene scene;
    auto root = scene.createEntity(), child = scene.createEntity(), leaf = scene.createEntity(), other = scene.createEntity();
    REQUIRE(scene.setParent(child, root)); REQUIRE(scene.setParent(leaf, child));
    auto& rootWrite = scene.getComponent<TransformComponent>(root);
    auto& childWrite = scene.getComponent<TransformComponent>(child);
    auto sync = [&](std::size_t computations) {
        auto view = scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
        REQUIRE(view.computedMatrixCount() == computations);
        for (auto entity : scene.borrowEntities()) requireMatrixEqual(view.matrix(entity), scene.worldTransform(entity));
    };
    sync(4); sync(0);
    rootWrite.translation = {3, 4, 0}; sync(3); sync(0);
    childWrite.setRotation2D(0.25F); sync(2);
    childWrite.parent = other.id; sync(2);
    scene.getComponent<TransformComponent>(other).scale = {2, 3, 1}; sync(3);
    REQUIRE(scene.setParent(child, std::nullopt)); sync(2);
    { auto full = scene.synchronizeWorldTransforms(); REQUIRE(full.computedMatrixCount() == 4); }
    sync(0);
}

TEST_CASE("World matrix synchronization and live queries handle ten thousand deep nodes", "[scene][matrix][deep]")
{
    using namespace Arc::Scene;
    Scene scene;
    constexpr std::uint64_t count = 10000;
    {
        auto batch = scene.batchEntityChanges(count);
        for (std::uint64_t i = 1; i <= count; ++i)
        {
            auto entity = scene.createEntityWithId({1, i});
            auto& t = scene.getComponent<TransformComponent>(entity);
            t.translation = {1, 0, 0};
            if (i != count) t.parent = Arc::Core::Uuid{1, i + 1};
        }
    }
    { auto view = scene.synchronizeWorldTransforms();
      REQUIRE(view.computedMatrixCount() == count);
      REQUIRE(view.matrix(Entity{{1, 1}})[3].x == static_cast<float>(count)); }
    REQUIRE(scene.worldTransform(Entity{{1, 1}})[3].x == static_cast<float>(count));
    scene.getComponent<TransformComponent>(Entity{{1, count}}).translation.x = 2;
    REQUIRE(scene.worldTransform(Entity{{1, 1}})[3].x == static_cast<float>(count + 1));
    auto view = scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
    REQUIRE(view.computedMatrixCount() == count);
    REQUIRE(view.matrix(Entity{{1, 1}})[3].x == static_cast<float>(count + 1));
}

TEST_CASE("Invalid direct parent writes produce diagnostics and recover after repair", "[scene][matrix]")
{
    using namespace Arc::Scene;
    Scene scene;
    auto a = scene.createEntity(), b = scene.createEntity(), c = scene.createEntity();
    auto& aWrite = scene.getComponent<TransformComponent>(a);
    auto& bWrite = scene.getComponent<TransformComponent>(b);
    { auto view = scene.synchronizeWorldTransforms(); }
    aWrite.parent = b.id; bWrite.parent = a.id;
    REQUIRE_THROWS_AS(scene.synchronizeWorldTransforms(), std::logic_error);
    REQUIRE_THROWS_AS(scene.worldTransform(a), std::logic_error);
    REQUIRE_FALSE(scene.setParent(c, a)); // No unbounded walk into a pre-existing cycle.
    bWrite.parent.reset();
    { auto view = scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
      REQUIRE(view.computedMatrixCount() == 3); }
    aWrite.parent = Arc::Core::Uuid{99, 1};
    try { auto view = scene.synchronizeWorldTransforms(); FAIL("Missing parent should be rejected"); }
    catch (const std::logic_error& error) { REQUIRE(std::string(error.what()).find("Missing Scene parent") != std::string::npos); }
    REQUIRE_THROWS_AS(scene.worldTransform(a), std::out_of_range);
    aWrite.parent.reset();
    { auto view = scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
      REQUIRE(view.computedMatrixCount() == 3); }
    REQUIRE(scene.destroyEntity(b));
    auto view = scene.synchronizeWorldTransforms(); REQUIRE(view.entityCount() == 2);
}

TEST_CASE("World matrix caches copy cold move owned and invalidate on membership changes", "[scene][matrix][cache]")
{
    using namespace Arc::Scene;
    Scene source;
    auto entity = source.createEntity();
    { auto view = source.synchronizeWorldTransforms(); }
    Scene copied(source);
    { auto view = copied.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
      REQUIRE(view.computedMatrixCount() == 1); REQUIRE(view.refreshSerial() == 1); }
    source.getComponent<TransformComponent>(entity).translation.x = 7;
    { auto view = copied.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
      REQUIRE(view.computedMatrixCount() == 0); REQUIRE(view.matrix(entity)[3].x == 0); }
    Scene moved(std::move(copied));
    { auto view = moved.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
      REQUIRE(view.computedMatrixCount() == 0); }
    { auto empty = copied.synchronizeWorldTransforms(); REQUIRE(empty.entityCount() == 0); }
    auto second = moved.createEntity();
    { auto view = moved.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
      REQUIRE(view.computedMatrixCount() == 2); }
    REQUIRE(moved.destroyEntity(second));
    moved = source;
    { auto view = moved.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
      REQUIRE(view.computedMatrixCount() == 1); REQUIRE(view.matrix(entity)[3].x == 7); }
    moved = std::move(source);
    { auto view = moved.synchronizeWorldTransforms(); REQUIRE(view.entityCount() == 1); }
    REQUIRE(source.entityCount() == 0);
}

TEST_CASE("World transform indices refresh after UUID replacement, dense growth, and swap removal", "[scene][matrix][cache]")
{
    using namespace Arc::Scene;
    Scene scene;
    const Arc::Core::Uuid id{0x7788,1};
    auto entity=scene.createEntityWithId(id);
    scene.getComponent<TransformComponent>(entity).translation.x=3;
    { auto view=scene.synchronizeWorldTransforms(); REQUIRE(view.matrix(entity)[3].x==3); }
    REQUIRE(scene.destroyEntity(entity));
    entity=scene.createEntityWithId(id);
    scene.getComponent<TransformComponent>(entity).translation.x=11;
    { auto view=scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
      REQUIRE(view.matrix(entity)[3].x==11); REQUIRE(view.computedMatrixCount()==1); }
    { auto batch=scene.batchEntityChanges(5001);
      for(std::uint64_t i=2;i<=5001;++i)static_cast<void>(scene.createEntityWithId({0x7788,i})); }
    const Entity last{{0x7788,5001}};
    scene.getComponent<TransformComponent>(last).translation.y=31;
    { auto view=scene.synchronizeWorldTransforms(); REQUIRE(view.matrix(last)[3].y==31); }
    REQUIRE(scene.destroyEntity(Entity{{0x7788,2}}));
    auto& retained=scene.getComponent<TransformComponent>(entity);
    retained.translation.x=19;
    { auto view=scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
      REQUIRE(view.matrix(entity)[3].x==19); REQUIRE(view.matrix(last)[3].y==31); REQUIRE(view.entityCount()==5000); }
    retained.translation.x=23;
    { auto view=scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
      REQUIRE(view.matrix(entity)[3].x==23); REQUIRE(view.computedMatrixCount()==1); }
}

TEST_CASE("World synchronization reuses capacity and recovers from allocation failure", "[scene][matrix][performance]")
{
    using namespace Arc::Scene;
    Scene scene;
    { auto batch = scene.batchEntityChanges(1000);
      for (std::uint64_t i = 1; i <= 1000; ++i) static_cast<void>(scene.createEntityWithId({1, i})); }
    for (std::size_t minimum : {0U, 4096U})
    {
        Scene cold = scene;
        { auto ordered = cold.borrowEntities(); } // Isolate matrix-cache failures from entity-index rebuilding.
        bool failed = false;
        { SceneBaselineAllocations::FailScope fail(minimum);
          try { auto view = cold.synchronizeWorldTransforms(); }
          catch (const std::bad_alloc&) { failed = true; } }
        REQUIRE(failed);
        auto view = cold.synchronizeWorldTransforms(); REQUIRE(view.computedMatrixCount() == 1000);
    }
    {
        Scene partial = scene;
        { auto first = partial.synchronizeWorldTransforms(); }
        static_cast<void>(partial.createEntityWithId({2, 1}));
        bool failed = false;
        { SceneBaselineAllocations::FailScope fail(4096);
          try { auto view = partial.synchronizeWorldTransforms(); }
          catch (const std::bad_alloc&) { failed = true; } }
        REQUIRE(failed);
        auto repaired = partial.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
        REQUIRE(repaired.entityCount() == 1001); REQUIRE(repaired.computedMatrixCount() == 1001);
    }
    { auto first = scene.synchronizeWorldTransforms(); }
    std::size_t computations = 0;
    const auto full = SceneBaseline::measure([&] {
        auto view = scene.synchronizeWorldTransforms(); computations = view.computedMatrixCount();
    });
    REQUIRE(computations == 1000); REQUIRE(full.allocations == 0);
    const auto reused = SceneBaseline::measure([&] {
        auto view = scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
        computations = view.computedMatrixCount();
    });
    REQUIRE(computations == 0); REQUIRE(reused.allocations == 0);
}

TEST_CASE("Render synchronization sees multiple physics and script steps and viewport writes", "[scene][matrix][scripting]")
{
    using namespace Arc;
    Scene::Scene scene;
    auto entity = scene.createEntity();
    scene.addComponent<Scene::BoxCollider2DComponent>(entity);
    auto& body = scene.addComponent<Scene::RigidBody2DComponent>(entity);
    body.bodyType = 1; body.linearVelocity = {1, 0};
    Physics::PhysicsWorld2D physics(scene);
    std::string error; REQUIRE(physics.start(error));
    { auto view = scene.synchronizeWorldTransforms(); }
    REQUIRE(physics.step(1.0 / 60, error)); REQUIRE(physics.step(1.0 / 60, error));
    { auto view = scene.synchronizeWorldTransforms(); requireMatrixEqual(view.matrix(entity), scene.worldTransform(entity));
      REQUIRE(view.matrix(entity)[3].x > 0.03F); }
    const Core::Uuid asset{2, 1};
    scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset = asset;
    struct LiveReadAudio final : Scripting::ScriptAudioApi
    {
        Scene::Scene& scene;
        Scene::Entity entity;
        bool observed = false;
        LiveReadAudio(Scene::Scene& value, Scene::Entity id) : scene(value), entity(id) {}
        bool play(Core::Uuid, float) override { observed = scene.worldTransform(entity)[3].x == 9; return observed; }
        void stop(Core::Uuid) override {}
    } audio(scene, entity);
    Scripting::ScriptEngine engine(scene, [](Core::Uuid id, Scripting::ScriptSource& source, std::string&) {
        source = {id, "matrix-writes.lua", R"(return {update=function()
            Transform.set_local_position(Vec3(9, 4, Transform.get_local_position().z)); local p=Transform.get_local_position(); assert(p.x==9 and p.y==4)
            assert(Audio.play('00000000-0000-0002-0000-000000000001',1))
        end})"}; return true;
    }, nullptr, &audio);
    REQUIRE(engine.start()); engine.update(1.0 / 60); REQUIRE(engine.diagnostics().empty());
    REQUIRE(audio.observed); // A host world query on the Lua callback stack must see the write immediately.
    { auto firstView = scene.synchronizeWorldTransforms(); REQUIRE(firstView.matrix(entity)[3].x == 9); }
    auto& retained = scene.getComponent<Scene::TransformComponent>(entity);
    retained.translation.x = 12; // An edit can occur between Scene/Game viewport calls.
    { auto secondView = scene.synchronizeWorldTransforms(Scene::Scene::WorldTransformUpdate::ReuseUnchanged);
      REQUIRE(secondView.matrix(entity)[3].x == 12); }
    engine.stop();
}

TEST_CASE("Measure Scene world matrix synchronization", "[.scene-matrix-performance]")
{
    using namespace SceneBaseline;
    if (!std::getenv("ARC_SCENE_BASELINE_DIR")) SKIP("Run explicitly with Run-SceneBaseline.ps1");
#ifndef NDEBUG
    FAIL("Matrix performance measurement requires Release");
#else
    const auto directory = outputDirectory();
    std::ofstream raw(directory / "matrix-sync.csv");
    raw << "entities,hierarchy,motion_percent,mode,round,frame,phase,us,computed,cpp_allocations,cpp_bytes\n";
    for (std::size_t count : {1000U, 10000U})
        for (bool deep : {false, true})
            for (int motion : {0, 1, 100})
                for (auto mode : {Scene::Scene::WorldTransformUpdate::Full, Scene::Scene::WorldTransformUpdate::ReuseUnchanged})
                    for (int round = 0; round < 3; ++round)
                    {
                        Fixture fixture(count, deep);
                        const char* modeName = mode == Scene::Scene::WorldTransformUpdate::Full ? "full" : "reuse";
                        const auto write = [&](int frame, const char* phase, const Sample& sample, std::size_t computed) {
                            raw << count << ',' << (deep ? "chains256" : "wide") << ',' << motion << ','
                                << modeName << ',' << round << ',' << frame << ',' << phase << ',' << sample.us
                                << ',' << computed << ',' << sample.allocations << ',' << sample.bytes << '\n';
                        };
                        std::optional<Scene::Scene::WorldTransformView> snapshot;
                        const auto cold = measure([&] { snapshot.emplace(fixture.scene.synchronizeWorldTransforms(mode)); });
                        REQUIRE(snapshot->computedMatrixCount() == count);
                        write(-1, "cold", cold, snapshot->computedMatrixCount());
                        snapshot.reset();
                        for (int frame = -5; frame < 20; ++frame)
                        {
                            // Suffix motion exercises leaves/subchains; unlike the frame baseline's
                            // prefix motion it does not always move the common wide-tree root.
                            const auto movers = count * motion / 100;
                            for (std::size_t i = count - movers; i < count; ++i)
                                fixture.scene.getComponent<Scene::TransformComponent>(fixture.ordered[i]).translation.x += 0.001F;
                            const auto sample = measure([&] { snapshot.emplace(fixture.scene.synchronizeWorldTransforms(mode)); });
                            const auto computed = snapshot->computedMatrixCount();
                            REQUIRE(computed == (mode == Scene::Scene::WorldTransformUpdate::Full ? count : movers));
                            REQUIRE(sample.allocations == 0);
                            double sum = 0;
                            for (auto entity : fixture.ordered) sum += snapshot->matrix(entity)[3].x;
                            sink = sum;
                            snapshot.reset();
                            if (frame >= 0) write(frame, "steady", sample, computed);
                        }
                    }
    REQUIRE(raw.good());
    std::cout << "Results: " << directory.string() << std::endl;
#endif
}
