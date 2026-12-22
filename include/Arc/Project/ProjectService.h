#pragma once

#include <Arc/Project/ProjectContext.h>
#include <Arc/Project/ProjectSerializer.h>

#include <filesystem>
#include <optional>
#include <string>

namespace Arc::Project
{
class ProjectService final
{
public:
    [[nodiscard]] bool create(
        const std::filesystem::path& projectFile,
        std::string name,
        std::string* errorMessage = nullptr);
    [[nodiscard]] bool open(
        const std::filesystem::path& projectFile,
        std::string* errorMessage = nullptr);
    void close() noexcept;

    [[nodiscard]] bool hasOpenProject() const noexcept
    {
        return context_.has_value();
    }
    [[nodiscard]] const ProjectContext* context() const noexcept
    {
        return context_ ? &*context_ : nullptr;
    }
    [[nodiscard]] ProjectIoError lastError() const noexcept { return lastError_; }

private:
    std::optional<ProjectContext> context_;
    ProjectIoError lastError_ = ProjectIoError::None;
    Core::Uuid diagnosticSession_=Core::Uuid::generate();
};
}
