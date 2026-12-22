#include <Arc/Assets/Asset.h>

namespace Arc::Assets
{
std::string_view assetTypeName(const AssetType type) noexcept
{
    switch (type)
    {
    case AssetType::Texture:
        return "Texture";
    case AssetType::Audio:
        return "Audio";
    case AssetType::Font:
        return "Font";
    case AssetType::Script:
        return "Script";
    case AssetType::Prefab:
        return "Prefab";
    case AssetType::Scene:
        return "Scene";
    case AssetType::Model: return "Model";
    case AssetType::Skeleton: return "Skeleton";
    case AssetType::SkinnedMesh: return "SkinnedMesh";
    case AssetType::AnimationClip: return "AnimationClip";
    case AssetType::Mesh: return "Mesh";
    case AssetType::Material: return "Material";
    case AssetType::Flipbook: return "Flipbook";
    case AssetType::AnimationGraph: return "AnimationGraph";
    case AssetType::CollisionMesh: return "CollisionMesh";
    case AssetType::Unknown:
        return "Unknown";
    }
    return "Unknown";
}

std::string_view assetImportStatusName(const AssetImportStatus status) noexcept
{
    switch (status)
    {
    case AssetImportStatus::NotImported:
        return "Not Imported";
    case AssetImportStatus::Importing:
        return "Importing";
    case AssetImportStatus::Ready:
        return "Ready";
    case AssetImportStatus::Failed:
        return "Failed";
    case AssetImportStatus::Missing:
        return "Missing";
    }
    return "Unknown";
}
}

#include "FlipbookAsset.inl"
#include "AnimationGraphAsset.inl"
#include "MaterialAsset.inl"
