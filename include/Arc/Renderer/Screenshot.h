#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Arc::Rendering::Screenshot
{
// One exclusive directory per process. Names are UTF-8 basenames; extensions
// .png and .bmp on input are optional. The session chooses the actual format.
using Path = std::filesystem::path;
[[nodiscard]] bool save(const Path& directory, std::string name, std::uint32_t width,
    std::uint32_t height, std::uint32_t pitch, const void* bgra, std::uint64_t size,
    bool flip = false, int view = -1, std::uint32_t frame = 0);
[[nodiscard]] bool alias(const Path& directory, std::string name, std::string source);
[[nodiscard]] std::vector<std::string> names(const Path& directory);
[[nodiscard]] Path file(const Path& directory, std::string name);
[[nodiscard]] bool failed();
// Call only after the renderer has drained its callbacks. Preserves non-zero codes.
[[nodiscard]] int finish(int exitCode);
}
