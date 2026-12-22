#include <Arc/Audio/ProjectAudio.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Physics/PhysicsWorld2D.h>
#include <Arc/Project/ProjectService.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>

namespace
{
using namespace Arc;
Scene::Entity box(Scene::Scene& scene, const char* name, glm::vec2 position, bool dynamic = false)
{
    const auto entity = scene.createEntity(name);
    scene.getComponent<Scene::TransformComponent>(entity).translation = glm::vec3(position,0);
    scene.addComponent<Scene::BoxCollider2DComponent>(entity);
    if (dynamic) scene.addComponent<Scene::RigidBody2DComponent>(entity);
    return entity;
}
std::filesystem::path sampleProject()
{
    return std::filesystem::path(ARC_TEST_SOURCE_DIR) / "examples/SampleGame/SampleGame.arcproj";
}
float energy(const std::vector<float>& data)
{
    float value = 0;
    for (float sample : data) value += std::abs(sample);
    return value;
}
}

TEST_CASE("Box2D blocks walls and emits contact and trigger transitions", "[physics]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto player = box(scene, "Player", {0, 0}, true);
    const auto wall = box(scene, "Wall", {2, 0});
    const auto sensor = box(scene, "Trigger", {-1.5F, 0});
    scene.getComponent<Scene::BoxCollider2DComponent>(sensor).trigger = true;
    Physics::PhysicsWorld2D physics(scene);
    std::string error;
    REQUIRE(physics.start(error));
    int enters = 0, exits = 0, triggers = 0, triggerExits = 0;
    auto tick = [&](float velocity) {
        scene.getComponent<Scene::RigidBody2DComponent>(player).linearVelocity = {velocity, 0};
        REQUIRE(physics.step(1.0 / 60, error));
        for (const auto& event : physics.events())
        {
            if (event.trigger) { if (event.began) ++triggers; else ++triggerExits; }
            else { if (event.began) ++enters; else ++exits; }
        }
    };
    for (int i = 0; i < 120; ++i) tick(3);
    const auto x = scene.getComponent<Scene::TransformComponent>(player).translation.x;
    REQUIRE(x > 0.9F);
    REQUIRE(x < 1.05F);
    REQUIRE(enters == 1);
    for (int i = 0; i < 120; ++i) tick(-3);
    REQUIRE(exits == 1);
    REQUIRE(triggers == 1);
    REQUIRE(triggerExits == 1);
    REQUIRE(scene.getComponent<Scene::TransformComponent>(player).translation.x < -3);
    REQUIRE(scene.destroyEntity(wall));
    tick(0);
    REQUIRE(physics.bodyCount() == 2);
}

TEST_CASE("Physics worlds isolate gravity and reject invalid bodies before Box2D", "[physics]")
{
    using namespace Arc;
    Scene::Scene scene, isolated;
    const auto falling = box(scene, "Falling", {0, 0}, true);
    scene.getComponent<Scene::RigidBody2DComponent>(falling).gravityScale = 1;
    const auto other = box(isolated, "Other", {0, 0}, true);
    Physics::PhysicsWorld2D a(scene), b(isolated);
    std::string error;
    REQUIRE(a.start(error));
    REQUIRE(b.start(error));
    for (int i = 0; i < 60; ++i) REQUIRE(a.step(1.0 / 60, error));
    REQUIRE(scene.getComponent<Scene::TransformComponent>(falling).translation.y < -4);
    REQUIRE(isolated.getComponent<Scene::TransformComponent>(other).translation.y == 0);
    scene.getComponent<Scene::BoxCollider2DComponent>(falling).size.x = 0;
    REQUIRE_FALSE(a.step(1.0 / 60, error));
    REQUIRE_FALSE(error.empty());
    scene.getComponent<Scene::BoxCollider2DComponent>(falling).size.x = 1;
    scene.getComponent<Scene::TransformComponent>(falling).parent = scene.createEntity("Parent").id;
    REQUIRE_FALSE(a.start(error));
    REQUIRE_FALSE(b.step(std::numeric_limits<double>::quiet_NaN(), error));
}

