#pragma once

#include <Arc/Physics/PhysicsTypes.h>
#include <glm/mat4x4.hpp>
#include <glm/geometric.hpp>
#include <array>
#include <optional>

namespace Arc::Rendering {
struct PhysicsDebugQuad final { std::array<glm::vec3,4> corners; };
struct PhysicsDebugStyle final { glm::vec4 visible,occluded;bool xray=false; };

[[nodiscard]] inline PhysicsDebugStyle physicsDebugStyle(const Physics::DebugLine& line)
{
    if(line.backend!=Scene::PhysicsBackend::Jolt)return {line.color,{},false};
    return {{glm::vec3(line.color),1},{glm::vec3(line.color)*0.35F,0.25F},true};
}

// Clip before expanding in screen space. Every endpoint has the same pixel
// thickness, including perspective segments spanning different camera depths.
[[nodiscard]] inline std::optional<PhysicsDebugQuad> buildPhysicsDebugQuad(
    const Physics::DebugLine& line,const glm::mat4& viewProjection,
    const glm::mat4& inverseViewProjection,unsigned width,unsigned height,
    bool homogeneousDepth,float pixelWidth=1.5F)
{
    if(!width||!height||!std::isfinite(pixelWidth)||pixelWidth<=0
        ||!Physics::finiteVector(line.from)||!Physics::finiteVector(line.to))return {};
    auto a=viewProjection*glm::vec4(line.from,1),b=viewProjection*glm::vec4(line.to,1);
    for(int i=0;i<4;++i)if(!std::isfinite(a[i])||!std::isfinite(b[i]))return {};
    const auto clip=[&](float da,float db) {
        if(da<0&&db<0)return false;
        if(da<0||db<0) {
            const auto p=a+(b-a)*(da/(da-db));
            if(da<0)a=p;else b=p;
        }
        return true;
    };
    if(!clip(homogeneousDepth?a.z+a.w:a.z,homogeneousDepth?b.z+b.w:b.z)
        ||!clip(a.w-a.z,b.w-b.z)||a.w<=1e-7F||b.w<=1e-7F)return {};
    const glm::vec2 delta{(b.x/b.w-a.x/a.w)*width,(b.y/b.w-a.y/a.w)*height};
    const float length=glm::length(delta);if(!std::isfinite(length)||length<1e-5F)return {};
    const auto side=glm::vec2(-delta.y,delta.x)/length*glm::vec2(pixelWidth/width,pixelWidth/height);
    const auto offset=[&](glm::vec4 p,float sign){p.x+=sign*side.x*p.w;p.y+=sign*side.y*p.w;return p;};
    const std::array clipCorners{offset(a,-1),offset(b,-1),offset(b,1),offset(a,1)};
    PhysicsDebugQuad result;
    for(unsigned i=0;i<4;++i) {
        const auto p=inverseViewProjection*clipCorners[i];
        if(!std::isfinite(p.w)||std::abs(p.w)<1e-8F)return {};
        result.corners[i]=glm::vec3(p)/p.w;
        if(!Physics::finiteVector(result.corners[i]))return {};
    }
    return result;
}
}
