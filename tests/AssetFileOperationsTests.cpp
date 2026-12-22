#include <Arc/Assets/AssetFileOperations.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Scene/Components.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <algorithm>
#include <fstream>
#include <string>
#include <Arc/Assets/AssetImportQueue.h>
#include <Arc/Assets/Model.h>
#include <Arc/Assets/AssetCache.h>
#include <nlohmann/json.hpp>

TEST_CASE("Folder import preserves hierarchy empty directories raw companions and reports exclusions", "[asset-source-import][asset-folder-import]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("folder-import-"+Arc::Core::Uuid::generate().toString());
    const auto assets=root/"Assets",folder=root/std::filesystem::path(u8"机器人");
    std::filesystem::create_directories(assets);std::filesystem::create_directories(folder/"Data/Empty");
    std::filesystem::create_directories(folder/".git");std::filesystem::create_directories(folder/"Build");
    {std::ofstream(folder/"Data/input.bin")<<"buffer";std::ofstream(folder/"Readme.txt")<<"notes";
     std::ofstream(folder/"Readme.txt.meta")<<"foreign identity";std::ofstream(folder/".git/config")<<"private";
     std::ofstream(folder/"Build/output.obj")<<"object";std::ofstream(folder/"staged.tmp")<<"temporary";}
    AssetRegistry registry;AssetFileOperations operations(assets,registry);
    const auto preview=operations.importFiles({folder},"Imported",AssetImportConflictPolicy::Reject,true);
    INFO(preview.message);REQUIRE(preview.succeeded);CHECK(preview.fileCount==2);CHECK(preview.directoryCount==3);CHECK(preview.totalBytes==11);
    CHECK_FALSE(std::filesystem::exists(assets/"Imported"));
    CHECK(std::ranges::count_if(preview.files,[](const auto& file){return file.skipped;})==4);
    const auto imported=operations.importFiles({folder},"Imported");INFO(imported.message);REQUIRE(imported.succeeded);
    const auto target=assets/"Imported"/folder.filename();
    CHECK(std::filesystem::is_directory(target/"Data/Empty"));CHECK(std::filesystem::exists(target/"Data/input.bin"));
    CHECK(std::filesystem::exists(target/"Readme.txt"));CHECK_FALSE(std::filesystem::exists(target/"Readme.txt.meta"));
    CHECK_FALSE(std::filesystem::exists(target/"Build"));CHECK_FALSE(std::filesystem::exists(target/".git"));
    CHECK(AssetCache::hashFile(target/"Data/input.bin")==AssetCache::hashFile(folder/"Data/input.bin"));
}

TEST_CASE("Folder selections subsume overlapping children and accept independent files", "[asset-source-import][asset-folder-import]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("folder-mixed-"+Arc::Core::Uuid::generate().toString());
    const auto assets=root/"Assets",folder=root/"Pack";std::filesystem::create_directories(assets);std::filesystem::create_directories(folder/"Sub");
    {std::ofstream(folder/"Sub/a.lua")<<"return {}";std::ofstream(root/"outside.lua")<<"return {}";}
    AssetRegistry registry;AssetFileOperations operations(assets,registry);
    const auto imported=operations.importFiles({folder/"Sub/a.lua",folder/"Sub",folder,folder,root/"outside.lua"});
    INFO(imported.message);REQUIRE(imported.succeeded);CHECK(imported.fileCount==2);CHECK(imported.directoryCount==2);
    CHECK(std::filesystem::exists(assets/"Pack/Sub/a.lua"));CHECK(std::filesystem::exists(assets/"outside.lua"));
    CHECK_FALSE(std::filesystem::exists(assets/"a.lua"));CHECK_FALSE(std::filesystem::exists(assets/"Sub"));
    CHECK_FALSE(operations.importFiles({folder}).succeeded);
    const auto skipped=operations.importFiles({folder},{},AssetImportConflictPolicy::SkipExisting);
    REQUIRE(skipped.succeeded);REQUIRE(skipped.files.size()==1);CHECK(skipped.files[0].skipped);CHECK(skipped.files[0].directory);
    CHECK_FALSE(operations.importFiles({assets}).succeeded);
}

