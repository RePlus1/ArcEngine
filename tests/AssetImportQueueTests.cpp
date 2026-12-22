#include <Arc/Assets/AssetImportQueue.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetFileOperations.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Assets/AssetDatabaseSerializer.h>
#include <Arc/Assets/AssetImportService.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Scene/SceneSerializer.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace
{
class QueueTemporaryRoot final
{
public:
    QueueTemporaryRoot()
        : path_(std::filesystem::temp_directory_path()
              / ("arcengine-queue-" + Arc::Core::Uuid::generate().toString()))
    {
        std::filesystem::create_directories(path_ / "Assets");
        std::filesystem::create_directories(path_ / "Library");
    }

    ~QueueTemporaryRoot()
    {
        std::error_code error;
        // Retain the fixture: directory cleanup requires explicit user approval.
    }

    void writeScript(const std::string& text) const
    {
        std::ofstream output(path_ / "Assets" / "worker.lua", std::ios::binary);
        output << text;
    }

    [[nodiscard]] std::filesystem::path assets() const { return path_ / "Assets"; }
    [[nodiscard]] std::filesystem::path library() const { return path_ / "Library"; }

private:
    std::filesystem::path path_;
};

Arc::Assets::AssetRecord scriptRecord()
{
    Arc::Assets::AssetRecord record;
    record.id = Arc::Core::Uuid::generate();
    record.type = Arc::Assets::AssetType::Script;
    record.relativePath = "worker.lua";
    record.importer = "ScriptImporter";
    record.importerVersion = 1;
    return record;
}

class ThrowingScriptImporter final : public Arc::Assets::AssetImporter
{
public:
    [[nodiscard]] std::string_view name() const noexcept override
    {
        return "ThrowingScriptImporter";
    }
    [[nodiscard]] std::uint32_t version() const noexcept override { return 1; }
    [[nodiscard]] Arc::Assets::AssetType assetType() const noexcept override
    {
        return Arc::Assets::AssetType::Script;
    }
    [[nodiscard]] Arc::Assets::AssetImporterResult import(
        const Arc::Assets::AssetImportContext&) const override
    {
        throw std::runtime_error("test importer failure");
    }
};
}

