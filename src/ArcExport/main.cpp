#include <Arc/Export/WindowsExport.h>
#include <Arc/Project/ProjectService.h>
#include <Arc/Core/Path.h>
#include <iostream>

int main(int argc, char** argv)
{
    if(argc==3 && std::string_view(argv[1])=="--verify") {
        std::string error;
        if(!Arc::Export::validateWindowsPackage(Arc::Core::pathFromUtf8(argv[2]),error)){std::cerr<<error<<'\n';return 1;}
        std::cout<<"Package audit passed\n";return 0;
    }
    std::filesystem::path project,output,runtime;
    Arc::Export::WindowsExportOptions options;
    bool dry = false;
    for (int i=1;i<argc;++i)
    {
        const std::string_view argument(argv[i]);
        if (argument == "--dry-run") { dry = true; continue; }
        if (i+1 >= argc) { std::cerr << "Missing option value\n"; return 2; }
        const auto value = Arc::Core::pathFromUtf8(argv[++i]);
        if (argument == "--project") project = value;
        else if (argument == "--output") output = value;
        else if (argument == "--runtime") runtime = value;
        else if (argument == "--redist") options.redistributableDirectory = value;
        else if (argument == "--notices") options.noticesDirectory = value;
        else if (argument == "--startup-scene")
        {
            options.startupScene = Arc::Core::Uuid::parse(argv[i]);
            if (!options.startupScene) { std::cerr << "Invalid startup UUID\n"; return 2; }
        }
        else { std::cerr << "Unknown option\n"; return 2; }
    }
    if (project.empty() || output.empty() || runtime.empty())
    {
        std::cerr << "Usage: ArcExportTool --project file.arcproj --runtime Release-directory --output NEW-directory "
            "[--startup-scene UUID] [--redist directory] [--notices directory] [--dry-run]\n";
        return 2;
    }
    const auto defaults = Arc::Export::defaultWindowsExportOptions(runtime);
    options.runtimeDirectory = runtime;
    if (options.redistributableDirectory.empty()) options.redistributableDirectory = defaults.redistributableDirectory;
    if (options.noticesDirectory.empty()) options.noticesDirectory = defaults.noticesDirectory;
    Arc::Project::ProjectService service;
    Arc::Export::WindowsExportPlan plan;
    std::string error;
    if (!service.open(project,&error) || !Arc::Export::planWindowsExport(*service.context(),options,output,plan,error))
    { std::cerr << error << '\n'; return 1; }
    std::cout << "Release x64: " << plan.files.size() << " source files, " << plan.totalBytes << " bytes\n";
    if (!dry && !Arc::Export::writeWindowsExport(plan,error)) { std::cerr << error << '\n'; return 1; }
    std::cout << (dry ? "Validated: " : "Exported: ") << plan.outputDirectory.string() << '\n';
    return 0;
}
