#pragma once
#include <glm/vec4.hpp>
#include <cmath>

namespace Arc::Core {
inline constexpr glm::vec4 fullSpriteUv{0,0,1,1};
[[nodiscard]] inline bool validSpriteUv(glm::vec4 uv) noexcept {
    return std::isfinite(uv.x)&&std::isfinite(uv.y)&&std::isfinite(uv.z)&&std::isfinite(uv.w)
        &&uv.x>=0&&uv.y>=0&&uv.x<uv.z&&uv.y<uv.w&&uv.z<=1&&uv.w<=1;
}
}
