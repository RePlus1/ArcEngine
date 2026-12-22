#pragma once
#include <Arc/Core/SurfaceMaterial.h>
#include <cstdint>

namespace Arc::Scene
{
// Stable bits in scene format 22. A selected empty texture explicitly clears it.
struct MaterialOverrides
{
    enum Field : std::uint32_t {
    Mode = 1u << 0,
    BaseColor = 1u << 1,
    Emissive = 1u << 2,
    Metallic = 1u << 3,
    Roughness = 1u << 4,
    NormalScale = 1u << 5,
    Occlusion = 1u << 6,
    ToonBands = 1u << 7,
    AlphaMode = 1u << 8,
    AlphaCutoff = 1u << 9,
    DoubleSided = 1u << 10,
    BaseTexture = 1u << 11,
    NormalTexture = 1u << 12,
    MetallicRoughnessTexture = 1u << 13,
    OcclusionTexture = 1u << 14,
    EmissiveTexture = 1u << 15,
        All = 0xffffu
    };
    std::uint32_t mask = 0;
    Core::SurfaceMaterial values;
    bool operator==(const MaterialOverrides&) const = default;

    Core::SurfaceMaterial apply(Core::SurfaceMaterial base) const
    {
        if (mask & Mode) base.mode = values.mode;
        if (mask & BaseColor) base.baseColor = values.baseColor;
        if (mask & Emissive) base.emissive = values.emissive;
        if (mask & Metallic) base.metallic = values.metallic;
        if (mask & Roughness) base.roughness = values.roughness;
        if (mask & NormalScale) base.normalScale = values.normalScale;
        if (mask & Occlusion) base.occlusion = values.occlusion;
        if (mask & ToonBands) base.toonBands = values.toonBands;
        if (mask & AlphaMode) base.alphaMode = values.alphaMode;
        if (mask & AlphaCutoff) base.alphaCutoff = values.alphaCutoff;
        if (mask & DoubleSided) base.doubleSided = values.doubleSided;
        if (mask & BaseTexture) base.baseTexture = values.baseTexture;
        if (mask & NormalTexture) base.normalTexture = values.normalTexture;
        if (mask & MetallicRoughnessTexture) base.metallicRoughnessTexture = values.metallicRoughnessTexture;
        if (mask & OcclusionTexture) base.occlusionTexture = values.occlusionTexture;
        if (mask & EmissiveTexture) base.emissiveTexture = values.emissiveTexture;
        return base;
    }
    bool valid() const { return !(mask & ~All) && Core::validSurfaceMaterial(values); }
};

struct MaterialBinding
{
    Core::Uuid materialAsset;
    MaterialOverrides parameters;
    bool operator==(const MaterialBinding&) const = default;
    bool empty() const { return !materialAsset.isValid() && !parameters.mask; }
};
}