TEST_CASE("Physics removal and shape edits clear contacts safely", "[physics]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto player = box(scene, "Player", {0, 0}, true);
    const auto trigger = box(scene, "Trigger", {0, 0});
    scene.getComponent<Scene::BoxCollider2DComponent>(trigger).trigger = true;
    Physics::PhysicsWorld2D physics(scene);
    std::string error;
    REQUIRE(physics.start(error));
    REQUIRE(physics.step(1.0 / 60, error));
    REQUIRE(physics.events().size() == 1);
    REQUIRE(physics.events().front().began);
    REQUIRE(scene.destroyEntity(trigger));
    REQUIRE(physics.step(1.0 / 60, error));
    REQUIRE(physics.events().size() == 1);
    REQUIRE_FALSE(physics.events().front().began);
    REQUIRE(physics.bodyCount() == 1);
    scene.getComponent<Scene::TransformComponent>(player).scale = {2, 1, 1};
    REQUIRE(physics.step(1.0 / 60, error));
    REQUIRE(physics.bodyCount() == 1);
}

TEST_CASE("Physics components serialize and survive inspector commands and deletion undo", "[physics][editor][serialization]")
{
    using namespace Arc;
    Editor::EditorServices editor;
    const auto entity = editor.editScene().createEntity("Physics");
    REQUIRE(editor.executeCommand(std::make_unique<Editor::AddComponentCommand>(entity, "RigidBody2D")));
    REQUIRE(editor.executeCommand(std::make_unique<Editor::AddComponentCommand>(entity, "BoxCollider2D")));
    REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(
        entity, "BoxCollider2D", "size", glm::vec2{2, 3})));
    REQUIRE_FALSE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(
        entity, "BoxCollider2D", "size", glm::vec2{0, -1})));
    REQUIRE_FALSE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(
        entity, "RigidBody2D", "bodyType", 3)));
    auto& body = editor.editScene().getComponent<Scene::RigidBody2DComponent>(entity);
    body.linearVelocity = {2, 3}; body.gravityScale = 1; body.bullet = true;
    const auto serialized = Scene::SceneSerializer::serialize(editor.editScene());
    const auto loaded = Scene::SceneSerializer::deserialize(serialized);
    REQUIRE(loaded);
    REQUIRE(loaded.scene->getComponent<Scene::RigidBody2DComponent>(entity) == body);
    REQUIRE(loaded.scene->getComponent<Scene::BoxCollider2DComponent>(entity).size == glm::vec2(2, 3));
    REQUIRE(editor.executeCommand(std::make_unique<Editor::RemoveComponentCommand>(entity, "RigidBody2D")));
    REQUIRE(editor.undo());
    REQUIRE(editor.editScene().getComponent<Scene::RigidBody2DComponent>(entity).bullet);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::DeleteEntityCommand>(entity)));
    REQUIRE(editor.undo());
    REQUIRE(editor.editScene().getComponent<Scene::RigidBody2DComponent>(entity).linearVelocity == glm::vec2(2, 3));
    REQUIRE(editor.editScene().getComponent<Scene::BoxCollider2DComponent>(entity).size == glm::vec2(2, 3));
    auto invalid = serialized;
    const auto marker = invalid.find("boxcollider2d 1 2 3");
    REQUIRE(marker != std::string::npos);
    invalid.replace(marker, std::string("boxcollider2d 1 2 3").size(), "boxcollider2d 1 -2 3");
    REQUIRE_FALSE(Scene::SceneSerializer::deserialize(invalid));
}

TEST_CASE("Miniaudio decodes mixes loops pauses and releases project sounds", "[audio]")
{
    using namespace Arc;
    Project::ProjectService project;
    REQUIRE(project.open(sampleProject()));
    Assets::AssetRegistry assets;
    REQUIRE(Assets::AssetScanner(project.context()->assetsPath(), assets).scan().succeeded());
    const auto id = *Core::Uuid::parse("a790ce31-f36b-46af-90ab-25e81c6a0022");
    Audio::ProjectAudio audio(*project.context(), assets, true);
    std::vector<float> frames(48000 * 2);
    REQUIRE(audio.playLooped(id, 0.5F, true));
    REQUIRE(audio.activeSoundCount() == 1);
    REQUIRE(audio.render(frames.data(), 48000));
    REQUIRE(energy(frames) > 1);
    audio.update();
    REQUIRE(audio.activeSoundCount() == 1);
    audio.setPaused(true);
    REQUIRE(audio.render(frames.data(), 48000));
    REQUIRE(energy(frames) == 0);
    audio.setPaused(false);
    REQUIRE(audio.setVolume(id, 0));
    REQUIRE(audio.render(frames.data(), 48000));
    // Volume smoothing settles well before the end of this buffer.
    REQUIRE(std::all_of(frames.end() - 100, frames.end(), [](float v) { return std::abs(v) < 1e-6F; }));
    REQUIRE(audio.setVolume(id, 0.5F));
    REQUIRE(audio.setLooping(id, false));
    REQUIRE(audio.render(frames.data(), 48000));
    audio.update();
    REQUIRE(audio.activeSoundCount() == 0);
    REQUIRE(audio.play(id, 1));
    audio.stop(id);
    REQUIRE(audio.activeSoundCount() == 0);
    REQUIRE_FALSE(audio.play(id, std::numeric_limits<float>::quiet_NaN()));
    REQUIRE_FALSE(audio.play(Core::Uuid::generate(), 1));
    const auto wrongType = *Core::Uuid::parse("a790ce31-f36b-46af-90ab-25e81c6a0020");
    REQUIRE_FALSE(audio.play(wrongType, 1));
    REQUIRE_FALSE(audio.lastError().empty());
}

