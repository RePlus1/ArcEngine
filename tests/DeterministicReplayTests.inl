#include <Arc/Core/DeterministicRandom.h>
#include <Arc/Scene/GeneratedSceneData.h>
#include <Arc/Scene/Prefab.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include <array>
#include <fstream>
#include <locale>
#include <thread>

TEST_CASE("Scene and Prefab bytes are independent of dense pool order and system locale", "[deterministic-replay]")
{
    using namespace Arc::Scene;
    const Entity root{{11, 1}}, child{{11, 2}}, spare{{11, 3}};
    const auto build = [&](const std::array<Entity, 3>& order) {
        Scene scene;
        for (const auto entity : order) {
            REQUIRE(scene.createEntityWithId(entity.id) == entity);
            scene.addComponent<SpriteComponent>(entity).size.x = static_cast<float>(entity.id.low());
        }
        auto& script = scene.addComponent<ScriptComponent>(child);
        script.instanceId = {11, 4};
        script.scriptAsset = {11, 5};
        script.parameters.emplace("fraction", 1.123456789012345);
        REQUIRE(scene.setParent(child, root));
        REQUIRE(scene.destroyEntity(spare));
        return scene;
    };
    const auto first = build({spare, root, child});
    const auto second = build({child, root, spare});
    const auto expected = SceneSerializer::serialize(first);
    struct Comma final : std::numpunct<char> {
        char do_decimal_point() const override { return ','; }
    };
    struct LocaleScope final {
        std::locale previous = std::locale::global(std::locale(std::locale::classic(), new Comma));
        ~LocaleScope() { std::locale::global(previous); }
    } locale;
    CHECK(SceneSerializer::serialize(second) == expected);
    Arc::Core::StateDigest firstDigest, secondDigest;
    SceneSerializer::summarize(first, firstDigest);
    SceneSerializer::summarize(second, secondDigest);
    CHECK(firstDigest.value() == secondDigest.value());
    const auto loaded = SceneSerializer::deserialize(expected);
    REQUIRE(loaded);
    CHECK(std::get<double>(loaded.scene->getComponent<ScriptComponent>(child).parameters.at("fraction")) == 1.123456789012345);
    std::string error;
    const auto one = Prefab::capture(first, root, error);
    const auto two = Prefab::capture(second, root, error);
    REQUIRE(one);
    REQUIRE(two);
    CHECK(PrefabSerializer::serialize(*one) == PrefabSerializer::serialize(*two));
}

TEST_CASE("Scatter recipe and compressed grid storage have independent versioned round trips", "[deterministic-replay]")
{
    using namespace Arc::Scene;
    const ScatterRecipe recipe{{1, 2}, {1, 3}, {1, 4}, UINT64_MAX, 9, std::string{"\0abc", 4}};
    const auto encodedRecipe = serializeScatterRecipe(recipe);
    REQUIRE(encodedRecipe);
    CHECK(deserializeScatterRecipe(*encodedRecipe) == recipe);
    auto invalid = *encodedRecipe;
    invalid[10] = 2;
    CHECK_FALSE(deserializeScatterRecipe(invalid));
    const RuntimeGrid grid{1024, 768, 2, std::string(1024 * 768 * 2, '\0')};
    const auto encoded = serializeRuntimeGrid(grid);
    REQUIRE(encoded);
    CHECK(encoded->size() < grid.cells.size() / 10);
    CHECK(deserializeRuntimeGrid(*encoded) == grid);
    invalid = *encoded;
    invalid.back() = 3;
    CHECK_FALSE(deserializeRuntimeGrid(invalid));
    CHECK_FALSE(deserializeRuntimeGrid(std::string_view(*encoded).substr(0, encoded->size() - 1)));
    const RuntimeGrid raw{4, 2, 1, "ABCDEFGH"};
    const auto rawBytes = serializeRuntimeGrid(raw);
    REQUIRE(rawBytes);
    CHECK(deserializeRuntimeGrid(*rawBytes) == raw);
    CHECK_FALSE(serializeRuntimeGrid({UINT32_MAX, UINT32_MAX, 32, {}}));
}

