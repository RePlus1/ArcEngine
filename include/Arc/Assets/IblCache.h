#pragma once

#include <Arc/Core/Uuid.h>
#include <cstdint>
#include <span>
#include <vector>

namespace Arc::Assets
{
// Thread-safe. Returns a packed linear RGBA16F atlas. Throws std::runtime_error
// on invalid input or package failure. A package never builds a replacement.
[[nodiscard]] std::vector<std::uint16_t> loadOrBuildIbl(
    Core::Uuid id, std::uint32_t width, std::uint32_t height,
    std::span<const float> linearRgba);

// True for a packaged environment reference, including a missing artifact.
[[nodiscard]] bool packagedIbl(Core::Uuid id);
[[nodiscard]] bool observedIbl(Core::Uuid id);
// Zero means unregistered. Compare before publishing a background result.
[[nodiscard]] std::uint64_t iblRevision(Core::Uuid id);
// For a resident ordinary texture subsequently used for lighting. Call on
// a worker in development. Resolves and verifies the registered source.
[[nodiscard]] std::vector<std::uint16_t> loadOrBuildObservedIbl(Core::Uuid id);
}
