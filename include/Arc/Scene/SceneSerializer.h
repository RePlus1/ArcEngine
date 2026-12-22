#pragma once

#include <Arc/Scene/Scene.h>
#include <Arc/Core/StateDigest.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Arc::Scene
{
enum class SceneIoError
{
    None,
    FileOpenFailed,
    ReadFailed,
    WriteFailed,
    InvalidHeader,
    UnsupportedVersion,
    InvalidData
};

struct SceneLoadResult final
{
    std::optional<Scene> scene;
    SceneIoError error = SceneIoError::None;
    std::string message;

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return scene.has_value() && error == SceneIoError::None;
    }
};

class SceneSerializer final
{
public:
    static constexpr std::uint32_t minimumVersion = 1;
    static constexpr std::uint32_t currentVersion = 27;

    [[nodiscard]] static std::string serialize(const Scene& scene);
    static void summarize(const Scene& scene, Core::StateDigest& digest);
    [[nodiscard]] static SceneLoadResult deserialize(std::string_view text);
    [[nodiscard]] static bool save(
        const Scene& scene,
        const std::filesystem::path& path,
        std::string* errorMessage = nullptr);
    [[nodiscard]] static SceneLoadResult load(const std::filesystem::path& path);
};
}
