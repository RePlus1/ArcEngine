#pragma once
#include <filesystem>
#include <string>

namespace Arc::Export::Detail
{
// Same-volume publication; never replaces a target. Windows retries only
// short-lived access/sharing locks. Failed staging directories remain intact.
bool publishDirectory(const std::filesystem::path& staging,
    const std::filesystem::path& target, std::string& error);
}
