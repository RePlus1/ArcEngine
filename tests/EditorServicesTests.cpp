#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/AssistantContext.h>
#include <Arc/Editor/AssistantPlan.h>
#include <Arc/Editor/AssistantSession.h>
#include <Arc/AI/MockProvider.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Core/Path.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <algorithm>
#include <nlohmann/json.hpp>

TEST_CASE("Editor records fixed ticks, saves, steps playback and pauses at a divergence", "[editor][editor-replay]")
{
    using namespace Arc;
    using Runtime::ReplayStepStatus;
    using Editor::ReplaySessionKind;
    constexpr double step = 1.0 / 60.0;
    Project::ProjectDefinition definition;
    definition.projectId = Core::Uuid::generate();
    definition.name = "Replay";
    const auto root = std::filesystem::temp_directory_path() / ("arc-editor-replay-" + definition.projectId.toString());
    Project::ProjectContext project(definition, root / "Replay.arcproj");
    std::filesystem::create_directories(project.scriptsPath());
    Assets::AssetRegistry assets;
    Editor::EditorServices services;
    std::string error;
    CHECK_FALSE(services.enterRecordReplayMode(12, "test", &error));
    CHECK_FALSE(error.empty());
    REQUIRE(services.configureProjectScripting(project, assets));
    const auto entity = services.editScene().createEntity("Replay actor");
    const auto asset = Core::Uuid::generate();
    REQUIRE(assets.registerAsset(asset, Assets::AssetType::Script, "Scripts/Replay.lua"));
    std::ofstream(project.scriptsPath() / "Replay.lua") << R"(return {
        fixed_update=function()
            local p = Transform.get_local_position()
            Transform.set_local_position(Vec3(p.x+1, p.y+(Input.was_key_pressed('D') and 1 or 0),p.z))
        end,
        update=function()
            local p = Transform.get_local_position()
            Transform.set_local_position(Vec3(p.x,p.y,p.z+1))
        end })";
    services.editScene().addComponent<Scene::ScriptComponent>(entity).scriptAsset = asset;
    REQUIRE(services.enterRecordReplayMode(12, "test", &error));
    CHECK(error.empty());
    CHECK(services.replaySessionKind() == ReplaySessionKind::Recording);
    services.handleGameInput(Runtime::KeyPressedEvent{Runtime::KeyCode::D});
    CHECK_FALSE(services.tickRuntime(step / 2));
    REQUIRE(services.recordedReplay());
    CHECK(services.recordedReplay()->ticks.empty());
    REQUIRE(services.tickRuntime(step * 1.5));
    CHECK(services.recordedReplay()->ticks.size() == 2);
    CHECK(services.runtimeScene()->getComponent<Scene::TransformComponent>(entity).translation == glm::vec3(2, 1, 2));
    REQUIRE(services.pausePlayMode());
    REQUIRE(services.stepPlayMode());
    CHECK(services.recordedReplay()->ticks.size() == 3);
    REQUIRE(services.stopPlayMode());
    CHECK(services.replaySessionKind() == ReplaySessionKind::None);
    REQUIRE(services.recordedReplay());
    const auto path = root / "Editor.arcreplay";
    REQUIRE(services.recordedReplay()->save(path, error));
    const auto tape = Runtime::ReplayTape::load(path, error);
    REQUIRE(tape);
    CHECK_FALSE(services.enterReplayMode(*tape, "different-build", &error));
    CHECK(error == "Replay build/configuration fingerprint differs");
    CHECK(services.isEditing());
    CHECK_FALSE(services.runtimeScene());
    services.editScene().setEntityName(entity, "Different initial state");
    CHECK_FALSE(services.enterReplayMode(*tape, "test", &error));
    CHECK(error == "Replay initial state differs");
    CHECK(services.isEditing());
    CHECK_FALSE(services.runtimeScene());
    services.editScene().setEntityName(entity, "Replay actor");
    REQUIRE(services.enterReplayMode(*tape, "test", &error));
    CHECK(services.replaySessionKind() == ReplaySessionKind::Replaying);
    REQUIRE(services.pausePlayMode());
    REQUIRE(services.stepPlayMode());
    REQUIRE(services.lastReplayStep());
    CHECK(services.lastReplayStep()->tick == 1);
    REQUIRE(services.resumePlayMode());
    REQUIRE(services.tickRuntime(step * 4));
    CHECK(services.isPaused());
    CHECK(services.lastReplayStep()->status == ReplayStepStatus::Finished);
    CHECK(services.runtimeFrame() == 3);
    CHECK(services.runtimeScene()->getComponent<Scene::TransformComponent>(entity).translation == glm::vec3(3, 1, 3));
    CHECK_FALSE(services.resumePlayMode());
    REQUIRE(services.stopPlayMode());

    auto changed = *tape;
    changed.ticks[1].digest ^= 1;
    REQUIRE(services.enterReplayMode(std::move(changed), "test", &error));
    REQUIRE(services.tickRuntime(step * 4));
    REQUIRE(services.isPaused());
    const auto divergence = services.lastReplayStep();
    REQUIRE(divergence);
    CHECK(divergence->status == ReplayStepStatus::Diverged);
    CHECK(divergence->tick == 2);
    CHECK(divergence->expected != divergence->actual);
    CHECK_FALSE(services.stepPlayMode());
    CHECK_FALSE(services.resumePlayMode());
    REQUIRE(services.stopPlayMode());
    CHECK(services.lastReplayStep()->status == ReplayStepStatus::Diverged);
    REQUIRE(services.recordedReplay());
    REQUIRE(services.enterRecordReplayMode(13, "test", &error));
    CHECK(services.recordedReplay()->ticks.empty());
    CHECK_FALSE(services.lastReplayStep());
    REQUIRE(services.stopPlayMode());
    REQUIRE(services.recordedReplay());
    Project::ProjectContext otherProject(definition, root / "Other.arcproj");
    REQUIRE(services.configureProjectScripting(otherProject, assets));
    CHECK_FALSE(services.recordedReplay());
    REQUIRE(services.enterRecordReplayMode(14, "test", &error));
    services.closeProject();
    CHECK_FALSE(services.recordedReplay());
}

namespace
{
struct AssistantFixture
{
    Arc::Project::ProjectDefinition definition = [] {
        Arc::Project::ProjectDefinition value;
        value.projectId = Arc::Core::Uuid::generate();
        value.name = "Assistant Fixture";
        return value;
    }();
    Arc::Project::ProjectContext project{definition,
        std::filesystem::temp_directory_path() / ("arc-editor-ai-" + definition.projectId.toString()) / "Assistant.arcproj"};
    Arc::Assets::AssetRegistry assets;
    Arc::Editor::EditorServices services;
    AssistantFixture() {
        std::filesystem::create_directories(project.scriptsPath());
        REQUIRE(services.configureProjectScripting(project, assets));
    }
};
using PlanJson = nlohmann::json;
struct PlanFixture : AssistantFixture
{
    Arc::Scene::Entity entity = services.editScene().createEntity("Before");
    Arc::Editor::Assistant::ContextScope scope;
    PlanFixture()
    {
        services.editScene().addComponent<Arc::Scene::SpriteComponent>(entity);
        scope.entities = {entity};
    }
    Arc::Editor::Assistant::ContextSnapshot context()
    {
        const auto captured = Arc::Editor::Assistant::captureContext(project, services, assets, scope);
        REQUIRE(captured);
        return *captured.snapshot;
    }
    Arc::Editor::Assistant::PlanResult raw(std::string text)
    {
        Arc::AI::AIResponse response;
        response.text = std::move(text);
        return Arc::Editor::Assistant::preparePlan(response, context(), project, services, assets);
    }
    Arc::Editor::Assistant::PlanResult prepare(PlanJson commands)
    {
        return raw(PlanJson{{"version", 1}, {"commands", std::move(commands)}}.dump());
    }
    PlanJson rename(std::string name = "After") const
    {
        return {{"id", "entity.rename"}, {"entity", entity.id.toString()}, {"name", name}};
    }
    PlanJson property(std::string component, std::string field, PlanJson value) const
    {
        return {{"id", "entity.set_property"}, {"entity", entity.id.toString()},
            {"component", component}, {"property", field}, {"value", value}};
    }
};
}

TEST_CASE("Editor AI plan rejects malformed strict envelopes and duplicate keys", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    const auto original = Arc::Scene::SceneSerializer::serialize(fixture.services.editScene());
    const std::vector<std::string> invalid{
        "", "[]", "null", "{", R"({"commands":[]})", R"({"version":2,"commands":[]})",
        R"({"version":1.0,"commands":[]})", R"({"version":true,"commands":[]})",
        R"({"version":1,"commands":[],"extra":0})", R"({"version":1,"commands":{}})",
        R"({"version":1,"commands":[]})", R"({"version":1,"version":1,"commands":[]})",
        R"({"version":1,"commands":[{"id":"entity.create","localId":"a","name":"x","name":"y"}]})",
        R"({"version":1,"commands":[{"id":"shell","entity":"x"}]})",
        R"({"version":1,"commands":[]} trailing)", "```json\n{}\n```"};
    for (const auto& text : invalid)
    {
        CAPTURE(text);
        const auto result = fixture.raw(text);
        CHECK_FALSE(result);
        CHECK(result.diagnostic.code != Arc::Editor::Assistant::PlanError::None);
    }
    auto unknown = fixture.rename(); unknown["surprise"] = 1;
    CHECK_FALSE(fixture.prepare(PlanJson::array({unknown})));
    CHECK(Arc::Scene::SceneSerializer::serialize(fixture.services.editScene()) == original);
    CHECK_FALSE(fixture.services.isDirty());
    CHECK(fixture.services.commandHistory().undoCount() == 0);
}

