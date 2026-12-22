#pragma once
#include <Arc/Core/Uuid.h>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace Arc::Core
{
// Texture RGB: base/emission sRGB; normal, metallic/roughness and AO linear.
// Factors and light colors are linear. Stable modes: Unlit/Lambert/PBR/Toon.
struct SurfaceMaterial
{
    int mode = 0;
    glm::vec4 baseColor{1};
    glm::vec3 emissive{0};
    float metallic = 0, roughness = .5F, normalScale = 1, occlusion = 1;
    int toonBands = 3, alphaMode = 0;
    float alphaCutoff = .5F;
    bool doubleSided = false;
    Uuid baseTexture, normalTexture, metallicRoughnessTexture, occlusionTexture, emissiveTexture;
    bool operator==(const SurfaceMaterial&) const = default;
};
inline bool validSurfaceMaterial(const SurfaceMaterial& s)
{
    const auto range=[](float f,float lo,float hi){return std::isfinite(f)&&f>=lo&&f<=hi;};
    for(int i=0;i<4;++i)if(!range(s.baseColor[i],0,1))return false;
    for(int i=0;i<3;++i)if(!range(s.emissive[i],0,10000))return false;
    return s.mode>=0&&s.mode<=3&&s.alphaMode>=0&&s.alphaMode<=2&&s.toonBands>=1&&s.toonBands<=8
        &&range(s.metallic,0,1)&&range(s.roughness,.045F,1)&&range(s.normalScale,0,4)
        &&range(s.occlusion,0,1)&&range(s.alphaCutoff,0,1);
}
inline std::array<Uuid,5> surfaceTextures(const SurfaceMaterial& s)
{return {s.baseTexture,s.normalTexture,s.metallicRoughnessTexture,s.occlusionTexture,s.emissiveTexture};}
std::string serializeSurfaceMaterial(const SurfaceMaterial&);
std::optional<SurfaceMaterial> parseSurfaceMaterial(std::string_view,std::string& error);
}
