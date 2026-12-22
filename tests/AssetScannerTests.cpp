#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace
{
class TemporaryAssetRoot final
{
public:
    TemporaryAssetRoot()
        : path_(std::filesystem::temp_directory_path()
              / ("arcengine-scan-" + Arc::Core::Uuid::generate().toString()))
    {
        std::filesystem::create_directories(path_);
    }

    ~TemporaryAssetRoot()
    {
        std::error_code error;
        // Retain the fixture: directory cleanup requires explicit user approval.
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    std::filesystem::path createFile(
        const std::filesystem::path& relative,
        const std::string& contents = "asset") const
    {
        const std::filesystem::path result = path_ / relative;
        std::filesystem::create_directories(result.parent_path());
        std::ofstream output(result, std::ios::binary);
        output << contents;
        return result;
    }

private:
    std::filesystem::path path_;
};

Arc::Assets::AssetMetadata metadataFor(
    const Arc::Assets::AssetType type,
    const Arc::Core::Uuid id = Arc::Core::Uuid::generate())
{
    Arc::Assets::AssetMetadata metadata;
    metadata.id = id;
    metadata.type = type;
    metadata.importer = Arc::Assets::AssetScanner::defaultImporterName(type);
    metadata.importerVersion = 1;
    return metadata;
}
}

TEST_CASE("Asset scanner creates metadata and registers supported resources", "[assets][scanner]")
{
    using namespace Arc::Assets;
    TemporaryAssetRoot root;
    root.createFile("Textures/Hero.PNG");
    root.createFile("Audio/Theme.ogg");
    root.createFile("Fonts/Ui.ttf");
    root.createFile("Scripts/Player.lua");
    root.createFile("Scenes/Main.arcscene");
    root.createFile("Shaders/sprite.sc");
    root.createFile("Textures/ignored.tmp");
    root.createFile(".cache/hidden.png");

    AssetRegistry registry;
    const AssetScanResult result = AssetScanner(root.path(), registry).scan();

    REQUIRE(result.succeeded());
    REQUIRE(result.discoveredAssets == 5);
    REQUIRE(result.generatedMetadata == 5);
    REQUIRE(registry.size() == 5);
    REQUIRE(registry.find("Textures/Hero.PNG") != nullptr);
    REQUIRE(registry.find("Textures/Hero.PNG")->type == AssetType::Texture);
    REQUIRE(std::filesystem::is_regular_file(root.path() / "Textures/Hero.PNG.meta"));
    REQUIRE_FALSE(std::filesystem::exists(root.path() / "Shaders/sprite.sc.meta"));
    REQUIRE_FALSE(std::filesystem::exists(root.path() / ".cache/hidden.png.meta"));
}

TEST_CASE("Asset scanner restores UUIDs from existing metadata", "[assets][scanner]")
{
    using namespace Arc::Assets;
    TemporaryAssetRoot root;
    const auto source = root.createFile("Textures/Hero.png");

    AssetRegistry firstRegistry;
    REQUIRE(AssetScanner(root.path(), firstRegistry).scan().succeeded());
    const Arc::Core::Uuid originalId = firstRegistry.find("Textures/Hero.png")->id;

    AssetRegistry restoredRegistry;
    const AssetScanResult restored = AssetScanner(root.path(), restoredRegistry).scan();
    REQUIRE(restored.succeeded());
    REQUIRE(restored.generatedMetadata == 0);
    REQUIRE(restored.restoredMetadata == 1);
    REQUIRE(restoredRegistry.find("Textures/Hero.png")->id == originalId);
    REQUIRE(std::filesystem::is_regular_file(
        AssetMetadataSerializer::metaPathFor(source)));
}

TEST_CASE("Asset scanner rebuilds missing metadata from the registered path", "[assets][scanner]")
{
    using namespace Arc::Assets;
    TemporaryAssetRoot root;
    const auto source = root.createFile("Textures/Hero.png");
    const Arc::Core::Uuid originalId = Arc::Core::Uuid::generate();

    AssetRegistry registry;
    AssetRecord record;
    record.id = originalId;
    record.type = AssetType::Texture;
    record.relativePath = "Textures/Hero.png";
    record.status = AssetImportStatus::Missing;
    record.importer = "TextureImporter";
    record.importerVersion = 1;
    record.importSettings["srgb"] = true;
    REQUIRE(registry.registerAsset(record));

    const AssetScanResult result = AssetScanner(root.path(), registry).scan();

    REQUIRE(result.succeeded());
    REQUIRE(result.generatedMetadata == 1);
    REQUIRE(result.missingAssets == 0);
    const auto loaded = AssetMetadataSerializer::load(
        AssetMetadataSerializer::metaPathFor(source));
    REQUIRE(loaded);
    CHECK(loaded.metadata->id == originalId);
    CHECK(loaded.metadata->importSettings == record.importSettings);
    REQUIRE(registry.find(originalId) != nullptr);
    CHECK(registry.find(originalId)->status == AssetImportStatus::NotImported);
}

TEST_CASE("Moving a source and its metadata preserves the registered UUID", "[assets][scanner]")
{
    using namespace Arc::Assets;
    TemporaryAssetRoot root;
    const auto oldSource = root.createFile("Textures/Hero.png");
    const auto oldMetadata = AssetMetadataSerializer::metaPathFor(oldSource);

    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid id = registry.find("Textures/Hero.png")->id;

    const auto newSource = root.path() / "Art/Characters/Hero.png";
    const auto newMetadata = AssetMetadataSerializer::metaPathFor(newSource);
    std::filesystem::create_directories(newSource.parent_path());
    std::filesystem::rename(oldSource, newSource);
    std::filesystem::rename(oldMetadata, newMetadata);

    const AssetScanResult moved = AssetScanner(root.path(), registry).scan();
    REQUIRE(moved.succeeded());
    REQUIRE(registry.find("Textures/Hero.png") == nullptr);
    REQUIRE(registry.find("Art/Characters/Hero.png") != nullptr);
    REQUIRE(registry.find("Art/Characters/Hero.png")->id == id);
}

TEST_CASE("Deleting a source leaves a missing asset identified by its metadata", "[assets][scanner]")
{
    using namespace Arc::Assets;
    TemporaryAssetRoot root;
    const auto source = root.createFile("Audio/Theme.wav");

    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid id = registry.find("Audio/Theme.wav")->id;
    std::filesystem::remove(source);

    const AssetScanResult missing = AssetScanner(root.path(), registry).scan();
    REQUIRE(missing.succeeded());
    REQUIRE(missing.missingAssets == 1);
    REQUIRE(registry.find(id)->status == AssetImportStatus::Missing);
    REQUIRE(registry.find(id)->relativePath == "Audio/Theme.wav");

    AssetRegistry restoredRegistry;
    const AssetScanResult restored = AssetScanner(root.path(), restoredRegistry).scan();
    REQUIRE(restored.succeeded());
    REQUIRE(restoredRegistry.find(id) != nullptr);
    REQUIRE(restoredRegistry.find(id)->status == AssetImportStatus::Missing);
}

TEST_CASE("Asset scanner reports corrupt metadata without overwriting it", "[assets][scanner]")
{
    using namespace Arc::Assets;
    TemporaryAssetRoot root;
    root.createFile("Textures/Broken.png");
    const auto metadataPath = root.createFile("Textures/Broken.png.meta", "{broken json");

    AssetRegistry registry;
    const AssetScanResult result = AssetScanner(root.path(), registry).scan();
    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.issues.size() == 1);
    REQUIRE(result.issues.front().code == AssetScanIssueCode::InvalidMetadata);
    REQUIRE(registry.empty());

    std::ifstream input(metadataPath, std::ios::binary);
    const std::string contents(
        std::istreambuf_iterator<char>{input},
        std::istreambuf_iterator<char>{});
    REQUIRE(contents == "{broken json");
}