TEST_CASE("Worker frame results use phase, source and sequence and reject ambiguous batches", "[deterministic-replay]")
{
    using namespace Arc;
    Scene::FrameWork work;
    const auto ticket = work.ticket();
    const Scene::FrameWork::Key early{Scene::SystemPhase::BeforePhysics, {1, 1}, 0};
    const Scene::FrameWork::Key middle{Scene::SystemPhase::BeforePhysics, {1, 1}, 1};
    const Scene::FrameWork::Key later{Scene::SystemPhase::AfterPhysics, {1, 1}, 0};
    REQUIRE(ticket.post(later, Scene::SystemEvent{{1, 1}, "later", ""}));
    REQUIRE(ticket.post(middle, Scene::SystemEvent{{1, 1}, "middle", ""}));
    REQUIRE(ticket.post(early, Scene::SystemEvent{{1, 1}, "early", ""}));
    Scene::CommandBuffer commands;
    std::vector<Scene::SystemEvent> events;
    std::string error;
    REQUIRE(work.drain(commands, events, error));
    REQUIRE(events.size() == 3);
    CHECK(events[0].topic == "early");
    CHECK(events[1].topic == "middle");
    CHECK(events[2].topic == "later");
    CHECK_FALSE(ticket.post(early, Scene::SystemEvent{{1, 1}, "stale", ""}));
    const auto next = work.ticket();
    REQUIRE(next.post(early, Scene::SystemEvent{{1, 1}, "duplicate", ""}));
    REQUIRE(next.post(early, Scene::SystemEvent{{1, 1}, "duplicate", ""}));
    CHECK_FALSE(work.drain(commands, events, error));
    CHECK(error == "Duplicate worker frame key");
    CHECK(events.size() == 3);
}