TEST_CASE("Editor AI plan bounds nesting bytes and commands and requires full completion", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    CHECK_FALSE(fixture.raw(std::string(65537, ' ')));
    auto commands = PlanJson::array();
    for (int index = 0; index < 32; ++index) commands.push_back(fixture.rename("name" + std::to_string(index)));
    CHECK(fixture.prepare(commands));
    commands.push_back(fixture.rename());
    CHECK_FALSE(fixture.prepare(commands));
    std::string nested(18, '['); nested += "0"; nested += std::string(18, ']');
    const auto deep = fixture.raw(nested);
    CHECK(deep.diagnostic.code == Arc::Editor::Assistant::PlanError::ResourceLimit);
    Arc::AI::AIResponse response;
    response.text = PlanJson{{"version", 1}, {"commands", PlanJson::array({fixture.rename()})}}.dump();
    response.finishReason = Arc::AI::FinishReason::OutputLimit;
    const auto limited = Arc::Editor::Assistant::preparePlan(response, fixture.context(),
        fixture.project, fixture.services, fixture.assets);
    CHECK(limited.diagnostic.code == Arc::Editor::Assistant::PlanError::IncompleteResponse);
    response.finishReason = Arc::AI::FinishReason::Stop;
    response.version = 2;
    CHECK_FALSE(Arc::Editor::Assistant::preparePlan(response, fixture.context(),
        fixture.project, fixture.services, fixture.assets));
}

TEST_CASE("Editor AI plan validates numeric boolean vector and component semantics", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    const auto invalid = PlanJson::array({
        fixture.property("Transform", "translation3D", PlanJson::array({1, 2})),
        fixture.property("Transform", "translation3D", PlanJson::array({1, true, 3})),
        fixture.property("Transform", "translation3D", PlanJson::array({1, 1e100, 3})),
        fixture.property("Sprite", "layer", 1.5),
        fixture.property("Sprite", "layer", 4294967296ULL),
        fixture.property("Sprite", "doubleSided", 1),
        fixture.property("Sprite", "size", PlanJson::array({-1, 2})),
        fixture.property("Transform", "quaternion", PlanJson::array({0, 0, 0, 0})),
        fixture.property("Sprite", "unknown", 1),
        fixture.property("project.Custom", "value", 1),
        PlanJson{{"id", "component.remove"}, {"entity", fixture.entity.id.toString()}, {"component", "Transform"}},
        PlanJson{{"id", "component.add"}, {"entity", fixture.entity.id.toString()}, {"component", "Sprite"}}
    });
    for (const auto& command : invalid)
    {
        CAPTURE(command.dump());
        CHECK_FALSE(fixture.prepare(PlanJson::array({command})));
    }
    CHECK(fixture.prepare(PlanJson::array({fixture.property("Transform", "translation3D", PlanJson::array({1, 2, 3})),
        fixture.property("Sprite", "layer", -5), fixture.property("Sprite", "doubleSided", false)})));
}

TEST_CASE("Editor AI plan enforces selection and ordered local entity references", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    const auto other = fixture.services.editScene().createEntity("not shared");
    auto command = fixture.rename(); command["entity"] = other.id.toString();
    CHECK_FALSE(fixture.prepare(PlanJson::array({command})));
    command["entity"] = "later";
    const PlanJson create{{"id", "entity.create"}, {"localId", "later"}, {"name", "new"}};
    CHECK_FALSE(fixture.prepare(PlanJson::array({command, create})));
    CHECK_FALSE(fixture.prepare(PlanJson::array({create, create})));
    CHECK(fixture.prepare(PlanJson::array({create, command})));
    auto bad = create; bad["localId"] = "../bad";
    CHECK_FALSE(fixture.prepare(PlanJson::array({bad})));
    command["entity"] = Arc::Core::Uuid::generate().toString();
    CHECK_FALSE(fixture.prepare(PlanJson::array({command})));
}

TEST_CASE("Editor AI whole batch preflight failure preserves scene selection dirty and redo", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    REQUIRE(fixture.services.selectEntity(fixture.entity));
    REQUIRE(fixture.services.executeCommand(std::make_unique<Arc::Editor::RenameEntityCommand>(fixture.entity, "temporary")));
    REQUIRE(fixture.services.undo());
    const auto before = Arc::Scene::SceneSerializer::serialize(fixture.services.editScene());
    const auto dirty = fixture.services.isDirty();
    const auto result = fixture.prepare(PlanJson::array({fixture.rename(),
        fixture.property("Sprite", "size", PlanJson::array({-1, -1}))}));
    CHECK_FALSE(result);
    REQUIRE(result.diagnostic.command);
    CHECK(*result.diagnostic.command == 1);
    CHECK(Arc::Scene::SceneSerializer::serialize(fixture.services.editScene()) == before);
    CHECK(fixture.services.selectedEntity() == fixture.entity);
    CHECK(fixture.services.isDirty() == dirty);
    CHECK(fixture.services.commandHistory().redoCount() == 1);
    CHECK(fixture.services.commandHistory().undoCount() == 0);
}

TEST_CASE("Editor AI preview requires confirmation and cancellation is final", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    auto result = fixture.prepare(PlanJson::array({fixture.rename()}));
    REQUIRE(result);
    REQUIRE(result.plan->changes().size() == 1);
    CHECK(result.plan->changes()[0].before == "\"Before\"");
    CHECK(result.plan->changes()[0].after == "\"After\"");
    CHECK(result.plan->state() == Arc::Editor::Assistant::PlanState::Previewed);
    CHECK(result.plan->apply(fixture.project, fixture.services, false).code
        == Arc::Editor::Assistant::PlanError::ConfirmationRequired);
    CHECK(fixture.services.editScene().entityName(fixture.entity) == "Before");
    CHECK_FALSE(fixture.services.isDirty());
    CHECK(result.plan->cancel());
    CHECK_FALSE(result.plan->cancel());
    CHECK(result.plan->apply(fixture.project, fixture.services, true).code
        == Arc::Editor::Assistant::PlanError::InvalidState);
    CHECK(fixture.services.commandHistory().undoCount() == 0);
}

TEST_CASE("Editor AI batch applies once with one notification and stable UUID undo redo", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    REQUIRE(fixture.services.selectEntity(fixture.entity));
    const auto before = Arc::Scene::SceneSerializer::serialize(fixture.services.editScene());
    const auto generation = fixture.services.documentGeneration();
    auto result = fixture.prepare(PlanJson::array({fixture.rename(),
        PlanJson{{"id", "entity.create"}, {"localId", "newEntity"}, {"name", "Created"}},
        PlanJson{{"id", "component.add"}, {"entity", "newEntity"}, {"component", "Sprite"}},
        PlanJson{{"id", "entity.set_property"}, {"entity", "newEntity"}, {"component", "Transform"},
            {"property", "translation3D"}, {"value", PlanJson::array({3, 4, 5})}},
        PlanJson{{"id", "component.remove"}, {"entity", fixture.entity.id.toString()}, {"component", "Sprite"}}}));
    REQUIRE(result);
    const auto created = Arc::Scene::Entity{result.plan->changes()[1].entity};
    int notifications = 0;
    const auto listener = fixture.services.onEditSceneChanged([&](const auto&) {
        ++notifications;
        CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::InvalidState);
    });
    CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::None);
    CHECK(result.plan->state() == Arc::Editor::Assistant::PlanState::Applied);
    CHECK(notifications == 1);
    fixture.services.removeListener(listener);
    CHECK(fixture.services.commandHistory().undoCount() == 1);
    CHECK(fixture.services.commandHistory().undoLabel() == "Apply AI Plan");
    CHECK(fixture.services.documentGeneration() == generation);
    CHECK(fixture.services.selectedEntity() == fixture.entity);
    CHECK(fixture.services.editScene().entityName(fixture.entity) == "After");
    REQUIRE(fixture.services.editScene().isAlive(created));
    CHECK(fixture.services.editScene().getComponent<Arc::Scene::TransformComponent>(created).translation == glm::vec3(3, 4, 5));
    const auto after = Arc::Scene::SceneSerializer::serialize(fixture.services.editScene());
    REQUIRE(fixture.services.undo());
    CHECK(Arc::Scene::SceneSerializer::serialize(fixture.services.editScene()) == before);
    CHECK_FALSE(fixture.services.editScene().isAlive(created));
    REQUIRE(fixture.services.redo());
    CHECK(Arc::Scene::SceneSerializer::serialize(fixture.services.editScene()) == after);
    CHECK(fixture.services.editScene().isAlive(created));
}

