#pragma once

#include <Arc/Assets/Asset.h>
#include <Arc/Assets/IblCache.h>
#include <Arc/Assets/EnvironmentImage.h>

namespace Arc::Assets::IblStorage
{
// Private host integration. Sessions never own a pointer to a live registry.
void attach(const std::filesystem::path& assets, const std::filesystem::path& cache, Core::Uuid session);
void detach(Core::Uuid session) noexcept;
void observe(const std::filesystem::path& assets, const AssetRecord& texture);
void bindPlayer(const AssetRecord& texture, const std::filesystem::path& source,
                const std::filesystem::path& cache, const std::filesystem::path& packageRoot,
                Core::Uuid session={});
void unbindPlayer(Core::Uuid id,Core::Uuid session);
std::filesystem::path packagePath(Core::Uuid id);
EnvironmentImage panorama(const std::filesystem::path& path);
std::string prepareExport(const AssetRecord& texture, std::string_view sourceHash,
    const std::filesystem::path& cache, std::uint32_t width, std::uint32_t height,
    std::span<const float> linearRgba);
}
