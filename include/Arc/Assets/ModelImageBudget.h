#pragma once

#include <cstdint>
#include <span>

namespace Arc::Assets
{
inline constexpr std::uint32_t MaxModelImageDimension = 8192;
inline constexpr std::uint64_t ModelImageDecodeBudget = 1024ULL * 1024 * 1024;

struct ModelImageDimensions
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

// Read the PNG/JPEG dimensions without allocating the decoded image.
[[nodiscard]] ModelImageDimensions readModelImageDimensions(std::span<const std::uint8_t> encoded);
// Return the RGBA8 byte count, or throw with details on an invalid size or budget.
[[nodiscard]] std::uint64_t modelImageRgbaBytes(ModelImageDimensions image, std::uint64_t alreadyDecodedBytes);
}
