#pragma once
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace Arc::Assets
{
// GPU layout v1. Cache uses explicit little-endian float32/uint32 base64 streams;
// legacy JSON scalar arrays remain readable. Never serialize raw GLM memory.
inline constexpr std::uint32_t ModelContractVersion = 1;
inline constexpr std::uint32_t ModelCacheVersion = 3;
struct ModelVertex final { glm::vec3 position; glm::vec3 normal; glm::vec2 uv0; };
using ModelIndex = std::uint32_t;
struct ModelBounds final { glm::vec3 minimum{0}; glm::vec3 maximum{0}; };
struct ModelSubmesh final
{
    std::uint32_t firstIndex=0, indexCount=0, materialSlot=0;
    ModelBounds bounds;
};
static_assert(std::is_standard_layout_v<ModelVertex>);
static_assert(sizeof(ModelVertex)==32 && offsetof(ModelVertex,normal)==12 && offsetof(ModelVertex,uv0)==24);
inline constexpr std::uint64_t ModelMaxSourceBytes = 256ULL*1024*1024;
inline constexpr std::uint64_t ModelMaxResolvedBytes = 512ULL*1024*1024;
inline constexpr std::uint32_t ModelMaxNodes = 65536;
inline constexpr std::uint32_t ModelMaxDepth = 256;
}
