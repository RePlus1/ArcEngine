#include <Arc/Assets/AssetImportQueue.h>
#include "IblStorage.h"

#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Assets/Model.h>
#include <Arc/Core/Path.h>
#include <Arc/Assets/AssetRegistry.h>

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <mutex>
#include <optional>
#include <queue>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <utility>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace Arc::Assets
{
namespace
{
std::string errorSummary(const std::vector<AssetImportDiagnostic>& diagnostics)
{
    std::ostringstream output;
    bool first = true;
    for (const auto& diagnostic : diagnostics)
    {
        if (diagnostic.severity != AssetImportDiagnosticSeverity::Error)
            continue;
        if (!first)
            output << "; ";
        output << diagnostic.message;
        first = false;
    }
    return first ? "Asset import failed" : output.str();
}

void addError(AssetImportQueueResult& result, std::string message)
{
    result.diagnostics.push_back({
        AssetImportDiagnosticSeverity::Error, std::move(message)});
}
}

struct AssetImportQueue::Impl final
{
    struct Task final
    {
        AssetRecord record;
        int priority = 0;
        std::uint64_t sequence = 0;
        std::uint64_t generation = 0;
    };

    struct TaskOrder final
    {
        bool operator()(const Task& left, const Task& right) const noexcept
        {
            if (left.priority != right.priority)
                return left.priority < right.priority;
            return left.sequence > right.sequence;
        }
    };

    struct State final
    {
        std::uint64_t generation = 0;
        bool queued = false;
        bool running = false;
        bool canceled = false;
    };

    Impl(
        std::filesystem::path assetRoot,
        std::filesystem::path libraryRoot,
        AssetImporterRegistry importerRegistry,
        Core::Uuid session, ModelImagePreparer prepareImages)
        : assetRoot(std::filesystem::absolute(std::move(assetRoot)).lexically_normal())
        , cache(std::move(libraryRoot))
        , importers(std::move(importerRegistry))
        , projectSession(session.isValid() ? session : Core::Uuid::generate())
        , imagePreparer(std::move(prepareImages))
        , worker([this]() { run(); })
    {
        try { IblStorage::attach(this->assetRoot,cache.libraryRoot(),projectSession); }
        catch (...) { stop(); throw; }
    }

    ~Impl() { stop(); IblStorage::detach(projectSession); }

    AssetImportQueueResult process(const Task& task)
    {
        AssetImportQueueResult result;
        result.projectSession = projectSession;
        result.id = task.record.id;
        result.generation = task.generation;
        result.sourceRecord = task.record;
        result.previousContentHash = task.record.contentHash;
        result.previousCachePath = task.record.cachePath;

        if (task.record.status == AssetImportStatus::Missing)
        {
            addError(result, "Source asset is missing");
            return result;
        }

        AssetImportContext context;
        context.sourcePath = assetRoot / task.record.relativePath;
        context.assetRoot = assetRoot;
        context.metadata.id = task.record.id;
        context.metadata.type = task.record.type;
        context.metadata.importer = task.record.importer;
        context.metadata.importerVersion = task.record.importerVersion;
        context.metadata.importSettings = task.record.importSettings;

        if(task.record.type==AssetType::Model) {
            std::string error;
            if(auto model=loadCurrentModel(assetRoot,cache.libraryRoot(),task.record,error)) {
                result.succeeded=true;result.cacheHit=true;result.sourceHash=task.record.contentHash;
                result.cachePath=task.record.cachePath;result.dependencies=task.record.dependencies;
                result.sourceFiles=model->inputs;result.modelAsset=std::make_shared<ModelAsset>(std::move(*model));
                return result;
            }
        }

        std::string hashError;
        std::optional<std::string> sourceHash;
        if(task.record.type!=AssetType::Model)sourceHash=AssetCache::hashFile(context.sourcePath,&hashError);
        if (task.record.type!=AssetType::Model && !sourceHash.has_value())
        {
            addError(result, std::move(hashError));
            return result;
        }
        std::optional<AssetImporterResult> modelResult;
        if(task.record.type==AssetType::Model) {
            const auto* importer=importers.find(task.record.importer,task.record.importerVersion,task.record.type);
            if(!importer){addError(result,"No model importer");return result;}
            modelResult=importer->import(context);
            if(!modelResult->succeeded){result.diagnostics=std::move(modelResult->diagnostics);return result;}
            if(modelResult->updatedSettings)context.metadata.importSettings=*modelResult->updatedSettings;
            result.sourceFiles=modelResult->sourceFiles;
            result.modelAsset=modelResult->modelAsset;
            // The model importer already hashes the exact source bytes before
            // and after reading and rechecks all inputs. Reuse that hash rather
            // than opening/hashing the source once more before conversion.
            const auto utf8=task.record.relativePath.generic_u8string();
            const auto found=result.sourceFiles.find(std::string(utf8.begin(),utf8.end()));
            if(found!=result.sourceFiles.end())sourceHash=found->second;
            else sourceHash=AssetCache::hashFile(context.sourcePath,&hashError);
            if(!sourceHash){addError(result,std::move(hashError));return result;}
            std::string fingerprint=*sourceHash;
            for(const auto& [name,hash]:result.sourceFiles)fingerprint+='\n'+name+'='+hash;
            auto fingerprintMeta=context.metadata;fingerprintMeta.importSettings["model.inputs"]=fingerprint;
            sourceHash=AssetCache::cacheKey(*sourceHash,fingerprintMeta);
        }
        result.sourceHash = *sourceHash;
        const std::string key = AssetCache::cacheKey(*sourceHash, context.metadata);
        const std::filesystem::path expected = AssetCache::relativePath(task.record.id, key);
        if (task.record.status != AssetImportStatus::NotImported
            && task.record.contentHash == *sourceHash
            && task.record.cachePath == expected
            && cache.contains(expected)
            && task.record.type!=AssetType::Model)
        {
            result.succeeded = true;
            result.cacheHit = true;
            result.cachePath = expected;
            result.dependencies = task.record.dependencies;
            return result;
        }

        const AssetImporter* importer = importers.find(
            task.record.importer, task.record.importerVersion, task.record.type);
        if (importer == nullptr)
        {
            addError(result, "No matching asset importer is registered");
            return result;
        }

        AssetImporterResult imported = modelResult?std::move(*modelResult):importer->import(context);
        result.updatedSettings=std::move(imported.updatedSettings);
        result.diagnostics = std::move(imported.diagnostics);
        if (!imported.succeeded)
            return result;

        std::string cacheError;
        if (!(imported.artifact?cache.storeTextAtomic(*imported.artifact,task.record.id,key,result.cachePath,&cacheError):cache.storeAtomic(
                context.sourcePath, task.record.id, key, result.cachePath, &cacheError)))
        {
            addError(result, std::move(cacheError));
            return result;
        }
        result.succeeded = true;
        result.dependencies = std::move(imported.dependencies);
        result.artifactChanged = !task.record.contentHash.empty()
            && (task.record.contentHash != result.sourceHash
                || task.record.cachePath != result.cachePath);
        return result;
    }

    AssetImportQueueResult processSafely(const Task& task)
    {
        try
        {
            const char* profileFlag=std::getenv("ARC_ASSET_PROFILE_MODEL");
            const bool profile=profileFlag&&std::string_view(profileFlag)=="1";
            const auto start=std::chrono::steady_clock::now();
            auto result=process(task);
            const auto processed=profile?std::chrono::steady_clock::now():start;
            auto stamped=processed,prepared=processed;
            if(result.succeeded&&task.record.type==AssetType::Model) {
                // Snapshot before potentially long CPU image preparation. An
                // edit during preparation must make commit reject this result.
                for(const auto& [name,hash]:result.sourceFiles) {
                    const auto path=assetRoot/Core::pathFromUtf8(name);
                    result.sourceStamps[name]={std::filesystem::file_size(path),std::filesystem::last_write_time(path)};
                }
                if(profile)stamped=std::chrono::steady_clock::now();
                if(result.modelAsset) {
                    std::string error;
                    if(auto placement=modelPrefab(*result.modelAsset,error))
                        result.modelPlacement=std::make_shared<const Scene::Prefab>(std::move(*placement));
                    result.modelPlacementPrepared=true;
                    if(imagePreparer) {
                        result.modelImages=imagePreparer(*result.modelAsset);
                        if(!result.modelImages)throw std::runtime_error("Model image preparer returned no result");
                    }
                }
                if(profile)prepared=std::chrono::steady_clock::now();
            }
            result.elapsedMicroseconds=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
            if(profile&&task.record.type==AssetType::Model)
                std::fprintf(stderr,"Model worker phases: cache-hit=%d process-us=%lld prepare-us=%lld stamps-us=%lld\n",
                    int(result.cacheHit),
                    static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(processed-start).count()),
                    static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(prepared-stamped).count()),
                    static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(stamped-processed).count()));
            return result;
        }
        catch (const std::exception& exception)
        {
            AssetImportQueueResult result;
            result.projectSession = projectSession;
            result.id = task.record.id;
            result.generation = task.generation;
            result.sourceRecord = task.record;
            result.previousContentHash = task.record.contentHash;
            result.previousCachePath = task.record.cachePath;
            addError(result, std::string("Asset import task threw an exception: ")
                    + exception.what());
            return result;
        }
        catch (...)
        {
            AssetImportQueueResult result;
            result.projectSession = projectSession;
            result.id = task.record.id;
            result.generation = task.generation;
            result.sourceRecord = task.record;
            result.previousContentHash = task.record.contentHash;
            result.previousCachePath = task.record.cachePath;
            addError(result, "Asset import task threw an unknown exception");
            return result;
        }
    }

    void discardArtifact(const AssetImportQueueResult& result)
    {
        if (result.sourceRecord.type==AssetType::Model) return; // Retain canceled model artifacts; no implicit cache cleanup.
        if (!result.succeeded || result.cacheHit || result.cachePath.empty()
            || result.cachePath == result.previousCachePath)
        {
            return;
        }
        std::string ignored;
        static_cast<void>(cache.remove(result.cachePath, &ignored));
    }

    void run()
    {
        for (;;)
        {
            Task task;
            {
                std::unique_lock lock(mutex);
                ready.wait(lock, [this]() { return stopping || !tasks.empty(); });
                if (stopping && tasks.empty())
                    break;
                task = tasks.top();
                tasks.pop();
                auto found = states.find(task.record.id);
                if (found == states.end()
                    || found->second.generation != task.generation
                    || found->second.canceled)
                {
                    idle.notify_all();
                    continue;
                }
                found->second.queued = false;
                found->second.running = true;
            }

            AssetImportQueueResult result = processSafely(task);
            bool accept = false;
            {
                std::lock_guard lock(mutex);
                auto found = states.find(task.record.id);
                if (found != states.end())
                {
                    found->second.running = false;
                    accept = !found->second.canceled
                        && found->second.generation == task.generation;
                }
                if (accept)
                    completed.push_back(std::move(result));
                idle.notify_all();
            }
            if (!accept)
                discardArtifact(result);
        }
        std::lock_guard lock(mutex);
        idle.notify_all();
    }

    bool hasWork() const
    {
        return std::ranges::any_of(states, [](const auto& item) {
            return item.second.queued || item.second.running;
        });
    }

    void stop()
    {
        {
            std::lock_guard lock(mutex);
            if (stopping)
            {
                // The worker is joined below if shutdown raced with destruction.
            }
            stopping = true;
            for (auto& [id, state] : states)
            {
                static_cast<void>(id);
                state.canceled = true;
                state.queued = false;
                ++state.generation;
            }
            while (!tasks.empty())
                tasks.pop();
        }
        ready.notify_all();
        idle.notify_all();
        if (worker.joinable())
            worker.join();
    }

    std::filesystem::path assetRoot;
    AssetCache cache;
    AssetImporterRegistry importers;
    Core::Uuid projectSession;
    ModelImagePreparer imagePreparer;
    mutable std::mutex mutex;
    std::condition_variable ready;
    std::condition_variable idle;
    std::priority_queue<Task, std::vector<Task>, TaskOrder> tasks;
    std::unordered_map<Core::Uuid, State> states;
    std::vector<AssetImportQueueResult> completed;
    std::uint64_t nextSequence = 0;
    bool stopping = false;
    std::thread worker;
};