TEST_CASE("Record and replay fixed inputs, Lua random, Prefab IDs, physics and reordered worker results",
    "[deterministic-replay]")
{
    using namespace Arc;
    using Runtime::ReplayStepStatus;
    const auto root = std::filesystem::temp_directory_path() / ("arc-replay-" + Core::Uuid::generate().toString());
    Project::ProjectDefinition definition;
    definition.projectId = {31, 1};
    definition.name = "Deterministic";
    Project::ProjectContext project(definition, root / "Game.arcproj");
    std::filesystem::create_directories(project.scriptsPath());
    const Core::Uuid scriptId{31, 2}, prefabId{31, 3}, nextScene{31, 10};
    const Scene::Entity actor{{31, 4}}, physics{{31, 5}}, counter{{31, 6}}, jolt{{31, 9}};
    Assets::AssetRegistry assets;
    REQUIRE(assets.registerAsset(scriptId, Assets::AssetType::Script, "Scripts/Replay.lua"));
    REQUIRE(assets.registerAsset(prefabId, Assets::AssetType::Prefab, "Replay.arcprefab"));
    REQUIRE(assets.registerAsset(nextScene, Assets::AssetType::Scene, "Next.arcscene"));
    {
        std::ofstream script(project.scriptsPath() / "Replay.lua");
        script << "local target = '" << prefabId.toString() << R"lua('
local tick = 0
return {
    fixed_update = function()
        tick = tick + 1
        local checksum = 0
        for k,v in pairs({c=3, b=2, a=1}) do checksum = checksum * 10 + v end
        assert(checksum == 123)
        local dx, dy = Input.mouse_delta()
        local result = tonumber(Replay.external('wind')) or 0
        local y = Input.was_key_pressed('D') and 1 or 0
        local z = Input.was_key_released('D') and 2 or 0
        Transform.set_local_position(Vec3(math.random(1, 100) + result + dx, y, z))
        if tick == 1 then assert(Prefab.spawn(target, 4, 6)) end
        local nextScene = Replay.external('next_scene')
        if nextScene then assert(Scene.load(nextScene)) end
    end
})lua";
        REQUIRE(script.good());
    }
    std::string error;
    Scene::Scene destination("Recorded destination");
    REQUIRE(destination.createEntityWithId({31, 11}, "Static destination").id.isValid());
    REQUIRE(Scene::SceneSerializer::save(destination, project.assetsPath() / "Next.arcscene", &error));
    Scene::Scene prototype;
    const auto prototypeRoot = prototype.createEntityWithId({31, 7}, "Recorded prefab");
    const auto prefab = Scene::Prefab::capture(prototype, prototypeRoot, error);
    REQUIRE(prefab);
    REQUIRE(Scene::PrefabSerializer::save(*prefab, project.assetsPath() / "Replay.arcprefab", error));
    Scene::Scene initial;
    REQUIRE(initial.createEntityWithId(actor.id) == actor);
    auto& scriptComponent = initial.addComponent<Scene::ScriptComponent>(actor);
    scriptComponent.instanceId = {31, 8};
    scriptComponent.scriptAsset = scriptId;
    REQUIRE(initial.createEntityWithId(physics.id) == physics);
    initial.addComponent<Scene::RigidBody2DComponent>(physics).gravityScale = 1;
    initial.addComponent<Scene::BoxCollider2DComponent>(physics);
    REQUIRE(initial.createEntityWithId(counter.id) == counter);
    REQUIRE(initial.createEntityWithId(jolt.id) == jolt);
    initial.addComponent<Scene::RigidBody3DComponent>(jolt).bodyType = 2;
    initial.addComponent<Scene::Collider3DComponent>(jolt);
    const auto publishWork = [&](Scripting::ProjectScriptRuntime& runtime, bool reverse) {
        const auto ticket = runtime.frameWork().ticket();
        const std::array digits = reverse ? std::array{2, 1} : std::array{1, 2};
        for (const auto value : digits) {
            bool posted = false;
            std::jthread worker([&] {
                posted = ticket.post({Scene::SystemPhase::Frame, counter.id, static_cast<std::uint64_t>(value)},
                    [counter, value](Scene::Scene& candidate, std::string&) {
                        auto& x = candidate.getComponent<Scene::TransformComponent>(counter).translation.x;
                        x = x * 10 + static_cast<float>(value);
                        return true;
                    });
            });
            worker.join();
            REQUIRE(posted);
        }
    };

    auto recorded = initial;
    Scripting::ProjectScriptRuntime recording(recorded, project, assets);
    REQUIRE(recording.recordReplay(1234, 1.0 / 60.0, "local-test-build", error));
    REQUIRE(recording.start());
    Runtime::InputState input;
    input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::D});
    input.handleEvent(Runtime::MouseMovedEvent{3, 4, 5, 6, .25F, .75F, true});
    publishWork(recording, false);
    REQUIRE(recording.recordTick(input, {{"wind", "5"}}).status == ReplayStepStatus::Processed);
    CHECK(recorded.getComponent<Scene::TransformComponent>(actor).translation.y == 1);
    input.beginFrame();
    input.handleEvent(Runtime::KeyReleasedEvent{Runtime::KeyCode::D});
    publishWork(recording, true);
    REQUIRE(recording.recordTick(input).status == ReplayStepStatus::Processed);
    CHECK(recorded.getComponent<Scene::TransformComponent>(actor).translation.z == 2);
    CHECK(recorded.getComponent<Scene::TransformComponent>(counter).translation.x == 1212);
    CHECK(recorded.getComponent<Scene::TransformComponent>(physics).translation.y < 0);
    CHECK(recorded.getComponent<Scene::TransformComponent>(jolt).translation.y < 0);
    CHECK(recorded.entityCount() == 5);
    CHECK(recording.diagnostics().empty());
    input.beginFrame();
    const auto staleTicket = recording.frameWork().ticket();
    REQUIRE(recording.recordTick(input, {{"next_scene", nextScene.toString()}}).status == ReplayStepStatus::Processed);
    CHECK(recording.sceneGeneration() == 1);
    CHECK_FALSE(staleTicket.post({Scene::SystemPhase::Frame, counter.id, 0}, Scene::SystemEvent{counter.id, "stale", ""}));
    REQUIRE(recording.recordedReplay());
    const auto path = root / "session.arcreplay";
    REQUIRE(recording.recordedReplay()->save(path, error));
    auto tape = Runtime::ReplayTape::load(path, error);
    REQUIRE(tape);
    const auto expected = Scene::SceneSerializer::serialize(recorded);
    auto replayed = initial;
    Scripting::ProjectScriptRuntime playback(replayed, project, assets);
    CHECK_FALSE(playback.replay(*tape, "different-build", error));
    REQUIRE(playback.replay(*tape, "local-test-build", error));
    REQUIRE(playback.start());
    playback.update(.05); // The variable-frame path cannot advance deterministic play.
    publishWork(playback, true);
    REQUIRE(playback.playTick().status == ReplayStepStatus::Processed);
    publishWork(playback, false);
    REQUIRE(playback.playTick().status == ReplayStepStatus::Processed);
    REQUIRE(playback.playTick().status == ReplayStepStatus::Processed);
    CHECK(playback.sceneGeneration() == 1);
    CHECK(playback.playTick().status == ReplayStepStatus::Finished);
    CHECK(Scene::SceneSerializer::serialize(replayed) == expected);
    CHECK(playback.diagnostics().empty());

    tape->ticks[1].external.emplace("wind", "99");
    auto modified = initial;
    Scripting::ProjectScriptRuntime bad(modified, project, assets);
    REQUIRE(bad.replay(*tape, "local-test-build", error));
    REQUIRE(bad.start());
    publishWork(bad, false);
    REQUIRE(bad.playTick().status == ReplayStepStatus::Processed);
    publishWork(bad, true);
    const auto divergence = bad.playTick();
    CHECK(divergence.status == ReplayStepStatus::Diverged);
    CHECK(divergence.tick == 2);
    CHECK(divergence.actual != divergence.expected);
    CHECK(bad.playTick().tick == 2);

    auto wrongScene = initial;
    wrongScene.setEntityName(actor, "Edited");
    Scripting::ProjectScriptRuntime invalid(wrongScene, project, assets);
    REQUIRE(invalid.replay(*tape, "local-test-build", error));
    CHECK_FALSE(invalid.start());
    CHECK(invalid.playTick().status == ReplayStepStatus::Diverged);
    CHECK(invalid.playTick().tick == 0);
}
