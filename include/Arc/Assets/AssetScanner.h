#pragma once

#include <Arc/Assets/Asset.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include <map>

namespace Arc::Assets
{
class AssetRegistry;

enum class AssetScanIssueCode
{
    AssetRootMissing,
    IoError,
    InvalidMetadata,
    UnsupportedMetadataVersion,
    MetadataTypeMismatch,
    DuplicateUuid,
    PathConflict,
    MetadataWriteFailed
};

struct AssetScanIssue final
{
    AssetScanIssueCode code = AssetScanIssueCode::IoError;
    std::filesystem::path relativePath;
    std::string message;
};

struct AssetScanResult final
{
    std::size_t discoveredAssets = 0;
    std::size_t generatedMetadata = 0;
    std::size_t restoredMetadata = 0;
    std::size_t missingAssets = 0;
    std::size_t ignoredFiles = 0;
    std::vector<AssetScanIssue> issues;

    [[nodiscard]] bool succeeded() const noexcept { return issues.empty(); }
};

class AssetScanner final
{
public:
    AssetScanner(std::filesystem::path assetRoot, AssetRegistry& registry);

    [[nodiscard]] AssetScanResult scan();

    [[nodiscard]] static std::optional<AssetType> assetTypeForPath(
        const std::filesystem::path& path);
    [[nodiscard]] static std::string defaultImporterName(AssetType type);

private:
    std::filesystem::path assetRoot_;
    AssetRegistry& registry_;
};

// Session-local file observations: directory notifications do not invalidate
// unrelated ready assets. Content hashing stays on the import worker.
class AssetImportTracker final
{
public:
    [[nodiscard]] std::vector<Core::Uuid> pendingImports(
        const std::filesystem::path& root, const AssetRegistry& registry);
    void acknowledge(const std::filesystem::path& root, const AssetRecord& record);
private:
    using Stamp = std::pair<std::uintmax_t, std::filesystem::file_time_type>;
    std::map<std::filesystem::path, Stamp> files_;
    std::map<Core::Uuid, AssetRecord> records_;
};
}