TEST_CASE("Folder import rejects invalid model dependencies before copying any selected sources", "[asset-source-import][asset-folder-import]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("folder-boundary-"+Arc::Core::Uuid::generate().toString());
    const auto assets=root/"Assets",folder=root/"Pack";
    std::filesystem::create_directories(assets);std::filesystem::create_directories(folder/"Models");std::filesystem::create_directories(folder/"Cache");
    {std::ofstream(root/"outside.bin")<<"1234";std::ofstream(root/"good.lua")<<"return {}";std::ofstream(folder/"Cache/input.bin")<<"1234";}
    AssetRegistry registry;AssetFileOperations operations(assets,registry);
    for(const auto* uri:{"../../outside.bin","../Cache/input.bin","missing.bin"}) {
        std::ofstream(folder/"Models/bad.gltf")<<nlohmann::json{{"asset",{{"version","2.0"}}},{"buffers",nlohmann::json::array({{{"uri",uri},{"byteLength",4}}})}};
        const auto result=operations.importFiles({root/"good.lua",folder});
        CHECK_FALSE(result.succeeded);CHECK(std::filesystem::is_empty(assets));
        CHECK(std::ranges::any_of(result.files,[](const auto& file){return file.error==AssetSourceImportError::InvalidModel;}));
    }
}

TEST_CASE("Folder import handles empty roots and rejects same-name folders from different sources", "[asset-source-import][asset-folder-import]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("folder-empty-"+Arc::Core::Uuid::generate().toString());
    const auto assets=root/"Assets";std::filesystem::create_directories(assets);
    std::filesystem::create_directories(root/"one/Pack");std::filesystem::create_directories(root/"two/Pack");
    AssetRegistry registry;AssetFileOperations operations(assets,registry);
    CHECK_FALSE(operations.importFiles({root/"one/Pack",root/"two/Pack"}).succeeded);CHECK(std::filesystem::is_empty(assets));
    const auto empty=operations.importFiles({root/"one/Pack"});REQUIRE(empty.succeeded);
    CHECK(empty.fileCount==0);CHECK(empty.directoryCount==1);CHECK(std::filesystem::is_empty(assets/"Pack"));
}

TEST_CASE("Source import preflights batches and never overwrites identities", "[asset-source-import]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("source-import-"+Arc::Core::Uuid::generate().toString());
    const auto assets=root/"Assets",external=root/"External";
    std::filesystem::create_directories(assets);std::filesystem::create_directories(external);
    {std::ofstream(external/"A.lua")<<"return {}";std::ofstream(external/"B.lua")<<"return {}";}
    AssetRegistry registry;AssetFileOperations operations(assets,registry);
    const auto preview=operations.importFiles({external/"A.lua",external/"B.lua"},"Scripts",AssetImportConflictPolicy::Reject,true);
    REQUIRE(preview.succeeded);CHECK(preview.files.size()==2);CHECK_FALSE(std::filesystem::exists(assets/"Scripts"));
    REQUIRE(operations.importFiles({external/"A.lua"},"Scripts").succeeded);
    REQUIRE(AssetScanner(assets,registry).scan().succeeded());
    const auto id=registry.find(std::filesystem::path("Scripts/A.lua"))->id;
    const auto conflict=operations.importFiles({external/"B.lua",external/"A.lua"},"Scripts");
    CHECK_FALSE(conflict.succeeded);CHECK_FALSE(std::filesystem::exists(assets/"Scripts/B.lua"));
    CHECK(registry.find(id));
    const auto skip=operations.importFiles({external/"A.lua",external/"B.lua"},"Scripts",AssetImportConflictPolicy::SkipExisting);
    REQUIRE(skip.succeeded);CHECK(skip.files[0].skipped);CHECK(skip.files[1].copied);
    CHECK_FALSE(operations.importFiles({external/"A.lua"},"../Outside").succeeded);
    CHECK_FALSE(operations.importFiles({external/"A.lua"},assets).succeeded);
    CHECK_FALSE(operations.importFiles({external/"A.lua"},".arc").succeeded);
    CHECK_FALSE(operations.importFiles({external/"A.lua"},"Cache").succeeded);
    {std::ofstream(external/"identity.meta")<<"external UUID";}
    CHECK_FALSE(operations.importFiles({external/"identity.meta"}).succeeded);
    CHECK_FALSE(operations.importFiles({external/"missing.lua"}).succeeded);
    REQUIRE(AssetScanner(assets,registry).scan().succeeded());CHECK(registry.find(std::filesystem::path("Scripts/A.lua"))->id==id);
    // Fixtures deliberately retained; no directory cleanup.
}