AssetImportQueue::AssetImportQueue(
    std::filesystem::path assetRoot,
    std::filesystem::path libraryRoot,
    const Core::Uuid projectSession, ModelImagePreparer imagePreparer)
    : impl_(std::make_unique<Impl>(
          std::move(assetRoot),
          std::move(libraryRoot),
          AssetImporterRegistry::createDefaults(),
          projectSession,std::move(imagePreparer)))
{
}

AssetImportQueue::AssetImportQueue(
    std::filesystem::path assetRoot,
    std::filesystem::path libraryRoot,
    AssetImporterRegistry importers,
    const Core::Uuid projectSession, ModelImagePreparer imagePreparer)
    : impl_(std::make_unique<Impl>(
          std::move(assetRoot),
          std::move(libraryRoot),
          std::move(importers),
          projectSession,std::move(imagePreparer)))
{
}

AssetImportQueue::~AssetImportQueue() = default;

void AssetImportQueue::enqueue(const AssetRecord& record, const int priority)
{
    if (!record.id.isValid())
        return;
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopping)
        return;
    auto& state = impl_->states[record.id];
    ++state.generation;
    state.queued = true;
    state.canceled = false;
    std::erase_if(impl_->completed, [id = record.id](const auto& result) {
        return result.id == id;
    });
    impl_->tasks.push({record, priority, impl_->nextSequence++, state.generation});
    impl_->ready.notify_one();
}

