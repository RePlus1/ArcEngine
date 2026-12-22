#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/BuiltinPrimitives.h>
#include <Arc/Core/Path.h>

#include <algorithm>
#include <cctype>
#include <functional>
#include <sstream>
#include <unordered_set>
#include <utility>

namespace Arc::Assets
{
std::optional<Core::Uuid> AssetRegistry::registerAsset(
    const AssetType type,
    const std::filesystem::path& relativePath)
{
    Core::Uuid id;
    do
    {
        id = Core::Uuid::generate();
    } while (assets_.contains(id));

    if (!registerAsset(id, type, relativePath))
        return std::nullopt;
    return id;
}

bool AssetRegistry::registerAsset(
    const Core::Uuid id,
    const AssetType type,
    const std::filesystem::path& relativePath)
{
    const auto normalized = normalizePath(relativePath);
    if (!id.isValid() || isBuiltinPrimitiveResource(id) || type == AssetType::Unknown || !normalized.has_value())
        return false;

    const std::string key = pathKey(*normalized);
    if (assets_.contains(id) || pathToId_.contains(key))
        return false;

    AssetRecord record;
    record.id = id;
    record.type = type;
    record.relativePath = *normalized;
    assets_.emplace(id, std::move(record));
    pathToId_.emplace(key, id);
    invalidateSubresourceIndex();
    return true;
}

bool AssetRegistry::registerAsset(
    const AssetMetadata& metadata,
    const std::filesystem::path& relativePath,
    const AssetImportStatus status)
{
    const auto normalized = normalizePath(relativePath);
    if (!metadata.id.isValid() || isBuiltinPrimitiveResource(metadata.id) || metadata.type == AssetType::Unknown
        || metadata.importer.empty() || metadata.importerVersion == 0
        || !normalized.has_value())
    {
        return false;
    }

    const std::string key = pathKey(*normalized);
    if (assets_.contains(metadata.id) || pathToId_.contains(key))
        return false;

    AssetRecord record;
    record.id = metadata.id;
    record.type = metadata.type;
    record.relativePath = *normalized;
    record.status = status;
    record.importer = metadata.importer;
    record.importerVersion = metadata.importerVersion;
    record.importSettings = metadata.importSettings;
    assets_.emplace(metadata.id, std::move(record));
    pathToId_.emplace(key, metadata.id);
    invalidateSubresourceIndex();
    return true;
}

bool AssetRegistry::registerAsset(const AssetRecord& record)
{
    const auto normalizedPath = normalizePath(record.relativePath);
    const auto normalizedCachePath = record.cachePath.empty()
        ? std::optional<std::filesystem::path>(std::filesystem::path{})
        : normalizePath(record.cachePath);
    if (!record.id.isValid() || isBuiltinPrimitiveResource(record.id) || record.type == AssetType::Unknown
        || !normalizedPath.has_value() || !normalizedCachePath.has_value()
        || record.importer.empty() != (record.importerVersion == 0))
    {
        return false;
    }
    for (const Core::Uuid dependency : record.dependencies)
    {
        if (!dependency.isValid())
            return false;
    }

    const std::string key = pathKey(*normalizedPath);
    if (assets_.contains(record.id) || pathToId_.contains(key))
        return false;

    AssetRecord normalized = record;
    normalized.relativePath = *normalizedPath;
    normalized.cachePath = *normalizedCachePath;
    const auto [inserted, succeeded] = assets_.emplace(normalized.id, std::move(normalized));
    if (!succeeded)
        return false;
    pathToId_.emplace(key, record.id);
    addReverseDependencies(inserted->second);
    invalidateSubresourceIndex();
    return true;
}

bool AssetRegistry::replaceRecords(std::vector<AssetRecord> records)
{
    AssetRegistry replacement;
    for (const AssetRecord& record : records)
    {
        if (!replacement.registerAsset(record))
            return false;
    }
    assets_ = std::move(replacement.assets_);
    pathToId_ = std::move(replacement.pathToId_);
    dependents_ = std::move(replacement.dependents_);
    invalidateSubresourceIndex();
    return true;
}

bool AssetRegistry::unregisterAsset(const Core::Uuid id)
{
    const auto found = assets_.find(id);
    if (found == assets_.end())
        return false;

    removeReverseDependencies(found->second);
    pathToId_.erase(pathKey(found->second.relativePath));
    assets_.erase(found);
    invalidateSubresourceIndex();
    return true;
}

bool AssetRegistry::updatePath(
    const Core::Uuid id,
    const std::filesystem::path& relativePath)
{
    auto asset = assets_.find(id);
    const auto normalized = normalizePath(relativePath);
    if (asset == assets_.end() || !normalized.has_value())
        return false;

    const std::string oldKey = pathKey(asset->second.relativePath);
    const std::string newKey = pathKey(*normalized);
    const auto pathOwner = pathToId_.find(newKey);
    if (pathOwner != pathToId_.end() && pathOwner->second != id)
        return false;

    if (oldKey != newKey)
    {
        pathToId_.erase(oldKey);
        pathToId_.emplace(newKey, id);
    }
    if(asset->second.relativePath!=*normalized){asset->second.relativePath=*normalized;invalidateSubresourceIndex();}
    return true;
}

bool AssetRegistry::updateMetadata(const AssetMetadata& metadata)
{
    auto found = assets_.find(metadata.id);
    if (found == assets_.end() || metadata.type == AssetType::Unknown
        || metadata.importer.empty() || metadata.importerVersion == 0)
    {
        return false;
    }

    AssetRecord& record = found->second;
    const bool importerChanged = record.type != metadata.type
        || record.importer != metadata.importer
        || record.importerVersion != metadata.importerVersion
        || record.importSettings != metadata.importSettings;
    if(!importerChanged)return true;
    invalidateSubresourceIndex();
    record.type = metadata.type;
    record.importer = metadata.importer;
    record.importerVersion = metadata.importerVersion;
    record.importSettings = metadata.importSettings;
    if (importerChanged && record.status == AssetImportStatus::Ready)
        record.status = AssetImportStatus::NotImported;
    return true;
}

bool AssetRegistry::setImportStatus(
    const Core::Uuid id,
    const AssetImportStatus status,
    std::string errorMessage)
{
    auto found = assets_.find(id);
    if (found == assets_.end())
        return false;
    found->second.status = status;
    found->second.errorMessage = std::move(errorMessage);
    return true;
}

bool AssetRegistry::setDependencies(
    const Core::Uuid id,
    std::vector<Core::Uuid> dependencies)
{
    auto found = assets_.find(id);
    if (found == assets_.end())
        return false;
    std::unordered_set<Core::Uuid> unique;
    for (const Core::Uuid dependency : dependencies)
    {
        if (!dependency.isValid() || !unique.emplace(dependency).second)
            return false;
    }
    removeReverseDependencies(found->second);
    found->second.dependencies = std::move(dependencies);
    addReverseDependencies(found->second);
    return true;
}

bool AssetRegistry::setImportArtifact(
    const Core::Uuid id,
    std::string contentHash,
    std::filesystem::path cachePath,
    std::vector<Core::Uuid> dependencies)
{
    auto found = assets_.find(id);
    const auto normalizedCachePath = normalizePath(cachePath);
    if (found == assets_.end() || contentHash.empty()
        || !normalizedCachePath.has_value())
    {
        return false;
    }
    std::unordered_set<Core::Uuid> unique;
    for (const Core::Uuid dependency : dependencies)
    {
        if (!dependency.isValid() || !unique.emplace(dependency).second)
            return false;
    }
    removeReverseDependencies(found->second);
    found->second.contentHash = std::move(contentHash);
    found->second.cachePath = *normalizedCachePath;
    found->second.dependencies = std::move(dependencies);
    addReverseDependencies(found->second);
    return true;
}

void AssetRegistry::ensureSubresourceIndex() const
{
    if(subresourcesIndexed_)return;
    std::map<Core::Uuid,AssetRecord> next;
    for(const auto& [parent,record]:assets_)if(record.type==AssetType::Model){
        for(const auto& [key,value]:record.importSettings){
            const auto type=key.starts_with("model.id/mesh/")?AssetType::Mesh:
                key.starts_with("model.id/material/")?AssetType::Material:
                key.starts_with("model.id/collision/")?AssetType::CollisionMesh:
                key.starts_with("model.id/skeleton/")?AssetType::Skeleton:
                key.starts_with("model.id/skinned/")?AssetType::SkinnedMesh:
                key.starts_with("model.id/clip/")?AssetType::AnimationClip:AssetType::Unknown;
            if(type==AssetType::Unknown)continue;
            const auto active=record.importSettings.find("model.live/"+key.substr(9));
            if(active==record.importSettings.end()||!std::get_if<bool>(&active->second)||!std::get<bool>(active->second))continue;
            const auto* text=std::get_if<std::string>(&value);if(!text)continue;
            const auto id=Core::Uuid::parse(*text);if(!id||assets_.contains(*id))continue;
            AssetRecord view;view.id=*id;view.type=type;view.status=record.status;
            view.contentHash=record.contentHash;view.cachePath=record.cachePath;
            view.relativePath=record.relativePath/Core::pathFromUtf8(key.substr(9));view.dependencies={parent};
            next.try_emplace(*id,std::move(view));
        }
        constexpr std::string_view prefix="model.dependency/";
        for(const auto& [key,value]:record.importSettings)if(key.starts_with(prefix)){
            auto suffix=std::string_view(key).substr(prefix.size());auto resource=Core::Uuid::parse(suffix.substr(0,suffix.find('/')));
            const auto* text=std::get_if<std::string>(&value);if(!resource||!text)continue;
            auto found=next.find(*resource);if(found==next.end()||found->second.dependencies.front()!=parent)continue;
            auto dependency=Core::Uuid::parse(*text);if(!dependency)continue;
            auto& deps=found->second.dependencies;if(std::find(deps.begin(),deps.end(),*dependency)==deps.end())deps.push_back(*dependency);
        }
    }
    subresourceViews_=std::move(next);subresourcesIndexed_=true;
}
const AssetRecord* AssetRegistry::find(const Core::Uuid id) const noexcept
{
    if(const auto* builtin=builtinPrimitiveRecord(id))return builtin;
    const auto found=assets_.find(id);if(found!=assets_.end())return &found->second;
    try{
        ensureSubresourceIndex();const auto resource=subresourceViews_.find(id);if(resource==subresourceViews_.end())return nullptr;
        auto& view=resource->second;const auto owner=assets_.find(view.dependencies.front());if(owner==assets_.end())return nullptr;
        view.status=owner->second.status;
        if(view.contentHash!=owner->second.contentHash)view.contentHash=owner->second.contentHash;
        if(view.cachePath!=owner->second.cachePath)view.cachePath=owner->second.cachePath;
        return &view;
    }catch(...){return nullptr;}
}

const AssetRecord* AssetRegistry::find(
    const std::filesystem::path& relativePath) const
{
    const auto normalized = normalizePath(relativePath);
    if (!normalized.has_value())
        return nullptr;

    const auto path = pathToId_.find(pathKey(*normalized));
    return path == pathToId_.end() ? nullptr : find(path->second);
}

bool AssetRegistry::isValidReference(
    const Core::Uuid id,
    const AssetType expectedType) const noexcept
{
    const AssetRecord* asset = find(id);
    return asset != nullptr
        && (expectedType == AssetType::Unknown || asset->type == expectedType || (expectedType==AssetType::Mesh&&asset->type==AssetType::SkinnedMesh));
}

std::vector<Core::Uuid> AssetRegistry::assetIds() const
{
    std::vector<Core::Uuid> result;
    result.reserve(assets_.size());
    for (const auto& [id, record] : assets_)
    {
        static_cast<void>(record);
        result.push_back(id);
    }
    return result;
}

std::vector<AssetRecord> AssetRegistry::records() const
{
    std::vector<AssetRecord> result;
    result.reserve(assets_.size());
    for (const auto& [id, record] : assets_)
    {
        static_cast<void>(id);
        result.push_back(record);
    }
    std::ranges::sort(result, {}, &AssetRecord::relativePath);
    return result;
}

std::vector<const AssetRecord*> AssetRegistry::findByType(
    const AssetType type) const
{
    std::vector<const AssetRecord*> result;
    for (const auto& [id, record] : assets_)
    {
        static_cast<void>(id);
        if (record.type == type)
            result.push_back(&record);
    }
    if(type==AssetType::Mesh||type==AssetType::Material||type==AssetType::CollisionMesh||type==AssetType::Skeleton||type==AssetType::SkinnedMesh||type==AssetType::AnimationClip) {
        ensureSubresourceIndex();
        for(const auto& [id,view]:subresourceViews_)
            if(view.type==type||(type==AssetType::Mesh&&view.type==AssetType::SkinnedMesh))
                if(const auto* current=find(id))result.push_back(current);
    }
    std::ranges::sort(result, {}, [](const AssetRecord* record) {return record->relativePath;});
    return result;
}

std::vector<const AssetRecord*> AssetRegistry::findByStatus(
    const AssetImportStatus status) const
{
    std::vector<const AssetRecord*> result;
    for (const auto& [id, record] : assets_)
    {
        static_cast<void>(id);
        if (record.status == status)
            result.push_back(&record);
    }
    std::ranges::sort(result, {}, [](const AssetRecord* record) {
        return record->relativePath;
    });
    return result;
}

std::vector<const AssetRecord*> AssetRegistry::findDependents(
    const Core::Uuid dependency) const
{
    std::vector<const AssetRecord*> result;
    const auto found = dependents_.find(dependency);
    if (found == dependents_.end())
        return result;
    for (const Core::Uuid id : found->second)
    {
        const AssetRecord* record = find(id);
        if (record != nullptr)
            result.push_back(record);
    }
    std::ranges::sort(result, {}, [](const AssetRecord* record) {
        return record->relativePath;
    });
    return result;
}

std::vector<Core::Uuid> AssetRegistry::invalidateDependents(
    const Core::Uuid dependency)
{
    std::vector<Core::Uuid> result;
    std::vector<Core::Uuid> pending{dependency};
    std::unordered_set<Core::Uuid> visited{dependency};
    while (!pending.empty())
    {
        const Core::Uuid current = pending.back();
        pending.pop_back();
        const auto found = dependents_.find(current);
        if (found == dependents_.end())
            continue;
        for (const Core::Uuid dependent : found->second)
        {
            if (!visited.emplace(dependent).second)
                continue;
            auto asset = assets_.find(dependent);
            if (asset == assets_.end())
                continue;
            if (asset->second.status != AssetImportStatus::Missing)
            {
                asset->second.status = AssetImportStatus::NotImported;
                asset->second.errorMessage.clear();
                result.push_back(dependent);
            }
            pending.push_back(dependent);
        }
    }
    std::ranges::sort(result, {}, [this](const Core::Uuid id) {
        return assets_.at(id).relativePath;
    });
    return result;
}

std::vector<Core::Uuid> AssetRegistry::dependencyOrder() const
{
    std::vector<Core::Uuid> result;
    std::unordered_set<Core::Uuid> visiting;
    std::unordered_set<Core::Uuid> visited;
    const std::function<void(Core::Uuid)> visit =
        [this, &result, &visiting, &visited, &visit](const Core::Uuid id) {
            if (visited.contains(id) || visiting.contains(id))
                return;
            visiting.insert(id);
            const AssetRecord* record = find(id);
            if (record != nullptr)
            {
                for (const Core::Uuid dependency : record->dependencies)
                {
                    if (find(dependency))
                        visit(dependency);
                }
            }
            visiting.erase(id);
            visited.insert(id);
            result.push_back(id);
        };
    for (const AssetRecord& record : records())
        visit(record.id);
    return result;
}

std::vector<AssetDependencyIssue> AssetRegistry::validateDependencies() const
{
    std::vector<AssetDependencyIssue> issues;
    for (const AssetRecord& record : records())
    {
        for (const Core::Uuid dependency : record.dependencies)
        {
            const AssetRecord* target = find(dependency);
            if (target == nullptr || target->status == AssetImportStatus::Missing)
            {
                issues.push_back({
                    AssetDependencyIssueCode::Missing,
                    record.id,
                    dependency,
                    {},
                    "Asset dependency is missing: " + dependency.toString()});
            }
        }
    }

    enum class VisitState { Unvisited, Visiting, Visited };
    std::unordered_map<Core::Uuid, VisitState> states;
    std::vector<Core::Uuid> stack;
    std::unordered_set<std::string> reportedCycles;
    const std::function<void(Core::Uuid)> visit =
        [this, &issues, &states, &stack, &reportedCycles, &visit](const Core::Uuid id) {
            states[id] = VisitState::Visiting;
            stack.push_back(id);
            const AssetRecord* record = find(id);
            if (record != nullptr)
            {
                for (const Core::Uuid dependency : record->dependencies)
                {
                    if (!find(dependency))
                        continue;
                    const VisitState state = states.contains(dependency)
                        ? states.at(dependency) : VisitState::Unvisited;
                    if (state == VisitState::Unvisited)
                    {
                        visit(dependency);
                    }
                    else if (state == VisitState::Visiting)
                    {
                        const auto start = std::ranges::find(stack, dependency);
                        std::vector<Core::Uuid> cycle(start, stack.end());
                        cycle.push_back(dependency);
                        std::vector<std::string> canonical;
                        canonical.reserve(cycle.size() - 1);
                        for (auto iterator = cycle.begin(); iterator + 1 != cycle.end(); ++iterator)
                            canonical.push_back(iterator->toString());
                        std::ranges::sort(canonical);
                        std::ostringstream key;
                        for (const std::string& value : canonical)
                            key << value << ';';
                        if (reportedCycles.emplace(key.str()).second)
                        {
                            issues.push_back({
                                AssetDependencyIssueCode::Cycle,
                                id,
                                dependency,
                                std::move(cycle),
                                "Asset dependency cycle detected"});
                        }
                    }
                }
            }
            stack.pop_back();
            states[id] = VisitState::Visited;
        };
    for (const AssetRecord& record : records())
    {
        if (!states.contains(record.id))
            visit(record.id);
    }
    return issues;
}

void AssetRegistry::addReverseDependencies(const AssetRecord& record)
{
    for (const Core::Uuid dependency : record.dependencies)
        dependents_[dependency].insert(record.id);
}

void AssetRegistry::removeReverseDependencies(const AssetRecord& record)
{
    for (const Core::Uuid dependency : record.dependencies)
    {
        auto found = dependents_.find(dependency);
        if (found == dependents_.end())
            continue;
        found->second.erase(record.id);
        if (found->second.empty())
            dependents_.erase(found);
    }
}

std::optional<std::filesystem::path> AssetRegistry::normalizePath(
    const std::filesystem::path& path)
{
    if (path.empty() || path.is_absolute() || path.has_root_name() || path.has_root_directory())
        return std::nullopt;

    const std::filesystem::path normalized = path.lexically_normal();
    if (normalized.empty() || normalized == ".")
        return std::nullopt;
    for (const auto& part : normalized)
    {
        if (part == "..")
            return std::nullopt;
    }
    return normalized;
}

std::vector<AssetDependencyIssue> AssetRegistry::applyDependencyValidation()
{
    auto issues=validateDependencies();
    for(const auto& issue:issues) {
        if(issue.code==AssetDependencyIssueCode::Missing) {
            const auto* asset=find(issue.asset);
            if(asset&&(asset->type==AssetType::Scene||asset->type==AssetType::Prefab||asset->type==AssetType::Flipbook
                ||asset->type==AssetType::AnimationGraph))continue;
            static_cast<void>(setImportStatus(issue.asset,AssetImportStatus::Failed,issue.message));
        } else for(auto id:issue.cycle)
            static_cast<void>(setImportStatus(id,AssetImportStatus::Failed,issue.message));
    }
    return issues;
}

std::string AssetRegistry::pathKey(const std::filesystem::path& path)
{
    std::string key = path.generic_string();
    std::ranges::transform(key, key.begin(), [](const unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return key;
}
}
