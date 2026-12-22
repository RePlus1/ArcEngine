#pragma once

#include <Arc/Assets/Asset.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Arc::Assets
{
enum class AssetMetadataIoError
{
    None,
    FileNotFound,
    IoError,
    InvalidJson,
    UnsupportedVersion,
    InvalidData
};

struct AssetMetadataLoadResult final
{
    std::optional<AssetMetadata> metadata;
    AssetMetadataIoError error = AssetMetadataIoError::None;
    std::string message;

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return metadata.has_value();
    }
};

class AssetMetadataSerializer final
{
public:
    [[nodiscard]] static std::filesystem::path metaPathFor(
        const std::filesystem::path& sourcePath);

    [[nodiscard]] static bool serialize(
        const AssetMetadata& metadata,
        std::string& output,
        std::string* errorMessage = nullptr);
    [[nodiscard]] static AssetMetadataLoadResult deserialize(std::string_view text);

    [[nodiscard]] static AssetMetadataLoadResult load(
        const std::filesystem::path& path);
    [[nodiscard]] static bool saveAtomic(
        const AssetMetadata& metadata,
        const std::filesystem::path& path,
        std::string* errorMessage = nullptr);
};
}
