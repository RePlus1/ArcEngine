#include <Arc/Assets/AssetScanner.h>

#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Core/Path.h>

#include <algorithm>
#include <cctype>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace Arc::Assets
{
namespace
{
std::string lowercase(std::string value)
{
    std::ranges::transform(value, value.begin(), [](const unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

bool ignoredDirectory(const std::filesystem::path& path)
{
    const std::string name = lowercase(path.filename().string());
    return name.starts_with('.') || name == "library" || name == "cache";
}

bool temporaryFile(const std::filesystem::path& path)
{
    const std::string name = lowercase(path.filename().string());
    return name.starts_with('~') || name.ends_with(".tmp");
}

std::string pathKey(const std::filesystem::path& path)
{
    return lowercase(path.lexically_normal().generic_string());
}

AssetScanIssueCode issueCodeFor(const AssetMetadataIoError error)
{
    if (error == AssetMetadataIoError::UnsupportedVersion)
        return AssetScanIssueCode::UnsupportedMetadataVersion;
    if (error == AssetMetadataIoError::IoError)
        return AssetScanIssueCode::IoError;
    return AssetScanIssueCode::InvalidMetadata;
}
}

AssetScanner::AssetScanner(
    std::filesystem::path assetRoot,
    AssetRegistry& registry)
    : assetRoot_(std::move(assetRoot))
    , registry_(registry)
{
}

std::optional<AssetType> AssetScanner::assetTypeForPath(
    const std::filesystem::path& path)
{
    const std::string extension = lowercase(path.extension().string());
    if (extension == ".png" || extension == ".jpg" || extension == ".jpeg"
        || extension == ".bmp" || extension == ".tga" || extension == ".dds" || extension == ".hdr" || extension == ".exr")
    {
        return AssetType::Texture;
    }
    if (extension == ".gltf" || extension == ".glb") return AssetType::Model;
    if (extension == ".wav" || extension == ".ogg" || extension == ".mp3"
        || extension == ".flac")
    {
        return AssetType::Audio;
    }
    if (extension == ".ttf" || extension == ".otf")
        return AssetType::Font;
    if (extension == ".lua")
        return AssetType::Script;
    if (extension == ".arcprefab")
        return AssetType::Prefab;
    if (extension == ".arcscene")
        return AssetType::Scene;
    if (extension == ".arcflipbook") return AssetType::Flipbook;
    if (extension == ".arcanimgraph") return AssetType::AnimationGraph;
    if (extension == ".arcmaterial") return AssetType::Material;
    if (extension == ".arccollision") return AssetType::CollisionMesh;
    return std::nullopt;
}

std::string AssetScanner::defaultImporterName(const AssetType type)
{
    switch (type)
    {
    case AssetType::Texture:
        return "TextureImporter";
    case AssetType::Audio:
        return "AudioImporter";
    case AssetType::Font:
        return "FontImporter";
    case AssetType::Script:
        return "ScriptImporter";
    case AssetType::Prefab:
        return "PrefabImporter";
    case AssetType::Scene:
        return "SceneImporter";
    case AssetType::Model: return "ModelImporter";
    case AssetType::Flipbook: return "FlipbookImporter";
    case AssetType::AnimationGraph: return "AnimationGraphImporter";
    case AssetType::Material: return "MaterialImporter";
    case AssetType::CollisionMesh: return "CollisionMeshImporter";
    case AssetType::Skeleton:
    case AssetType::SkinnedMesh:
    case AssetType::AnimationClip:
    case AssetType::Mesh:
    case AssetType::Unknown:
        return {};
    }
    return {};
}

AssetScanResult AssetScanner::scan()
{
    AssetScanResult result;
    std::error_code error;
    const std::filesystem::path root = std::filesystem::absolute(assetRoot_, error)
        .lexically_normal();
    if (error || !std::filesystem::is_directory(root, error))
    {
        result.issues.push_back({
            AssetScanIssueCode::AssetRootMissing,
            {},
            "Asset root does not exist or is not a directory"});
        return result;
    }

    std::vector<std::filesystem::path> sourcePaths;
    std::vector<std::filesystem::path> metadataPaths;
    std::filesystem::recursive_directory_iterator iterator(
        root,
        std::filesystem::directory_options::skip_permission_denied,
        error);
    const std::filesystem::recursive_directory_iterator end;
    while (iterator != end)
    {
        if (error)
        {
            result.issues.push_back({
                AssetScanIssueCode::IoError,
                {},
                "Unable to enumerate part of the asset root"});
            error.clear();
            iterator.increment(error);
            continue;
        }

        const std::filesystem::directory_entry entry = *iterator;
        if (entry.is_directory(error))
        {
            if (ignoredDirectory(entry.path()))
                iterator.disable_recursion_pending();
        }
        else if (!entry.is_symlink(error) && entry.is_regular_file(error))
        {
            const std::string name = lowercase(entry.path().filename().string());
            if (name.ends_with(".meta"))
                metadataPaths.push_back(entry.path());
            else if (temporaryFile(entry.path()))
                ++result.ignoredFiles;
            else if (assetTypeForPath(entry.path()).has_value())
                sourcePaths.push_back(entry.path());
            else
                ++result.ignoredFiles;
        }
        iterator.increment(error);
    }

    std::ranges::sort(sourcePaths);
    std::ranges::sort(metadataPaths);
    std::unordered_set<std::string> sourcePathKeys;
    sourcePathKeys.reserve(sourcePaths.size());
    for (const auto& source : sourcePaths)
        sourcePathKeys.insert(pathKey(source));

    std::unordered_map<Core::Uuid, std::filesystem::path> seenIds;
    std::unordered_map<std::string, std::filesystem::path> seenPaths;
    std::unordered_set<Core::Uuid> seenRegistryIds;

    const auto process = [this, &result, &root, &seenIds, &seenPaths, &seenRegistryIds](
                             const std::filesystem::path& sourcePath,
                             const std::filesystem::path& metadataPath,
                             const bool sourceExists) {
        const std::filesystem::path relative =
            sourcePath.lexically_relative(root).lexically_normal();
        if (relative.empty() || relative.is_absolute()
            || (!relative.empty() && *relative.begin() == ".."))
        {
            result.issues.push_back({
                AssetScanIssueCode::IoError,
                {},
                "Unable to make an asset path relative to the asset root"});
            return;
        }

        const auto inferredType = assetTypeForPath(sourcePath);
        if (!inferredType.has_value())
        {
            ++result.ignoredFiles;
            return;
        }

        const std::string relativeKey = pathKey(relative);
        const auto duplicatePath = seenPaths.find(relativeKey);
        if (duplicatePath != seenPaths.end() && duplicatePath->second != relative)
        {
            result.issues.push_back({
                AssetScanIssueCode::PathConflict,
                relative,
                "Asset paths differ only by case"});
            return;
        }
        seenPaths.emplace(relativeKey, relative);

        const AssetRecord* recordAtPath = registry_.find(relative);
        AssetMetadata metadata;
        std::error_code existsError;
        if (std::filesystem::is_regular_file(metadataPath, existsError))
        {
            auto loaded = AssetMetadataSerializer::load(metadataPath);
            if (!loaded)
            {
                result.issues.push_back({
                    issueCodeFor(loaded.error),
                    relative,
                    std::move(loaded.message)});
                return;
            }
            metadata = std::move(*loaded.metadata);
            ++result.restoredMetadata;
        }
        else if (sourceExists)
        {
            if (recordAtPath != nullptr && recordAtPath->type != *inferredType)
            {
                result.issues.push_back({
                    AssetScanIssueCode::PathConflict,
                    relative,
                    "Asset path is registered with a different resource type"});
                return;
            }
            metadata.id = recordAtPath != nullptr
                ? recordAtPath->id
                : Core::Uuid::generate();
            metadata.type = *inferredType;
            metadata.importer = recordAtPath != nullptr
                ? recordAtPath->importer
                : defaultImporterName(*inferredType);
            metadata.importerVersion = recordAtPath != nullptr
                ? recordAtPath->importerVersion
                : 1;
            if (recordAtPath != nullptr)
                metadata.importSettings = recordAtPath->importSettings;
            std::string saveError;
            if (!AssetMetadataSerializer::saveAtomic(metadata, metadataPath, &saveError))
            {
                result.issues.push_back({
                    AssetScanIssueCode::MetadataWriteFailed,
                    relative,
                    std::move(saveError)});
                return;
            }
            ++result.generatedMetadata;
        }
        else
        {
            return;
        }

        if (metadata.type != *inferredType)
        {
            result.issues.push_back({
                AssetScanIssueCode::MetadataTypeMismatch,
                relative,
                "Asset metadata type does not match the source extension"});
            return;
        }

        const auto duplicateId = seenIds.find(metadata.id);
        if (duplicateId != seenIds.end() && duplicateId->second != relative)
        {
            result.issues.push_back({
                AssetScanIssueCode::DuplicateUuid,
                relative,
                "Asset metadata UUID is already used by another source"});
            return;
        }
        seenIds.emplace(metadata.id, relative);

        if (recordAtPath != nullptr && recordAtPath->id != metadata.id)
        {
            result.issues.push_back({
                AssetScanIssueCode::PathConflict,
                relative,
                "Asset path is already registered to a different UUID"});
            return;
        }

        const AssetRecord* existing = registry_.find(metadata.id);
        if (existing == nullptr)
        {
            const AssetImportStatus status = sourceExists
                ? AssetImportStatus::NotImported
                : AssetImportStatus::Missing;
            if (!registry_.registerAsset(metadata, relative, status))
            {
                result.issues.push_back({
                    AssetScanIssueCode::PathConflict,
                    relative,
                    "Unable to register asset metadata"});
                return;
            }
        }
        else
        {
            if (existing->relativePath != relative
                && !registry_.updatePath(metadata.id, relative))
            {
                result.issues.push_back({
                    AssetScanIssueCode::PathConflict,
                    relative,
                    "Unable to update the registered asset path"});
                return;
            }
            if (!registry_.updateMetadata(metadata))
            {
                result.issues.push_back({
                    AssetScanIssueCode::InvalidMetadata,
                    relative,
                    "Unable to update registered asset metadata"});
                return;
            }
            const AssetRecord* updated = registry_.find(metadata.id);
            if (sourceExists && updated != nullptr
                && updated->status == AssetImportStatus::Missing)
            {
                static_cast<void>(registry_.setImportStatus(
                    metadata.id, AssetImportStatus::NotImported));
            }
        }

        if (!sourceExists)
        {
            static_cast<void>(registry_.setImportStatus(
                metadata.id,
                AssetImportStatus::Missing,
                "Source asset is missing"));
            ++result.missingAssets;
        }
        else
        {
            ++result.discoveredAssets;
        }
        seenRegistryIds.insert(metadata.id);
    };

    for (const auto& sourcePath : sourcePaths)
    {
        process(
            sourcePath,
            AssetMetadataSerializer::metaPathFor(sourcePath),
            true);
    }

    for (const auto& metadataPath : metadataPaths)
    {
        std::filesystem::path sourcePath = metadataPath;
        sourcePath.replace_extension();
        if (sourcePathKeys.contains(pathKey(sourcePath)))
            continue;
        process(sourcePath, metadataPath, false);
    }

    for (const Core::Uuid id : registry_.assetIds())
    {
        if (seenRegistryIds.contains(id))
            continue;
        const AssetRecord* existing = registry_.find(id);
        if (existing != nullptr && existing->status != AssetImportStatus::Missing)
        {
            static_cast<void>(registry_.setImportStatus(
                id,
                AssetImportStatus::Missing,
                "Source asset and metadata are missing"));
            ++result.missingAssets;
        }
    }

    return result;
}

std::vector<Core::Uuid> AssetImportTracker::pendingImports(
    const std::filesystem::path& root, const AssetRegistry& registry)
{
    std::map<std::filesystem::path, Stamp> nextFiles;
    const auto changed = [&](const std::filesystem::path& path) {
        auto [it, inserted] = nextFiles.try_emplace(path);
        if (inserted) {
            std::error_code error;
            const auto size = std::filesystem::file_size(root / path, error);
            const auto time = std::filesystem::last_write_time(root / path, error);
            it->second = error ? Stamp{UINTMAX_MAX, {}} : Stamp{size, time};
        }
        const auto old = files_.find(path);
        return old == files_.end() || old->second != it->second;
    };
    std::vector<Core::Uuid> pending;
    for (const auto id : registry.dependencyOrder()) {
        const auto* record = registry.find(id);
        if (!record || record->status == AssetImportStatus::Missing) continue;
        if (record->type == AssetType::Skeleton || record->type == AssetType::SkinnedMesh || record->type == AssetType::AnimationClip || record->type == AssetType::Mesh || (record->type == AssetType::Material&&record->importer!="MaterialImporter")
            || (record->type == AssetType::CollisionMesh&&record->importer!="CollisionMeshImporter")) continue;
        const auto old = records_.find(id);
        bool dirty = changed(record->relativePath);
        if (record->type == AssetType::Model)
            for (const auto& [key, value] : record->importSettings)
                if (key.starts_with("model.input/"))
                    dirty = changed(Core::pathFromUtf8(key.substr(12))) || dirty;
        dirty = dirty || old == records_.end() || record->status == AssetImportStatus::NotImported;
        if (old != records_.end())
            dirty = dirty || old->second.relativePath != record->relativePath
                || old->second.importer != record->importer
                || old->second.importerVersion != record->importerVersion
                || old->second.importSettings != record->importSettings;
        if (dirty) pending.push_back(id);
        records_[id] = *record;
    }
    files_ = std::move(nextFiles);
    return pending;
}
void AssetImportTracker::acknowledge(const std::filesystem::path& root, const AssetRecord& record)
{
    records_[record.id] = record;
    for (const auto& [key, value] : record.importSettings) {
        if (!key.starts_with("model.input/")) continue;
        const auto path = Core::pathFromUtf8(key.substr(12));
        if (files_.contains(path)) continue;
        std::error_code error;
        const auto size = std::filesystem::file_size(root / path, error);
        const auto time = std::filesystem::last_write_time(root / path, error);
        files_.emplace(path, error ? Stamp{UINTMAX_MAX, {}} : Stamp{size, time});
    }
}
}
