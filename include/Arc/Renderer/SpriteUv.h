#pragma once
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>
namespace Arc::Rendering {
// Corners use binary 0/1 UVs. Selecting exact endpoints preserves legacy bytes.
[[nodiscard]] inline glm::vec2 spriteCornerUv(glm::vec4 rect,float u,float v) {
    return {u==0?rect.x:rect.z,v==0?rect.y:rect.w};
}
}
