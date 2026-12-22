#pragma once
#include <Arc/AI/RequestManager.h>
#include <filesystem>

namespace Arc::AI
{
[[nodiscard]] AIConfiguration offlineSampleConfiguration();
// Shared Editor/Player sample model. No scene edits, generated scripts or logs of text.
class ProviderSample final
{
public:
    bool load(const std::filesystem::path& configuration, AIError& error);
    bool selectModel(std::string_view capability, std::string model, AIError& error);
    bool useConfiguration(const AIConfiguration& configuration, AIError& error);
    Submission send(std::string capability, std::string prompt, bool cache,
        std::uint32_t maxOutputTokens = 32, Milliseconds timeout = Milliseconds{5000});
    bool cancel();
    void update();
    void shutdown();
    bool busy() const { return active_ != 0; }
    const std::string& text() const { return text_; }
    const std::string& status() const { return status_; }
    const AIConfiguration& configuration() const { return configuration_; }
    std::optional<RequestDiagnostics> diagnostic() const;
    ProjectUsage usage() const;
private:
    RequestManager manager_;
    AIConfiguration configuration_;
    SessionId session_ = 0;
    RequestId active_ = 0, last_ = 0;
    std::string text_, status_ = "Ready";
    std::string identity_;
};

// Standalone native sample entry shared by both executables; report enables the
// offline control-driven smoke sequence. Report contains counters, never text/keys.
int runProviderSampleWindow(const std::filesystem::path& configuration,
    const std::filesystem::path& smokeReport = {});
}
