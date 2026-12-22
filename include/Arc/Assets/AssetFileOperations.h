#pragma once

#include <Arc/Core/Uuid.h>

#include <filesystem>
#include <string>
#include <vector>
#include <optional>

namespace Arc::Assets
{
class AssetRegistry;

enum class AssetImportConflictPolicy { Reject, SkipExisting };
enum class AssetSourceImportError { None, InvalidPath, UnsupportedType, InvalidModel,
    DestinationExists, BatchAborted, IoError, SourceChanged };
struct AssetSourceImportFile final
{
    std::filesystem::path source, relativePath;
    AssetSourceImportError error = AssetSourceImportError::None;
    std::string message;
    bool skipped = false;
    bool copied = false;
    bool directory = false;
    std::uintmax_t bytes = 0;
};
struct AssetSourceImportResult final
{
    std::vector<AssetSourceImportFile> files;
    bool succeeded = false;
    std::string message;
    std::size_t fileCount = 0;
    std::size_t directoryCount = 0;
    std::uintmax_t totalBytes = 0;
};

enum class AssetFileOperationError
{
    None,
    AssetNotFound,
    InvalidPath,
    TypeMismatch,
    SourceMissing,
    MetadataMissing,
    DestinationExists,
    Referenced,
    IoError,
    RegistryConflict
};

struct AssetFileOperationResult final
{
    AssetFileOperationError error = AssetFileOperationError::None;
    std::string message;
    std::vector<Core::Uuid> dependents;

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return error == AssetFileOperationError::None;
    }
};

struct AssetRemovalEntry final
{
    std::filesystem::path relativePath;
    bool directory=false;
    std::uintmax_t bytes=0;
    std::size_t files=0;
    std::vector<std::pair<std::filesystem::path,std::pair<std::uintmax_t,std::filesystem::file_time_type>>> stamps;
};
struct AssetRemovalPlan final
{
    std::filesystem::path root,archive;
    std::vector<std::filesystem::path> requestedPaths;
    std::vector<AssetRemovalEntry> entries;
    std::vector<Core::Uuid> assets,dependents;
    std::uintmax_t bytes=0;
    std::size_t files=0;
};

class AssetFileOperations final
{
public:
    AssetFileOperations(std::filesystem::path assetRoot, AssetRegistry& registry);

    // Accepts mixed files/directories. Directory roots and hierarchy (including
    // empty directories) are preserved. Never imports external .meta identities or
    // overwrites existing files. Caller scans and enqueues after success.
    // Preflight is read-only. On copy failure only newly copied files are
    // rolled back; created directories are retained.
    [[nodiscard]] AssetSourceImportResult importFiles(
        const std::vector<std::filesystem::path>& sources,
        const std::filesystem::path& destination = {},
        AssetImportConflictPolicy policy = AssetImportConflictPolicy::Reject,
        bool previewOnly = false);

    [[nodiscard]] AssetFileOperationResult move(
        Core::Uuid id,
        const std::filesystem::path& newRelativePath);
    [[nodiscard]] AssetFileOperationResult remove(
        Core::Uuid id,
        bool allowReferenced = false);
    [[nodiscard]] std::optional<AssetRemovalPlan> planRemoval(
        std::vector<std::filesystem::path> paths,std::string& error) const;
    // Moves complete files/folders and sidecars to the project archive. No
    // recursive deletion or cache cleanup; callers confirm the displayed plan.
    [[nodiscard]] AssetFileOperationResult archiveRemoval(
        const AssetRemovalPlan& plan,bool allowReferenced=false);

private:
    std::filesystem::path assetRoot_;
    AssetRegistry& registry_;
};
}
