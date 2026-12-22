#pragma once
#include <filesystem>

namespace Arc::Core {
inline bool newDiagnosticPath(const std::filesystem::path& path)
{
    std::error_code ec;
    return path.is_absolute() && path.has_filename()
        && std::filesystem::is_directory(path.parent_path(), ec)
        && std::filesystem::symlink_status(path, ec).type() == std::filesystem::file_type::not_found;
}
}
