#pragma once

#include <Arc/Project/Project.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Arc::Project
{
enum class ProjectIoError
{
    None,
    FileNotFound,
    IoError,
    InvalidJson,
    UnsupportedVersion,
    InvalidData,
    ProjectAlreadyOpen,
    FileAlreadyExists
};

struct ProjectLoadResult final
{
    std::optional<ProjectDefinition> project;
    ProjectIoError error = ProjectIoError::None;
    std::string message;

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return project.has_value();
    }
};

class ProjectSerializer final
{
public:
    [[nodiscard]] static bool serialize(
        const ProjectDefinition& project,
        std::string& output,
        std::string* errorMessage = nullptr);
    [[nodiscard]] static ProjectLoadResult deserialize(std::string_view text);
    [[nodiscard]] static ProjectLoadResult load(
        const std::filesystem::path& path);
    [[nodiscard]] static bool saveAtomic(
        const ProjectDefinition& project,
        const std::filesystem::path& path,
        std::string* errorMessage = nullptr);
};
}