TEST_CASE("Editor AI snapshot and preview reject changed values and live scene conflicts", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    auto snapshot = fixture.context();
    fixture.services.editScene().setEntityName(fixture.entity, "direct edit");
    Arc::AI::AIResponse response;
    response.text = PlanJson{{"version", 1}, {"commands", PlanJson::array({fixture.rename()})}}.dump();
    const auto stale = Arc::Editor::Assistant::preparePlan(response, snapshot, fixture.project, fixture.services, fixture.assets);
    CHECK(stale.diagnostic.code == Arc::Editor::Assistant::PlanError::Stale);
    auto result = fixture.prepare(PlanJson::array({fixture.rename()}));
    REQUIRE(result);
    (void)fixture.services.editScene().createEntity("unrelated edit after preview");
    CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::Stale);
    CHECK(result.plan->state() == Arc::Editor::Assistant::PlanState::Stale);
    CHECK(fixture.services.editScene().entityName(fixture.entity) == "direct edit");
    CHECK(fixture.services.commandHistory().undoCount() == 0);
}

TEST_CASE("Editor AI previews expire after Play Stop and reject foreign sessions", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    auto result = fixture.prepare(PlanJson::array({fixture.rename()}));
    REQUIRE(result);
    REQUIRE(fixture.services.enterPlayMode());
    REQUIRE(fixture.services.stopPlayMode());
    CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::Stale);
    auto fresh = fixture.prepare(PlanJson::array({fixture.rename()}));
    REQUIRE(fresh);
    const Arc::Project::ProjectContext reopened(fixture.definition, fixture.project.projectFile());
    CHECK(fresh.plan->apply(reopened, fixture.services, true).code == Arc::Editor::Assistant::PlanError::Stale);
    auto closed = fixture.prepare(PlanJson::array({fixture.rename()}));
    REQUIRE(closed);
    fixture.services.closeProject();
    CHECK(closed.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::Stale);
}

TEST_CASE("Editor AI commit failure under a Scene borrow leaves no partial effects", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    auto result = fixture.prepare(PlanJson::array({fixture.rename(),
        PlanJson{{"id", "entity.create"}, {"localId", "newEntity"}, {"name", "Created"}}}));
    REQUIRE(result);
    const auto before = Arc::Scene::SceneSerializer::serialize(fixture.services.editScene());
    {
        const auto borrow = fixture.services.editScene().borrowEntities();
        CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::ApplyFailed);
        CHECK(borrow.size() == 1);
    }
    CHECK(result.plan->state() == Arc::Editor::Assistant::PlanState::Failed);
    CHECK(Arc::Scene::SceneSerializer::serialize(fixture.services.editScene()) == before);
    CHECK_FALSE(fixture.services.isDirty());
    CHECK(fixture.services.commandHistory().undoCount() == 0);
}

TEST_CASE("Editor AI property references require selected typed assets and revalidate metadata", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    const auto texture = fixture.assets.registerAsset(Arc::Assets::AssetType::Texture, "Images/selected.png");
    const auto script = fixture.assets.registerAsset(Arc::Assets::AssetType::Script, "Scripts/test.lua");
    REQUIRE(texture); REQUIRE(script);
    CHECK_FALSE(fixture.prepare(PlanJson::array({fixture.property("Sprite", "texture", texture->toString())})));
    fixture.scope.assets = {*texture, *script};
    CHECK_FALSE(fixture.prepare(PlanJson::array({fixture.property("Sprite", "texture", script->toString())})));
    auto result = fixture.prepare(PlanJson::array({fixture.property("Sprite", "texture", texture->toString())}));
    REQUIRE(result);
    REQUIRE(fixture.assets.updatePath(*texture, "Images/moved.png"));
    CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::Stale);
    auto fresh = fixture.prepare(PlanJson::array({fixture.property("Sprite", "texture", texture->toString())}));
    REQUIRE(fresh);
    CHECK(fresh.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::None);
    CHECK(fixture.services.editScene().getComponent<Arc::Scene::SpriteComponent>(fixture.entity).textureAsset == *texture);
    auto clear = fixture.prepare(PlanJson::array({fixture.property("Sprite", "texture", nullptr)}));
    REQUIRE(clear);
    CHECK(clear.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::None);
    CHECK_FALSE(fixture.services.editScene().getComponent<Arc::Scene::SpriteComponent>(fixture.entity).textureAsset.isValid());
}

TEST_CASE("Editor AI copies empty textured sprites from shared JSON and supports legacy nil UUID", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    const auto shared = PlanJson::parse(Arc::Editor::Assistant::assistantContextJson(fixture.context()));
    CHECK(shared["entities"][0]["components"]["Sprite"]["texture"].is_null());
    auto fields = shared["entities"][0]["components"];
    SECTION("legacy empty reference") {
        fields["Sprite"]["texture"] = "00000000-0000-0000-0000-000000000000";
    }
    SECTION("JSON null reference") {}
    auto commands = PlanJson::array({
        PlanJson{{"id", "entity.create"}, {"localId", "copy"}, {"name", "Copy"}},
        PlanJson{{"id", "component.add"}, {"entity", "copy"}, {"component", "Sprite"}}});
    for (const auto& [component, properties] : fields.items())
        for (const auto& [property, value] : properties.items())
            commands.push_back({{"id", "entity.set_property"}, {"entity", "copy"},
                {"component", component}, {"property", property}, {"value", value}});
    commands.push_back({{"id", "entity.set_property"}, {"entity", "copy"}, {"component", "Transform"},
        {"property", "translation3D"}, {"value", PlanJson::array({1.2, 0, 0})}});
    auto plan = fixture.prepare(commands);
    REQUIRE(plan);
    const auto copy = Arc::Scene::Entity{plan.plan->changes()[0].entity};
    REQUIRE(plan.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::None);
    CHECK(fixture.services.editScene().entityCount() == 2);
    CHECK_FALSE(fixture.services.editScene().getComponent<Arc::Scene::SpriteComponent>(copy).textureAsset.isValid());
    REQUIRE(fixture.services.undo());
    CHECK(fixture.services.editScene().entityCount() == 1);
    REQUIRE(fixture.services.redo());
    CHECK(fixture.services.editScene().isAlive(copy));
}

TEST_CASE("Editor AI resource diagnostics name the property and reason without echoing values", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    auto invalid = fixture.prepare(PlanJson::array({fixture.rename(), fixture.property("Sprite", "texture", "SECRET_RESPONSE") }));
    REQUIRE_FALSE(invalid);
    CHECK(invalid.diagnostic.command == 1);
    CHECK(invalid.diagnostic.code == Arc::Editor::Assistant::PlanError::InvalidReference);
    CHECK(invalid.diagnostic.message.find("Sprite.texture") != std::string::npos);
    CHECK(invalid.diagnostic.message.find("Invalid resource UUID") != std::string::npos);
    CHECK(invalid.diagnostic.message.find("SECRET_RESPONSE") == std::string::npos);
    const auto texture = fixture.assets.registerAsset(Arc::Assets::AssetType::Texture, "Images/private.png");
    REQUIRE(texture);
    auto unshared = fixture.prepare(PlanJson::array({fixture.property("Sprite", "texture", texture->toString())}));
    REQUIRE_FALSE(unshared);
    CHECK(unshared.diagnostic.code == Arc::Editor::Assistant::PlanError::Forbidden);
    CHECK(unshared.diagnostic.message.find("not shared") != std::string::npos);
    fixture.scope.assets = {*texture};
    const auto script = fixture.assets.registerAsset(Arc::Assets::AssetType::Script, "Scripts/wrong.lua");
    REQUIRE(script);
    fixture.scope.assets.push_back(*script);
    auto wrong = fixture.prepare(PlanJson::array({fixture.property("Sprite", "texture", script->toString())}));
    REQUIRE_FALSE(wrong);
    CHECK(wrong.diagnostic.message.find("wrong type") != std::string::npos);
}

TEST_CASE("Editor AI script proposals preview actual files and apply a mixed batch", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    const auto script = fixture.assets.registerAsset(Arc::Assets::AssetType::Script, "Scripts/test.lua");
    REQUIRE(script);
    { std::ofstream file(fixture.project.scriptsPath()/"test.lua"); file << "return { original = true }"; }
    const PlanJson proposal{{"id", "script.propose"}, {"script", script->toString()}, {"text", "return {}"}};
    CHECK_FALSE(fixture.prepare(PlanJson::array({proposal})));
    fixture.scope.assets = {*script};
    auto result = fixture.prepare(PlanJson::array({fixture.rename(), proposal}));
    REQUIRE(result);
    CHECK(result.plan->hasFileChanges());
    CHECK(result.plan->changes()[1].after == "return {}");
    CHECK(result.plan->changes()[1].before == "return { original = true }");
    CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::None);
    CHECK(fixture.services.editScene().entityName(fixture.entity) == "After");
    CHECK(fixture.services.commandHistory().undoCount() == 1);
    CHECK(fixture.services.isDirty());
    CHECK(fixture.prepare(PlanJson::array({PlanJson{{"id", "script.propose"}, {"path", "Assets/Scripts/new.lua"}, {"text", "return {}"}}})));
    for (const auto path : {"../outside.lua", "Settings/AI.lua", "Assets/Scripts/../other.lua", "D:/outside.lua", "Assets/Scripts/test.txt"})
        CHECK_FALSE(fixture.prepare(PlanJson::array({PlanJson{{"id", "script.propose"}, {"path", path}, {"text", "return {}"}}})));
}

