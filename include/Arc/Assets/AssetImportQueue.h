#pragma once

#include <Arc/Assets/AssetImporter.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Arc::Scene {struct Prefab;}

namespace Arc::Assets
{
class AssetRegistry;
struct PreparedModelImages;
using ModelImagePreparer=std::function<std::shared_ptr<const PreparedModelImages>(const ModelAsset&)>;

struct AssetImportQueueResult final
{
    Core::Uuid projectSession;
    Core::Uuid id;
    bool succeeded = false;
    bool cacheHit = false;
    bool artifactChanged = false;
    std::uint64_t elapsedMicroseconds = 0;
    std::uint64_t generation = 0;
    AssetRecord sourceRecord;
    std::string sourceHash;
    std::shared_ptr<const ModelAsset> modelAsset;
    // Prepared and fully validated on the worker, including cache hits. Consume
    // only after commit succeeds; null with prepared=true means unplaceable.
    bool modelPlacementPrepared = false;
    std::shared_ptr<const Scene::Prefab> modelPlacement;
    std::shared_ptr<const PreparedModelImages> modelImages;
    std::optional<AssetImportSettings> updatedSettings;
    std::map<std::string,std::string,std::less<>> sourceFiles;
    std::map<std::string,std::pair<std::uintmax_t,std::filesystem::file_time_type>,std::less<>> sourceStamps;
    std::filesystem::path cachePath;
    std::string previousContentHash;
    std::filesystem::path previousCachePath;
    std::vector<Core::Uuid> dependencies;
    std::vector<Core::Uuid> invalidatedDependents;
    std::vector<AssetImportDiagnostic> diagnostics;
};

struct AssetImportQueueProgress final
{
    std::size_t queued = 0;
    std::size_t running = 0;
    std::size_t completed = 0;
};

class AssetImportQueue final
{
public:
    AssetImportQueue(
        std::filesystem::path assetRoot,
        std::filesystem::path libraryRoot,
        Core::Uuid projectSession = {}, ModelImagePreparer imagePreparer = {});
    AssetImportQueue(
        std::filesystem::path assetRoot,
        std::filesystem::path libraryRoot,
        AssetImporterRegistry importers,
        Core::Uuid projectSession = {}, ModelImagePreparer imagePreparer = {});
    ~AssetImportQueue();

    AssetImportQueue(const AssetImportQueue&) = delete;
    AssetImportQueue& operator=(const AssetImportQueue&) = delete;

    void enqueue(const AssetRecord& record, int priority = 0);
    void cancel(Core::Uuid id);
    void cancelAll();
    void waitIdle();
    void shutdown();

    [[nodiscard]] std::vector<AssetImportQueueResult> drainCompleted();
    [[nodiscard]] AssetImportQueueProgress progress() const;
    [[nodiscard]] Core::Uuid projectSession() const noexcept;
    [[nodiscard]] bool commit(
        AssetImportQueueResult& result,
        AssetRegistry& registry);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
