#pragma once

#include <Arc/Assets/Asset.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Arc::Assets
{
class AssetRegistry;

enum class AssetDatabaseIoError
{
    None,
    FileNotFound,
    IoError,
    InvalidJson,
    UnsupportedVersion,
    InvalidData
};

struct AssetDatabaseLoadResult final
{
    std::optional<std::vector<AssetRecord>> records;
    AssetDatabaseIoError error = AssetDatabaseIoError::None;
    std::string message;

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return records.has_value();
    }
};

class AssetDatabaseSerializer final
{
public:
    [[nodiscard]] static bool serialize(
        const AssetRegistry& registry,
        std::string& output,
        std::string* errorMessage = nullptr);
    [[nodiscard]] static AssetDatabaseLoadResult deserialize(
        std::string_view text);
    [[nodiscard]] static AssetDatabaseLoadResult load(
        const std::filesystem::path& path);
    [[nodiscard]] static bool saveAtomic(
        const AssetRegistry& registry,
        const std::filesystem::path& path,
        std::string* errorMessage = nullptr);
};
}
