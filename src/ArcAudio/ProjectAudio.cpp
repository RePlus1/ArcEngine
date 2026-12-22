#include <Arc/Audio/ProjectAudio.h>

#ifdef _WIN32
#define NOGDI
#define NOMINMAX
#endif
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#include <algorithm>
#include <cmath>
#include <map>

namespace Arc::Audio
{
class ProjectAudio::Impl
{
public:
    Impl(const Project::ProjectContext& project, const Assets::AssetRegistry& assets, bool offline)
        : root(project.assetsPath()), assets(assets), offline(offline) {}
    ~Impl()
    {
        clear();
        if (initialized) ma_engine_uninit(&engine);
    }
    bool fail(std::string message) { error = std::move(message); return false; }
    bool resolve(Core::Uuid asset, std::filesystem::path& path) const
    {
        const auto* record = assets.find(asset);
        if (!record || record->type != Assets::AssetType::Audio
            || record->status == Assets::AssetImportStatus::Missing
            || record->status == Assets::AssetImportStatus::Failed) return false;
        std::error_code ec;
        const auto canonicalRoot = std::filesystem::weakly_canonical(root, ec);
        if (ec) return false;
        path = std::filesystem::weakly_canonical(root / record->relativePath, ec);
        if (ec) return false;
        const auto relative = path.lexically_relative(canonicalRoot);
        return !relative.empty() && !relative.is_absolute() && *relative.begin() != ".."
            && std::filesystem::is_regular_file(path, ec) && !ec;
    }
    bool initialize()
    {
        if (initialized) return true;
        auto config = ma_engine_config_init();
        config.noDevice = offline;
        if (offline) { config.channels = 2; config.sampleRate = 48000; }
        const auto result = ma_engine_init(&config, &engine);
        if (result != MA_SUCCESS) return fail("Audio device initialization failed: " + std::to_string(result));
        initialized = true;
        if (paused) ma_engine_stop(&engine);
        return true;
    }
    void clear()
    {
        for (auto& [id, sound] : sounds) ma_sound_uninit(sound.get());
        sounds.clear();
    }
    std::filesystem::path root;
    const Assets::AssetRegistry& assets;
    bool offline = false, initialized = false, paused = false;
    ma_engine engine{};
    std::map<Core::Uuid, std::unique_ptr<ma_sound>> sounds;
    std::string error;
};

ProjectAudio::ProjectAudio(const Project::ProjectContext& project, const Assets::AssetRegistry& assets, bool offline)
    : impl_(std::make_unique<Impl>(project, assets, offline)) {}
ProjectAudio::~ProjectAudio() = default;
bool ProjectAudio::play(Core::Uuid asset, float volume) { return playLooped(asset, volume, false); }
bool ProjectAudio::playLooped(Core::Uuid asset, float volume, bool loop)
{
    if (!std::isfinite(volume)) return impl_->fail("Audio volume must be finite");
    std::filesystem::path path;
    if (!impl_->resolve(asset, path)) return impl_->fail("Audio asset is unavailable or outside this project's Assets root");
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > 64 * 1024 * 1024) return impl_->fail("Audio source unavailable or exceeds 64 MiB");
    update();
    if (!impl_->sounds.contains(asset) && impl_->sounds.size() >= 64)
        return impl_->fail("Project audio voice limit (64) exceeded");
    if (!impl_->initialize()) return false;
    auto sound = std::make_unique<ma_sound>();
#ifdef _WIN32
    const auto result = ma_sound_init_from_file_w(&impl_->engine, path.c_str(),
        MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, nullptr, sound.get());
#else
    const auto result = ma_sound_init_from_file(&impl_->engine, path.c_str(),
        MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, nullptr, sound.get());
#endif
    if (result != MA_SUCCESS) return impl_->fail("Audio decode failed for " + path.generic_string()
        + " (code " + std::to_string(result) + ")");
    ma_sound_set_volume(sound.get(), std::clamp(volume, 0.0F, 1.0F));
    ma_sound_set_looping(sound.get(), loop);
    const auto started = ma_sound_start(sound.get());
    if (started != MA_SUCCESS)
    {
        ma_sound_uninit(sound.get());
        return impl_->fail("Unable to start audio playback");
    }
    stop(asset);
    impl_->sounds.emplace(asset, std::move(sound));
    impl_->error.clear();
    return true;
}
void ProjectAudio::stop(Core::Uuid asset)
{
    const auto found = impl_->sounds.find(asset);
    if (found != impl_->sounds.end())
    {
        ma_sound_uninit(found->second.get());
        impl_->sounds.erase(found);
    }
}
bool ProjectAudio::setVolume(Core::Uuid asset, float volume)
{
    const auto found = impl_->sounds.find(asset);
    if (found == impl_->sounds.end() || !std::isfinite(volume) || !validAsset(asset))
        return impl_->fail("No active audio asset or invalid volume");
    ma_sound_set_volume(found->second.get(), std::clamp(volume, 0.0F, 1.0F));
    impl_->error.clear();
    return true;
}
bool ProjectAudio::setLooping(Core::Uuid asset, bool loop)
{
    const auto found = impl_->sounds.find(asset);
    if (found == impl_->sounds.end() || !validAsset(asset)) return impl_->fail("No active audio asset");
    ma_sound_set_looping(found->second.get(), loop);
    impl_->error.clear();
    return true;
}
bool ProjectAudio::validAsset(Core::Uuid asset) const
{
    std::filesystem::path path;
    return impl_->resolve(asset, path);
}
void ProjectAudio::setPaused(bool paused)
{
    impl_->paused = paused;
    if (impl_->initialized)
    {
        if (paused) ma_engine_stop(&impl_->engine);
        else ma_engine_start(&impl_->engine);
    }
}
void ProjectAudio::update()
{
    for (auto it = impl_->sounds.begin(); it != impl_->sounds.end();)
    {
        if (ma_sound_at_end(it->second.get()) || !validAsset(it->first))
        {
            ma_sound_uninit(it->second.get());
            it = impl_->sounds.erase(it);
        }
        else ++it;
    }
}
void ProjectAudio::stopAll() { impl_->clear(); }
std::string_view ProjectAudio::lastError() const { return impl_->error; }
std::size_t ProjectAudio::activeSoundCount() const { return impl_->sounds.size(); }
bool ProjectAudio::render(float* frames, std::size_t count)
{
    if (!impl_->offline || !frames || count > 48000 * 10 || !impl_->initialize()) return false;
    if (impl_->paused) { std::fill_n(frames, count * 2, 0.0F); return true; }
    return ma_engine_read_pcm_frames(&impl_->engine, frames, count, nullptr) == MA_SUCCESS;
}
}
