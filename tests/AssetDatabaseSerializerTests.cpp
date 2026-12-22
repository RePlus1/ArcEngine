#include <Arc/Assets/AssetDatabaseSerializer.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace
{
class TemporaryDatabaseRoot final
{
public:
    TemporaryDatabaseRoot()
        : path_(std::filesystem::temp_directory_path()
              / ("arcengine-database-" + Arc::Core::Uuid::generate().toString()))
    {
        std::filesystem::create_directories(path_);
    }

    ~TemporaryDatabaseRoot()
    {
        std::error_code error;
        // Retain the fixture: directory cleanup requires explicit user approval.
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

Arc::Assets::AssetRecord textureRecord()
{
    Arc::Assets::AssetRecord record;
    record.id = Arc::Core::Uuid::generate();
    record.type = Arc::Assets::AssetType::Texture;
    record.relativePath = "Textures/Hero.png";
    record.status = Arc::Assets::AssetImportStatus::Ready;
    record.importer = "TextureImporter";
    record.importerVersion = 3;
    record.importSettings.emplace("srgb", true);
    record.importSettings.emplace("maxSize", std::int64_t{2048});
    record.contentHash = "sha256:source";
    record.cachePath = "Textures/hero.texture";
    record.dependencies.push_back(Arc::Core::Uuid::generate());
    return record;
}
}

TEST_CASE("Asset database round-trips complete rebuildable records", "[assets][database]")
{
    using namespace Arc::Assets;
    AssetRegistry source;
    const AssetRecord expected = textureRecord();
    REQUIRE(source.registerAsset(expected));

    std::string json;
    REQUIRE(AssetDatabaseSerializer::serialize(source, json));
    const AssetDatabaseLoadResult loaded = AssetDatabaseSerializer::deserialize(json);
    REQUIRE(loaded);
    REQUIRE(loaded.records->size() == 1);

    const AssetRecord& actual = loaded.records->front();
    REQUIRE(actual.id == expected.id);
    REQUIRE(actual.type == expected.type);
    REQUIRE(actual.relativePath == expected.relativePath);
    REQUIRE(actual.status == expected.status);
    REQUIRE(actual.importer == expected.importer);
    REQUIRE(actual.importerVersion == expected.importerVersion);
    REQUIRE(actual.importSettings == expected.importSettings);
    REQUIRE(actual.contentHash == expected.contentHash);
    REQUIRE(actual.cachePath == expected.cachePath);
    REQUIRE(actual.dependencies == expected.dependencies);
}

TEST_CASE("Asset database saves atomically and loads from disk", "[assets][database]")
{
    using namespace Arc::Assets;
    TemporaryDatabaseRoot root;
    const auto path = root.path() / "Library/AssetDatabase.json";
    AssetRegistry source;
    const AssetRecord expected = textureRecord();
    REQUIRE(source.registerAsset(expected));
    REQUIRE(AssetDatabaseSerializer::saveAtomic(source, path));
    REQUIRE(std::filesystem::is_regular_file(path));

    const AssetDatabaseLoadResult loaded = AssetDatabaseSerializer::load(path);
    REQUIRE(loaded);
    AssetRegistry restored;
    REQUIRE(restored.replaceRecords(*loaded.records));
    REQUIRE(restored.find(expected.id) != nullptr);
    REQUIRE(restored.find("textures/HERO.png")->id == expected.id);
}

TEST_CASE("Asset registry queries records by type and status", "[assets][database]")
{
    using namespace Arc::Assets;
    AssetRegistry registry;
    AssetRecord texture = textureRecord();
    AssetRecord missing = textureRecord();
    missing.id = Arc::Core::Uuid::generate();
    missing.type = AssetType::Audio;
    missing.relativePath = "Audio/Missing.wav";
    missing.status = AssetImportStatus::Missing;
    missing.importer = "AudioImporter";
    REQUIRE(registry.registerAsset(texture));
    REQUIRE(registry.registerAsset(missing));

    const auto textures = registry.findByType(AssetType::Texture);
    const auto missingAssets = registry.findByStatus(AssetImportStatus::Missing);
    REQUIRE(textures.size() == 1);
    REQUIRE(textures.front()->id == texture.id);
    REQUIRE(missingAssets.size() == 1);
    REQUIRE(missingAssets.front()->id == missing.id);
}

TEST_CASE("Asset database rejects corrupt future and duplicate records", "[assets][database]")
{
    using namespace Arc::Assets;
    REQUIRE(AssetDatabaseSerializer::deserialize("{broken").error
        == AssetDatabaseIoError::InvalidJson);
    REQUIRE(AssetDatabaseSerializer::deserialize(R"({
        "formatVersion": 999,
        "assets": []
    })").error == AssetDatabaseIoError::UnsupportedVersion);

    AssetRegistry registry;
    AssetRecord first = textureRecord();
    AssetRecord duplicate = first;
    duplicate.relativePath = "Textures/Other.png";
    REQUIRE(registry.registerAsset(first));
    std::string json;
    REQUIRE(AssetDatabaseSerializer::serialize(registry, json));
    const std::string marker = "\n  ]";
    const auto insertion = json.find(marker);
    REQUIRE(insertion != std::string::npos);
    const auto objectStart = json.find("    {");
    REQUIRE(objectStart != std::string::npos);
    const std::string object = json.substr(objectStart, insertion - objectStart);
    json.insert(insertion, ",\n" + object);
    REQUIRE(AssetDatabaseSerializer::deserialize(json).error
        == AssetDatabaseIoError::InvalidData);
}

TEST_CASE("Missing asset database rebuilds stable identity from meta files", "[assets][database]")
{
    using namespace Arc::Assets;
    TemporaryDatabaseRoot root;
    const auto assetRoot = root.path() / "assets";
    const auto libraryPath = root.path() / "Library/AssetDatabase.json";
    std::filesystem::create_directories(assetRoot / "Textures");
    {
        std::ofstream output(assetRoot / "Textures/Hero.png", std::ios::binary);
        output << "texture";
    }

    AssetRegistry original;
    REQUIRE(AssetScanner(assetRoot, original).scan().succeeded());
    const Arc::Core::Uuid id = original.find("Textures/Hero.png")->id;
    REQUIRE(AssetDatabaseSerializer::saveAtomic(original, libraryPath));
    REQUIRE(std::filesystem::remove(libraryPath));

    AssetRegistry rebuilt;
    const AssetScanResult scan = AssetScanner(assetRoot, rebuilt).scan();
    REQUIRE(scan.succeeded());
    REQUIRE(scan.restoredMetadata == 1);
    REQUIRE(rebuilt.find("Textures/Hero.png") != nullptr);
    REQUIRE(rebuilt.find("Textures/Hero.png")->id == id);
}
