#pragma once

#include <Arc/Assets/Asset.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Arc::Assets
{
enum class AssetDependencyIssueCode
{
    Missing,
    Cycle
};

struct AssetDependencyIssue final
{
    AssetDependencyIssueCode code = AssetDependencyIssueCode::Missing;
    Core::Uuid asset;
    Core::Uuid dependency;
    std::vector<Core::Uuid> cycle;
    std::string message;
};

class AssetRegistry final
{
public:
    [[nodiscard]] std::optional<Core::Uuid> registerAsset(
        AssetType type,
        const std::filesystem::path& relativePath);

    [[nodiscard]] bool registerAsset(
        Core::Uuid id,
        AssetType type,
        const std::filesystem::path& relativePath);
    [[nodiscard]] bool registerAsset(
        const AssetMetadata& metadata,
        const std::filesystem::path& relativePath,
        AssetImportStatus status = AssetImportStatus::NotImported);
    [[nodiscard]] bool registerAsset(const AssetRecord& record);
    [[nodiscard]] bool replaceRecords(std::vector<AssetRecord> records);

    [[nodiscard]] bool unregisterAsset(Core::Uuid id);
    [[nodiscard]] bool updatePath(
        Core::Uuid id,
        const std::filesystem::path& relativePath);
    [[nodiscard]] bool updateMetadata(const AssetMetadata& metadata);
    [[nodiscard]] bool setImportStatus(
        Core::Uuid id,
        AssetImportStatus status,
        std::string errorMessage = {});
    [[nodiscard]] bool setDependencies(
        Core::Uuid id,
        std::vector<Core::Uuid> dependencies);
    [[nodiscard]] bool setImportArtifact(
        Core::Uuid id,
        std::string contentHash,
        std::filesystem::path cachePath,
        std::vector<Core::Uuid> dependencies);

    [[nodiscard]] const AssetRecord* find(Core::Uuid id) const noexcept;
    [[nodiscard]] const AssetRecord* find(
        const std::filesystem::path& relativePath) const;

    [[nodiscard]] bool isValidReference(
        Core::Uuid id,
        AssetType expectedType = AssetType::Unknown) const noexcept;
    [[nodiscard]] std::vector<Core::Uuid> assetIds() const;
    [[nodiscard]] std::vector<AssetRecord> records() const;
    [[nodiscard]] std::vector<const AssetRecord*> findByType(AssetType type) const;
    [[nodiscard]] std::vector<const AssetRecord*> findByStatus(
        AssetImportStatus status) const;
    [[nodiscard]] std::vector<const AssetRecord*> findDependents(
        Core::Uuid dependency) const;
    [[nodiscard]] std::vector<Core::Uuid> invalidateDependents(
        Core::Uuid dependency);
    [[nodiscard]] std::vector<Core::Uuid> dependencyOrder() const;
    [[nodiscard]] std::vector<AssetDependencyIssue> validateDependencies() const;
    // Missing references in editable documents are diagnostics, not parse failures.
    [[nodiscard]] std::vector<AssetDependencyIssue> applyDependencyValidation();

    [[nodiscard]] std::size_t size() const noexcept { return assets_.size(); }
    [[nodiscard]] bool empty() const noexcept { return assets_.empty(); }

    // Canonical comparison key for normalized relative asset paths.
    [[nodiscard]] static std::string pathKey(const std::filesystem::path& path);

private:
    void ensureSubresourceIndex() const;
    void invalidateSubresourceIndex() noexcept { subresourcesIndexed_=false; }
    [[nodiscard]] static std::optional<std::filesystem::path> normalizePath(
        const std::filesystem::path& path);
    void addReverseDependencies(const AssetRecord& record);
    void removeReverseDependencies(const AssetRecord& record);

    mutable std::map<Core::Uuid,AssetRecord> subresourceViews_;
    mutable bool subresourcesIndexed_=false;
    std::unordered_map<Core::Uuid, AssetRecord> assets_;
    std::unordered_map<std::string, Core::Uuid> pathToId_;
    std::unordered_map<Core::Uuid, std::unordered_set<Core::Uuid>> dependents_;
};
}
