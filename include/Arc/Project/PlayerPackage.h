#pragma once
#include <filesystem>
#include <optional>
#include <string>

namespace Arc::Project
{
// Runtime boot paths are relative to the executable, never the process working directory.
[[nodiscard]] std::optional<std::filesystem::path> resolvePlayerProject(
    const std::filesystem::path& executableDirectory, std::string& error);
}