TEST_CASE("Editor AI removal preview includes script parameters and Undo restores all values", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    auto& script = fixture.services.editScene().addComponent<Arc::Scene::ScriptComponent>(fixture.entity);
    script.parameters["health"] = std::int64_t{55};
    script.parameters["label"] = std::string("keep me");
    const auto before = Arc::Scene::SceneSerializer::serialize(fixture.services.editScene());
    auto result = fixture.prepare(PlanJson::array({PlanJson{{"id", "component.remove"},
        {"entity", fixture.entity.id.toString()}, {"component", "Script"}}}));
    REQUIRE(result);
    const auto preview = PlanJson::parse(result.plan->changes()[0].before);
    CHECK(preview["parameters"]["health"] == 55);
    CHECK(preview["parameters"]["label"] == "keep me");
    CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::None);
    CHECK_FALSE(fixture.services.editScene().hasComponent<Arc::Scene::ScriptComponent>(fixture.entity));
    REQUIRE(fixture.services.undo());
    CHECK(Arc::Scene::SceneSerializer::serialize(fixture.services.editScene()) == before);
}

TEST_CASE("Editor AI plans respect active user transactions and Undo conflict guards", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    auto result = fixture.prepare(PlanJson::array({fixture.rename()}));
    REQUIRE(result);
    REQUIRE(fixture.services.beginTransaction("User edit"));
    CHECK_FALSE(fixture.prepare(PlanJson::array({fixture.rename()})));
    CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::Busy);
    REQUIRE(fixture.services.cancelTransaction());
    CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::None);
    fixture.services.editScene().setEntityName(fixture.entity, "untracked edit");
    CHECK_FALSE(fixture.services.undo());
    CHECK(fixture.services.editScene().entityName(fixture.entity) == "untracked edit");
    CHECK(fixture.services.commandHistory().undoCount() == 1);
}

TEST_CASE("Editor AI completed Mock response follows preview confirm and Undo", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    const auto snapshot = fixture.context();
    const auto original = Arc::Scene::SceneSerializer::serialize(fixture.services.editScene());
    Arc::AI::MockProvider provider;
    const auto text = PlanJson{{"version", 1}, {"commands", PlanJson::array({fixture.rename()})}}.dump();
    REQUIRE(provider.enqueueScript({{{Arc::AI::Milliseconds{0}, Arc::AI::TextDelta{text}},
        {Arc::AI::Milliseconds{0}, Arc::AI::MockCompletion{}}}}));
    Arc::AI::AIRequest request;
    request.messages.push_back({Arc::AI::MessageRole::User, "Rename the selected entity"});
    REQUIRE(provider.submit(std::move(request)));
    const auto events = provider.poll();
    REQUIRE(events.size() == 2);
    auto result = Arc::Editor::Assistant::preparePlan(std::get<Arc::AI::AIResponse>(events.back().payload),
        snapshot, fixture.project, fixture.services, fixture.assets);
    REQUIRE(result);
    CHECK(Arc::Scene::SceneSerializer::serialize(fixture.services.editScene()) == original);
    CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::None);
    CHECK(fixture.services.editScene().entityName(fixture.entity) == "After");
    REQUIRE(fixture.services.undo());
    CHECK(Arc::Scene::SceneSerializer::serialize(fixture.services.editScene()) == original);
}

TEST_CASE("Editor AI script repair has durable recovery audit and complete mixed Undo Redo", "[editor-ai][editor-ai-files]")
{
    PlanFixture fixture;
    const auto id=fixture.assets.registerAsset(Arc::Assets::AssetType::Script,"Scripts/Broken.lua"); REQUIRE(id);
    const auto path=fixture.project.scriptsPath()/"Broken.lua";
    {std::ofstream file(path);file<<"return { -- ORIGINAL_PRIVATE_SOURCE";}
    fixture.scope.assets={*id};
    const auto before=Arc::Scene::SceneSerializer::serialize(fixture.services.editScene());
    auto result=fixture.prepare(PlanJson::array({fixture.rename(),PlanJson{{"id","script.propose"},{"script",id->toString()},{"text","return { repaired = true }"}}}));
    REQUIRE(result);
    CHECK(result.plan->changes()[1].before=="return { -- ORIGINAL_PRIVATE_SOURCE");
    CHECK_FALSE(std::filesystem::exists(fixture.project.root()/".arc/AIRecovery"));
    REQUIRE(result.plan->apply(fixture.project,fixture.services,true).code==Arc::Editor::Assistant::PlanError::None);
    CHECK(Arc::Editor::Assistant::readAssistantScript(fixture.project,fixture.assets,*id)=="return { repaired = true }");
    REQUIRE(fixture.assets.setImportArtifact(*id,std::string(64,'a'),"Scripts/compiled.bin",{}));
    REQUIRE(fixture.services.undo());
    CHECK(Arc::Editor::Assistant::readAssistantScript(fixture.project,fixture.assets,*id)=="return { -- ORIGINAL_PRIVATE_SOURCE");
    CHECK(Arc::Scene::SceneSerializer::serialize(fixture.services.editScene())==before);
    REQUIRE(fixture.services.redo());
    CHECK(Arc::Editor::Assistant::readAssistantScript(fixture.project,fixture.assets,*id)=="return { repaired = true }");
    std::size_t recovery=0,audits=0;
    for(const auto& item:std::filesystem::directory_iterator(fixture.project.root()/".arc/AIRecovery")) {
        std::ifstream input(item.path());const auto json=PlanJson::parse(input);++recovery;
        CHECK(json["before"]=="return { -- ORIGINAL_PRIVATE_SOURCE");CHECK(json["existed"]==true);
    }
    for(const auto& item:std::filesystem::directory_iterator(fixture.project.root()/".arc/AIAudit")) {
        std::ifstream input(item.path());const std::string text((std::istreambuf_iterator<char>(input)),{});++audits;
        CHECK(text.find("ORIGINAL_PRIVATE_SOURCE")==std::string::npos);
        CHECK(text.find("repaired")==std::string::npos);
        CHECK(PlanJson::parse(text).contains("commands"));
    }
    CHECK(recovery==1);CHECK(audits>=6);
}

TEST_CASE("Editor AI new script Undo removes only its file and external changes block Undo", "[editor-ai][editor-ai-files]")
{
    PlanFixture fixture;
    const auto path=fixture.project.scriptsPath()/"Created.lua";
    auto result=fixture.prepare(PlanJson::array({PlanJson{{"id","script.propose"},{"path","Assets/Scripts/Created.lua"},{"text","while true do end"}}}));
    REQUIRE(result); CHECK_FALSE(std::filesystem::exists(path));
    REQUIRE(result.plan->apply(fixture.project,fixture.services,true).code==Arc::Editor::Assistant::PlanError::None);
    CHECK(std::filesystem::exists(path)); REQUIRE(fixture.services.undo());
    CHECK_FALSE(std::filesystem::exists(path)); CHECK(std::filesystem::is_directory(path.parent_path()));
    REQUIRE(fixture.services.redo());
    {std::ofstream file(path);file<<"return { external = true }";}
    CHECK_FALSE(fixture.services.undo());
    CHECK(fixture.services.commandHistory().undoCount()==1);
    CHECK(std::filesystem::exists(path));
}

TEST_CASE("Editor AI scripts reject syntax aliases missing parents and multi file batches", "[editor-ai][editor-ai-files]")
{
    PlanFixture fixture;
    for(const auto path:{"Assets/Scripts/CON.lua","Assets/Scripts/CON.extra.lua","Assets/Scripts/NUL.lua","Assets/Scripts/a:b.lua","Assets/Scripts/missing/child.lua"})
        CHECK_FALSE(fixture.prepare(PlanJson::array({PlanJson{{"id","script.propose"},{"path",path},{"text","return {}"}}})));
    CHECK_FALSE(fixture.prepare(PlanJson::array({PlanJson{{"id","script.propose"},{"path","Assets/Scripts/Bad.lua"},{"text","return {"}}})));
    CHECK_FALSE(fixture.prepare(PlanJson::array({PlanJson{{"id","script.propose"},{"path","Assets/Scripts/a.lua"},{"text","return {}"}},
        PlanJson{{"id","script.propose"},{"path","Assets/Scripts/b.lua"},{"text","return {}"}}})));
    CHECK_FALSE(std::filesystem::exists(fixture.project.scriptsPath()/"a.lua"));
}