TEST_CASE("Audio rejects external sources and reports corrupt decoders", "[audio][isolation]")
{
    using namespace Arc;
    Project::ProjectService project;
    REQUIRE(project.open(sampleProject()));
    Assets::AssetRegistry assets;
    const auto bad = Core::Uuid::generate(), missing = Core::Uuid::generate();
    REQUIRE(assets.registerAsset(bad, Assets::AssetType::Audio, "Scripts/PhysicsController.lua"));
    REQUIRE(assets.registerAsset(missing, Assets::AssetType::Audio, "Audio/Missing.wav"));
    Audio::ProjectAudio audio(*project.context(), assets, true);
    REQUIRE_FALSE(audio.play(bad, 1));
    REQUIRE(audio.lastError().find("decode") != std::string_view::npos);
    REQUIRE_FALSE(audio.play(missing, 1));
    REQUIRE(audio.activeSoundCount() == 0);
    const auto id = Core::Uuid::generate();
    REQUIRE_FALSE(assets.registerAsset(id, Assets::AssetType::Audio, "../Outside.wav"));
}

TEST_CASE("SampleGame physics and audio run together with collision callbacks and restart", "[physics][audio][sample]")
{
    using namespace Arc;
    Project::ProjectService project;
    REQUIRE(project.open(sampleProject()));
    Assets::AssetRegistry assets;
    REQUIRE(Assets::AssetScanner(project.context()->assetsPath(), assets).scan().succeeded());
    auto loaded = Scene::SceneSerializer::load(project.context()->scenesPath() / "PhysicsAudioSample.arcscene");
    REQUIRE(loaded);
    const auto original = Scene::SceneSerializer::serialize(*loaded.scene);
    const Scene::Entity player{*Core::Uuid::parse("10000000-0000-0000-0000-000000000002")};
    auto run = [&](Scene::Scene& scene) {
        Runtime::InputState input;
        Audio::ProjectAudio audio(*project.context(), assets, true);
        Scripting::ProjectScriptRuntime runtime(scene, *project.context(), assets, &input, &audio);
        REQUIRE(runtime.start());
        input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::D});
        std::vector<float> frames(1600);
        float mixed = 0;
        for (int i = 0; i < 180; ++i)
        {
            runtime.fixedUpdate(1.0 / 60);
            runtime.update(1.0 / 60);
            REQUIRE(audio.render(frames.data(), 800));
            mixed += energy(frames);
            input.beginFrame();
        }
        const auto x = scene.getComponent<Scene::TransformComponent>(player).translation.x;
        REQUIRE(x > 1.0F);
        REQUIRE(x < 1.15F);
        bool contact = false, trigger = false, triggerExit = false;
        for (const auto& diagnostic : runtime.diagnostics())
        {
            INFO(diagnostic.message);
            REQUIRE(diagnostic.severity != Scripting::ScriptDiagnosticSeverity::Error);
            REQUIRE(diagnostic.severity != Scripting::ScriptDiagnosticSeverity::Warning);
            contact |= diagnostic.message.starts_with("Physics sample collision enter");
            trigger |= diagnostic.message.starts_with("Physics sample trigger enter");
            triggerExit |= diagnostic.message.starts_with("Physics sample trigger exit");
        }
        REQUIRE(contact);
        REQUIRE(trigger);
        REQUIRE(triggerExit);
        REQUIRE(mixed > 1);
        runtime.setPaused(true);
        runtime.setPaused(false);
        runtime.close();
        REQUIRE(audio.activeSoundCount() == 0);
        REQUIRE_FALSE(runtime.running());
        const auto stopped = scene.getComponent<Scene::TransformComponent>(player).translation;
        runtime.fixedUpdate(1.0 / 60);
        REQUIRE(scene.getComponent<Scene::TransformComponent>(player).translation == stopped);
    };
    run(*loaded.scene);
    auto restarted = Scene::SceneSerializer::deserialize(original);
    REQUIRE(restarted);
    run(*restarted.scene);
}
