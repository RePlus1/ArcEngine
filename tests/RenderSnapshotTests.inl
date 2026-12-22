#include <Arc/Renderer/RenderSnapshot.h>
#include <latch>

TEST_CASE("Render snapshot owns the committed camera, draws, selection and game UI", "[render-snapshot]")
{
    using namespace Arc;
    Rendering::RenderSnapshot frame;
    const Scene::Entity camera{{20, 1}}, selected{{20, 3}};
    {
        Scene::Scene scene;
        scene.addComponent<Scene::CameraComponent>(scene.createEntityWithId({20, 2})).primary = true;
        scene.addComponent<Scene::CameraComponent>(scene.createEntityWithId(camera.id)).primary = true;
        REQUIRE(scene.createEntityWithId(selected.id) == selected);
        scene.getComponent<Scene::TransformComponent>(selected).translation.x = 2;
        scene.addComponent<Scene::SpriteComponent>(selected).size = {3, 4};
        scene.addComponent<Scene::MeshRendererComponent>(selected).materials.push_back({2, 3});
        Runtime::GameUi ui;
        REQUIRE(ui.panel(0, 0, 5, 7));
        frame.capture(scene, selected.id, {}, {}, ui.quads());
        scene.getComponent<Scene::SpriteComponent>(selected).size.x = 18;
        REQUIRE(scene.destroyEntity(selected));
        ui.clear();
    }
    REQUIRE(frame.camera);
    CHECK(frame.camera->entity == camera.id);
    REQUIRE(frame.sprites.size() == 1);
    CHECK(frame.sprites[0].settings.size.x == 3);
    CHECK(frame.sprites[0].world[3].x == 2);
    REQUIRE(frame.meshes.size() == 1);
    CHECK(frame.meshes[0].settings.materials == std::vector<Core::Uuid>{{2, 3}});
    REQUIRE(frame.selection);
    CHECK(frame.selection->spriteSize == glm::vec2{3, 4});
    REQUIRE(frame.ui.size() == 1);
    CHECK(frame.ui[0].height == 7);
}

TEST_CASE("Render snapshot mailbox applies backpressure, returns leases and invalidates old frames", "[render-snapshot]")
{
    using namespace Arc::Rendering;
    RenderSnapshotBuffer buffer;
    auto writer = buffer.tryWrite();
    REQUIRE(writer);
    writer->frame().sprites.resize(1);
    auto pose = std::make_shared<const Arc::Animation::SkeletonPose>();
    const std::weak_ptr posesLifetime = pose;
    writer->frame().skinPoses.push_back({{}, std::move(pose), {}, {}});
    REQUIRE(writer->publish());
    auto reading = buffer.tryReadLatest();
    REQUIRE(reading);
    std::latch written{1}, verified{1};
    bool published = false;
    std::jthread producer([&] {
        if (auto next = buffer.tryWrite()) {
            next->frame().sprites.resize(2);
            if (next->publish()) {
                if (auto latest = buffer.tryWrite()) {
                    latest->frame().sprites.resize(3);
                    published = latest->publish();
                }
            }
        }
        written.count_down();
        verified.wait();
    });
    written.wait();
    CHECK(published);
    CHECK(reading->frame().sprites.size() == 1);
    auto latest = buffer.tryReadLatest();
    CHECK(latest.has_value());
    if (latest) CHECK(latest->frame().sprites.size() == 3);
    CHECK_FALSE(buffer.tryWrite());
    verified.count_down();
    producer.join();
    latest.reset();
    auto stale = buffer.tryWrite();
    REQUIRE(stale);
    buffer.invalidate();
    CHECK_FALSE(stale->publish());
    CHECK_FALSE(buffer.tryReadLatest());
    auto next = buffer.tryWrite();
    REQUIRE(next);
    next->frame().sprites.resize(4);
    REQUIRE(next->publish());
    buffer.close();
    CHECK_FALSE(buffer.tryReadLatest());
    CHECK_FALSE(buffer.tryWrite());
    CHECK(reading->frame().sprites.size() == 1);
    CHECK_FALSE(posesLifetime.expired());
    reading.reset();
    CHECK(posesLifetime.expired());
}