TEST_CASE("Source import rejects ambiguous names and rolls back a failed copy batch", "[asset-source-import]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("source-conflict-"+Arc::Core::Uuid::generate().toString());
    const auto assets=root/"Assets";std::filesystem::create_directories(assets);
    std::filesystem::create_directories(root/"one");std::filesystem::create_directories(root/"two");
    {std::ofstream(root/"one/A.lua")<<"return {}";std::ofstream(root/"two/a.lua")<<"return {}";}
    AssetRegistry registry;AssetFileOperations operations(assets,registry);
    CHECK_FALSE(operations.importFiles({root/"one/A.lua",root/"two/a.lua"}).succeeded);
    CHECK_FALSE(std::filesystem::exists(assets/"A.lua"));
    {std::ofstream(assets/"A.lua.meta")<<"orphan sidecar";}
    CHECK_FALSE(operations.importFiles({root/"one/A.lua"}).succeeded);
    // Force an I/O failure after the first file: a dependency's parent is a file.
    const auto package=root/"Package";std::filesystem::create_directories(package/"sub");
    {std::ofstream(package/"model.gltf")<<R"({"asset":{"version":"2.0"},"buffers":[{"uri":"sub/data.bin","byteLength":4}]})";
     std::ofstream(package/"sub/data.bin")<<"1234";std::ofstream(assets/"sub")<<"obstruction";}
    const auto failure=operations.importFiles({package/"model.gltf"});
    CHECK_FALSE(failure.succeeded);CHECK_FALSE(std::filesystem::exists(assets/"model.gltf"));
    CHECK(std::filesystem::is_regular_file(assets/"sub"));CHECK(std::filesystem::exists(package/"model.gltf"));
}

TEST_CASE("Source import preserves glTF dependencies and commits through the existing queue", "[asset-source-import]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("source-model-"+Arc::Core::Uuid::generate().toString());
    const auto assets=root/std::filesystem::path(u8"Assets/导入");std::filesystem::create_directories(assets);
    const auto fixture=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"tests/models/contract-v1";
    AssetRegistry registry;AssetFileOperations operations(assets,registry);
    auto result=operations.importFiles({fixture/"external.gltf"},"Models");
    INFO(result.message);REQUIRE(result.succeeded);REQUIRE(result.files.size()==3);
    for(const auto& file:result.files){CHECK(file.copied);CHECK(AssetCache::hashFile(file.source)==AssetCache::hashFile(assets/file.relativePath));}
    REQUIRE(AssetScanner(assets,registry).scan().succeeded());
    const auto id=registry.find(std::filesystem::path("Models/external.gltf"))->id;
    AssetImportQueue queue(assets,root/"Library");queue.enqueue(*registry.find(id));queue.waitIdle();
    auto completed=queue.drainCompleted();REQUIRE(completed.size()==1);REQUIRE(completed[0].succeeded);
    REQUIRE(queue.commit(completed[0],registry));REQUIRE(completed[0].modelAsset);
    std::string error;CHECK(modelPrefab(*completed[0].modelAsset,error));
    auto metadata=AssetMetadataSerializer::load(assets/"Models/external.gltf.meta");REQUIRE(metadata);CHECK(metadata.metadata->id==id);
    const auto skipped=operations.importFiles({fixture/"external.gltf"},"Models",AssetImportConflictPolicy::SkipExisting);
    REQUIRE(skipped.succeeded);REQUIRE(skipped.files.size()==1);CHECK(skipped.files[0].skipped);
}

TEST_CASE("Source model import rejects missing escaped and identity dependencies before writes", "[asset-source-import]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("source-invalid-"+Arc::Core::Uuid::generate().toString());
    const auto assets=root/"Assets",package=root/"Package";
    std::filesystem::create_directories(assets);std::filesystem::create_directories(package);
    AssetRegistry registry;AssetFileOperations operations(assets,registry);
    for(const auto* uri:{"missing.bin","../outside.bin","%2e%2e/outside.bin","https://example.com/data","file.meta"}) {
        std::ofstream(package/"bad.gltf")<<nlohmann::json{{"asset",{{"version","2.0"}}},{"buffers",nlohmann::json::array({{{"uri",uri},{"byteLength",4}}})}};
        const auto result=operations.importFiles({package/"bad.gltf"});
        CHECK_FALSE(result.succeeded);CHECK(std::filesystem::is_empty(assets));
    }
}

