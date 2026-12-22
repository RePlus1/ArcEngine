#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetImporter.h>
#include <Arc/Assets/AssetImportService.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Scene/Components.h>
#include <Arc/Scene/SceneSerializer.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <vector>

namespace
{
Arc::Assets::AssetRecord record(
    const Arc::Assets::AssetType type,
    const std::filesystem::path& path)
{
    Arc::Assets::AssetRecord result;
    result.id = Arc::Core::Uuid::generate();
    result.type = type;
    result.relativePath = path;
    result.importer = type == Arc::Assets::AssetType::Scene
        ? "SceneImporter" : "TextureImporter";
    result.importerVersion = 1;
    return result;
}

class TemporaryDependencyRoot final
{
public:
    TemporaryDependencyRoot()
        : path_(std::filesystem::temp_directory_path()
              / ("arcengine-dependency-" + Arc::Core::Uuid::generate().toString()))
    {
        std::filesystem::create_directories(path_);
    }

    ~TemporaryDependencyRoot()
    {
        std::error_code error;
        // Retain the fixture: directory cleanup requires explicit user approval.
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    void writeTexture(const unsigned char width) const
    {
        std::vector<unsigned char> bytes(24, 0);
        const unsigned char signature[] = {
            0x89U, 0x50U, 0x4eU, 0x47U, 0x0dU, 0x0aU, 0x1aU, 0x0aU};
        std::copy(std::begin(signature), std::end(signature), bytes.begin());
        bytes[19] = width;
        bytes[23] = 16;
        const auto path = path_ / "Textures/Hero.png";
        std::filesystem::create_directories(path.parent_path());
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }

private:
    std::filesystem::path path_;
};
}

TEST_CASE("Asset registry maintains reverse dependency indexes", "[assets][dependencies]")
{
    using namespace Arc::Assets;
    AssetRegistry registry;
    AssetRecord texture = record(AssetType::Texture, "Textures/Hero.png");
    AssetRecord scene = record(AssetType::Scene, "Scenes/Main.arcscene");
    scene.dependencies.push_back(texture.id);
    REQUIRE(registry.registerAsset(texture));
    REQUIRE(registry.registerAsset(scene));
    REQUIRE(registry.findDependents(texture.id).size() == 1);
    REQUIRE(registry.findDependents(texture.id).front()->id == scene.id);

    REQUIRE(registry.setDependencies(scene.id, {}));
    REQUIRE(registry.findDependents(texture.id).empty());
    REQUIRE(registry.setDependencies(scene.id, {texture.id}));
    REQUIRE(registry.unregisterAsset(scene.id));
    REQUIRE(registry.findDependents(texture.id).empty());
}

TEST_CASE("Dependency validation reports missing resources", "[assets][dependencies]")
{
    using namespace Arc::Assets;
    AssetRegistry registry;
    AssetRecord scene = record(AssetType::Scene, "Scenes/Main.arcscene");
    const Arc::Core::Uuid missing = Arc::Core::Uuid::generate();
    scene.dependencies.push_back(missing);
    REQUIRE(registry.registerAsset(scene));

    const auto issues = registry.validateDependencies();
    REQUIRE(issues.size() == 1);
    REQUIRE(issues.front().code == AssetDependencyIssueCode::Missing);
    REQUIRE(issues.front().asset == scene.id);
    REQUIRE(issues.front().dependency == missing);
}

TEST_CASE("BUG03 dependency status preserves editable documents and genuine failures", "[bug03][assets][dependencies]")
{
    using namespace Arc::Assets;AssetRegistry registry;
    const auto missing=Arc::Core::Uuid::generate();
    for(auto type:{AssetType::Scene,AssetType::Prefab,AssetType::Flipbook,AssetType::Model}) {
        auto asset=record(type,std::string(assetTypeName(type))+"/source");asset.status=AssetImportStatus::Ready;asset.dependencies={missing};
        REQUIRE(registry.registerAsset(asset));
        static_cast<void>(registry.applyDependencyValidation());
        CHECK(registry.find(asset.id)->status==(type==AssetType::Model?AssetImportStatus::Failed:AssetImportStatus::Ready));
    }
    auto invalid=record(AssetType::Scene,"Invalid.arcscene");invalid.status=AssetImportStatus::Failed;
    invalid.errorMessage="Scene syntax is invalid";invalid.dependencies={missing};REQUIRE(registry.registerAsset(invalid));
    static_cast<void>(registry.applyDependencyValidation());
    CHECK(registry.find(invalid.id)->status==AssetImportStatus::Failed);CHECK(registry.find(invalid.id)->errorMessage==invalid.errorMessage);
    auto first=record(AssetType::Prefab,"A.arcprefab"),second=record(AssetType::Prefab,"B.arcprefab");
    first.dependencies={second.id};second.dependencies={first.id};REQUIRE(registry.registerAsset(first));REQUIRE(registry.registerAsset(second));
    static_cast<void>(registry.applyDependencyValidation());
    CHECK(registry.find(first.id)->status==AssetImportStatus::Failed);CHECK(registry.find(second.id)->status==AssetImportStatus::Failed);
}

TEST_CASE("Dependency validation detects cycles without losing ordering", "[assets][dependencies]")
{
    using namespace Arc::Assets;
    AssetRegistry registry;
    AssetRecord first = record(AssetType::Scene, "Scenes/First.arcscene");
    AssetRecord second = record(AssetType::Scene, "Scenes/Second.arcscene");
    first.dependencies.push_back(second.id);
    second.dependencies.push_back(first.id);
    REQUIRE(registry.registerAsset(first));
    REQUIRE(registry.registerAsset(second));

    const auto issues = registry.validateDependencies();
    REQUIRE(issues.size() == 1);
    REQUIRE(issues.front().code == AssetDependencyIssueCode::Cycle);
    REQUIRE(issues.front().cycle.size() == 3);
    const auto order = registry.dependencyOrder();
    REQUIRE(order.size() == 2);
}

TEST_CASE("Changing a dependency reimports only its downstream resources", "[assets][dependencies]")
{
    using namespace Arc::Assets;
    TemporaryDependencyRoot root;
    root.writeTexture(32);
    const auto scriptPath = root.path() / "Scripts/Unrelated.lua";
    std::filesystem::create_directories(scriptPath.parent_path());
    {
        std::ofstream output(scriptPath, std::ios::binary);
        output << "return {}\n";
    }

    Arc::Scene::Scene scene("Dependency Scene");
    const Arc::Scene::Entity entity = scene.createEntity("Sprite");
    const auto scenePath = root.path() / "Scenes/Main.arcscene";
    std::filesystem::create_directories(scenePath.parent_path());

    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid textureId = registry.find("Textures/Hero.png")->id;
    const Arc::Core::Uuid scriptId = registry.find("Scripts/Unrelated.lua")->id;
    Arc::Scene::SpriteComponent sprite;
    sprite.textureAsset = textureId;
    scene.addComponent<Arc::Scene::SpriteComponent>(entity, sprite);
    REQUIRE(Arc::Scene::SceneSerializer::save(scene, scenePath));
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid sceneId = registry.find("Scenes/Main.arcscene")->id;

    const AssetImporterRegistry importers = AssetImporterRegistry::createDefaults();
    AssetCache cache(root.path() / "Library");
    AssetImportService service(root.path(), registry, importers, cache);
    REQUIRE(service.importPending().failed == 0);
    REQUIRE(registry.findDependents(textureId).front()->id == sceneId);

    root.writeTexture(64);
    const AssetImportBatchResult changed = service.importPending();
    const auto textureResult = std::ranges::find_if(changed.assets,
        [textureId](const auto& result) { return result.id == textureId; });
    const auto sceneResult = std::ranges::find_if(changed.assets,
        [sceneId](const auto& result) { return result.id == sceneId; });
    const auto scriptResult = std::ranges::find_if(changed.assets,
        [scriptId](const auto& result) { return result.id == scriptId; });
    REQUIRE(textureResult != changed.assets.end());
    REQUIRE(textureResult->artifactChanged);
    REQUIRE(textureResult->invalidatedDependents
        == std::vector<Arc::Core::Uuid>{sceneId});
    REQUIRE(sceneResult != changed.assets.end());
    REQUIRE_FALSE(sceneResult->cacheHit);
    REQUIRE(scriptResult != changed.assets.end());
    REQUIRE(scriptResult->cacheHit);
    REQUIRE(registry.find(textureId)->status == AssetImportStatus::Ready);
    REQUIRE(registry.find(sceneId)->status == AssetImportStatus::Ready);
}
