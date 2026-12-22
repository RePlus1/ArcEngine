#pragma once
#include <cmath>
#include <glm/vec3.hpp>

namespace Arc::Scene
{
struct LightComponent
{
    int type=0; // Directional, Point, Spot. Local -Z is the emitted direction.
    glm::vec3 color{1};
    float intensity=1, range=10, innerAngle=20, outerAngle=30;
    bool enabled=true;
    bool operator==(const LightComponent&) const = default;
};
inline bool validLight(const LightComponent& c)
{
    const auto range=[](float f,float lo,float hi){return std::isfinite(f)&&f>=lo&&f<=hi;};
    for(int i=0;i<3;++i)if(!range(c.color[i],0,1))return false;
    return c.type>=0&&c.type<=2&&range(c.intensity,0,100000)&&range(c.range,.001F,100000)
        &&range(c.innerAngle,0,89.8F)&&range(c.outerAngle,.1F,89.9F)&&c.innerAngle<c.outerAngle;
}
}
