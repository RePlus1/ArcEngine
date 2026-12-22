#pragma once
#include <filesystem>
#include <fstream>
#include <string>

namespace Arc::Core
{
inline bool preserveMigrationOriginal(const std::filesystem::path& source,
    const std::filesystem::path& backup, const std::string& versions, std::string* error)
{
    const auto fail = [&](const std::string& reason) {
        const auto utf8 = [](const std::filesystem::path& path) { const auto text=path.u8string(); return std::string(text.begin(),text.end()); };
        if (error) *error = reason + "; source=" + utf8(source) + "; backup=" + utf8(backup) + "; " + versions;
        return false;
    };
    try {
        // copy_file without overwrite_existing also protects against concurrent creation.
        if (!std::filesystem::exists(backup)) {
            if (!std::filesystem::copy_file(source, backup)) return fail("Migration backup creation failed");
        }
        std::ifstream original(source, std::ios::binary), saved(backup, std::ios::binary);
        if (!original || !saved) return fail("Migration backup cannot be read");
        const std::string a(std::istreambuf_iterator<char>{original}, {}), b(std::istreambuf_iterator<char>{saved}, {});
        if (original.bad() || saved.bad() || a != b) return fail("Migration backup conflicts with original");
        return true;
    } catch (const std::exception& exception) { return fail(std::string("Migration backup failed: ") + exception.what()); }
}
}