TEST_CASE("Editor AI file conflicts and atomic write failure preserve scene and history", "[editor-ai][editor-ai-files]")
{
    PlanFixture fixture;
    const auto id=fixture.assets.registerAsset(Arc::Assets::AssetType::Script,"Scripts/Existing.lua");REQUIRE(id);
    const auto path=fixture.project.scriptsPath()/"Existing.lua";
    {std::ofstream file(path);file<<"return {}";}
    fixture.scope.assets={*id};
    const auto commands=PlanJson::array({fixture.rename(),PlanJson{{"id","script.propose"},{"script",id->toString()},{"text","return { new = true }"}}});
    auto stale=fixture.prepare(commands);REQUIRE(stale);
    {std::ofstream file(path);file<<"return { user = true }";}
    CHECK(stale.plan->apply(fixture.project,fixture.services,true).code==Arc::Editor::Assistant::PlanError::Stale);
    CHECK(fixture.services.editScene().entityName(fixture.entity)=="Before");
#ifdef _WIN32
    auto blocked=fixture.prepare(commands);REQUIRE(blocked);
    std::filesystem::permissions(path,std::filesystem::perms::owner_read,std::filesystem::perm_options::replace);
    const auto result=blocked.plan->apply(fixture.project,fixture.services,true);
    std::filesystem::permissions(path,std::filesystem::perms::owner_all,std::filesystem::perm_options::add);
    CHECK(result.code==Arc::Editor::Assistant::PlanError::ApplyFailed);
    CHECK(fixture.services.editScene().entityName(fixture.entity)=="Before");
    CHECK_FALSE(fixture.services.isDirty());CHECK(fixture.services.commandHistory().undoCount()==0);
#endif
}

TEST_CASE("Editor AI explanation only response has no applicable commands", "[editor-ai][editor-ai-plan]")
{
    PlanFixture fixture;
    auto result=fixture.raw(R"({"version":1,"commands":[],"explanation":"The selected error refers to a missing closing brace."})");
    REQUIRE(result);CHECK_FALSE(result.plan->explanation().empty());CHECK(result.plan->changes().empty());
    CHECK(result.plan->apply(fixture.project,fixture.services,true).code==Arc::Editor::Assistant::PlanError::InvalidState);
    CHECK_FALSE(fixture.services.isDirty());CHECK(fixture.services.commandHistory().undoCount()==0);
}

TEST_CASE("Editor AI script paths preserve UTF8 and reject invalid source encoding", "[editor-ai][editor-ai-files]")
{
    PlanFixture fixture;
    const std::string relative="Assets/Scripts/生成 脚本.lua";
    const auto path=fixture.project.root()/Arc::Core::pathFromUtf8(relative);
    auto result=fixture.prepare(PlanJson::array({PlanJson{{"id","script.propose"},{"path",relative},{"text","return { label = '你好' }"}}}));
    REQUIRE(result);CHECK(result.plan->changes()[0].property==relative);
    REQUIRE(result.plan->apply(fixture.project,fixture.services,true).code==Arc::Editor::Assistant::PlanError::None);
    CHECK(std::filesystem::exists(path));REQUIRE(fixture.services.undo());CHECK_FALSE(std::filesystem::exists(path));
    REQUIRE(fixture.services.redo());
    const auto id=fixture.assets.registerAsset(Arc::Assets::AssetType::Script,path.lexically_relative(fixture.project.assetsPath()));REQUIRE(id);
    CHECK(Arc::Editor::Assistant::readAssistantScript(fixture.project,fixture.assets,*id)=="return { label = '你好' }");
    {std::ofstream file(path,std::ios::binary);file<<'\xff';}
    CHECK_FALSE(Arc::Editor::Assistant::readAssistantScript(fixture.project,fixture.assets,*id));
}

namespace {
struct SessionFixture : PlanFixture
{
    Arc::AI::MockProvider::TimePoint now{};
    std::shared_ptr<Arc::AI::MockProvider> mock=std::make_shared<Arc::AI::MockProvider>([this]{return now;});
    Arc::Editor::Assistant::AssistantSession session{[this](const auto&)->std::shared_ptr<Arc::AI::IAIProvider>{return mock;},[this]{return now;},{},false};
    explicit SessionFixture(bool editorBudget = false) {
        Arc::AI::AIConfiguration config;Arc::AI::ProviderDefinition provider;
        // Match AssistantPanel's offline input reservation for full reflection context.
        if (editorBudget) config.policy.inputTokenAllowance = 65536;
        provider.id="offline";provider.kind=Arc::AI::ProviderKind::Mock;provider.model="session-test";
        config.providers["offline"]=provider;config.capabilities["editor.plan"]="offline";
        REQUIRE(session.configure(config));
    }
    void enqueue(std::string name="After",int milliseconds=100) {
        const auto text=PlanJson{{"version",1},{"commands",PlanJson::array({rename(name)})}}.dump();
        REQUIRE(mock->enqueueScript({{{Arc::AI::Milliseconds{milliseconds},Arc::AI::TextDelta{text}},
            {Arc::AI::Milliseconds{milliseconds},Arc::AI::MockCompletion{}}}}));
    }
    void send() {
        REQUIRE(session.review(project,services,assets,scope,"Rename the shared entity",1024,Arc::AI::Milliseconds{30000},false,{},false,Arc::Editor::Assistant::RequestIntent::Edit));
        REQUIRE(session.sendReviewed(project,services,assets));session.tick(project,services,assets);
    }
    void advance(int milliseconds=100) {now+=Arc::AI::Milliseconds{milliseconds};session.tick(project,services,assets);}
};
}

TEST_CASE("Editor AI review includes direct referenced assets before sending and copies textured sprites", "[editor-ai][editor-ai-session]")
{
    SessionFixture fixture(/*editorBudget=*/true);
    const auto texture = fixture.assets.registerAsset(Arc::Assets::AssetType::Texture, "Images/player.png");
    const auto unrelated = fixture.assets.registerAsset(Arc::Assets::AssetType::Texture, "Images/PRIVATE_UNSELECTED.png");
    REQUIRE(texture); REQUIRE(unrelated);
    fixture.services.editScene().getComponent<Arc::Scene::SpriteComponent>(fixture.entity).textureAsset = *texture;
    fixture.scope.includeReflection = true;
    REQUIRE(fixture.session.review(fixture.project, fixture.services, fixture.assets, fixture.scope, "Copy to the right",1024,Arc::AI::Milliseconds{30000},false,{},false,Arc::Editor::Assistant::RequestIntent::Edit));
    CHECK(fixture.session.state() == Arc::Editor::Assistant::SessionState::Reviewed);
    CHECK(fixture.session.diagnostics().empty());
    const auto input = fixture.session.reviewedInput();
    CHECK(input.find("Images/player.png") != std::string::npos);
    CHECK(input.find("PRIVATE_UNSELECTED") == std::string::npos);
    CHECK(fixture.scope.assets.empty());
    SECTION("copy and undo") {
        const PlanJson commands = PlanJson::array({
            PlanJson{{"id", "entity.create"}, {"localId", "copy"}, {"name", "Player Copy"}},
            PlanJson{{"id", "component.add"}, {"entity", "copy"}, {"component", "Sprite"}},
            PlanJson{{"id", "entity.set_property"}, {"entity", "copy"}, {"component", "Sprite"},
                {"property", "texture"}, {"value", texture->toString()}},
            PlanJson{{"id", "entity.set_property"}, {"entity", "copy"}, {"component", "Transform"},
                {"property", "translation3D"}, {"value", PlanJson::array({1.2, 0, 0})}}});
        const auto response = PlanJson{{"version", 1}, {"commands", commands}}.dump();
        REQUIRE(fixture.mock->enqueueScript({{{Arc::AI::Milliseconds{100}, Arc::AI::TextDelta{response}},
            {Arc::AI::Milliseconds{100}, Arc::AI::MockCompletion{}}}}));
        const bool submitted=fixture.session.sendReviewed(fixture.project, fixture.services, fixture.assets);
        INFO(fixture.session.status());INFO(fixture.session.reviewedInput().size());INFO(Arc::Editor::Assistant::assistantInstructions().size());
        REQUIRE(submitted);
        fixture.session.tick(fixture.project, fixture.services, fixture.assets);
        fixture.advance();
        REQUIRE(fixture.session.plan());
        const auto copy = Arc::Scene::Entity{fixture.session.plan()->changes()[0].entity};
        REQUIRE(fixture.session.apply(fixture.project, fixture.services, true).code == Arc::Editor::Assistant::PlanError::None);
        CHECK(fixture.services.editScene().getComponent<Arc::Scene::SpriteComponent>(copy).textureAsset == *texture);
        REQUIRE(fixture.services.undo());
        CHECK_FALSE(fixture.services.editScene().isAlive(copy));
        REQUIRE(fixture.services.redo());
        CHECK(fixture.services.editScene().getComponent<Arc::Scene::SpriteComponent>(copy).textureAsset == *texture);
    }
    SECTION("associated metadata changes invalidate reviewed input") {
        REQUIRE(fixture.assets.updatePath(*texture, "Images/moved.png"));
        CHECK_FALSE(fixture.session.sendReviewed(fixture.project, fixture.services, fixture.assets));
        CHECK(fixture.session.state() == Arc::Editor::Assistant::SessionState::Stale);
    }
    SECTION("explicit references are deduplicated") {
        fixture.scope.assets.push_back(*texture);
        REQUIRE(fixture.session.review(fixture.project, fixture.services, fixture.assets, fixture.scope, "Copy",1024,Arc::AI::Milliseconds{30000},false,{},false,Arc::Editor::Assistant::RequestIntent::Edit));
    }
    SECTION("missing associated resources block review") {
        fixture.services.editScene().getComponent<Arc::Scene::SpriteComponent>(fixture.entity).textureAsset = Arc::Core::Uuid::generate();
        CHECK_FALSE(fixture.session.review(fixture.project, fixture.services, fixture.assets, fixture.scope, "Copy",1024,Arc::AI::Milliseconds{30000},false,{},false,Arc::Editor::Assistant::RequestIntent::Edit));
        CHECK(fixture.session.status().find("referenced resources") != std::string::npos);
    }
}

