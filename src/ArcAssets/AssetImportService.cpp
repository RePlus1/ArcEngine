#include <Arc/Assets/AssetImportService.h>

#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Assets/Model.h>
#include <Arc/Core/Path.h>
#include <Arc/Assets/AssetRegistry.h>

#include <sstream>
#include <unordered_set>
#include <utility>

namespace Arc::Assets
{
namespace
{
AssetImportExecutionResult executionFailure(
    const Core::Uuid id,
    std::string message)
{
    AssetImportExecutionResult result;
    result.id = id;
    result.diagnostics.push_back({
        AssetImportDiagnosticSeverity::Error, std::move(message)});
    return result;
}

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
}

AssetImportService::AssetImportService(
    std::filesystem::path assetRoot,
    AssetRegistry& registry,
    const AssetImporterRegistry& importers,
    AssetCache& cache)
    : assetRoot_(std::filesystem::absolute(std::move(assetRoot)).lexically_normal())
    , registry_(registry)
    , importers_(importers)
    , cache_(cache)
{
}

AssetImportExecutionResult AssetImportService::import(const Core::Uuid id)
{
    const AssetRecord* found = registry_.find(id);
    if (found == nullptr)
        return executionFailure(id, "Asset is not registered");
    const AssetRecord record = *found;
    if (record.status == AssetImportStatus::Missing)
        return executionFailure(id, "Source asset is missing");

    AssetImportContext context;
    context.sourcePath = assetRoot_ / record.relativePath;
    context.assetRoot = assetRoot_;
    context.metadata.id = record.id;
    context.metadata.type = record.type;
    context.metadata.importer = record.importer;
    context.metadata.importerVersion = record.importerVersion;
    context.metadata.importSettings = record.importSettings;

    if(record.type==AssetType::Model) {
        std::string error;
        if(loadCurrentModel(assetRoot_,cache_.libraryRoot(),record,error)) {
            static_cast<void>(registry_.setImportStatus(id,AssetImportStatus::Ready));
            AssetImportExecutionResult result;result.id=id;result.succeeded=true;result.cacheHit=true;return result;
        }
    }

    std::string hashError;
    auto sourceHash = AssetCache::hashFile(context.sourcePath, &hashError);
    if (!sourceHash.has_value())
    {
        static_cast<void>(registry_.setImportStatus(
            id, AssetImportStatus::Failed, hashError));
        return executionFailure(id, hashError);
    }
    std::optional<AssetImporterResult> modelResult;
    if(record.type==AssetType::Model) {
        const auto* modelImporter=importers_.find(record.importer,record.importerVersion,record.type);
        if(!modelImporter)return executionFailure(id,"No model importer");
        modelResult=modelImporter->import(context);
        if(!modelResult->succeeded){static_cast<void>(registry_.setImportStatus(id,AssetImportStatus::Failed,errorSummary(modelResult->diagnostics)));return executionFailure(id,errorSummary(modelResult->diagnostics));}
        if(modelResult->updatedSettings)context.metadata.importSettings=*modelResult->updatedSettings;
        std::string fingerprint=*sourceHash;
        for(const auto& [name,hash]:modelResult->sourceFiles)fingerprint+='\n'+name+'='+hash;
        AssetMetadata fingerprintMeta=context.metadata;fingerprintMeta.importSettings["model.inputs"]=fingerprint;
        sourceHash=AssetCache::cacheKey(*sourceHash,fingerprintMeta);
    }
    const std::string key = AssetCache::cacheKey(*sourceHash, context.metadata);
    const std::filesystem::path expectedCachePath =
        AssetCache::relativePath(id, key);
    if (record.status != AssetImportStatus::NotImported
        && record.contentHash == *sourceHash
        && record.cachePath == expectedCachePath
        && cache_.contains(expectedCachePath)
        && record.type!=AssetType::Model)
    {
        static_cast<void>(registry_.setImportStatus(id, AssetImportStatus::Ready));
        AssetImportExecutionResult result;
        result.id = id;
        result.succeeded = true;
        result.cacheHit = true;
        return result;
    }

    const AssetImporter* importer = importers_.find(
        record.importer, record.importerVersion, record.type);
    if (importer == nullptr)
    {
        const std::string message = "No matching asset importer is registered";
        static_cast<void>(registry_.setImportStatus(
            id, AssetImportStatus::Failed, message));
        return executionFailure(id, message);
    }

    static_cast<void>(registry_.setImportStatus(id, AssetImportStatus::Importing));

    AssetImporterResult imported = modelResult?std::move(*modelResult):importer->import(context);
    AssetImportExecutionResult result;
    result.id = id;
    result.succeeded = imported.succeeded;
    result.diagnostics = std::move(imported.diagnostics);
    if (!imported.succeeded)
    {
        static_cast<void>(registry_.setImportStatus(
            id, AssetImportStatus::Failed, errorSummary(result.diagnostics)));
        return result;
    }
    std::filesystem::path cachePath;
    std::string cacheError;
    if (!(imported.artifact?cache_.storeTextAtomic(*imported.artifact,id,key,cachePath,&cacheError):cache_.storeAtomic(
            context.sourcePath, id, key, cachePath, &cacheError)))
    {
        result.succeeded = false;
        result.diagnostics.push_back({
            AssetImportDiagnosticSeverity::Error,
            cacheError});
        static_cast<void>(registry_.setImportStatus(
            id, AssetImportStatus::Failed, cacheError));
        return result;
    }
    if(imported.updatedSettings) {
        auto metadata=context.metadata;metadata.importSettings=*imported.updatedSettings;
        if(!AssetMetadataSerializer::saveAtomic(metadata,AssetMetadataSerializer::metaPathFor(context.sourcePath),&cacheError))return executionFailure(id,cacheError);
        static_cast<void>(registry_.updateMetadata(metadata));
    }
    if (!registry_.setImportArtifact(
            id, *sourceHash, cachePath, std::move(imported.dependencies)))
    {
        result.succeeded = false;
        result.diagnostics.push_back({
            AssetImportDiagnosticSeverity::Error,
            "Importer returned invalid cache metadata or dependencies"});
        static_cast<void>(registry_.setImportStatus(
            id, AssetImportStatus::Failed,
            "Importer returned invalid cache metadata or dependencies"));
        return result;
    }
    result.artifactChanged = !record.contentHash.empty()
        && (record.contentHash != *sourceHash || record.cachePath != cachePath);
    if (result.artifactChanged)
        result.invalidatedDependents = registry_.invalidateDependents(id);
    if(result.artifactChanged&&record.type==AssetType::Model) {
        for(const auto& [resourceKey,value]:registry_.find(id)->importSettings)if(resourceKey.starts_with("model.id/"))if(const auto* text=std::get_if<std::string>(&value))if(auto resource=Core::Uuid::parse(*text)) {
            auto affected=registry_.invalidateDependents(*resource);result.invalidatedDependents.insert(result.invalidatedDependents.end(),affected.begin(),affected.end());
        }
    }
    if (record.type!=AssetType::Model && !record.cachePath.empty() && record.cachePath != cachePath)
    {
        std::string cleanupError;
        if (!cache_.remove(record.cachePath, &cleanupError))
        {
            result.diagnostics.push_back({
                AssetImportDiagnosticSeverity::Warning,
                std::move(cleanupError)});
        }
    }
    static_cast<void>(registry_.setImportStatus(id, AssetImportStatus::Ready));
    return result;
}

AssetImportBatchResult AssetImportService::importPending()
{
    AssetImportBatchResult result;
    for (const Core::Uuid id : registry_.dependencyOrder())
    {
        const AssetRecord* record = registry_.find(id);
        if (record == nullptr || record->type==AssetType::Mesh || (record->type==AssetType::Material&&record->importer!="MaterialImporter") || (record->type==AssetType::CollisionMesh&&record->importer!="CollisionMeshImporter") || record->status == AssetImportStatus::Missing
            || record->status == AssetImportStatus::Importing)
            continue;
        ++result.attempted;
        AssetImportExecutionResult imported = import(id);
        if (imported.succeeded)
            ++result.succeeded;
        else
            ++result.failed;
        if (imported.cacheHit)
            ++result.cacheHits;
        result.assets.push_back(std::move(imported));
    }
    result.dependencyIssues = registry_.applyDependencyValidation();
    return result;
}
}
