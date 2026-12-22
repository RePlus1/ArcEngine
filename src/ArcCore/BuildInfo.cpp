#include <Arc/Core/BuildInfo.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <spdlog/spdlog.h>

namespace Arc::Core
{
std::string_view version() noexcept
{
    return ARC_ENGINE_VERSION;
}

float dependencyProbe() noexcept
{
    return glm::length(glm::vec2{3.0F, 4.0F});
}

void initializeLogging()
{
    spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] %v");
    spdlog::info("ArcEngine {} logging initialized", version());
}
}

#include "Diagnostics.inl"
#include "CrashCapture.inl"
#include "SurfaceMaterial.inl"
