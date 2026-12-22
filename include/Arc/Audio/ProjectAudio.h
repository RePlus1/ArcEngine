#pragma once
#include <Arc/Audio/AudioApi.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Project/ProjectContext.h>
#include <memory>

namespace Arc::Audio
{
class ProjectAudio final : public AudioApi
{
public:
    // Offline mode uses the real decoder/mixer without opening a hardware device.
    ProjectAudio(const Project::ProjectContext& project, const Assets::AssetRegistry& assets,
        bool offline = false);
    ~ProjectAudio() override;
    ProjectAudio(const ProjectAudio&) = delete;
    ProjectAudio& operator=(const ProjectAudio&) = delete;
    [[nodiscard]] bool play(Core::Uuid asset, float volume) override;
    [[nodiscard]] bool playLooped(Core::Uuid asset, float volume, bool loop) override;
    void stop(Core::Uuid asset) override;
    [[nodiscard]] bool setVolume(Core::Uuid asset, float volume) override;
    [[nodiscard]] bool setLooping(Core::Uuid asset, bool loop) override;
    [[nodiscard]] bool validAsset(Core::Uuid asset) const override;
    void setPaused(bool paused) override;
    void update() override;
    void stopAll() override;
    [[nodiscard]] std::string_view lastError() const override;
    [[nodiscard]] std::size_t activeSoundCount() const;
    [[nodiscard]] bool render(float* stereoFrames, std::size_t frameCount);
private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
}
