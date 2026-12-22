#pragma once
#include <filesystem>
#include <string>
#include <string_view>

namespace Arc::Core
{
[[nodiscard]] bool writeTextFileAtomic(const std::filesystem::path& path,
    std::string_view text, std::string* error = nullptr);
[[nodiscard]] bool writeNewTextFileAtomic(const std::filesystem::path& path,
    std::string_view text, std::string* error = nullptr);
}