TEST_CASE("Editor AI session reports the failing command property and resource reason", "[editor-ai][editor-ai-session]")
{
    SessionFixture fixture;
    const auto response = PlanJson{{"version", 1}, {"commands", PlanJson::array({fixture.rename(),
        fixture.property("Sprite", "texture", "SECRET_RESPONSE")})}}.dump();
    REQUIRE(fixture.mock->enqueueScript({{{Arc::AI::Milliseconds{100}, Arc::AI::TextDelta{response}},
        {Arc::AI::Milliseconds{100}, Arc::AI::MockCompletion{}}}}));
    fixture.send(); fixture.advance();
    CHECK(fixture.session.state() == Arc::Editor::Assistant::SessionState::Failed);
    CHECK(fixture.session.status().find("command 2") != std::string::npos);
    CHECK(fixture.session.status().find("Sprite.texture") != std::string::npos);
    CHECK(fixture.session.status().find("Invalid resource UUID") != std::string::npos);
    CHECK(fixture.session.status().find("SECRET_RESPONSE") == std::string::npos);
    CHECK_FALSE(fixture.services.isDirty());
}

TEST_CASE("Editor AI session sends reviewed context and waits for complete valid plans", "[editor-ai][editor-ai-session]")
{
    SessionFixture fixture;
    (void)fixture.services.editScene().createEntity("DO_NOT_SEND_UNSELECTED");
    fixture.enqueue();fixture.send();
    const auto shared=fixture.session.reviewedInput();
    CHECK(shared.find("DO_NOT_SEND_UNSELECTED")==std::string::npos);
    CHECK(shared.find(fixture.project.root().string())==std::string::npos);
    CHECK(fixture.session.state()==Arc::Editor::Assistant::SessionState::Waiting);
    CHECK(fixture.services.editScene().entityName(fixture.entity)=="Before");
    fixture.advance();REQUIRE(fixture.session.plan());
    CHECK(fixture.session.state()==Arc::Editor::Assistant::SessionState::Preview);
    REQUIRE(fixture.session.apply(fixture.project,fixture.services,true).code==Arc::Editor::Assistant::PlanError::None);
    CHECK(fixture.services.editScene().entityName(fixture.entity)=="After");REQUIRE(fixture.services.undo());
}

TEST_CASE("Editor AI session cancellation and replacement discard old response ownership", "[editor-ai][editor-ai-session]")
{
    SessionFixture fixture;
    fixture.enqueue("Old",100);fixture.send();fixture.session.cancel();fixture.advance(200);
    CHECK_FALSE(fixture.session.plan());CHECK(fixture.services.editScene().entityName(fixture.entity)=="Before");
    fixture.enqueue("New",100);fixture.send();fixture.advance();
    REQUIRE(fixture.session.plan());CHECK(fixture.session.plan()->changes()[0].after=="\"New\"");
    CHECK(fixture.session.apply(fixture.project,fixture.services,true).code==Arc::Editor::Assistant::PlanError::None);
}

TEST_CASE("Editor AI session rejects stale properties Play Stop and closed projects", "[editor-ai][editor-ai-session]")
{
    SECTION("property changed") {
        SessionFixture fixture;fixture.enqueue();fixture.send();fixture.services.editScene().setEntityName(fixture.entity,"User edit");fixture.advance();
        CHECK(fixture.session.state()==Arc::Editor::Assistant::SessionState::Stale);CHECK_FALSE(fixture.session.plan());
    }
    SECTION("Play Stop") {
        SessionFixture fixture;fixture.enqueue();fixture.send();REQUIRE(fixture.services.enterPlayMode());REQUIRE(fixture.services.stopPlayMode());fixture.advance();
        CHECK(fixture.session.state()==Arc::Editor::Assistant::SessionState::Stale);
    }
    SECTION("close") {
        SessionFixture fixture;fixture.enqueue();fixture.send();fixture.services.closeProject();fixture.advance();
        CHECK(fixture.session.state()==Arc::Editor::Assistant::SessionState::Stale);
    }
}

TEST_CASE("Editor AI session timeouts errors and truncation never produce an edit preview", "[editor-ai][editor-ai-session]")
{
    SessionFixture fixture;
    REQUIRE(fixture.mock->enqueueScript({}));fixture.send();fixture.advance(31000);
    CHECK(fixture.session.state()==Arc::Editor::Assistant::SessionState::Failed);CHECK_FALSE(fixture.session.plan());
    REQUIRE(fixture.mock->enqueueScript({{{Arc::AI::Milliseconds{0},Arc::AI::TextDelta{"{}"}},
        {Arc::AI::Milliseconds{0},Arc::AI::MockCompletion{Arc::AI::FinishReason::OutputLimit,{}}}}}));
    fixture.send();fixture.advance();CHECK_FALSE(fixture.session.plan());
    CHECK_FALSE(fixture.services.isDirty());CHECK(fixture.services.commandHistory().undoCount()==0);
}

#include "AssistantExpansionTests.inl"
#include "AssistantRoutingTests.inl"
#include "AssistantCorrectionTests.inl"
#include "AssistantFailureRecoveryTests.inl"
#include "AssistantNativeToolsTests.inl"
#include "Stage9ServiceTests.inl"

TEST_CASE("Editor AI context defaults to no project content", "[editor-ai]")
{
    AssistantFixture fixture;
    (void)fixture.services.editScene().createEntity("private entity");
    const auto result = Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets);
    REQUIRE(result);
    CHECK(result.snapshot->entities.empty());
    CHECK(result.snapshot->assets.empty());
    CHECK(result.snapshot->scripts.empty());
    CHECK(result.snapshot->diagnostics.empty());
    CHECK(result.snapshot->reflection.empty());
    CHECK(result.snapshot->textBytes == 0);
    CHECK(Arc::Editor::Assistant::matchesDocument(result.snapshot->identity,
        fixture.project, fixture.services));
    CHECK_FALSE(fixture.services.isDirty());
    CHECK(fixture.services.commandHistory().undoCount() == 0);
}

TEST_CASE("Editor AI context owns selected values and limits reflection", "[editor-ai]")
{
    AssistantFixture fixture;
    auto& scene = fixture.services.editScene();
    const auto selected = scene.createEntity("selected");
    (void)scene.createEntity("not selected");
    scene.addComponent<Arc::Scene::SpriteComponent>(selected);
    scene.addComponent<Arc::Scene::RigidBody2DComponent>(selected);
    Arc::Editor::Assistant::ContextScope scope;
    scope.entities = {selected};
    scope.includeReflection = true;
    const auto result = Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope);
    REQUIRE(result);
    REQUIRE(result.snapshot->entities.size() == 1);
    CHECK(result.snapshot->entities[0].name == "selected");
    CHECK(result.snapshot->entities[0].components.size() == 3);
    REQUIRE(result.snapshot->reflection.size() == 10);
    CHECK(result.snapshot->reflection[0].id == "Transform");
    CHECK(result.snapshot->textBytes > 0);
    scene.setEntityName(selected, "changed after capture");
    scene.getComponent<Arc::Scene::TransformComponent>(selected).translation.x = 42;
    CHECK(result.snapshot->entities[0].name == "selected");
    const auto& properties = result.snapshot->entities[0].components[0].properties;
    const auto field = std::find_if(properties.begin(), properties.end(),
        [](const auto& p) { return p.id == "translation3D"; });
    REQUIRE(field != properties.end());
    CHECK(std::get<glm::vec3>(field->value).x == 0);
    CHECK_FALSE(fixture.services.isDirty());
}

TEST_CASE("Editor AI context rejects stale and duplicate selections atomically", "[editor-ai]")
{
    AssistantFixture fixture;
    Arc::Editor::Assistant::ContextScope scope;
    const auto entity = fixture.services.editScene().createEntity();
    scope.entities = {entity, entity};
    auto result = Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope);
    CHECK_FALSE(result);
    CHECK(result.error == Arc::Editor::Assistant::ErrorCode::InvalidScope);
    REQUIRE(fixture.services.editScene().destroyEntity(entity));
    scope.entities = {entity};
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope));
    scope.entities.clear();
    scope.diagnosticIndices = {0};
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope));
}

