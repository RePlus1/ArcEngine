#pragma once
#include <Arc/Project/ProjectContext.h>
#include <vector>
#include <map>

namespace Arc::Export
{
struct WindowsExportOptions final
{
    std::filesystem::path runtimeDirectory;
    std::filesystem::path redistributableDirectory;
    std::filesystem::path noticesDirectory;
    std::optional<Core::Uuid> startupScene;
};
struct ExportFile final
{
    std::filesystem::path source;
    std::filesystem::path relativePath;
    std::string sha256;
    std::uintmax_t bytes = 0;
};
struct WindowsExportPlan final
{
    std::filesystem::path outputDirectory;
    Project::ProjectDefinition project;
    std::vector<ExportFile> files;
    std::map<std::filesystem::path,std::string> generatedFiles;
    std::vector<std::string> systemDlls;
    std::vector<std::string> physicsWorlds;
    std::uintmax_t totalBytes = 0;
    Core::Uuid projectSession;
};

// Planning reads source assets and binaries without generating metadata or changing the project.
[[nodiscard]] bool planWindowsExport(const Project::ProjectContext& project,
    const WindowsExportOptions& options, const std::filesystem::path& output,
    WindowsExportPlan& plan, std::string& error);
// An existing target is never replaced. Failed staging directories are retained for inspection.
[[nodiscard]] bool writeWindowsExport(const WindowsExportPlan& plan, std::string& error);
[[nodiscard]] WindowsExportOptions defaultWindowsExportOptions(const std::filesystem::path& runtimeDirectory);
// Read-only audit of the published manifest, runtime paths, hashes and dependencies.
[[nodiscard]] bool validateWindowsPackage(const std::filesystem::path& directory,std::string& error);
}
