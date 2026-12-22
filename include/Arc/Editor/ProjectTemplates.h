#pragma once
#include <Arc/Project/ProjectService.h>
#include <span>
namespace Arc::Editor {
struct ProjectTemplate { std::string_view id;std::string_view exampleDirectory;std::string_view projectFile;bool spatial=false; };
[[nodiscard]] std::span<const ProjectTemplate> projectTemplates();
// Publishes a complete new project directory; never replaces an existing folder.
// Failure retains its uniquely named staging directory for inspection.
[[nodiscard]] bool createProjectFromTemplate(Project::ProjectService& service,
    const std::filesystem::path& projectFile,std::string name,std::string_view templateId,
    const std::filesystem::path& bundledExamples,std::string& error);
}