void AssetImportQueue::cancel(const Core::Uuid id)
{
    std::lock_guard lock(impl_->mutex);
    auto& state = impl_->states[id];
    ++state.generation;
    state.queued = false;
    state.canceled = true;
    std::erase_if(impl_->completed, [id](const auto& result) {
        return result.id == id;
    });
    impl_->idle.notify_all();
}

void AssetImportQueue::cancelAll()
{
    std::lock_guard lock(impl_->mutex);
    for (auto& [id, state] : impl_->states)
    {
        static_cast<void>(id);
        ++state.generation;
        state.queued = false;
        state.canceled = true;
    }
    while (!impl_->tasks.empty())
        impl_->tasks.pop();
    impl_->completed.clear();
    impl_->idle.notify_all();
}

void AssetImportQueue::waitIdle()
{
    std::unique_lock lock(impl_->mutex);
    impl_->idle.wait(lock, [this]() { return !impl_->hasWork(); });
}

void AssetImportQueue::shutdown()
{
    impl_->stop();
}

std::vector<AssetImportQueueResult> AssetImportQueue::drainCompleted()
{
    std::lock_guard lock(impl_->mutex);
    std::vector<AssetImportQueueResult> results;
    results.swap(impl_->completed);
    return results;
}

AssetImportQueueProgress AssetImportQueue::progress() const
{
    std::lock_guard lock(impl_->mutex);
    AssetImportQueueProgress result;
    for (const auto& [id, state] : impl_->states)
    {
        static_cast<void>(id);
        result.queued += state.queued ? 1U : 0U;
        result.running += state.running ? 1U : 0U;
    }
    result.completed = impl_->completed.size();
    return result;
}

