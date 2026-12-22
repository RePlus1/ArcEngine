#pragma once

#include <Arc/Core/Uuid.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Arc::Assets
{
inline constexpr std::uint32_t currentAssetMetaFormatVersion = 1;
inline constexpr std::uint32_t minimumAssetMetaFormatVersion = 1;
inline constexpr std::uint32_t currentAssetDatabaseFormatVersion = 1;
inline constexpr std::uint32_t minimumAssetDatabaseFormatVersion = 1;

enum class AssetType
{
    Unknown,
    Texture,
    Audio,
    Font,
    Script,
    Scene,
    Prefab,
    Model,
    Mesh,
    Material,
    CollisionMesh,
    Flipbook,
    Skeleton,
    SkinnedMesh,
    AnimationClip,
    AnimationGraph
};

enum class AssetImportStatus
{
    NotImported,
    Importing,
    Ready,
    Failed,
    Missing
};

using AssetImportSettingValue = std::variant<bool, std::int64_t, double, std::string>;
using AssetImportSettings = std::map<std::string, AssetImportSettingValue, std::less<>>;

// AssetMetadata is the durable identity and importer configuration stored in a
// source asset's sidecar .meta file. Cache and database state deliberately do
// not belong here, so deleting either cannot change an asset's UUID.
struct AssetMetadata final
{
    std::uint32_t formatVersion = currentAssetMetaFormatVersion;
    Core::Uuid id;
    AssetType type = AssetType::Unknown;
    std::string importer;
    std::uint32_t importerVersion = 0;
    AssetImportSettings importSettings;
};

// AssetRecord is the resource database's complete, rebuildable view of an
// asset. Paths are project-relative and dependencies are stable asset UUIDs.
struct AssetRecord final
{
    Core::Uuid id;
    AssetType type = AssetType::Unknown;
    std::filesystem::path relativePath;
    AssetImportStatus status = AssetImportStatus::NotImported;
    std::string importer;
    std::uint32_t importerVersion = 0;
    AssetImportSettings importSettings;
    std::string contentHash;
    std::filesystem::path cachePath;
    std::vector<Core::Uuid> dependencies;
    std::string errorMessage;
};

[[nodiscard]] constexpr bool isSupportedAssetMetaFormatVersion(
    const std::uint32_t version) noexcept
{
    return version >= minimumAssetMetaFormatVersion
        && version <= currentAssetMetaFormatVersion;
}

[[nodiscard]] constexpr bool isSupportedAssetDatabaseFormatVersion(
    const std::uint32_t version) noexcept
{
    return version >= minimumAssetDatabaseFormatVersion
        && version <= currentAssetDatabaseFormatVersion;
}

[[nodiscard]] std::string_view assetTypeName(AssetType type) noexcept;
[[nodiscard]] std::string_view assetImportStatusName(AssetImportStatus status) noexcept;
}
