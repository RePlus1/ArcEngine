#include <Arc/Project/ProjectContext.h>
#include <Arc/Project/ProjectSerializer.h>
#include <Arc/Project/ProjectService.h>
#include <Arc/Assets/AssetResolver.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>

#include "AnimationA4Tests.inl"
#include "SceneSystemsTests.inl"
#include "DeterministicReplayTests.inl"

namespace
{
class TemporaryProjectRoot final
{
public:
    TemporaryProjectRoot()
        : path_(std::filesystem::temp_directory_path()
              / ("arcengine-project-" + Arc::Core::Uuid::generate().toString()))
    {
        std::filesystem::create_directories(path_);
    }

    ~TemporaryProjectRoot()
    {
        std::error_code error;
        // Retain the fixture: directory cleanup requires explicit user approval.
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

Arc::Project::ProjectDefinition projectDefinition()
{
    Arc::Project::ProjectDefinition project;
    project.projectId = Arc::Core::Uuid::generate();
    project.name = "Sample Game";
    project.startupScene = Arc::Core::Uuid::generate();
    return project;
}
}

TEST_CASE("Project files round-trip identity startup scene and paths", "[project]")
{
    using namespace Arc::Project;
    const ProjectDefinition expected = projectDefinition();
    std::string json;
    REQUIRE(ProjectSerializer::serialize(expected, json));

    const ProjectLoadResult loaded = ProjectSerializer::deserialize(json);
    REQUIRE(loaded);
    REQUIRE(loaded.project->formatVersion == currentProjectFormatVersion);
    REQUIRE(loaded.project->projectId == expected.projectId);
    REQUIRE(loaded.project->name == expected.name);
    REQUIRE(loaded.project->startupScene == expected.startupScene);
    REQUIRE(loaded.project->paths == expected.paths);
}

TEST_CASE("Project files reject future versions and unsafe paths", "[project]")
{
    using namespace Arc::Project;
    REQUIRE(ProjectSerializer::deserialize(R"({
        "formatVersion": 999,
        "projectUuid": "00000000-0000-0000-0000-000000000001",
        "name": "Future",
        "startupScene": null,
        "paths": {"assets":"Assets","scenes":"Assets/Scenes","scripts":"Assets/Scripts","settings":"Settings","cache":".arc/Cache","assetDatabase":".arc/AssetDatabase.json","autosave":".arc/Autosave/recovery.arcscene"}
    })").error == ProjectIoError::UnsupportedVersion);

    REQUIRE(ProjectSerializer::deserialize(R"({
        "formatVersion": 1,
        "projectUuid": "00000000-0000-0000-0000-000000000001",
        "name": "Unsafe",
        "startupScene": null,
        "paths": {"assets":"../OtherProject","scenes":"Assets/Scenes","scripts":"Assets/Scripts","settings":"Settings","cache":".arc/Cache","assetDatabase":".arc/AssetDatabase.json","autosave":".arc/Autosave/recovery.arcscene"}
    })").error == ProjectIoError::InvalidData);
}

TEST_CASE("Project context exposes normalized project-scoped paths", "[project]")
{
    using namespace Arc::Project;
    TemporaryProjectRoot root;
    const auto file = root.path() / "Sample.arcproj";
    ProjectContext context(projectDefinition(), file);

    REQUIRE(context.projectFile() == std::filesystem::absolute(file).lexically_normal());
    REQUIRE(context.root() == std::filesystem::absolute(root.path()).lexically_normal());
    REQUIRE(context.assetsPath() == context.root() / "Assets");
    REQUIRE(context.scenesPath() == context.root() / "Assets/Scenes");
    REQUIRE(context.scriptsPath() == context.root() / "Assets/Scripts");
    REQUIRE(context.settingsPath() == context.root() / "Settings");
    REQUIRE(context.cachePath() == context.root() / ".arc/Cache");
    REQUIRE(context.assetDatabasePath() == context.root() / ".arc/AssetDatabase.json");
    REQUIRE(context.autosavePath() == context.root() / ".arc/Autosave/recovery.arcscene");
}

TEST_CASE("Project context atomically persists startup scene changes", "[project]")
{
    using namespace Arc::Project;
    TemporaryProjectRoot root;
    const auto file = root.path() / "Sample.arcproj";
    ProjectDefinition definition = projectDefinition();
    definition.startupScene.reset();
    REQUIRE(ProjectSerializer::saveAtomic(definition, file));

    ProjectContext context(definition, file);
    const Arc::Core::Uuid session = context.sessionId();
    const Arc::Core::Uuid scene = Arc::Core::Uuid::generate();
    REQUIRE(context.setStartupScene(scene));
    CHECK(context.definition().startupScene == scene);
    CHECK(context.sessionId() == session);

    ProjectLoadResult loaded = ProjectSerializer::load(file);
    REQUIRE(loaded);
    CHECK(loaded.project->startupScene == scene);

    REQUIRE(context.setStartupScene(std::nullopt));
    loaded = ProjectSerializer::load(file);
    REQUIRE(loaded);
    CHECK_FALSE(loaded.project->startupScene.has_value());
    CHECK(context.sessionId() == session);
}

TEST_CASE("Project service opens one project and clears it on close", "[project]")
{
    using namespace Arc::Project;
    TemporaryProjectRoot root;
    const auto file = root.path() / "Sample.arcproj";
    const ProjectDefinition expected = projectDefinition();
    REQUIRE(ProjectSerializer::saveAtomic(expected, file));

    ProjectService service;
    REQUIRE(service.open(file));
    REQUIRE(service.hasOpenProject());
    REQUIRE(service.context() != nullptr);
    REQUIRE(service.context()->definition().projectId == expected.projectId);

    ProjectDefinition other = projectDefinition();
    const auto otherFile = root.path() / "Other.arcproj";
    REQUIRE(ProjectSerializer::saveAtomic(other, otherFile));
    REQUIRE_FALSE(service.open(otherFile));
    REQUIRE(service.lastError() == ProjectIoError::ProjectAlreadyOpen);
    REQUIRE(service.context()->definition().projectId == expected.projectId);

    service.close();
    REQUIRE_FALSE(service.hasOpenProject());
    REQUIRE(service.context() == nullptr);
    REQUIRE(service.open(otherFile));
    REQUIRE(service.context()->definition().projectId == other.projectId);
}

TEST_CASE("Moving a complete project preserves its relative paths", "[project]")
{
    using namespace Arc::Project;
    TemporaryProjectRoot root;
    const auto originalRoot = root.path() / "Original";
    const auto originalFile = originalRoot / "Game.arcproj";
    REQUIRE(ProjectSerializer::saveAtomic(projectDefinition(), originalFile));
    std::filesystem::create_directories(originalRoot / "Assets/Scenes");

    const auto movedRoot = root.path() / "Moved";
    std::filesystem::rename(originalRoot, movedRoot);
    ProjectService service;
    REQUIRE(service.open(movedRoot / "Game.arcproj"));
    REQUIRE(service.context()->root() == std::filesystem::absolute(movedRoot));
    REQUIRE(service.context()->scenesPath() == movedRoot / "Assets/Scenes");
    REQUIRE_FALSE(std::filesystem::exists(originalRoot));
}

TEST_CASE("Project service creates an isolated project layout", "[project]")
{
    using namespace Arc::Project;
    TemporaryProjectRoot root;
    const auto file = root.path() / "Created/Game.arcproj";
    ProjectService service;
    REQUIRE(service.create(file, "Created Game"));
    REQUIRE(service.hasOpenProject());
    const ProjectContext& context = *service.context();
    REQUIRE(context.definition().projectId.isValid());
    REQUIRE(context.definition().name == "Created Game");
    REQUIRE(std::filesystem::is_regular_file(file));
    REQUIRE(std::filesystem::is_directory(context.assetsPath()));
    REQUIRE(std::filesystem::is_directory(context.scenesPath()));
    REQUIRE(std::filesystem::is_directory(context.scriptsPath()));
    REQUIRE(std::filesystem::is_directory(context.settingsPath()));
    REQUIRE(std::filesystem::is_directory(context.cachePath()));

    const Arc::Core::Uuid projectId = context.definition().projectId;
    service.close();
    ProjectService reopened;
    REQUIRE(reopened.open(file));
    REQUIRE(reopened.context()->definition().projectId
        == projectId);
}

TEST_CASE("Project and engine asset namespaces resolve without collisions", "[project][assets]")
{
    using namespace Arc::Assets;
    const Arc::Core::Uuid sharedId = Arc::Core::Uuid::generate();
    AssetRegistry projectA;
    AssetRegistry projectB;
    AssetRegistry engine;
    REQUIRE(projectA.registerAsset(sharedId, AssetType::Texture, "A/Hero.png"));
    REQUIRE(projectB.registerAsset(sharedId, AssetType::Script, "B/Hero.lua"));
    REQUIRE(engine.registerAsset(sharedId, AssetType::Font, "Fonts/Default.ttf"));

    const Arc::Core::Uuid projectAId = Arc::Core::Uuid::generate();
    const Arc::Core::Uuid projectBId = Arc::Core::Uuid::generate();
    const AssetResolver resolverA(projectAId, projectA, &engine);
    const AssetResolver resolverB(projectBId, projectB, &engine);

    const AssetReference projectReference{AssetNamespace::Project, sharedId};
    const AssetReference engineReference{AssetNamespace::Engine, sharedId};
    REQUIRE(resolverA.projectId() != resolverB.projectId());
    REQUIRE(resolverA.find(projectReference)->relativePath == "A/Hero.png");
    REQUIRE(resolverB.find(projectReference)->relativePath == "B/Hero.lua");
    REQUIRE(resolverA.find(engineReference)->relativePath == "Fonts/Default.ttf");
    REQUIRE(resolverB.find(engineReference)->relativePath == "Fonts/Default.ttf");
}