TEST_CASE("Source import handles GLB embedded inputs and escaped relative dependency names", "[asset-source-import]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("source-uri-"+Arc::Core::Uuid::generate().toString());
    const auto assets=root/"Assets",package=root/"Package";
    std::filesystem::create_directories(assets);std::filesystem::create_directories(package/"sub");
    AssetRegistry registry;AssetFileOperations operations(assets,registry);
    const auto fixtures=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"tests/models/contract-v1";
    auto glb=operations.importFiles({fixtures/"embedded.glb"});REQUIRE(glb.succeeded);CHECK(glb.files.size()==1);
    {std::ofstream(package/"sub/data file.bin")<<"1234";
     std::ofstream(package/"uri.gltf")<<R"({"asset":{"version":"2.0"},"buffers":[{"uri":"sub\/data%20file.bin","byteLength":4}]})";}
    auto escaped=operations.importFiles({package/"uri.gltf"},"Nested");INFO(escaped.message);REQUIRE(escaped.succeeded);
    CHECK(std::filesystem::is_regular_file(assets/"Nested/sub/data file.bin"));
    const auto duplicate=operations.importFiles({fixtures/"external.gltf",fixtures/"external.gltf"},"Deduplicated");
    REQUIRE(duplicate.succeeded);CHECK(duplicate.files.size()==3);
}

TEST_CASE("Batch asset removal previews complete folders and archives files with identity sidecars", "[asset-batch]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("asset-batch-"+Arc::Core::Uuid::generate().toString());
    std::filesystem::create_directories(root/"Assets/Models/Nested");
    const auto assets=root/"Assets";
    {std::ofstream(assets/"Models/A.png")<<"png";std::ofstream(assets/"Models/Nested/B.lua")<<"return {}";std::ofstream(assets/"Models/data.bin")<<"raw buffer";std::ofstream(assets/"Outside.arcscene")<<"scene";}
    AssetRegistry registry;REQUIRE(AssetScanner(assets,registry).scan().succeeded());
    const auto image=registry.find("Models/A.png")->id,script=registry.find("Models/Nested/B.lua")->id,outside=registry.find("Outside.arcscene")->id;
    REQUIRE(registry.setDependencies(outside,{image}));
    AssetFileOperations operations(assets,registry);std::string error;
    const auto folder=operations.planRemoval({"Models","Models/A.png","Models/Nested"},error);INFO(error);REQUIRE(folder);
    CHECK(folder->entries.size()==1);CHECK(folder->assets.size()==2);CHECK(folder->files==5);CHECK(folder->bytes>10);
    REQUIRE(folder->dependents.size()==1);CHECK(folder->dependents[0]==outside);
    CHECK(std::filesystem::exists(assets/"Models/data.bin"));
    CHECK_FALSE(operations.planRemoval({"."},error));CHECK_FALSE(operations.planRemoval({"../Outside"},error));
    // Folder planning is read-only; actual directory removal is not exercised.
    auto files=operations.planRemoval({"Models/A.png","Models/Nested/B.lua"},error);REQUIRE(files);
    CHECK_FALSE(operations.archiveRemoval(*files));CHECK(std::filesystem::exists(assets/"Models/A.png"));
    REQUIRE(operations.archiveRemoval(*files,true));
    CHECK_FALSE(registry.find(image));CHECK_FALSE(registry.find(script));CHECK(registry.find(outside));
    CHECK(std::filesystem::exists(files->archive/"Models/A.png"));
    CHECK(std::filesystem::exists(files->archive/"Models/A.png.meta"));
    CHECK(std::filesystem::exists(files->archive/"Models/Nested/B.lua.meta"));
    auto metadata=AssetMetadataSerializer::load(files->archive/"Models/A.png.meta");REQUIRE(metadata);CHECK(metadata.metadata->id==image);
    CHECK(std::filesystem::is_directory(assets/"Models/Nested"));CHECK(std::filesystem::exists(assets/"Models/data.bin"));
    auto stale=operations.planRemoval({"Outside.arcscene"},error);REQUIRE(stale);
    {std::ofstream file(assets/"Outside.arcscene",std::ios::app);file<<" changed";}
    CHECK_FALSE(operations.archiveRemoval(*stale,true));CHECK(std::filesystem::exists(assets/"Outside.arcscene"));
}

