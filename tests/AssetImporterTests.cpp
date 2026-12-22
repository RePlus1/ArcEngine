#include <Arc/Assets/AssetImporter.h>
#include <Arc/Assets/AssetImportService.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <nlohmann/json.hpp>
#include <Arc/Scene/Components.h>
#include <Arc/Scene/SceneSerializer.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include "SpriteSheetAtlasTests.inl"
#include "SpriteSlicePersistenceTests.inl"

namespace
{
class TemporaryImportRoot final
{
public:
    TemporaryImportRoot()
        : path_(std::filesystem::temp_directory_path()
              / ("arcengine-import-" + Arc::Core::Uuid::generate().toString()))
    {
        std::filesystem::create_directories(path_);
    }

    ~TemporaryImportRoot()
    {
        std::error_code error;
        // Retain the fixture: directory cleanup requires explicit user approval.
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    std::filesystem::path write(
        const std::filesystem::path& relative,
        const std::vector<unsigned char>& bytes) const
    {
        const auto result = path_ / relative;
        std::filesystem::create_directories(result.parent_path());
        std::ofstream output(result, std::ios::binary);
        output.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        return result;
    }

    std::filesystem::path writeText(
        const std::filesystem::path& relative,
        const std::string& text) const
    {
        return write(relative,
            std::vector<unsigned char>(text.begin(), text.end()));
    }

private:
    std::filesystem::path path_;
};

std::vector<unsigned char> validPngHeader()
{
    std::vector<unsigned char> bytes(24, 0);
    const unsigned char signature[] = {
        0x89U, 0x50U, 0x4eU, 0x47U, 0x0dU, 0x0aU, 0x1aU, 0x0aU};
    std::copy(std::begin(signature), std::end(signature), bytes.begin());
    bytes[16] = 0;
    bytes[17] = 0;
    bytes[18] = 0;
    bytes[19] = 32;
    bytes[20] = 0;
    bytes[21] = 0;
    bytes[22] = 0;
    bytes[23] = 16;
    return bytes;
}
}

TEST_CASE("Default importer registry resolves exact type name and version", "[assets][importer]")
{
    using namespace Arc::Assets;
    const AssetImporterRegistry importers = AssetImporterRegistry::createDefaults();
    REQUIRE(importers.find("TextureImporter", 1, AssetType::Texture) != nullptr);
    REQUIRE(importers.find("ScriptImporter", 1, AssetType::Script) != nullptr);
    REQUIRE(importers.find("AudioImporter", 1, AssetType::Audio) != nullptr);
    REQUIRE(importers.find("FontImporter", 1, AssetType::Font) != nullptr);
    REQUIRE(importers.find("SceneImporter", 1, AssetType::Scene) != nullptr);
    REQUIRE(importers.find("TextureImporter", 2, AssetType::Texture) == nullptr);
    REQUIRE(importers.find("TextureImporter", 1, AssetType::Audio) == nullptr);
}

TEST_CASE("Synchronous texture import updates resource status", "[assets][importer]")
{
    using namespace Arc::Assets;
    TemporaryImportRoot root;
    root.write("Textures/Hero.png", validPngHeader());
    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid id = registry.find("Textures/Hero.png")->id;
    const AssetImporterRegistry importers = AssetImporterRegistry::createDefaults();
    AssetCache cache(root.path() / "Library");
    AssetImportService service(root.path(), registry, importers, cache);

    const AssetImportExecutionResult result = service.import(id);
    INFO(registry.find(id)->errorMessage);
    REQUIRE(result.succeeded);
    REQUIRE(registry.find(id)->status == AssetImportStatus::Ready);
    REQUIRE(registry.find(id)->errorMessage.empty());
}

TEST_CASE("Invalid texture import preserves diagnostics in the database", "[assets][importer]")
{
    using namespace Arc::Assets;
    TemporaryImportRoot root;
    root.writeText("Textures/Broken.png", "not a png");
    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid id = registry.find("Textures/Broken.png")->id;
    const AssetImporterRegistry importers = AssetImporterRegistry::createDefaults();
    AssetCache cache(root.path() / "Library");
    AssetImportService service(root.path(), registry, importers, cache);

    const AssetImportExecutionResult result = service.import(id);
    REQUIRE_FALSE(result.succeeded);
    REQUIRE_FALSE(result.diagnostics.empty());
    REQUIRE(registry.find(id)->status == AssetImportStatus::Failed);
    REQUIRE_FALSE(registry.find(id)->errorMessage.empty());
}

TEST_CASE("Script audio and font importers validate their source headers", "[assets][importer]")
{
    using namespace Arc::Assets;
    TemporaryImportRoot root;
    root.writeText("Scripts/Player.lua", "return { speed = 4 }\n");
    root.write("Audio/Theme.wav", {
        'R', 'I', 'F', 'F', 4, 0, 0, 0, 'W', 'A', 'V', 'E'});
    root.write("Fonts/Ui.otf", {'O', 'T', 'T', 'O'});
    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const AssetImporterRegistry importers = AssetImporterRegistry::createDefaults();
    AssetCache cache(root.path() / "Library");
    AssetImportService service(root.path(), registry, importers, cache);

    const AssetImportBatchResult result = service.importPending();
    INFO(registry.find("Scripts/Player.lua")->errorMessage);
    INFO(registry.find("Audio/Theme.wav")->errorMessage);
    INFO(registry.find("Fonts/Ui.otf")->errorMessage);
    REQUIRE(result.attempted == 3);
    REQUIRE(result.succeeded == 3);
    REQUIRE(result.failed == 0);
    REQUIRE(registry.find("Scripts/Player.lua")->status == AssetImportStatus::Ready);
    REQUIRE(registry.find("Audio/Theme.wav")->status == AssetImportStatus::Ready);
    REQUIRE(registry.find("Fonts/Ui.otf")->status == AssetImportStatus::Ready);
}

TEST_CASE("Scene importer extracts texture UUID dependencies", "[assets][importer]")
{
    using namespace Arc::Assets;
    TemporaryImportRoot root;
    const Arc::Core::Uuid textureId = Arc::Core::Uuid::generate();
    Arc::Scene::Scene scene("Dependency Scene");
    const Arc::Scene::Entity entity = scene.createEntity("Sprite");
    Arc::Scene::SpriteComponent sprite;
    sprite.textureAsset = textureId;
    scene.addComponent<Arc::Scene::SpriteComponent>(entity, sprite);
    const auto scenePath = root.path() / "Scenes/Main.arcscene";
    std::filesystem::create_directories(scenePath.parent_path());
    REQUIRE(Arc::Scene::SceneSerializer::save(scene, scenePath));

    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid sceneId = registry.find("Scenes/Main.arcscene")->id;
    const AssetImporterRegistry importers = AssetImporterRegistry::createDefaults();
    AssetCache cache(root.path() / "Library");
    AssetImportService service(root.path(), registry, importers, cache);
    const AssetImportExecutionResult imported = service.import(sceneId);
    INFO(registry.find(sceneId)->errorMessage);
    REQUIRE(imported.succeeded);
    REQUIRE(registry.find(sceneId)->dependencies
        == std::vector<Arc::Core::Uuid>{textureId});
    REQUIRE(registry.findDependents(textureId).size() == 1);
    REQUIRE(registry.findDependents(textureId).front()->id == sceneId);
}
