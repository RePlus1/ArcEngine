#pragma once
#include <Arc/AI/AIConfiguration.h>
#include <filesystem>
#include <vector>

namespace Arc::AI
{
enum class KeyStorage { Keep, Process, Windows };
struct ModelProfile final { std::string id, name; ProviderDefinition provider; };
// Injectable credential storage for deterministic tests; production uses WinCred.
struct CredentialBackend final
{
    std::function<std::optional<std::string>(std::string_view)> read;
    std::function<bool(std::string_view, std::string_view)> write;
    std::function<bool(std::string_view)> erase;
};
class ModelProfileStore final
{
public:
    explicit ModelProfileStore(std::filesystem::path directory, CredentialBackend backend = {});
    bool load(std::vector<ModelProfile>& profiles, AIError& error) const;
    bool save(ModelProfile& profile, std::string_view key, KeyStorage storage, AIError& error);
    bool forgetKey(ModelProfile& profile, AIError& error);
private:
    std::filesystem::path directory_;
    CredentialBackend backend_;
};
[[nodiscard]] std::filesystem::path modelProfileDirectory(); // Shared bin/AIProfiles for Debug/Release; otherwise beside executable. Never cwd.
[[nodiscard]] std::optional<std::string> providerCredential(const ProviderDefinition& provider, CredentialBackend backend = {});
[[nodiscard]] std::string serializeConfiguration(const AIConfiguration& configuration);
[[nodiscard]] bool saveConfiguration(const std::filesystem::path& path, const AIConfiguration& configuration, AIError& error);
[[nodiscard]] bool bindModelProfile(AIConfiguration& configuration, const ModelProfile& profile, std::string capability, AIError& error);
}