TEST_CASE("BUG03 removal matches registry casing and preserves adjacent folders", "[bug03][asset-batch]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("bug03-paths-"+Arc::Core::Uuid::generate().toString());
    const auto assets=root/"Assets";
    std::filesystem::create_directories(assets/"Models");
    std::ofstream(assets/"Models/Hero.png")<<"png";
    AssetRegistry registry;
    const auto image=registry.registerAsset(AssetType::Texture,"models/hero.png");REQUIRE(image);
    const auto adjacent=registry.registerAsset(AssetType::Texture,"ModelsExtra/keep.png");REQUIRE(adjacent);
    AssetFileOperations operations(assets,registry);std::string error;
    const auto folder=operations.planRemoval({"Models"},error);INFO(error);REQUIRE(folder);
    REQUIRE(folder->assets.size()==1);CHECK(folder->assets.front()==*image);
    // Archive files only; keep all fixture directories for inspection.
    const auto file=operations.planRemoval({"Models/Hero.png"},error);INFO(error);REQUIRE(file);
    REQUIRE(file->assets==folder->assets);REQUIRE(operations.archiveRemoval(*file));
    CHECK_FALSE(registry.find(*image));CHECK(registry.find(*adjacent));
    REQUIRE(AssetScanner(assets,registry).scan().succeeded());
    CHECK_FALSE(registry.find(*image));
}

TEST_CASE("BUG03 removal handles virtual and registered model resources", "[bug03][asset-batch]")
{
    using namespace Arc::Assets;
    const auto root=std::filesystem::temp_directory_path()/("bug03-model-"+Arc::Core::Uuid::generate().toString());
    const auto assets=root/"Assets";std::filesystem::create_directories(assets/"Models");
    std::ofstream(assets/"Models/Hero.glb")<<"model";
    AssetRegistry registry;AssetMetadata model;model.id=Arc::Core::Uuid::generate();model.type=AssetType::Model;
    model.importer="ModelImporter";model.importerVersion=1;
    const auto mesh=Arc::Core::Uuid::generate(),material=Arc::Core::Uuid::generate(),collision=Arc::Core::Uuid::generate();
    model.importSettings={{"model.id/mesh/0",mesh.toString()},{"model.live/mesh/0",true},
        {"model.id/material/0",material.toString()},{"model.live/material/0",true},
        {"model.id/collision/0",collision.toString()},{"model.live/collision/0",true}};
    REQUIRE(registry.registerAsset(model,"models/hero.glb",AssetImportStatus::Ready));
    REQUIRE(registry.registerAsset(collision,AssetType::CollisionMesh,"Generated/Hero.collision"));
    const auto outside=registry.registerAsset(AssetType::Scene,"Outside.arcscene");REQUIRE(outside);
    REQUIRE(registry.setDependencies(*outside,{mesh,material,collision}));
    REQUIRE(registry.find(mesh));REQUIRE(registry.find(material)); // Populate virtual views before deletion.
    AssetFileOperations operations(assets,registry);std::string error;
    const auto plan=operations.planRemoval({"Models/Hero.glb"},error);INFO(error);REQUIRE(plan);
    CHECK(plan->assets.size()==2);REQUIRE(plan->dependents.size()==1);CHECK(plan->dependents.front()==*outside);
    CHECK_FALSE(operations.archiveRemoval(*plan));CHECK(registry.find(model.id));
    REQUIRE(operations.archiveRemoval(*plan,true));
    for(auto id:{model.id,mesh,material,collision})CHECK_FALSE(registry.find(id));
    CHECK(registry.find(*outside));CHECK(registry.records().size()==1);
}

namespace
{
class TemporaryOperationRoot final
{
public:
    TemporaryOperationRoot()
        : path_(std::filesystem::temp_directory_path()
              / ("arcengine-operation-" + Arc::Core::Uuid::generate().toString()))
    {
        std::filesystem::create_directories(path_);
    }

