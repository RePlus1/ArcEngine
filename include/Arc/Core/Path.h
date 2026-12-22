#pragma once
#include <filesystem>
#include <string_view>

namespace Arc::Core
{
[[nodiscard]] inline std::filesystem::path pathFromUtf8(std::string_view text)
{
    return std::filesystem::path(std::u8string(text.begin(),text.end()));
}
// For native file I/O only; keep logical/project-relative paths unchanged.
[[nodiscard]] inline std::filesystem::path nativeFilePath(const std::filesystem::path& path)
{
#ifdef _WIN32
    auto absolute=std::filesystem::absolute(path).lexically_normal();auto value=absolute.native();
    for(auto& c:value)if(c==L'/')c=L'\\';
    if(value.starts_with(L"\\\\?\\"))return std::filesystem::path(value);
    if(value.starts_with(L"\\\\"))return std::filesystem::path(L"\\\\?\\UNC\\"+value.substr(2));
    return std::filesystem::path(L"\\\\?\\"+value);
#else
    return path;
#endif
}
}
