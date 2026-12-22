#pragma once
#include <Arc/Scene/PhysicsSettings.h>
#include <Arc/Core/Uuid.h>
#include <glm/vec4.hpp>

namespace Arc::Scene
{
enum class ToneMapping { None, Reinhard };

struct DisplaySettings final
{
    bool overrideBackground = false;
    glm::vec3 backgroundColor{0.08F, 0.09F, 0.11F}; // Display RGB, like Camera.clearColor.
    float exposureEV = 0;
    ToneMapping toneMapping = ToneMapping::None;
    bool operator==(const DisplaySettings&) const = default;

    glm::vec4 clearColor(const glm::vec4& camera) const noexcept
    {
        return overrideBackground ? glm::vec4(backgroundColor, 1.0F) : camera;
    }
};

struct SkySettings final
{
    Core::Uuid texture;
    bool enabled = false;
    float rotationDegrees = 0;
    bool operator==(const SkySettings&) const = default;
};

struct ShadowSettings final
{
    bool enabled = false;
    float distance = 30;
    float bias = 1; // Shadow texels, scaled by the light projection.
    bool operator==(const ShadowSettings&) const = default;
};

enum class EnvironmentSource { None, Solid, Sky, Texture };

struct IblSettings final
{
    Core::Uuid texture;
    float intensity = 1;
    float rotationDegrees = 0;
    bool syncSkyRotation = true;
    bool operator==(const IblSettings&) const = default;
};

struct EnvironmentSettings final
{
    glm::vec3 ambientColor{0.03F};
    float ambientIntensity = 1.0F;
    // An explicit environment activates imported lighting even with no light entities.
    bool enabled = false;
    DisplaySettings display;
    SkySettings sky;
    ShadowSettings shadows;
    IblSettings ibl;
    // Preserve the v23 enabled field as the solid-source bit for existing callers.
    bool useIbl = false;
    bool useSkyTexture = false;

    EnvironmentSource source() const noexcept
    {
        if (useIbl) return useSkyTexture ? EnvironmentSource::Sky : EnvironmentSource::Texture;
        return enabled ? EnvironmentSource::Solid : EnvironmentSource::None;
    }
    void setSource(EnvironmentSource selection) noexcept
    {
        enabled = selection == EnvironmentSource::Solid;
        useSkyTexture = selection == EnvironmentSource::Sky;
        useIbl = useSkyTexture || selection == EnvironmentSource::Texture;
    }
    Core::Uuid lightingTexture() const noexcept
    {
        return useIbl ? (useSkyTexture ? sky.texture : ibl.texture) : Core::Uuid{};
    }
    float lightingRotation() const noexcept
    {
        return ibl.syncSkyRotation ? sky.rotationDegrees : ibl.rotationDegrees;
    }
    bool operator==(const EnvironmentSettings&) const = default;

    glm::vec3 ambient() const noexcept
    {
        if (useIbl) return glm::vec3(0);
        return enabled ? ambientColor * ambientIntensity : glm::vec3(0.03F);
    }
};

inline bool validEnvironmentSettings(const EnvironmentSettings& value) noexcept
{
    const auto valid = [](float v) { return std::isfinite(v) && v >= 0 && v <= 1000; };
    if ((value.enabled && value.useIbl) || (value.useSkyTexture && !value.useIbl)
        || (value.useIbl && !value.lightingTexture().isValid()) || !valid(value.ibl.intensity)
        || !(value.ibl.rotationDegrees>=-360 && value.ibl.rotationDegrees<=360)) return false;
    const auto& display = value.display;
    for (int i = 0; i < 3; ++i)
        if (!(display.backgroundColor[i] >= 0 && display.backgroundColor[i] <= 1)) return false;
    if (value.sky.enabled && !value.sky.texture.isValid()) return false;
    return value.sky.rotationDegrees >= -360 && value.sky.rotationDegrees <= 360
        && value.shadows.distance >= 1 && value.shadows.distance <= 1000
        && value.shadows.bias >= 0 && value.shadows.bias <= 8
        && display.exposureEV >= -10 && display.exposureEV <= 10
        && (display.toneMapping == ToneMapping::None || display.toneMapping == ToneMapping::Reinhard)
        && valid(value.ambientColor.r) && valid(value.ambientColor.g)
        && valid(value.ambientColor.b) && valid(value.ambientIntensity);
}

struct SceneSettings final
{
    EnvironmentSettings environment;
    PhysicsSettings physics;
    bool operator==(const SceneSettings&) const = default;
};

inline bool validSceneSettings(const SceneSettings& value) noexcept
{
    return validEnvironmentSettings(value.environment) && validPhysicsSettings(value.physics);
}
}
