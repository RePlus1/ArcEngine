#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetDatabaseSerializer.h>
#include <Arc/Assets/AssetImportQueue.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Project/ProjectService.h>
#include <Arc/Scene/SceneSerializer.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <cmath>
#include <fstream>
#include <memory>
#include <string>

namespace
{
class IsolationRoot final
{
public:
    IsolationRoot()
        : path_(std::filesystem::temp_directory_path()
              / ("arcengine-project-isolation-"
                  + Arc::Core::Uuid::generate().toString()))
    {
        std::filesystem::create_directories(path_);
    }

    ~IsolationRoot()
    {
        std::error_code error;
        // Retain the fixture: directory cleanup requires explicit user approval.
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept
    {
        return path_;
    }

private:
    std::filesystem::path path_;
};

Arc::Project::ProjectContext createProject(
    const std::filesystem::path& root,
    const std::string& name)
{
    Arc::Project::ProjectService service;
    const auto projectFile = root / name / (name + ".arcproj");
    REQUIRE(service.create(projectFile, name));
    Arc::Project::ProjectContext context = *service.context();
    service.close();
    return context;
}

void writeScript(
    const Arc::Project::ProjectContext& project,
    const std::string& text)
{
    std::ofstream output(
        project.scriptsPath() / "Shared.lua",
        std::ios::binary | std::ios::trunc);
    REQUIRE(output);
    output << text;
    REQUIRE(output.good());
}

void importScript(
    const Arc::Project::ProjectContext& project,
    Arc::Assets::AssetRegistry& registry,
    const Arc::Core::Uuid id)
{
    Arc::Assets::AssetImportQueue queue(
        project.assetsPath(), project.cachePath(), project.sessionId());
    const Arc::Assets::AssetRecord* record = registry.find(id);
    REQUIRE(record != nullptr);
    queue.enqueue(*record);
    queue.waitIdle();
    auto completed = queue.drainCompleted();
    REQUIRE(completed.size() == 1);
    REQUIRE(completed.front().projectSession == project.sessionId());
    REQUIRE(completed.front().succeeded);
    REQUIRE(queue.commit(completed.front(), registry));
    queue.shutdown();
}

void writeAutosave(const Arc::Project::ProjectContext& project)
{
    Arc::Editor::EditorServices editor;
    editor.setRecoveryPath(project.autosavePath());
    const auto entity = editor.editScene().createEntity("Autosave");
    REQUIRE(editor.executeCommand(
        std::make_unique<Arc::Editor::RenameEntityCommand>(
            entity, project.definition().name)));
    REQUIRE(editor.writeRecovery());
    REQUIRE(std::filesystem::is_regular_file(project.autosavePath()));
}
}

TEST_CASE("Two projects isolate import database cache autosave and relocation",
    "[project][isolation][acceptance]")
{
    using namespace Arc;
    IsolationRoot root;
    const Project::ProjectContext projectA =
        createProject(root.path(), "ProjectA");
    const Project::ProjectContext projectB =
        createProject(root.path(), "ProjectB");
    REQUIRE(projectA.definition().projectId != projectB.definition().projectId);
    REQUIRE(projectA.sessionId() != projectB.sessionId());

    writeScript(projectA, "return { project = 'A' }\n");
    writeScript(projectB, "return { project = 'B' }\n");
    Assets::AssetRegistry assetsA;
    Assets::AssetRegistry assetsB;
    REQUIRE(Assets::AssetScanner(projectA.assetsPath(), assetsA).scan().succeeded());
    REQUIRE(Assets::AssetScanner(projectB.assetsPath(), assetsB).scan().succeeded());
    const Assets::AssetRecord* sourceA = assetsA.find("Scripts/Shared.lua");
    const Assets::AssetRecord* sourceB = assetsB.find("Scripts/Shared.lua");
    REQUIRE(sourceA != nullptr);
    REQUIRE(sourceB != nullptr);
    REQUIRE(sourceA->id != sourceB->id);
    const Core::Uuid scriptA = sourceA->id;
    const Core::Uuid scriptB = sourceB->id;

    importScript(projectA, assetsA, scriptA);
    importScript(projectB, assetsB, scriptB);
    REQUIRE(assetsA.find(scriptA)->contentHash != assetsB.find(scriptB)->contentHash);
    REQUIRE(Assets::AssetDatabaseSerializer::saveAtomic(
        assetsA, projectA.assetDatabasePath()));
    REQUIRE(Assets::AssetDatabaseSerializer::saveAtomic(
        assetsB, projectB.assetDatabasePath()));
    writeAutosave(projectA);
    writeAutosave(projectB);

    const std::filesystem::path artifactA =
        projectA.cachePath() / assetsA.find(scriptA)->cachePath;
    const std::filesystem::path artifactB =
        projectB.cachePath() / assetsB.find(scriptB)->cachePath;
    REQUIRE(std::filesystem::is_regular_file(artifactA));
    REQUIRE(std::filesystem::is_regular_file(artifactB));
    Assets::AssetCache cacheA(projectA.cachePath());
    REQUIRE(cacheA.clear());
    REQUIRE_FALSE(std::filesystem::exists(artifactA));
    REQUIRE(std::filesystem::is_regular_file(artifactB));
    REQUIRE(std::filesystem::is_regular_file(projectA.assetDatabasePath()));
    REQUIRE(std::filesystem::is_regular_file(projectB.assetDatabasePath()));
    REQUIRE(std::filesystem::is_regular_file(projectA.autosavePath()));
    REQUIRE(std::filesystem::is_regular_file(projectB.autosavePath()));

    Project::ProjectService reopenedA;
    REQUIRE(reopenedA.open(projectA.projectFile()));
    REQUIRE(reopenedA.context()->definition().projectId
        == projectA.definition().projectId);
    const auto databaseA = Assets::AssetDatabaseSerializer::load(
        reopenedA.context()->assetDatabasePath());
    REQUIRE(databaseA);
    REQUIRE(databaseA.records->size() == 1);
    reopenedA.close();

    const std::filesystem::path movedRoot = root.path() / "ProjectB-Moved";
    std::filesystem::rename(projectB.root(), movedRoot);
    Project::ProjectService movedB;
    REQUIRE(movedB.open(movedRoot / "ProjectB.arcproj"));
    REQUIRE(movedB.context()->definition().projectId
        == projectB.definition().projectId);
    REQUIRE(movedB.context()->root() == std::filesystem::absolute(movedRoot));
    REQUIRE(std::filesystem::is_regular_file(
        movedB.context()->scriptsPath() / "Shared.lua"));
    REQUIRE(std::filesystem::is_regular_file(movedB.context()->autosavePath()));
    const auto databaseB = Assets::AssetDatabaseSerializer::load(
        movedB.context()->assetDatabasePath());
    REQUIRE(databaseB);
    REQUIRE(databaseB.records->size() == 1);
}

TEST_CASE("Closing during import cannot publish into another project session",
    "[project][isolation][async]")
{
    using namespace Arc;
    IsolationRoot root;
    const Project::ProjectContext projectA =
        createProject(root.path(), "ClosingA");
    const Project::ProjectContext projectB =
        createProject(root.path(), "OpeningB");
    writeScript(projectA, "return { value = 'A' }\n" + std::string(1024U * 1024U, ' '));
    writeScript(projectB, "return { value = 'B' }\n");
    Assets::AssetRegistry assetsA;
    Assets::AssetRegistry assetsB;
    REQUIRE(Assets::AssetScanner(projectA.assetsPath(), assetsA).scan().succeeded());
    REQUIRE(Assets::AssetScanner(projectB.assetsPath(), assetsB).scan().succeeded());

    Assets::AssetImportQueue closingQueue(
        projectA.assetsPath(), projectA.cachePath(), projectA.sessionId());
    closingQueue.enqueue(*assetsA.find("Scripts/Shared.lua"));
    closingQueue.cancelAll();
    closingQueue.waitIdle();
    closingQueue.shutdown();
    REQUIRE(closingQueue.drainCompleted().empty());
    REQUIRE(assetsA.find("Scripts/Shared.lua")->status
        == Assets::AssetImportStatus::NotImported);

    Assets::AssetImportQueue currentQueue(
        projectB.assetsPath(), projectB.cachePath(), projectB.sessionId());
    const Assets::AssetRecord* sourceB = assetsB.find("Scripts/Shared.lua");
    currentQueue.enqueue(*sourceB);
    currentQueue.waitIdle();
    auto completedB = currentQueue.drainCompleted();
    REQUIRE(completedB.size() == 1);
    REQUIRE(currentQueue.commit(completedB.front(), assetsB));
    auto stale = completedB.front();
    stale.projectSession = projectA.sessionId();
    stale.succeeded = false;
    REQUIRE_FALSE(currentQueue.commit(stale, assetsB));
    REQUIRE(assetsB.find(sourceB->id)->status == Assets::AssetImportStatus::Ready);
}

TEST_CASE("Sample project resolves its script startup scene and preserved regression asset",
    "[project][isolation][sample]")
{
    using namespace Arc;
    const std::filesystem::path sourceRoot(ARC_TEST_SOURCE_DIR);
    Project::ProjectService sample;
    REQUIRE(sample.open(
        sourceRoot / "examples/SampleGame/SampleGame.arcproj"));
    REQUIRE(sample.context()->definition().startupScene.has_value());
    Assets::AssetRegistry assets;
    REQUIRE(Assets::AssetScanner(sample.context()->assetsPath(), assets)
        .scan().succeeded());
    const Assets::AssetRecord* scene = assets.find(
        *sample.context()->definition().startupScene);
    REQUIRE(scene != nullptr);
    REQUIRE(scene->type == Assets::AssetType::Scene);
    REQUIRE(scene->relativePath == "Scenes/ScriptSample.arcscene");
    const auto preserved = Core::Uuid::parse("8e265923-018c-e94f-c152-b7be3314e10a");
    REQUIRE(preserved.has_value());
    REQUIRE(assets.find(*preserved) != nullptr);
    REQUIRE(assets.find(*preserved)->relativePath == "Scenes/runtime_regression.arcscene");
    const auto loaded = Scene::SceneSerializer::load(
        sample.context()->assetsPath() / scene->relativePath);
    REQUIRE(loaded);
    REQUIRE(loaded.scene->entityCount() == 3);
}

TEST_CASE("SampleGame accepts input parameters pause reload recovery and project relocation",
    "[project][sample][acceptance]")
{
    using namespace Arc;
    // Retain the small fixtures under the configured D-drive TEMP for inspection.
    const auto root = std::filesystem::temp_directory_path()
        / ("arc-sample-acceptance-" + Core::Uuid::generate().toString());
    const auto original = std::filesystem::path(ARC_TEST_SOURCE_DIR) / "examples/SampleGame";
    for (const auto& directory : {root / "First", root / "Relocated"})
    {
        std::filesystem::create_directories(directory);
        std::filesystem::copy(original / "Assets", directory / "Assets",
            std::filesystem::copy_options::recursive);
        std::filesystem::create_directories(directory / "Settings");
        std::filesystem::copy_file(original / "Settings/Input.json", directory / "Settings/Input.json");
        std::filesystem::copy_file(original / "SampleGame.arcproj", directory / "SampleGame.arcproj");
    }
    Project::ProjectService first, relocated;
    REQUIRE(first.open(root / "First/SampleGame.arcproj"));
    REQUIRE(relocated.open(root / "Relocated/SampleGame.arcproj"));
    REQUIRE(first.context()->definition().projectId == relocated.context()->definition().projectId);
    REQUIRE(first.context()->sessionId() != relocated.context()->sessionId());
    Assets::AssetRegistry assetsA, assetsB;
    REQUIRE(Assets::AssetScanner(first.context()->assetsPath(), assetsA).scan().succeeded());
    REQUIRE(Assets::AssetScanner(relocated.context()->assetsPath(), assetsB).scan().succeeded());
    const auto* startup = assetsA.find(*first.context()->definition().startupScene);
    REQUIRE(startup != nullptr);
    Editor::EditorServices a, b;
    REQUIRE(a.configureProjectScripting(*first.context(), assetsA));
    REQUIRE(b.configureProjectScripting(*relocated.context(), assetsB));
    REQUIRE(a.openScene(first.context()->assetsPath() / startup->relativePath));
    REQUIRE(b.openScene(relocated.context()->assetsPath() / startup->relativePath));
    const Scene::Entity player{*Core::Uuid::parse("00000000-0000-0000-0000-000000000003")};
    const auto script = a.editScene().getComponent<Scene::ScriptComponent>(player).scriptAsset;
    REQUIRE(a.executeCommand(std::make_unique<Editor::SetScriptParameterCommand>(player, "speed", 6.0)));
    REQUIRE(a.saveScene());
    REQUIRE(a.openScene(*a.scenePath()));
    REQUIRE(std::get<double>(a.editScene().getComponent<Scene::ScriptComponent>(player).parameters.at("speed")) == 6.0);
    const auto start = a.editScene().getComponent<Scene::TransformComponent>(player).translation;
    auto x = [&]() { return a.runtimeScene()->getComponent<Scene::TransformComponent>(player).translation.x; };
    REQUIRE(a.enterPlayMode());
    REQUIRE(b.enterPlayMode());
    a.handleGameInput(Runtime::KeyPressedEvent{Runtime::KeyCode::D});
    b.handleGameInput(Runtime::KeyPressedEvent{Runtime::KeyCode::D});
    REQUIRE(a.tickRuntime(0.25));
    REQUIRE(b.tickRuntime(0.25));
    REQUIRE(std::abs(x() - start.x - 1.5F) < 0.001F);
    REQUIRE(std::abs(b.runtimeScene()->getComponent<Scene::TransformComponent>(player).translation.x - start.x - 1.0F) < 0.001F);
    REQUIRE(a.pausePlayMode());
    const auto beforeStep = x();
    REQUIRE_FALSE(a.tickRuntime(1));
    REQUIRE(x() == beforeStep);
    REQUIRE(a.stepPlayMode());
    REQUIRE(x() > beforeStep);
    a.handleGameInput(Runtime::WindowFocusLostEvent{});
    const auto beforeFocus = x();
    REQUIRE(a.stepPlayMode());
    REQUIRE(x() == beforeFocus);
    const auto rotation = a.runtimeScene()->getComponent<Scene::TransformComponent>(player).rotation2D();
    a.handleGameInput(Runtime::MouseButtonPressedEvent{Runtime::MouseButton::Left});
    REQUIRE(a.stepPlayMode());
    INFO((a.scriptDiagnostics().empty() ? "" : a.scriptDiagnostics().back().message));
    REQUIRE(a.runtimeScene()->getComponent<Scene::TransformComponent>(player).rotation2D() > rotation);
    a.handleGameInput(Runtime::WindowFocusLostEvent{});
    a.handleGameInput(Runtime::KeyPressedEvent{Runtime::KeyCode::E});
    REQUIRE(a.stepPlayMode());
    REQUIRE_FALSE(a.scriptDiagnostics().empty());
    bool foundError = false;
    for (const auto& diagnostic : a.scriptDiagnostics())
    {
        if (diagnostic.message.find("SampleGame diagnostic probe") != std::string::npos)
        {
            foundError = true;
            REQUIRE(diagnostic.line > 0);
            REQUIRE(diagnostic.projectSession == first.context()->sessionId());
            REQUIRE(diagnostic.sourceName == "Scripts/PlayerController.lua");
        }
    }
    REQUIRE(foundError);
    REQUIRE(a.reloadProjectScript(script, first.context()->sessionId()));
    a.handleGameInput(Runtime::KeyReleasedEvent{Runtime::KeyCode::E});
    const auto codePath = first.context()->scriptsPath() / "PlayerController.lua";
    { std::ofstream output(codePath); output << "return { broken = "; }
    REQUIRE_FALSE(a.reloadProjectScript(script, first.context()->sessionId()));
    a.handleGameInput(Runtime::KeyPressedEvent{Runtime::KeyCode::D});
    const auto beforeBadReload = x();
    REQUIRE(a.stepPlayMode());
    REQUIRE(x() > beforeBadReload);
    std::filesystem::copy_file(original / "Assets/Scripts/PlayerController.lua", codePath,
        std::filesystem::copy_options::overwrite_existing);
    REQUIRE(a.reloadProjectScript(script, first.context()->sessionId()));
    REQUIRE_FALSE(a.reloadProjectScript(script, relocated.context()->sessionId()));
    REQUIRE(a.stopPlayMode());
    REQUIRE(a.editScene().getComponent<Scene::TransformComponent>(player).translation == start);
    REQUIRE(a.enterPlayMode());
    const auto restarted = x();
    REQUIRE(a.tickRuntime(0.1));
    REQUIRE(x() == restarted);
    a.closeProject();
    REQUIRE_FALSE(a.reloadProjectScript(script, first.context()->sessionId()));
    REQUIRE(b.isPlaying());
    REQUIRE(b.tickRuntime(0.1));
    REQUIRE(b.stopPlayMode());
}
