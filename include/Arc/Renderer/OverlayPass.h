#pragma once
#include <bgfx/defines.h>
#include <cstdint>

namespace Arc::Rendering {
// Submitted last in the sequential viewport, with no depth access or face culling.
inline constexpr std::uint64_t overlayTriangleRenderState =
    BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_BLEND_ALPHA | BGFX_STATE_MSAA;
}