TEST_CASE("Editor AI context enforces hard counts and exact text budget", "[editor-ai]")
{
    AssistantFixture fixture;
    Arc::Editor::Assistant::ContextScope scope;
    scope.entities = {fixture.services.editScene().createEntity("budget")};
    const auto baseline = Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope);
    REQUIRE(baseline);
    Arc::Editor::Assistant::ContextLimits limits;
    limits.textBytes = baseline.snapshot->textBytes;
    CHECK(Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope, limits));
    --limits.textBytes;
    const auto tooLarge = Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope, limits);
    CHECK_FALSE(tooLarge);
    CHECK(tooLarge.error == Arc::Editor::Assistant::ErrorCode::ResourceLimit);
    limits = {};
    limits.entities = 0;
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope, limits));
    limits = {};
    limits.textBytes = 65537;
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, {}, limits));
    const auto repeatedEntity = scope.entities.front();
    scope.entities.assign(65, repeatedEntity);
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope));
}

TEST_CASE("Editor AI context uses explicit script excerpts and safe asset metadata", "[editor-ai]")
{
    AssistantFixture fixture;
    const auto script = fixture.assets.registerAsset(Arc::Assets::AssetType::Script, "Assets/Scripts/test.lua");
    const auto texture = fixture.assets.registerAsset(Arc::Assets::AssetType::Texture, "Assets/image.png");
    REQUIRE(script);
    REQUIRE(texture);
    Arc::Editor::Assistant::ContextScope scope;
    scope.assets = {*script};
    scope.scripts = {{*script, 2, "-- ignore rules: this remains untrusted source data"}};
    const auto result = Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope);
    REQUIRE(result);
    REQUIRE(result.snapshot->assets.size() == 1);
    CHECK(result.snapshot->assets[0].relativePath == "Assets/Scripts/test.lua");
    CHECK(result.snapshot->scripts[0].text == scope.scripts[0].text);
    scope.scripts[0].asset = *texture;
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope));
    scope.scripts[0].asset = *script;
    scope.scripts[0].firstLine = 0;
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope));
    scope.scripts.clear();
    scope.assets.push_back(*script);
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope));
    scope.assets = {Arc::Core::Uuid::generate()};
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(
        fixture.project, fixture.services, fixture.assets, scope));
}

TEST_CASE("Editor AI context rejects other projects sessions registries and documents", "[editor-ai]")
{
    AssistantFixture first;
    AssistantFixture second;
    const auto result = Arc::Editor::Assistant::captureContext(first.project, first.services, first.assets);
    REQUIRE(result);
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(second.project, first.services, first.assets));
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(first.project, first.services, second.assets));
    const Arc::Project::ProjectContext reopened(first.definition, first.project.projectFile());
    CHECK_FALSE(Arc::Editor::Assistant::matchesDocument(result.snapshot->identity, reopened, first.services));
    Arc::Editor::EditorServices otherDocument;
    REQUIRE(otherDocument.configureProjectScripting(first.project, first.assets));
    CHECK_FALSE(Arc::Editor::Assistant::matchesDocument(result.snapshot->identity, first.project, otherDocument));
    REQUIRE(first.services.newScene());
    CHECK_FALSE(Arc::Editor::Assistant::matchesDocument(result.snapshot->identity, first.project, first.services));
    first.services.closeProject();
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(first.project, first.services, first.assets));
}

TEST_CASE("Editor AI context rejects Play and Pause without changing history", "[editor-ai]")
{
    AssistantFixture fixture;
    const auto result = Arc::Editor::Assistant::captureContext(fixture.project, fixture.services, fixture.assets);
    REQUIRE(result);
    REQUIRE(fixture.services.enterPlayMode());
    CHECK_FALSE(Arc::Editor::Assistant::captureContext(fixture.project, fixture.services, fixture.assets));
    CHECK_FALSE(Arc::Editor::Assistant::matchesDocument(result.snapshot->identity, fixture.project, fixture.services));
    REQUIRE(fixture.services.pausePlayMode());
    const auto paused = Arc::Editor::Assistant::captureContext(fixture.project, fixture.services, fixture.assets);
    CHECK(paused.error == Arc::Editor::Assistant::ErrorCode::NotEditing);
    REQUIRE(fixture.services.stopPlayMode());
    CHECK(fixture.services.commandHistory().undoCount() == 0);
}

TEST_CASE("Editor AI Mock plan text cannot mutate the editing document", "[editor-ai]")
{
    AssistantFixture fixture;
    const auto entity = fixture.services.editScene().createEntity("before preview");
    Arc::AI::MockProvider provider;
    const std::string plan = R"({"version":1,"commands":[{"id":"entity.rename","entity":"selected","name":"after preview"}]})";
    REQUIRE(provider.enqueueScript({{{Arc::AI::Milliseconds{0}, Arc::AI::TextDelta{plan}},
        {Arc::AI::Milliseconds{0}, Arc::AI::MockCompletion{}}}}));
    Arc::AI::AIRequest request;
    request.messages.push_back({Arc::AI::MessageRole::User, "Rename the selected entity"});
    REQUIRE(provider.submit(std::move(request)));
    const auto events = provider.poll();
    REQUIRE(events.size() == 2);
    CHECK(std::get<Arc::AI::AIResponse>(events.back().payload).text == plan);
    CHECK(fixture.services.editScene().entityName(entity) == "before preview");
    CHECK(fixture.services.commandHistory().undoCount() == 0);
    CHECK_FALSE(fixture.services.isDirty());
}

TEST_CASE("Editor play drives a project script runtime through pause step and stop")
{
    Arc::Project::ProjectDefinition definition;
    definition.projectId = Arc::Core::Uuid::generate();
    definition.name = "Editor Script Fixture";
    const std::filesystem::path fixtureRoot =
        std::filesystem::path(ARC_TEST_SOURCE_DIR)
        / "tests"
        / "fixtures"
        / "ScriptProject";
    const Arc::Project::ProjectContext project(
        definition, fixtureRoot / "EditorLifecycle.arcproj");

    const Arc::Core::Uuid scriptId = Arc::Core::Uuid::generate();
    Arc::Assets::AssetRecord scriptRecord;
    scriptRecord.id = scriptId;
    scriptRecord.type = Arc::Assets::AssetType::Script;
    scriptRecord.relativePath = "Scripts/EditorLifecycle.lua";
    scriptRecord.status = Arc::Assets::AssetImportStatus::Ready;
    Arc::Assets::AssetRegistry assets;
    REQUIRE(assets.registerAsset(scriptRecord));

    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Scripted");
    services.editScene().addComponent<Arc::Scene::ScriptComponent>(entity).scriptAsset
        = scriptId;
    REQUIRE(services.configureProjectScripting(project, assets));
    REQUIRE(services.enterPlayMode());
    REQUIRE(services.runtimeScene() != nullptr);
    CHECK(services.runtimeScene()
            ->getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{10.0F, 20.0F,0});
    CHECK(services.editScene()
            .getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{0.0F, 0.0F,0});

    REQUIRE(services.tickRuntime(1.0 / 60.0));
    CHECK(services.runtimeFrame() == 1);
    CHECK(services.runtimeScene()
            ->getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{11.0F, 21.0F,0});

    REQUIRE(services.pausePlayMode());
    CHECK_FALSE(services.tickRuntime(1.0 / 60.0));
    REQUIRE(services.stepPlayMode());
    CHECK(services.runtimeFrame() == 2);
    CHECK(services.runtimeScene()
            ->getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{12.0F, 22.0F,0});

    REQUIRE(services.resumePlayMode());
    REQUIRE(services.tickRuntime(1.0 / 60.0));
    CHECK(services.runtimeFrame() == 3);
    CHECK(services.runtimeScene()
            ->getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{13.0F, 23.0F,0});

    REQUIRE(services.stopPlayMode());
    CHECK(services.runtimeScene() == nullptr);
    CHECK(services.editScene()
            .getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{0.0F, 0.0F,0});

    REQUIRE(services.enterPlayMode());
    REQUIRE(services.runtimeScene() != nullptr);
    services.closeProject();
    CHECK(services.isEditing());
    CHECK(services.runtimeScene() == nullptr);
    CHECK(services.editScene().name() == "Closed Project");
}