TEST_CASE("Parallel render preparation conservatively culls and preserves the visible order", "[render-snapshot]")
{
    using namespace Arc::Rendering;
    RenderSnapshot frame;
    for (std::uint64_t index = 300; index > 0; --index) {
        auto& sprite = frame.sprites.emplace_back();
        sprite.entity = {4, index};
        sprite.world[3].x = index % 3 ? 5.0F : 0.0F;
        sprite.settings.layer = static_cast<int>(index % 2);
    }
    std::vector<PreparedSprite> prepared;
    prepareSprites(frame, glm::mat4(1), glm::mat4(1), true, prepared);
    REQUIRE(prepared.size() == 100);
    CHECK(frame.sprites[prepared.front().source].entity.low() == 6);
    CHECK(frame.sprites[prepared.back().source].entity.low() == 297);
    auto clip = glm::mat4(1);
    clip[3].z = -0.2F;
    CHECK(spriteInFrustum(clip, true));
    CHECK_FALSE(spriteInFrustum(clip, false));
    clip[3] = glm::vec4(1.2F, 0, 0, 1);
    CHECK(spriteInFrustum(clip, false));

    auto& pool = Arc::Core::ParallelJobs::shared();
    CHECK(pool.workerCount() <= 2);
    CHECK_THROWS_AS(pool.run(256, 8, [](std::size_t index) {
        if (index == 17) throw std::logic_error("expected failure");
    }), std::logic_error);
    std::array<int, 256> completed{};
    pool.run(completed.size(), 8, [&](std::size_t i) {
        pool.run(2, 1, [&](std::size_t) { ++completed[i]; });
    });
    CHECK(std::ranges::all_of(completed, [](int count) { return count == 2; }));
}

TEST_CASE("Measure render snapshot capture and CPU sprite preparation", "[.render-snapshot-performance]")
{
    if (!std::getenv("ARC_SCENE_BASELINE_DIR")) SKIP("Opt-in render snapshot measurements");
#ifndef NDEBUG
    FAIL("Render snapshot measurements require Release");
#else
    using namespace Arc;
    using namespace SceneBaseline;
    const glm::mat4 identity(1);
    std::ofstream csv(outputDirectory() / "render-snapshot.csv");
    csv << "sprites,visible,round,stage,us,main_allocations,main_bytes,retained_sprite_bytes\n";
    for (const std::uint64_t count : {32U, 10000U}) {
        for (const bool sparseView : {false, true}) {
            Scene::Scene scene;
            {
                auto batch = scene.batchEntityChanges(count);
                for (std::uint64_t i = 1; i <= count; ++i) {
                    const auto entity = scene.createEntityWithId({41, i});
                    if (sparseView && i % 4)
                        scene.getComponent<Scene::TransformComponent>(entity).translation.x = 15;
                    scene.addComponent<Scene::SpriteComponent>(entity).layer = static_cast<int>(i % 9);
                }
            }
            Rendering::RenderSnapshotBuffer buffer;
            auto warm = buffer.tryWrite();
            REQUIRE(warm);
            warm->frame().capture(scene);
            const auto retainedOne = warm->frame().sprites.capacity() * sizeof(Rendering::RenderSnapshot::Sprite);
            REQUIRE(warm->publish());
            auto previous = buffer.tryReadLatest();
            REQUIRE(previous);
            std::vector<Rendering::PreparedSprite> prepared;
            for (int round = 0; round < 70; ++round) {
                const auto baseline = measure([&] {
                    const auto transforms = scene.synchronizeWorldTransforms(Scene::Scene::WorldTransformUpdate::ReuseUnchanged);
                    const auto sprites = Scene::spriteDrawOrder(scene, transforms, identity);
                    double checksum = 0;
                    for (const auto entity : sprites)
                        checksum += Scene::spriteModel(scene.getComponent<Scene::SpriteComponent>(entity),
                            transforms.matrix(entity), identity)[3].x;
                    sink = checksum;
                });
                auto writer = buffer.tryWrite();
                REQUIRE(writer);
                const auto capture = measure([&] { writer->frame().capture(scene); });
                REQUIRE(writer->publish());
                auto frame = buffer.tryReadLatest();
                REQUIRE(frame);
                const auto cull = measure([&] {
                    Rendering::prepareSprites(frame->frame(), identity, identity, true, prepared);
                });
                REQUIRE(prepared.size() == (sparseView ? count / 4 : count));
                if (round < 10) continue;
                const auto bytes = retainedOne + frame->frame().sprites.capacity() * sizeof(Rendering::RenderSnapshot::Sprite)
                    + prepared.capacity() * sizeof(Rendering::PreparedSprite);
                const auto write = [&](const char* name, const Sample& sample) {
                    csv << count << ',' << prepared.size() << ',' << round << ',' << name << ',' << sample.us
                        << ',' << sample.allocations << ',' << sample.bytes << ',' << bytes << '\n';
                };
                write("previous_fullPreparation", baseline);
                write("snapshot_capture", capture);
                write("snapshot_cullAndSort", cull);
                write("snapshot_totalCpu", {capture.us + cull.us, capture.allocations + cull.allocations,
                    capture.bytes + cull.bytes});
            }
        }
    }
#endif
}
