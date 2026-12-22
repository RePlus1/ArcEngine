#pragma once

#include <Arc/Assets/AssetReference.h>
#include <Arc/Assets/AssetRegistry.h>

namespace Arc::Assets
{
class AssetResolver final
{
public:
    AssetResolver(
        Core::Uuid projectId,
        const AssetRegistry& projectAssets,
        const AssetRegistry* engineAssets = nullptr);

    [[nodiscard]] Core::Uuid projectId() const noexcept { return projectId_; }
    [[nodiscard]] const AssetRecord* find(AssetReference reference) const noexcept;
    [[nodiscard]] bool isValidReference(
        AssetReference reference,
        AssetType expectedType = AssetType::Unknown) const noexcept;

private:
    Core::Uuid projectId_;
    const AssetRegistry* projectAssets_ = nullptr;
    const AssetRegistry* engineAssets_ = nullptr;
};
}