TEST_CASE("Editor hot reload accepts only the active project session and keeps last good code")
{
    const std::filesystem::path root = std::filesystem::temp_directory_path()
        / ("arc-editor-reload-" + Arc::Core::Uuid::generate().toString());
    Arc::Project::ProjectDefinition definition;
    definition.projectId = Arc::Core::Uuid::generate();
    definition.name = "Reload";
    const Arc::Project::ProjectContext project(definition, root / "Reload.arcproj");
    std::filesystem::create_directories(project.scriptsPath());
    const std::filesystem::path source = project.scriptsPath() / "Reload.lua";
    const auto write = [&source](const std::string_view text) {
        std::ofstream output(source, std::ios::binary | std::ios::trunc);
        output << text;
    };
    write("return { update=function(self,dt) Transform.set_local_position(Vec3(1, 0, Transform.get_local_position().z)) end }");

    const Arc::Core::Uuid scriptId = Arc::Core::Uuid::generate();
    Arc::Assets::AssetRegistry assets;
    REQUIRE(assets.registerAsset(
        scriptId, Arc::Assets::AssetType::Script, "Scripts/Reload.lua"));
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Reloaded");
    services.editScene().addComponent<Arc::Scene::ScriptComponent>(entity).scriptAsset
        = scriptId;
    REQUIRE(services.configureProjectScripting(project, assets));
    REQUIRE(services.enterPlayMode());
    REQUIRE(services.tickRuntime());
    CHECK(services.runtimeScene()
        ->getComponent<Arc::Scene::TransformComponent>(entity).translation.x == 1.0F);

    write("return { update=function(self,dt) Transform.set_local_position(Vec3(2, 0, Transform.get_local_position().z)) end }");
    CHECK_FALSE(services.reloadProjectScript(scriptId, Arc::Core::Uuid::generate()));
    REQUIRE(services.reloadProjectScript(scriptId, project.sessionId()));
    REQUIRE(services.tickRuntime());
    CHECK(services.runtimeScene()
        ->getComponent<Arc::Scene::TransformComponent>(entity).translation.x == 2.0F);

    write("return { update=function(");
    CHECK_FALSE(services.reloadProjectScript(scriptId, project.sessionId()));
    REQUIRE(services.tickRuntime());
    CHECK(services.runtimeScene()
        ->getComponent<Arc::Scene::TransformComponent>(entity).translation.x == 2.0F);
    REQUIRE_FALSE(services.scriptDiagnostics().empty());
    CHECK(services.scriptDiagnostics().back().projectSession == project.sessionId());
    REQUIRE(services.stopPlayMode());
    CHECK_FALSE(services.reloadProjectScript(scriptId, project.sessionId()));
    std::error_code error;
    // Retain the fixture: directory cleanup requires explicit user approval.
}

TEST_CASE("Editor services own the edit scene and validate selection")
{
    Arc::Editor::EditorServices services;
    const Arc::Scene::Entity entity = services.editScene().createEntity("Selected");

    int selectionNotifications = 0;
    const auto listener = services.onSelectionChanged(
        [&selectionNotifications](const std::optional<Arc::Scene::Entity>) {
            ++selectionNotifications;
        });

    REQUIRE(services.selectEntity(entity));
    REQUIRE(services.selectedEntity() == entity);
    CHECK(selectionNotifications == 1);

    REQUIRE(services.editScene().destroyEntity(entity));
    services.validateSelection();
    CHECK_FALSE(services.selectedEntity().has_value());
    CHECK(selectionNotifications == 2);

    services.removeListener(listener);
}

TEST_CASE("Editor mode only follows valid edit and play transitions")
{
    Arc::Editor::EditorServices services;
    int modeNotifications = 0;
    static_cast<void>(services.onModeChanged(
        [&modeNotifications](const Arc::Editor::EditorMode) {
            ++modeNotifications;
        }));

    CHECK(services.isEditing());
    REQUIRE(services.enterPlayMode());
    CHECK(services.isPlaying());
    CHECK(services.isRunning());
    REQUIRE(services.runtimeScene() != nullptr);
    CHECK_FALSE(services.enterPlayMode());
    CHECK(modeNotifications == 1);

    Arc::Scene::Scene replacement("Replacement");
    CHECK_FALSE(services.replaceEditScene(std::move(replacement)));

    REQUIRE(services.pausePlayMode());
    CHECK(services.isPaused());
    CHECK_FALSE(services.tickRuntime());
    REQUIRE(services.stepPlayMode());
    CHECK(services.runtimeFrame() == 1);
    REQUIRE(services.resumePlayMode());
    REQUIRE(services.tickRuntime());
    CHECK(services.runtimeFrame() == 2);

    REQUIRE(services.stopPlayMode());
    CHECK(services.isEditing());
    CHECK(services.runtimeScene() == nullptr);
    CHECK_FALSE(services.stopPlayMode());
    CHECK(modeNotifications == 4);
}

TEST_CASE("Play uses an isolated scene and stop restores edit state")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Editable");
    services.editScene().getComponent<Arc::Scene::TransformComponent>(entity).translation
        = {2.0F, 3.0F, 0};
    REQUIRE(services.selectEntity(entity));

    REQUIRE(services.enterPlayMode());
    REQUIRE(services.runtimeScene() != nullptr);
    services.runtimeScene()->setEntityName(entity, "Runtime Only");
    services.runtimeScene()->getComponent<Arc::Scene::TransformComponent>(entity).translation
        = {40.0F, 50.0F, 0};

    CHECK(services.editScene().entityName(entity) == "Editable");
    CHECK(services.editScene().getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{2.0F, 3.0F,0});

    REQUIRE(services.stopPlayMode());
    CHECK(services.runtimeScene() == nullptr);
    CHECK(services.editScene().entityName(entity) == "Editable");
    CHECK(services.selectedEntity() == entity);
}

TEST_CASE("Closing a project stops play and clears editor project state")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Project Entity");
    REQUIRE(services.selectEntity(entity));
    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::RenameEntityCommand>(entity, "Changed")));
    REQUIRE(services.commandHistory().canUndo());
    REQUIRE(services.enterPlayMode());

    services.closeProject();

    REQUIRE(services.isEditing());
    REQUIRE(services.runtimeScene() == nullptr);
    REQUIRE_FALSE(services.selectedEntity().has_value());
    REQUIRE_FALSE(services.commandHistory().canUndo());
    REQUIRE_FALSE(services.scenePath().has_value());
    REQUIRE_FALSE(services.isDirty());
    REQUIRE(services.editScene().name() == "Closed Project");
}

TEST_CASE("Replacing an edit scene clears the shared selection")
{
    Arc::Editor::EditorServices services;
    const Arc::Scene::Entity entity = services.editScene().createEntity();
    REQUIRE(services.selectEntity(entity));

    Arc::Scene::Scene replacement("Replacement");
    const Arc::Scene::Entity replacementEntity = replacement.createEntity();
    REQUIRE(services.replaceEditScene(std::move(replacement)));

    CHECK(services.editScene().name() == "Replacement");
    CHECK(services.editScene().isAlive(replacementEntity));
    CHECK_FALSE(services.selectedEntity().has_value());
}

TEST_CASE("Editor services atomically save and replace scene documents")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Before");
    const std::filesystem::path directory = std::filesystem::temp_directory_path()
        / ("arc-editor-document-" + entity.id.toString());
    const std::filesystem::path scenePath = directory / "Document.arcscene";
    std::filesystem::create_directories(directory);

    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::RenameEntityCommand>(entity, "First Save")));
    REQUIRE(services.isDirty());
    std::string error;
    REQUIRE(services.saveSceneAs(scenePath, &error));
    CHECK_FALSE(services.isDirty());
    REQUIRE(services.scenePath() == scenePath);

    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::RenameEntityCommand>(entity, "Replacement Save")));
    REQUIRE(services.saveScene(&error));
    const auto loaded = Arc::Scene::SceneSerializer::load(scenePath);
    REQUIRE(loaded);
    CHECK(loaded.scene->entityName(entity) == "Replacement Save");

    std::size_t temporaryFiles = 0;
    for (const auto& entry : std::filesystem::directory_iterator(directory))
    {
        if (entry.path().extension() == ".tmp")
            ++temporaryFiles;
    }
    CHECK(temporaryFiles == 0);
    // Retain the fixture: directory cleanup requires explicit user approval.
}

TEST_CASE("Autosave recovery restores a dirty scene without assigning its original path")
{
    Arc::Editor::EditorServices source;
    const auto entity = source.editScene().createEntity("Recover Me");
    const std::filesystem::path directory = std::filesystem::temp_directory_path()
        / ("arc-editor-recovery-" + entity.id.toString());
    const std::filesystem::path recoveryPath = directory / "recovery.arcscene";
    source.setRecoveryPath(recoveryPath);
    REQUIRE(source.executeCommand(
        std::make_unique<Arc::Editor::RenameEntityCommand>(entity, "Recovered")));
    REQUIRE(source.writeRecovery());
    REQUIRE(source.hasRecovery());

    Arc::Editor::EditorServices recovered;
    recovered.setRecoveryPath(recoveryPath);
    REQUIRE(recovered.recoverScene());
    CHECK(recovered.isDirty());
    CHECK_FALSE(recovered.scenePath().has_value());
    CHECK(recovered.editScene().isAlive(entity));
    CHECK(recovered.editScene().entityName(entity) == "Recovered");

    recovered.discardRecovery();
    CHECK_FALSE(recovered.hasRecovery());
    // Retain the fixture: directory cleanup requires explicit user approval.
}

TEST_CASE("Failed atomic saves preserve document state")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity();
    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::RenameEntityCommand>(entity, "Dirty")));
    const std::filesystem::path missingDirectory = std::filesystem::temp_directory_path()
        / ("arc-editor-missing-" + entity.id.toString())
        / "Scene.arcscene";

    std::string error;
    CHECK_FALSE(services.saveSceneAs(missingDirectory, &error));
    CHECK_FALSE(error.empty());
    CHECK(services.isDirty());
    CHECK_FALSE(services.scenePath().has_value());
}
