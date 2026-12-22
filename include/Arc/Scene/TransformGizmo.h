#pragma once
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <vector>
#include <optional>
#include <array>
#include <span>
#include <limits>

namespace Arc::Scene
{
enum class GizmoPart : int { None = -1, AxisX = 0, AxisY = 1, AxisZ = 2, PlaneXY = 3, PlaneYZ = 4, PlaneXZ = 5, Center = 6 };
struct GizmoSegment final {glm::vec3 from,to;int axis;float thickness;};
// Orthographic callers (drawing and picking) pass the same visible world height.
// Omitted height retains the existing perspective sizing contract.
[[nodiscard]] inline float gizmoLength(glm::vec3 origin,glm::vec3 eye,std::optional<float> orthographicHeight = {})
{
    if(orthographicHeight)return std::isfinite(*orthographicHeight)&&*orthographicHeight>0?*orthographicHeight*.12F:0;
    return std::clamp(glm::length(origin-eye)*0.12F,0.2F,100.0F);
}
[[nodiscard]] inline glm::vec3 gizmoDirection(const glm::mat4& world,int axis,int tool,std::optional<bool> local = {})
{
    glm::vec3 direction(0);direction[axis]=1;
    if(local.value_or(tool!=0)&&glm::length(glm::vec3(world[axis]))>1e-6F)direction=glm::normalize(glm::vec3(world[axis]));
    return direction;
}
// Shared by drawing and picking: the handle a user sees is the handle they grab.
[[nodiscard]] inline std::vector<GizmoSegment> transformGizmoSegments(const glm::mat4& world,glm::vec3 eye,int tool,std::optional<bool> local = {},std::optional<float> orthographicHeight = {})
{
    const auto origin=glm::vec3(world[3]);const float length=gizmoLength(origin,eye,orthographicHeight);
    std::vector<GizmoSegment> result;result.reserve(tool==1?192:12);
    if(!std::isfinite(length)||length<=0)return result;
    for(int i=0;i<3;++i) {
        const auto axis=gizmoDirection(world,i,tool,local);
        auto side=glm::cross(axis,eye-origin);
        if(glm::length(side)<1e-6F)side=glm::cross(axis,glm::vec3(.7F,.3F,.2F));
        side=glm::normalize(side);
        if(tool==1) {
            const auto second=glm::normalize(glm::cross(axis,side));
            for(int j=0;j<64;++j){const float a=j*6.283185307F/64,b=(j+1)*6.283185307F/64;
                result.push_back({origin+(side*std::cos(a)+second*std::sin(a))*length*.85F,
                    origin+(side*std::cos(b)+second*std::sin(b))*length*.85F,i,length*.025F});}
        } else {
            result.push_back({origin+axis*length*.12F,origin+axis*length,i,length*.025F});
            if(tool==0) {
                result.push_back({origin+axis*length,origin+axis*length*.76F+side*length*.10F,i,length*.035F});
                result.push_back({origin+axis*length,origin+axis*length*.76F-side*length*.10F,i,length*.035F});
            } else result.push_back({origin+axis*length*.91F,origin+axis*length*1.04F,i,length*.14F});
        }
    }
    return result;
}
}

#include <Arc/Scene/TransformGizmoGeometry.inl>
