#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Scene/Components.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>

TEST_CASE("Model subresource lookups follow reimport and registry lifetime changes", "[assets][asset-resource-index]")
{
    using namespace Arc::Assets;
    const auto parent = Arc::Core::Uuid::generate();
    const auto mesh = Arc::Core::Uuid::generate();
    const auto material = Arc::Core::Uuid::generate();
    AssetMetadata metadata;
    metadata.id = parent;
    metadata.type = AssetType::Model;
    metadata.importer = "ModelImporter";
    metadata.importerVersion = 1;
    metadata.importSettings["model.id/mesh/Body"] = mesh.toString();
    metadata.importSettings["model.live/mesh/Body"] = true;
    metadata.importSettings["model.id/material/Paint"] = material.toString();
    metadata.importSettings["model.live/material/Paint"] = true;
    metadata.importSettings["model.dependency/" + mesh.toString() + "/0"] = material.toString();
    AssetRegistry registry;
    CHECK(registry.find(mesh) == nullptr);
    REQUIRE(registry.registerAsset(metadata, "Models/Robot.gltf", AssetImportStatus::Ready));
    REQUIRE(registry.find(mesh));
    CHECK(registry.find(mesh)->dependencies == std::vector<Arc::Core::Uuid>{parent, material});
    CHECK(registry.findByType(AssetType::Mesh).size() == 1);
    CHECK(registry.isValidReference(material, AssetType::Material));

    REQUIRE(registry.setImportArtifact(parent, "hash1", "Models/Robot.bin", {}));
    CHECK(registry.find(mesh)->contentHash == "hash1");
    CHECK(registry.find(mesh)->cachePath == "Models/Robot.bin");
    REQUIRE(registry.setImportStatus(parent, AssetImportStatus::Failed, "failed"));
    CHECK(registry.find(mesh)->status == AssetImportStatus::Failed);
    REQUIRE(registry.updatePath(parent, "Art/Robot.gltf"));
    CHECK(registry.find(mesh)->relativePath == "Art/Robot.gltf/mesh/Body");

    auto snapshot = registry;
    metadata.importSettings["model.live/mesh/Body"] = false;
    REQUIRE(registry.updateMetadata(metadata));
    CHECK(registry.find(mesh) == nullptr);
    CHECK(registry.findByType(AssetType::Mesh).empty());
    REQUIRE(snapshot.find(mesh));
    CHECK(snapshot.find(mesh)->status == AssetImportStatus::Failed);
    metadata.importSettings["model.live/mesh/Body"] = true;
    REQUIRE(registry.updateMetadata(metadata));
    REQUIRE(registry.find(mesh));
    REQUIRE(registry.unregisterAsset(parent));
    CHECK(registry.find(mesh) == nullptr);
    REQUIRE(registry.replaceRecords(snapshot.records()));
    REQUIRE(registry.find(mesh));
    CHECK(registry.find(mesh)->relativePath == "Art/Robot.gltf/mesh/Body");
    REQUIRE(registry.replaceRecords({}));
    CHECK(registry.find(material) == nullptr);
}

TEST_CASE("Asset data model covers phase three resource types and states", "[assets]")
{
    using namespace Arc::Assets;

    REQUIRE(assetTypeName(AssetType::Texture) == "Texture");
    REQUIRE(assetTypeName(AssetType::Audio) == "Audio");
    REQUIRE(assetTypeName(AssetType::Font) == "Font");
    REQUIRE(assetTypeName(AssetType::Script) == "Script");
    REQUIRE(assetTypeName(AssetType::Scene) == "Scene");
    REQUIRE(assetTypeName(AssetType::Unknown) == "Unknown");

    REQUIRE(assetImportStatusName(AssetImportStatus::NotImported) == "Not Imported");
    REQUIRE(assetImportStatusName(AssetImportStatus::Importing) == "Importing");
    REQUIRE(assetImportStatusName(AssetImportStatus::Ready) == "Ready");
    REQUIRE(assetImportStatusName(AssetImportStatus::Failed) == "Failed");
    REQUIRE(assetImportStatusName(AssetImportStatus::Missing) == "Missing");
}

