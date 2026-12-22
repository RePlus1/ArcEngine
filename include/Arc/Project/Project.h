#pragma once

#include <Arc/Core/Uuid.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace Arc::Project
{
inline constexpr std::uint32_t currentProjectFormatVersion = 1;

struct ProjectPaths final
{
    std::filesystem::path assets = "Assets";
    std::filesystem::path scenes = "Assets/Scenes";
    std::filesystem::path scripts = "Assets/Scripts";
    std::filesystem::path settings = "Settings";
    std::filesystem::path cache = ".arc/Cache";
    std::filesystem::path assetDatabase = ".arc/AssetDatabase.json";
    std::filesystem::path autosave = ".arc/Autosave/recovery.arcscene";

    auto operator<=>(const ProjectPaths&) const = default;
};

struct ProjectDefinition final
{
    std::uint32_t formatVersion = currentProjectFormatVersion;
    Core::Uuid projectId;
    std::string name;
    std::optional<Core::Uuid> startupScene;
    ProjectPaths paths;
};

[[nodiscard]] bool isSafeProjectRelativePath(
    const std::filesystem::path& path) noexcept;
[[nodiscard]] bool isValidProjectDefinition(
    const ProjectDefinition& definition) noexcept;
}