TEST_CASE("Asset scanner rejects duplicate metadata UUIDs", "[assets][scanner]")
{
    using namespace Arc::Assets;
    TemporaryAssetRoot root;
    const auto first = root.createFile("Textures/First.png");
    const auto second = root.createFile("Textures/Second.png");
    const Arc::Core::Uuid duplicateId = Arc::Core::Uuid::generate();
    const AssetMetadata metadata = metadataFor(AssetType::Texture, duplicateId);
    REQUIRE(AssetMetadataSerializer::saveAtomic(
        metadata, AssetMetadataSerializer::metaPathFor(first)));
    REQUIRE(AssetMetadataSerializer::saveAtomic(
        metadata, AssetMetadataSerializer::metaPathFor(second)));

    AssetRegistry registry;
    const AssetScanResult result = AssetScanner(root.path(), registry).scan();
    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.issues.size() == 1);
    REQUIRE(result.issues.front().code == AssetScanIssueCode::DuplicateUuid);
    REQUIRE(registry.size() == 1);
}

TEST_CASE("Asset scanner rejects metadata types that disagree with extensions", "[assets][scanner]")
{
    using namespace Arc::Assets;
    TemporaryAssetRoot root;
    const auto source = root.createFile("Textures/Hero.png");
    const AssetMetadata wrongType = metadataFor(AssetType::Audio);
    REQUIRE(AssetMetadataSerializer::saveAtomic(
        wrongType, AssetMetadataSerializer::metaPathFor(source)));

    AssetRegistry registry;
    const AssetScanResult result = AssetScanner(root.path(), registry).scan();
    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.issues.size() == 1);
    REQUIRE(result.issues.front().code == AssetScanIssueCode::MetadataTypeMismatch);
    REQUIRE(registry.empty());
}