Core::Uuid AssetImportQueue::projectSession() const noexcept
{
    return impl_->projectSession;
}

bool AssetImportQueue::commit(
    AssetImportQueueResult& result,
    AssetRegistry& registry)
{
    if (result.projectSession != impl_->projectSession)
    {
        impl_->discardArtifact(result);
        return false;
    }
    {
        std::lock_guard lock(impl_->mutex);
        const auto state = impl_->states.find(result.id);
        if (state == impl_->states.end()
            || state->second.canceled
            || state->second.generation != result.generation)
        {
            impl_->discardArtifact(result);
            return false;
        }
    }

    const AssetRecord* current = registry.find(result.id);
    if (current == nullptr
        || current->relativePath != result.sourceRecord.relativePath
        || current->type != result.sourceRecord.type
        || current->importer != result.sourceRecord.importer
        || current->importerVersion != result.sourceRecord.importerVersion
        || current->importSettings != result.sourceRecord.importSettings)
    {
        impl_->discardArtifact(result);
        return false;
    }

    if(result.sourceRecord.type==AssetType::Model && result.succeeded) {
        // Hash validation already ran on the worker. Publication only observes
        // cheap file stamps, keeping large buffers off the UI thread.
        if(result.sourceStamps.size()!=result.sourceFiles.size())return false;
        for(const auto& [name,stamp]:result.sourceStamps) {
            const auto path=impl_->assetRoot/Core::pathFromUtf8(name);
            std::error_code error;
            const auto size=std::filesystem::file_size(path,error);
            if(error||size!=stamp.first)return false;
            const auto time=std::filesystem::last_write_time(path,error);
            if(error||time!=stamp.second)return false;
        }
    }
    if (!result.succeeded)
    {
        return registry.setImportStatus(
            result.id, AssetImportStatus::Failed, errorSummary(result.diagnostics));
    }
    if (result.cacheHit)
        return registry.setImportStatus(result.id, AssetImportStatus::Ready);
    if(result.updatedSettings) {
        AssetMetadata metadata;metadata.id=current->id;metadata.type=current->type;metadata.importer=current->importer;
        metadata.importerVersion=current->importerVersion;metadata.importSettings=*result.updatedSettings;
        std::string error;
        const auto onDisk=AssetMetadataSerializer::load(AssetMetadataSerializer::metaPathFor(impl_->assetRoot/current->relativePath));
        if(!onDisk||onDisk.metadata->id!=current->id||onDisk.metadata->importSettings!=current->importSettings)return false;
        for(const auto& [key,value]:metadata.importSettings)if(key.starts_with("model.id/"))if(const auto* text=std::get_if<std::string>(&value))if(auto id=Core::Uuid::parse(*text)) {
            const auto* owner=modelResourceOwner(registry,*id);if(owner&&owner->id!=metadata.id){addError(result,"Subresource identity conflicts with another model");result.succeeded=false;return registry.setImportStatus(result.id,AssetImportStatus::Failed,"Subresource identity conflict");}
        }
        if(!AssetMetadataSerializer::saveAtomic(metadata,AssetMetadataSerializer::metaPathFor(impl_->assetRoot/current->relativePath),&error)) {
            result.succeeded=false;addError(result,error);return registry.setImportStatus(result.id,AssetImportStatus::Failed,error);
        }
        static_cast<void>(registry.updateMetadata(metadata));
    }
    if (!registry.setImportArtifact(
            result.id, result.sourceHash, result.cachePath, result.dependencies))
    {
        impl_->discardArtifact(result);
        return registry.setImportStatus(
            result.id, AssetImportStatus::Failed,
            "Importer returned invalid cache metadata or dependencies");
    }
    if (result.artifactChanged)
        result.invalidatedDependents = registry.invalidateDependents(result.id);
    if(result.artifactChanged&&result.sourceRecord.type==AssetType::Model) {
        for(const auto& [key,value]:registry.find(result.id)->importSettings)if(key.starts_with("model.id/"))if(const auto* text=std::get_if<std::string>(&value))if(auto resource=Core::Uuid::parse(*text)) {
            auto affected=registry.invalidateDependents(*resource);result.invalidatedDependents.insert(result.invalidatedDependents.end(),affected.begin(),affected.end());
        }
    }
    if (result.sourceRecord.type!=AssetType::Model && !result.previousCachePath.empty()
        && result.previousCachePath != result.cachePath)
    {
        std::string cleanupError;
        if (!impl_->cache.remove(result.previousCachePath, &cleanupError))
        {
            result.diagnostics.push_back({
                AssetImportDiagnosticSeverity::Warning, std::move(cleanupError)});
        }
    }
    return registry.setImportStatus(result.id, AssetImportStatus::Ready);
}
}
