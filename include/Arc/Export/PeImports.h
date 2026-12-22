#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace Arc::Export
{
[[nodiscard]] bool readPeImports(const std::filesystem::path& file,
    std::vector<std::string>& imports, std::string& error);
}
