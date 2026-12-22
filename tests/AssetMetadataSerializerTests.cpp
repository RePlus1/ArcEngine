#include <Arc/Assets/AssetMetadataSerializer.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace
{
Arc::Assets::AssetMetadata textureMetadata()
{
    Arc::Assets::AssetMetadata metadata;
    metadata.id = Arc::Core::Uuid::generate();
    metadata.type = Arc::Assets::AssetType::Texture;
    metadata.importer = "TextureImporter";
    metadata.importerVersion = 3;
    metadata.importSettings.emplace("compression", std::string{"BC7"});
    metadata.importSettings.emplace("maxSize", std::int64_t{2048});
    metadata.importSettings.emplace("quality", 0.875);
    metadata.importSettings.emplace("srgb", true);
    return metadata;
}
}

TEST_CASE("Asset metadata JSON round-trips identity and typed settings", "[assets][metadata]")
{
    using namespace Arc::Assets;
    const AssetMetadata source = textureMetadata();

    std::string json;
    std::string error;
    REQUIRE(AssetMetadataSerializer::serialize(source, json, &error));
    REQUIRE(error.empty());
    REQUIRE(json.find("\"formatVersion\": 1") != std::string::npos);
    REQUIRE(json.back() == '\n');

    const auto loaded = AssetMetadataSerializer::deserialize(json);
    REQUIRE(loaded);
    REQUIRE(loaded.error == AssetMetadataIoError::None);
    REQUIRE(loaded.metadata->formatVersion == source.formatVersion);
    REQUIRE(loaded.metadata->id == source.id);
    REQUIRE(loaded.metadata->type == source.type);
    REQUIRE(loaded.metadata->importer == source.importer);
    REQUIRE(loaded.metadata->importerVersion == source.importerVersion);
    REQUIRE(loaded.metadata->importSettings == source.importSettings);
}

TEST_CASE("Asset metadata uses source-name sidecar paths", "[assets][metadata]")
{
    using Arc::Assets::AssetMetadataSerializer;
    REQUIRE(AssetMetadataSerializer::metaPathFor("Textures/Hero.png")
        == std::filesystem::path{"Textures/Hero.png.meta"});
    REQUIRE(AssetMetadataSerializer::metaPathFor({}).empty());
}

TEST_CASE("Asset metadata saves atomically and replaces an existing file", "[assets][metadata]")
{
    using namespace Arc::Assets;
    const std::filesystem::path directory = std::filesystem::temp_directory_path()
        / ("arcengine-meta-" + Arc::Core::Uuid::generate().toString());
    const std::filesystem::path path = directory / "Hero.png.meta";
    std::filesystem::create_directories(directory);

    AssetMetadata metadata = textureMetadata();
    std::string error;
    REQUIRE(AssetMetadataSerializer::saveAtomic(metadata, path, &error));
    REQUIRE(error.empty());

    metadata.importerVersion = 4;
    metadata.importSettings["srgb"] = false;
    REQUIRE(AssetMetadataSerializer::saveAtomic(metadata, path, &error));
    const auto loaded = AssetMetadataSerializer::load(path);
    REQUIRE(loaded);
    REQUIRE(loaded.metadata->id == metadata.id);
    REQUIRE(loaded.metadata->importerVersion == 4);
    REQUIRE_FALSE(std::get<bool>(loaded.metadata->importSettings.at("srgb")));

    std::size_t temporaryFiles = 0;
    for (const auto& entry : std::filesystem::directory_iterator(directory))
    {
        if (entry.path().extension() == ".tmp")
            ++temporaryFiles;
    }
    CHECK(temporaryFiles == 0);
    // Retain the fixture: directory cleanup requires explicit user approval.
}

TEST_CASE("Invalid asset metadata never replaces an existing file", "[assets][metadata]")
{
    using namespace Arc::Assets;
    const std::filesystem::path directory = std::filesystem::temp_directory_path()
        / ("arcengine-meta-invalid-" + Arc::Core::Uuid::generate().toString());
    const std::filesystem::path path = directory / "Hero.png.meta";
    std::filesystem::create_directories(directory);
    {
        std::ofstream output(path, std::ios::binary);
        output << "preserve me";
    }

    AssetMetadata metadata = textureMetadata();
    metadata.id = {};
    std::string error;
    REQUIRE_FALSE(AssetMetadataSerializer::saveAtomic(metadata, path, &error));
    REQUIRE_FALSE(error.empty());

    {
        std::ifstream input(path, std::ios::binary);
        const std::string contents(
            std::istreambuf_iterator<char>{input},
            std::istreambuf_iterator<char>{});
        CHECK(contents == "preserve me");
    }
    // Retain the fixture: directory cleanup requires explicit user approval.
}

TEST_CASE("Asset metadata reports malformed and unsupported documents", "[assets][metadata]")
{
    using namespace Arc::Assets;

    const auto malformed = AssetMetadataSerializer::deserialize("{not json");
    REQUIRE_FALSE(malformed);
    REQUIRE(malformed.error == AssetMetadataIoError::InvalidJson);

    const auto future = AssetMetadataSerializer::deserialize(R"({
        "formatVersion": 99,
        "uuid": "00000000-0000-0001-0000-000000000001",
        "type": "Texture",
        "importer": {"name": "TextureImporter", "version": 1},
        "settings": {}
    })");
    REQUIRE_FALSE(future);
    REQUIRE(future.error == AssetMetadataIoError::UnsupportedVersion);

    const auto unsupportedSetting = AssetMetadataSerializer::deserialize(R"({
        "formatVersion": 1,
        "uuid": "00000000-0000-0001-0000-000000000001",
        "type": "Texture",
        "importer": {"name": "TextureImporter", "version": 1},
        "settings": {"nested": {"value": true}}
    })");
    REQUIRE_FALSE(unsupportedSetting);
    REQUIRE(unsupportedSetting.error == AssetMetadataIoError::InvalidData);

    const auto oversizedVersion = AssetMetadataSerializer::deserialize(R"({
        "formatVersion": 4294967297,
        "uuid": "00000000-0000-0001-0000-000000000001",
        "type": "Texture",
        "importer": {"name": "TextureImporter", "version": 1},
        "settings": {}
    })");
    REQUIRE_FALSE(oversizedVersion);
    REQUIRE(oversizedVersion.error == AssetMetadataIoError::InvalidData);
}

TEST_CASE("Loading missing asset metadata has a distinct error", "[assets][metadata]")
{
    using namespace Arc::Assets;
    const std::filesystem::path missing = std::filesystem::temp_directory_path()
        / ("arcengine-missing-" + Arc::Core::Uuid::generate().toString() + ".meta");
    const auto result = AssetMetadataSerializer::load(missing);
    REQUIRE_FALSE(result);
    REQUIRE(result.error == AssetMetadataIoError::FileNotFound);
}
