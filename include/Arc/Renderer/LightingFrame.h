#pragma once
#include <Arc/Scene/Scene.h>
#include <array>
#include <map>

namespace Arc::Rendering
{
inline constexpr std::size_t directLightLimit=8;
struct DirectLight
{
    Core::Uuid entity;
    glm::vec3 position{0},direction{0,0,-1},color{1};
    float intensity=1,range=10,innerCos=1,outerCos=0;
    int type=0;
};
struct LightingFrame
{
    bool active=false;
    glm::vec3 ambient{.03F};
    std::array<DirectLight,directLightLimit> lights{};
    std::size_t count=0;
    Scene::DisplaySettings display;
    Scene::SkySettings sky;
    Core::Uuid iblTexture;
    float iblIntensity=0, iblRotationDegrees=0;
    Scene::ShadowSettings shadows;
    std::optional<std::size_t> shadowLight() const noexcept
    {
        if (shadows.enabled)
            for (std::size_t i=0; i<count; ++i)
                if (lights[i].type==0 && lights[i].intensity>0) return i;
        return {};
    }
};
// Bounded, UUID ordered, no native handles. Capture on the Scene owner thread.
inline std::optional<LightingFrame> captureLighting(const Scene::Scene& scene,std::string& error,
    const Scene::ViewportFilter* filter = nullptr)
{
    try {
    LightingFrame result;
    const auto& environment=scene.environmentSettings();
    result.display=environment.display;
    result.sky=environment.sky;
    result.shadows=environment.shadows;
    result.iblTexture=environment.lightingTexture();
    result.iblIntensity=environment.ibl.intensity;
    result.iblRotationDegrees=environment.lightingRotation();
    result.active=environment.enabled || environment.useIbl;
    result.ambient=environment.ambient();
    std::map<Core::Uuid,Scene::LightComponent> sorted;
    for(const auto entity:scene.query<Scene::LightComponent>()) {
        if (filter && !filter->visible(entity.id)) continue;
        const auto& light=scene.getComponent<Scene::LightComponent>(entity);result.active=true;
        if(!Scene::validLight(light)){error="LIGHTING_LIGHT_INVALID: invalid light parameters";return {};}
        if(light.enabled)sorted.emplace(entity.id,light);
        if(sorted.size()>directLightLimit){error="LIGHTING_BUDGET_EXCEEDED: at most eight enabled direct lights";return {};}
    }
    for(const auto& [id,light]:sorted) {
        const auto world=scene.worldTransform({id});
        for(int i=0;i<3;++i)if(!std::isfinite(world[3][i])){error="LIGHTING_POSITION_INVALID";return {};}
        auto direction=glm::vec3(world*glm::vec4(0,0,-1,0));const auto length=glm::length(direction);
        if(light.type!=1&&(!std::isfinite(length)||length<1e-8F)){error="LIGHTING_DIRECTION_INVALID: singular light transform";return {};}
        direction=length>1e-8F?direction/length:glm::vec3(0,0,-1);
        result.lights[result.count++]={id,glm::vec3(world[3]),direction,light.color,light.intensity,light.range,
            std::cos(glm::radians(light.innerAngle)),std::cos(glm::radians(light.outerAngle)),light.type};
    }
    error.clear();return result;
    }catch(const std::exception& e){error=std::string("LIGHTING_TRANSFORM_INVALID: ")+e.what();return {};}
}
inline float directLightAttenuation(const DirectLight& light,glm::vec3 point)
{
    if(light.type==0)return light.intensity;
    const auto delta=point-light.position;const float distance=glm::length(delta);
    const float x=distance/light.range;const float cutoff=std::max(0.0F,1-x*x*x*x);
    float attenuation=cutoff*cutoff/std::max(distance*distance,.01F);
    if(light.type==2) {
        const auto direction=distance>1e-6F?delta/distance:light.direction;
        const auto t=std::clamp((glm::dot(direction,light.direction)-light.outerCos)/std::max(light.innerCos-light.outerCos,1e-6F),0.0F,1.0F);
        attenuation*=t*t*(3-2*t);
    }
    return light.intensity*attenuation;
}
}
