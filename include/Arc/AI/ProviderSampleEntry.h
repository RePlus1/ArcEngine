#pragma once
#include <Arc/AI/ProviderSample.h>
#include <Arc/Core/Path.h>
#include <Arc/AI/ModelSettings.h>
#include <fstream>

namespace Arc::AI
{
// Check before Qt/SDL startup so standalone sample diagnostics never initialize
// a game project, renderer, editor settings or game save directories.
inline std::optional<int> providerSampleEntry(int argc, char** argv, const std::filesystem::path& executableDirectory)
{
    for(int i=1;i+1<argc;++i)if(std::string_view(argv[i])=="--ai-model-settings-smoke-report")return runModelSettingsSmoke(Core::pathFromUtf8(argv[i+1]));
    bool requested = false;
    for (int i=1;i<argc;++i) if (std::string_view(argv[i])=="--ai-provider-sample") requested=true;
    if (!requested) return std::nullopt;
    std::filesystem::path configuration, report;
    for (int i=1;i<argc;++i)
    {
        const std::string_view argument(argv[i]);
        if (argument=="--ai-config" && i+1<argc) configuration=Core::pathFromUtf8(argv[++i]);
        else if (argument=="--ai-smoke-report" && i+1<argc) report=Core::pathFromUtf8(argv[++i]);
    }
    if (configuration.empty()) configuration=executableDirectory/"project/Settings/AI.json";
    // The automatic native smoke is strictly offline, even if someone remaps
    // an offline-looking capability to a billable service in a custom project.
    if (!report.empty())
    {
        std::error_code ec;
        if (std::filesystem::file_size(configuration,ec)>65536 || ec) return 2;
        std::ifstream input(configuration,std::ios::binary);
        const std::string text(std::istreambuf_iterator<char>{input},{});
        AIConfiguration parsed; AIError error;
        if (!input.good() || !parseConfiguration(text,parsed,error)) return 2;
        for (const char* capability : {"offline.reply","offline.slow","offline.timeout"})
        {
            const auto route=parsed.capabilities.find(capability);
            if (route==parsed.capabilities.end() || parsed.providers.at(route->second).kind!=ProviderKind::Mock) return 2;
        }
    }
    return runProviderSampleWindow(configuration,report);
}
}