TEST_CASE("BUG03 deleted textures do not poison scene and flipbook imports after reopening", "[bug03][assets][queue]")
{
    using namespace Arc;
    QueueTemporaryRoot root;
    std::ofstream(root.assets()/"Deleted.png")<<"fixture source";
    Assets::AssetRegistry registry;REQUIRE(Assets::AssetScanner(root.assets(),registry).scan().succeeded());
    const auto texture=registry.find("Deleted.png")->id;
    Animation::Flipbook animation;animation.clips.push_back({"Idle",true,{{texture,0.1}},{}});
    std::ofstream(root.assets()/"NewFlipbook.arcflipbook")<<Assets::serializeFlipbook(animation);
    REQUIRE(Assets::AssetScanner(root.assets(),registry).scan().succeeded());
    const auto flipbook=registry.find("NewFlipbook.arcflipbook")->id;
    Scene::Scene scene("Referenced texture");const auto entity=scene.createEntity("Sprite");
    scene.addComponent<Scene::SpriteComponent>(entity).textureAsset=texture;
    scene.addComponent<Scene::AnimatorComponent>(entity).animationAsset=flipbook;
    const auto scenePath=root.assets()/"Main.arcscene";std::string error;
    REQUIRE(Scene::SceneSerializer::save(scene,scenePath,&error));
    REQUIRE(Assets::AssetScanner(root.assets(),registry).scan().succeeded());
    const auto document=registry.find("Main.arcscene")->id;
    {
        Assets::AssetImportQueue queue(root.assets(),root.library());
        for(auto id:{flipbook,document})queue.enqueue(*registry.find(id));
        queue.waitIdle();auto results=queue.drainCompleted();REQUIRE(results.size()==2);
        for(auto& result:results){REQUIRE(result.succeeded);REQUIRE(queue.commit(result,registry));}
    }
    Assets::AssetFileOperations operations(root.assets(),registry);
    const auto plan=operations.planRemoval({"Deleted.png"},error);INFO(error);REQUIRE(plan);
    REQUIRE(operations.archiveRemoval(*plan,true));
    const auto issues=registry.applyDependencyValidation();CHECK(issues.size()==2);
    for(auto id:{flipbook,document})CHECK(registry.find(id)->status==Assets::AssetImportStatus::Ready);
    // Reproduce databases written by the old editor, then discard all session objects.
    for(auto id:{flipbook,document})REQUIRE(registry.setImportStatus(id,Assets::AssetImportStatus::Failed,"Asset dependency is missing: "+texture.toString()));
    const auto database=root.library()/"Assets.json";
    REQUIRE(Assets::AssetDatabaseSerializer::saveAtomic(registry,database,&error));
    Assets::AssetRegistry reopened;const auto loaded=Assets::AssetDatabaseSerializer::load(database);REQUIRE(loaded);
    REQUIRE(reopened.replaceRecords(*loaded.records));REQUIRE(Assets::AssetScanner(root.assets(),reopened).scan().succeeded());
    SECTION("background editor import") {
        Assets::AssetImportQueue queue(root.assets(),root.library());
        for(auto id:{flipbook,document})queue.enqueue(*reopened.find(id));
        queue.waitIdle();auto results=queue.drainCompleted();REQUIRE(results.size()==2);
        for(auto& result:results){REQUIRE(result.succeeded);REQUIRE(queue.commit(result,reopened));}
        CHECK(reopened.applyDependencyValidation().size()==2);
    }
    SECTION("synchronous import with cached artifacts") {
        const auto importers=Assets::AssetImporterRegistry::createDefaults();Assets::AssetCache cache(root.library());
        Assets::AssetImportService service(root.assets(),reopened,importers,cache);
        const auto batch=service.importPending();CHECK(batch.failed==0);CHECK(batch.dependencyIssues.size()==2);
    }
    SECTION("synchronous forced source import") {
        for(auto id:{flipbook,document})REQUIRE(reopened.setImportStatus(id,Assets::AssetImportStatus::NotImported));
        const auto importers=Assets::AssetImporterRegistry::createDefaults();Assets::AssetCache cache(root.library());
        Assets::AssetImportService service(root.assets(),reopened,importers,cache);
        const auto batch=service.importPending();CHECK(batch.failed==0);CHECK(batch.dependencyIssues.size()==2);
    }
    for(auto id:{flipbook,document})CHECK(reopened.find(id)->status==Assets::AssetImportStatus::Ready);
    Editor::EditorServices editor;REQUIRE(editor.openScene(scenePath,&error));
    CHECK(editor.editScene().getComponent<Scene::SpriteComponent>(entity).textureAsset==texture);
    CHECK(editor.editScene().getComponent<Scene::AnimatorComponent>(entity).animationAsset==flipbook);
    CHECK(Assets::loadFlipbook(root.assets()/"NewFlipbook.arcflipbook",error));
    CHECK(reopened.validateDependencies().size()==2); // Diagnose the references without erasing them.
}

TEST_CASE("Background import requires an explicit main-thread commit", "[assets][queue]")
{
    using namespace Arc::Assets;
    QueueTemporaryRoot root;
    root.writeScript("return 42\n");
    AssetRecord record = scriptRecord();
    AssetRegistry registry;
    REQUIRE(registry.registerAsset(record));

    AssetImportQueue queue(root.assets(), root.library());
    queue.enqueue(record);
    queue.waitIdle();

    REQUIRE(registry.find(record.id)->status == AssetImportStatus::NotImported);
    auto completed = queue.drainCompleted();
    REQUIRE(completed.size() == 1);
    REQUIRE(completed.front().succeeded);
    REQUIRE(completed.front().projectSession == queue.projectSession());
    AssetImportQueueResult stale = completed.front();
    stale.projectSession = Arc::Core::Uuid::generate();
    stale.succeeded = false;
    REQUIRE_FALSE(queue.commit(stale, registry));
    REQUIRE(queue.commit(completed.front(), registry));
    REQUIRE(registry.find(record.id)->status == AssetImportStatus::Ready);
    REQUIRE_FALSE(registry.find(record.id)->cachePath.empty());
}