    ~TemporaryOperationRoot()
    {
        std::error_code error;
        // Retain the fixture: directory cleanup requires explicit user approval.
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    std::filesystem::path createFile(const std::filesystem::path& relative) const
    {
        const auto result = path_ / relative;
        std::filesystem::create_directories(result.parent_path());
        std::ofstream output(result, std::ios::binary);
        output << "asset";
        return result;
    }

private:
    std::filesystem::path path_;
};
}

TEST_CASE("Controlled asset move preserves UUID references and metadata", "[assets][operations]")
{
    using namespace Arc::Assets;
    TemporaryOperationRoot root;
    const auto source = root.createFile("Textures/Hero.png");
    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid id = registry.find("Textures/Hero.png")->id;
    Arc::Scene::SpriteComponent sprite;
    sprite.textureAsset = id;

    const AssetFileOperationResult result = AssetFileOperations(root.path(), registry)
        .move(id, "Art/Characters/Hero.png");
    REQUIRE(result);
    REQUIRE_FALSE(std::filesystem::exists(source));
    REQUIRE_FALSE(std::filesystem::exists(
        AssetMetadataSerializer::metaPathFor(source)));
    REQUIRE(std::filesystem::is_regular_file(
        root.path() / "Art/Characters/Hero.png"));
    REQUIRE(std::filesystem::is_regular_file(
        root.path() / "Art/Characters/Hero.png.meta"));
    REQUIRE(registry.find("Textures/Hero.png") == nullptr);
    REQUIRE(registry.find("Art/Characters/Hero.png")->id == sprite.textureAsset);
}

TEST_CASE("Controlled asset move rejects unsafe conflicting and type-changing paths", "[assets][operations]")
{
    using namespace Arc::Assets;
    TemporaryOperationRoot root;
    const auto source = root.createFile("Textures/Hero.png");
    root.createFile("Textures/Other.png");
    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid id = registry.find("Textures/Hero.png")->id;
    AssetFileOperations operations(root.path(), registry);

    REQUIRE(operations.move(id, "../Outside.png").error
        == AssetFileOperationError::InvalidPath);
    REQUIRE(operations.move(id, "Audio/Hero.wav").error
        == AssetFileOperationError::TypeMismatch);
    REQUIRE(operations.move(id, "Textures/Other.png").error
        == AssetFileOperationError::DestinationExists);
    REQUIRE(std::filesystem::is_regular_file(source));
    REQUIRE(registry.find("Textures/Hero.png")->id == id);
}

TEST_CASE("Controlled asset move leaves the source untouched when metadata is missing", "[assets][operations]")
{
    using namespace Arc::Assets;
    TemporaryOperationRoot root;
    const auto source = root.createFile("Textures/Hero.png");
    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid id = registry.find("Textures/Hero.png")->id;
    REQUIRE(std::filesystem::remove(
        AssetMetadataSerializer::metaPathFor(source)));

    const AssetFileOperationResult result = AssetFileOperations(root.path(), registry)
        .move(id, "Art/Hero.png");
    REQUIRE(result.error == AssetFileOperationError::MetadataMissing);
    REQUIRE(std::filesystem::is_regular_file(source));
    REQUIRE_FALSE(std::filesystem::exists(root.path() / "Art/Hero.png"));
    REQUIRE(registry.find(id)->relativePath == "Textures/Hero.png");
}

TEST_CASE("Controlled deletion warns about reverse dependencies", "[assets][operations]")
{
    using namespace Arc::Assets;
    TemporaryOperationRoot root;
    const auto texturePath = root.createFile("Textures/Hero.png");
    root.createFile("Scenes/Main.arcscene");
    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid textureId = registry.find("Textures/Hero.png")->id;
    const Arc::Core::Uuid sceneId = registry.find("Scenes/Main.arcscene")->id;

    std::vector<AssetRecord> records = registry.records();
    for (AssetRecord& record : records)
    {
        if (record.id == sceneId)
            record.dependencies.push_back(textureId);
    }
    REQUIRE(registry.replaceRecords(std::move(records)));
    AssetFileOperations operations(root.path(), registry);

    const AssetFileOperationResult blocked = operations.remove(textureId);
    REQUIRE(blocked.error == AssetFileOperationError::Referenced);
    REQUIRE(blocked.dependents == std::vector<Arc::Core::Uuid>{sceneId});
    REQUIRE(std::filesystem::is_regular_file(texturePath));
    REQUIRE(registry.find(textureId) != nullptr);

    const AssetFileOperationResult removed = operations.remove(textureId, true);
    REQUIRE(removed);
    REQUIRE_FALSE(std::filesystem::exists(texturePath));
    REQUIRE_FALSE(std::filesystem::exists(
        AssetMetadataSerializer::metaPathFor(texturePath)));
    REQUIRE(registry.find(textureId) == nullptr);
    REQUIRE(registry.find(sceneId) != nullptr);
}
