#pragma once

#include <Arc/Core/Uuid.h>

#include <compare>

namespace Arc::Assets
{
enum class AssetNamespace
{
    Project,
    Engine
};

struct AssetReference final
{
    AssetNamespace nameSpace = AssetNamespace::Project;
    Core::Uuid id;

    [[nodiscard]] bool isValid() const noexcept { return id.isValid(); }
    auto operator<=>(const AssetReference&) const = default;
};
}