TEST_CASE("Repeated queue requests keep only the latest generation", "[assets][queue]")
{
    using namespace Arc::Assets;
    QueueTemporaryRoot root;
    root.writeScript("first\n");
    AssetRecord first = scriptRecord();
    AssetRegistry registry;
    REQUIRE(registry.registerAsset(first));

    AssetImportQueue queue(root.assets(), root.library());
    queue.enqueue(first);
    AssetRecord latest = first;
    latest.importerVersion = 99;
    REQUIRE(registry.updateMetadata(AssetMetadata{
        .id = latest.id,
        .type = latest.type,
        .importer = latest.importer,
        .importerVersion = latest.importerVersion,
        .importSettings = latest.importSettings}));
    queue.enqueue(latest, 10);
    queue.waitIdle();

    auto completed = queue.drainCompleted();
    REQUIRE(completed.size() == 1);
    REQUIRE(completed.front().generation == 2);
    REQUIRE_FALSE(completed.front().succeeded);
    REQUIRE(queue.commit(completed.front(), registry));
    REQUIRE(registry.find(first.id)->status == AssetImportStatus::Failed);
}

TEST_CASE("Canceled imports are not published", "[assets][queue]")
{
    using namespace Arc::Assets;
    QueueTemporaryRoot root;
    root.writeScript(std::string(1024U * 1024U, 'x'));
    const AssetRecord record = scriptRecord();

    AssetImportQueue queue(root.assets(), root.library());
    queue.enqueue(record);
    queue.cancel(record.id);
    queue.waitIdle();
    REQUIRE(queue.drainCompleted().empty());
    const AssetImportQueueProgress progress = queue.progress();
    REQUIRE(progress.queued == 0);
    REQUIRE(progress.running == 0);
}

TEST_CASE("Queue shutdown waits for outstanding worker activity", "[assets][queue]")
{
    QueueTemporaryRoot root;
    root.writeScript("shutdown\n");
    Arc::Assets::AssetImportQueue queue(root.assets(), root.library());
    queue.enqueue(scriptRecord());
    queue.shutdown();
    const auto progress = queue.progress();
    REQUIRE(progress.queued == 0);
    REQUIRE(progress.running == 0);
}

TEST_CASE("Importer exceptions become failed queue results", "[assets][queue]")
{
    using namespace Arc::Assets;
    QueueTemporaryRoot root;
    root.writeScript("throw\n");
    AssetRecord record = scriptRecord();
    record.importer = "ThrowingScriptImporter";

    AssetRegistry registry;
    REQUIRE(registry.registerAsset(record));
    AssetImporterRegistry importers;
    REQUIRE(importers.registerImporter(std::make_unique<ThrowingScriptImporter>()));
    AssetImportQueue queue(root.assets(), root.library(), std::move(importers));

    queue.enqueue(record);
    queue.waitIdle();

    const auto progress = queue.progress();
    CHECK(progress.queued == 0);
    CHECK(progress.running == 0);
    auto completed = queue.drainCompleted();
    REQUIRE(completed.size() == 1);
    CHECK_FALSE(completed.front().succeeded);
    REQUIRE(completed.front().diagnostics.size() == 1);
    CHECK(completed.front().diagnostics.front().message.find("test importer failure")
        != std::string::npos);
    REQUIRE(queue.commit(completed.front(), registry));
    CHECK(registry.find(record.id)->status == AssetImportStatus::Failed);
}
