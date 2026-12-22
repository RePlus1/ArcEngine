#pragma once
#include <Arc/Core/Uuid.h>
#include <string_view>

namespace Arc::Audio
{
class AudioApi
{
public:
    virtual ~AudioApi() = default;
    [[nodiscard]] virtual bool play(Core::Uuid asset, float volume) = 0;
    virtual void stop(Core::Uuid asset) = 0;
    [[nodiscard]] virtual bool playLooped(Core::Uuid asset, float volume, bool loop)
    { return !loop && play(asset, volume); }
    [[nodiscard]] virtual bool setVolume(Core::Uuid, float) { return false; }
    [[nodiscard]] virtual bool setLooping(Core::Uuid, bool) { return false; }
    [[nodiscard]] virtual bool validAsset(Core::Uuid) const { return true; }
    virtual void setPaused(bool) {}
    virtual void update() {}
    virtual void stopAll() {}
    [[nodiscard]] virtual std::string_view lastError() const { return {}; }
};
}