TEST_CASE("Asset metadata separates durable identity from rebuildable state", "[assets]")
{
    using namespace Arc::Assets;

    const Arc::Core::Uuid id = Arc::Core::Uuid::generate();
    AssetMetadata metadata;
    metadata.id = id;
    metadata.type = AssetType::Texture;
    metadata.importer = "TextureImporter";
    metadata.importerVersion = 2;
    metadata.importSettings.emplace("srgb", true);
    metadata.importSettings.emplace("maxSize", std::int64_t{2048});
    metadata.importSettings.emplace("quality", 0.9);
    metadata.importSettings.emplace("compression", std::string{"BC7"});

    REQUIRE(metadata.formatVersion == currentAssetMetaFormatVersion);
    REQUIRE(metadata.id == id);
    REQUIRE(metadata.importSettings.size() == 4);
    REQUIRE(std::get<bool>(metadata.importSettings.at("srgb")));

    AssetRecord record;
    record.id = metadata.id;
    record.type = metadata.type;
    record.relativePath = "Textures/Hero.png";
    record.status = AssetImportStatus::Ready;
    record.importer = metadata.importer;
    record.importerVersion = metadata.importerVersion;
    record.importSettings = metadata.importSettings;
    record.contentHash = "sha256:example";
    record.cachePath = "Texture/hero.bin";
    record.dependencies.push_back(Arc::Core::Uuid::generate());

    REQUIRE(record.status == AssetImportStatus::Ready);
    REQUIRE(record.dependencies.size() == 1);
    REQUIRE(record.errorMessage.empty());
}

TEST_CASE("Asset meta format support is explicitly bounded", "[assets]")
{
    using namespace Arc::Assets;

    REQUIRE_FALSE(isSupportedAssetMetaFormatVersion(0));
    REQUIRE(isSupportedAssetMetaFormatVersion(currentAssetMetaFormatVersion));
    REQUIRE_FALSE(isSupportedAssetMetaFormatVersion(currentAssetMetaFormatVersion + 1));
}

TEST_CASE("AssetRegistry registers and resolves texture assets", "[assets]")
{
    Arc::Assets::AssetRegistry registry;
    const auto id = registry.registerAsset(
        Arc::Assets::AssetType::Texture,
        "Textures/Hero.png");

    REQUIRE(id.has_value());
    REQUIRE(registry.size() == 1);
    REQUIRE(registry.find(*id) != nullptr);
    REQUIRE(registry.find("Textures/Hero.png")->id == *id);
    REQUIRE(registry.find("textures/hero.png")->id == *id);
    REQUIRE(registry.isValidReference(*id, Arc::Assets::AssetType::Texture));
}

TEST_CASE("Moving an asset preserves its UUID reference", "[assets]")
{
    Arc::Assets::AssetRegistry registry;
    const auto id = registry.registerAsset(
        Arc::Assets::AssetType::Texture,
        "Textures/Hero.png");
    REQUIRE(id.has_value());

    Arc::Scene::SpriteComponent sprite;
    sprite.textureAsset = *id;
    REQUIRE(registry.updatePath(*id, "Art/Characters/Hero.png"));

    REQUIRE(registry.find("Textures/Hero.png") == nullptr);
    REQUIRE(registry.find("Art/Characters/Hero.png")->id == sprite.textureAsset);
    REQUIRE(registry.isValidReference(
        sprite.textureAsset,
        Arc::Assets::AssetType::Texture));
}

TEST_CASE("AssetRegistry rejects duplicate and unsafe registrations", "[assets]")
{
    Arc::Assets::AssetRegistry registry;
    const Arc::Core::Uuid firstId = Arc::Core::Uuid::generate();
    const Arc::Core::Uuid secondId = Arc::Core::Uuid::generate();

    REQUIRE(registry.registerAsset(
        firstId,
        Arc::Assets::AssetType::Texture,
        "Textures/Hero.png"));
    REQUIRE_FALSE(registry.registerAsset(
        secondId,
        Arc::Assets::AssetType::Texture,
        "textures/HERO.png"));
    REQUIRE_FALSE(registry.registerAsset(
        firstId,
        Arc::Assets::AssetType::Texture,
        "Textures/Other.png"));
    REQUIRE_FALSE(registry.registerAsset(
        secondId,
        Arc::Assets::AssetType::Unknown,
        "Textures/Other.png"));
    REQUIRE_FALSE(registry.registerAsset(
        secondId,
        Arc::Assets::AssetType::Texture,
        "../Outside.png"));
    REQUIRE_FALSE(registry.registerAsset(
        secondId,
        Arc::Assets::AssetType::Texture,
        "C:/Outside.png"));
}

TEST_CASE("AssetRegistry refuses moves onto another asset", "[assets]")
{
    Arc::Assets::AssetRegistry registry;
    const auto first = registry.registerAsset(
        Arc::Assets::AssetType::Texture,
        "Textures/First.png");
    const auto second = registry.registerAsset(
        Arc::Assets::AssetType::Texture,
        "Textures/Second.png");
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());

    REQUIRE_FALSE(registry.updatePath(*first, "Textures/Second.png"));
    REQUIRE(registry.find(*first)->relativePath == "Textures/First.png");
    REQUIRE(registry.unregisterAsset(*second));
    REQUIRE(registry.updatePath(*first, "Textures/Second.png"));
}
