#pragma once

#include <Arc/Scene/Components.h>
#include <glm/mat4x4.hpp>
#include <glm/geometric.hpp>
#include <glm/common.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Arc::Rendering {
struct EditorGridVertex { glm::vec3 position; glm::vec4 color; };
struct EditorGroundGrid {
    std::vector<EditorGridVertex> vertices;
    std::vector<std::uint16_t> indices;
    float spacing=1;
};

// Editor decoration on y=0. Geometry is bounded independently of camera distance.
// Colors live in the renderer, rather than in Qt's widget theme or scene assets.
[[nodiscard]] inline EditorGroundGrid buildEditorGroundGrid(
    const glm::mat4& cameraWorld, const Scene::CameraComponent& camera,
    std::uint32_t viewportHeight,float aspectRatio=1)
{
    EditorGroundGrid mesh;
    if(!viewportHeight || !Scene::validCamera(camera)||!std::isfinite(aspectRatio)||aspectRatio<=0)return mesh;
    for(int c=0;c<4;++c)for(int r=0;r<4;++r)if(!std::isfinite(cameraWorld[c][r]))return mesh;
    const glm::vec3 eye(cameraWorld[3]);
    if(glm::length(glm::vec3(cameraWorld[2]))<1e-6F ||
        std::max({std::abs(eye.x),std::abs(eye.y),std::abs(eye.z)})>1e8F)return mesh;
    const auto forward=-glm::normalize(glm::vec3(cameraWorld[2]));
    const bool orthographic=camera.projectionMode==0;
    float scale=std::max({1.0F,std::abs(eye.y)*0.1F,
        std::max(std::abs(eye.x),std::abs(eye.z))*1e-6F});
    constexpr int cells=40, subdivisions=8;
    glm::vec2 focus{eye.x,eye.z};
    if(orthographic) {
        const auto right=glm::vec3(cameraWorld[0]),up=glm::vec3(cameraWorld[1]);
        if(glm::length(right)<1e-6F||glm::length(up)<1e-6F)return mesh;
        const float halfHeight=camera.orthographicHeight*.5F,halfWidth=halfHeight*aspectRatio;
        glm::vec2 extent=glm::abs(glm::vec2(right.x,right.z))*halfWidth+glm::abs(glm::vec2(up.x,up.z))*halfHeight;
        float distance=std::clamp(camera.orthographicHeight,camera.nearPlane,camera.farPlane);
        if(std::abs(forward.y)>1e-4F) {
            distance=std::clamp(-eye.y/forward.y,camera.nearPlane,camera.farPlane);
            const auto horizontal=right-forward*(right.y/forward.y),vertical=up-forward*(up.y/forward.y);
            extent=glm::abs(glm::vec2(horizontal.x,horizontal.z))*halfWidth+glm::abs(glm::vec2(vertical.x,vertical.z))*halfHeight;
        } else extent+=glm::abs(glm::vec2(forward.x,forward.z))*(camera.farPlane-camera.nearPlane);
        focus+=glm::vec2(forward.x,forward.z)*distance;
        const float spanLimit=camera.orthographicHeight*std::max(1.0F,aspectRatio)+(camera.farPlane-camera.nearPlane);
        const float visibleRadius=std::min(std::hypot(extent.x,extent.y),spanLimit);
        scale=std::max({1e-6F,visibleRadius/(cells*.55F),std::max(std::abs(focus.x),std::abs(focus.y))*1e-6F});
    }
    if(!std::isfinite(scale)||scale<=0||!std::isfinite(focus.x)||!std::isfinite(focus.y))return mesh;
    mesh.spacing=std::pow(10.0F,orthographic?std::ceil(std::log10(scale)):std::floor(std::log10(scale)));
    const float blend=orthographic?0:std::clamp(std::log10(scale/mesh.spacing),0.0F,1.0F);
    const float radius=orthographic?mesh.spacing*cells:std::min(mesh.spacing*cells,camera.farPlane*0.45F);
    if(radius<mesh.spacing || !std::isfinite(radius))return mesh;
    const glm::vec2 center{std::floor(focus.x/mesh.spacing)*mesh.spacing,
                           std::floor(focus.y/mesh.spacing)*mesh.spacing};
    const float pixelScale=orthographic?camera.orthographicHeight/viewportHeight:2*std::tan(camera.verticalFovRadians*0.5F)/viewportHeight;
    mesh.vertices.reserve(5200);mesh.indices.reserve(7800);
    const auto opacity=[&](glm::vec3 p) {
        const float t=std::clamp((glm::length(glm::vec2(p.x,p.z)-focus)/radius-0.55F)/0.45F,0.0F,1.0F);
        return 1-t*t*(3-2*t);
    };
    const auto line=[&](glm::vec3 start,glm::vec3 end,glm::vec4 color,float pixels) {
        const auto direction=glm::normalize(end-start);
        const auto side=glm::vec3(-direction.z,0,direction.x);
        for(int i=0;i<subdivisions;++i) {
            const auto a=glm::mix(start,end,float(i)/subdivisions);
            const auto b=glm::mix(start,end,float(i+1)/subdivisions);
            const float da=glm::dot(a-eye,forward),db=glm::dot(b-eye,forward);
            if(std::max(da,db)<camera.nearPlane)continue;
            if(orthographic&&std::min(da,db)>camera.farPlane)continue;
            auto ca=color,cb=color;ca.a*=opacity(a);cb.a*=opacity(b);
            if(std::max(ca.a,cb.a)<0.002F)continue;
            const auto wa=side*std::min(mesh.spacing*.08F,(orthographic?1:std::max(da,camera.nearPlane))*pixelScale*pixels)*.5F;
            const auto wb=side*std::min(mesh.spacing*.08F,(orthographic?1:std::max(db,camera.nearPlane))*pixelScale*pixels)*.5F;
            const auto first=static_cast<std::uint16_t>(mesh.vertices.size());
            mesh.vertices.insert(mesh.vertices.end(),{{a-wa,ca},{b-wb,cb},{b+wb,cb},{a+wa,ca}});
            for(auto offset:{0,1,2,0,2,3})mesh.indices.push_back(static_cast<std::uint16_t>(first+offset));
        }
    };
    for(int axis=0;axis<2;++axis)for(int i=-cells;i<=cells;++i) {
        const float coordinate=center[axis]+i*mesh.spacing;
        if(std::abs(coordinate)<mesh.spacing*.001F)continue; // Draw origin axes once, below.
        const bool major=std::abs(std::remainder(coordinate,mesh.spacing*10))<mesh.spacing*.01F;
        const float alpha=major?(.48F-.18F*blend):(.30F*(1-blend));
        const glm::vec4 color{.43F,.46F,.50F,alpha};
        if(axis==0)line({coordinate,0,center.y-radius},{coordinate,0,center.y+radius},color,major?1.4F:1.0F);
        else line({center.x-radius,0,coordinate},{center.x+radius,0,coordinate},color,major?1.4F:1.0F);
    }
    if(std::abs(center.y)<radius)line({center.x-radius,0,0},{center.x+radius,0,0},{.85F,.22F,.20F,.78F},1.8F);
    if(std::abs(center.x)<radius)line({0,0,center.y-radius},{0,0,center.y+radius},{.22F,.45F,.90F,.78F},1.8F);
    return mesh;
}
} // namespace Arc::Rendering
