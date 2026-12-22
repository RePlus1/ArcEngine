#pragma once

#include <Arc/Scene/Components.h>
#include <string_view>

namespace Arc::Editor
{
// Presentation only: dormant fields remain persisted and writable so shape
// switching, importers and command history can restore their original values.
[[nodiscard]] inline bool collider3DPropertyApplies(
    const Scene::Collider3DComponent& collider, std::string_view property) noexcept
{
    if(property=="size")return collider.shape==0;
    if(property=="radius")return collider.shape==1||collider.shape==2;
    if(property=="halfHeight")return collider.shape==2;
    if(property=="points")return collider.shape==3;
    if(property=="mesh")return collider.shape==4;
    return true; // Shape selector, materials, filters and future common fields.
}

// Stable translation keys; the UI calls I18n::translate on the returned key.
[[nodiscard]] inline std::string_view collider3DGeometryHint(
    const Scene::Collider3DComponent& collider) noexcept
{
    switch(collider.shape) {
    case 0:return "Box size defines the full local extents of this collider.";
    case 1:return "Sphere geometry is defined by its radius.";
    case 2:return "Capsule geometry is defined by its radius and half height.";
    case 3:return "Convex geometry is defined by its points. Edit the points or regenerate the collider to resize it.";
    case 4:return "Static mesh geometry comes from its collision resource. Replace the resource or regenerate the collider to resize it.";
    default:return "Unknown collider shape.";
    }
}
}
