#include <Arc/Assets/AssetResolver.h>

#include <stdexcept>

namespace Arc::Assets
{
AssetResolver::AssetResolver(
    const Core::Uuid projectId,
    const AssetRegistry& projectAssets,
    const AssetRegistry* engineAssets)
    : projectId_(projectId)
    , projectAssets_(&projectAssets)
    , engineAssets_(engineAssets)
{
    if (!projectId_.isValid())
        throw std::invalid_argument("Asset resolver project UUID is invalid");
}

const AssetRecord* AssetResolver::find(const AssetReference reference) const noexcept
{
    if (!reference.isValid())
        return nullptr;
    if (reference.nameSpace == AssetNamespace::Project)
        return projectAssets_->find(reference.id);
    return engineAssets_ == nullptr ? nullptr : engineAssets_->find(reference.id);
}

bool AssetResolver::isValidReference(
    const AssetReference reference,
    const AssetType expectedType) const noexcept
{
    const AssetRecord* asset = find(reference);
    return asset != nullptr
        && (expectedType == AssetType::Unknown || asset->type == expectedType);
}
}
