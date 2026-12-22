#pragma once

#include <Arc/Assets/Asset.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Arc::Assets
{
class AssetCache final
{
public:
    explicit AssetCache(std::filesystem::path libraryRoot);
    [[nodiscard]] static std::string hashText(std::string_view text);

    [[nodiscard]] static std::optional<std::string> hashFile(
        const std::filesystem::path& sourcePath,
        std::string* errorMessage = nullptr);
    [[nodiscard]] static std::string cacheKey(
        std::string_view sourceHash,
        const AssetMetadata& metadata);

    [[nodiscard]] bool contains(
        const std::filesystem::path& relativeCachePath) const;
    [[nodiscard]] static std::filesystem::path relativePath(
        Core::Uuid id,
        std::string_view key);
    [[nodiscard]] bool storeAtomic(
        const std::filesystem::path& sourcePath,
        Core::Uuid id,
        std::string_view key,
        std::filesystem::path& relativeCachePath,
        std::string* errorMessage = nullptr) const;
    [[nodiscard]] bool storeTextAtomic(std::string_view text, Core::Uuid id,
        std::string_view key, std::filesystem::path& output, std::string* error=nullptr) const;
    [[nodiscard]] bool remove(
        const std::filesystem::path& relativeCachePath,
        std::string* errorMessage = nullptr) const;
    [[nodiscard]] bool clear(std::string* errorMessage = nullptr) const;

    [[nodiscard]] const std::filesystem::path& libraryRoot() const noexcept
    {
        return libraryRoot_;
    }

private:
    [[nodiscard]] std::optional<std::filesystem::path> resolve(
        const std::filesystem::path& relativeCachePath) const;

    std::filesystem::path libraryRoot_;
    std::filesystem::path cacheRoot_;
};
}
