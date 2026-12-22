#pragma once

#include <Arc/Project/Project.h>

#include <filesystem>
#include <optional>
#include <string>

namespace Arc::Project
{
class ProjectContext final
{
public:
    ProjectContext(
        ProjectDefinition definition,
        std::filesystem::path projectFile);

    [[nodiscard]] const ProjectDefinition& definition() const noexcept
    {
        return definition_;
    }
    [[nodiscard]] Core::Uuid sessionId() const noexcept { return sessionId_; }
    [[nodiscard]] const std::filesystem::path& projectFile() const noexcept
    {
        return projectFile_;
    }
    [[nodiscard]] const std::filesystem::path& root() const noexcept
    {
        return root_;
    }
    [[nodiscard]] const std::filesystem::path& assetsPath() const noexcept
    {
        return assetsPath_;
    }
    [[nodiscard]] const std::filesystem::path& scriptsPath() const noexcept
    {
        return scriptsPath_;
    }
    [[nodiscard]] const std::filesystem::path& scenesPath() const noexcept
    {
        return scenesPath_;
    }
    [[nodiscard]] const std::filesystem::path& settingsPath() const noexcept
    {
        return settingsPath_;
    }
    [[nodiscard]] const std::filesystem::path& cachePath() const noexcept
    {
        return cachePath_;
    }
    [[nodiscard]] const std::filesystem::path& assetDatabasePath() const noexcept
    {
        return assetDatabasePath_;
    }
    [[nodiscard]] const std::filesystem::path& autosavePath() const noexcept
    {
        return autosavePath_;
    }

    [[nodiscard]] bool setStartupScene(
        std::optional<Core::Uuid> scene,
        std::string* errorMessage = nullptr);

private:
    ProjectDefinition definition_;
    Core::Uuid sessionId_;
    std::filesystem::path projectFile_;
    std::filesystem::path root_;
    std::filesystem::path assetsPath_;
    std::filesystem::path scenesPath_;
    std::filesystem::path scriptsPath_;
    std::filesystem::path settingsPath_;
    std::filesystem::path cachePath_;
    std::filesystem::path assetDatabasePath_;
    std::filesystem::path autosavePath_;
};
}
