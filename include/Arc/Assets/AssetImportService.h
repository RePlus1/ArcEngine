#pragma once

#include <Arc/Assets/AssetImporter.h>
#include <Arc/Assets/AssetRegistry.h>

#include <cstddef>
#include <filesystem>
#include <vector>

namespace Arc::Assets
{
class AssetCache;

struct AssetImportExecutionResult final
{
    Core::Uuid id;
    bool succeeded = false;
    bool cacheHit = false;
    bool artifactChanged = false;
    std::vector<Core::Uuid> invalidatedDependents;
    std::vector<AssetImportDiagnostic> diagnostics;
};

struct AssetImportBatchResult final
{
    std::size_t attempted = 0;
    std::size_t succeeded = 0;
    std::size_t failed = 0;
    std::size_t cacheHits = 0;
    std::vector<AssetImportExecutionResult> assets;
    std::vector<AssetDependencyIssue> dependencyIssues;
};

class AssetImportService final
{
public:
    AssetImportService(
        std::filesystem::path assetRoot,
        AssetRegistry& registry,
        const AssetImporterRegistry& importers,
        AssetCache& cache);

    [[nodiscard]] AssetImportExecutionResult import(Core::Uuid id);
    [[nodiscard]] AssetImportBatchResult importPending();

private:
    std::filesystem::path assetRoot_;
    AssetRegistry& registry_;
    const AssetImporterRegistry& importers_;
    AssetCache& cache_;
};
}
