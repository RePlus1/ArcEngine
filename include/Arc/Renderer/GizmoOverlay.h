#pragma once
#include <Arc/Renderer/Renderer.h>
#include <Arc/Scene/TransformGizmo.h>

namespace Arc::Rendering {
[[nodiscard]] inline Scene::GizmoPart effectiveGizmoActivePart(const EditorSceneView& view) {
    const int part=view.gizmoActivePart==-1?view.gizmoAxis:view.gizmoActivePart;
    return part>=0&&part<=6?static_cast<Scene::GizmoPart>(part):Scene::GizmoPart::None;
}
[[nodiscard]] inline glm::vec4 gizmoPartColor(const Scene::GizmoTriangle& triangle,Scene::GizmoPart hovered,Scene::GizmoPart active) {
    using Scene::GizmoPart;
    constexpr std::array<glm::vec4,3> palette{{{229/255.F,57/255.F,53/255.F,1},{67/255.F,160/255.F,71/255.F,1},{30/255.F,136/255.F,229/255.F,1}}};
    const auto selected=active!=GizmoPart::None?active:hovered;
    bool highlight=triangle.part==selected;
    const auto pair=Scene::gizmoPartAxes(selected);
    if(static_cast<int>(triangle.part)>=0&&static_cast<int>(triangle.part)<3&&pair[1]>=0)
        highlight=static_cast<int>(triangle.part)==pair[0]||static_cast<int>(triangle.part)==pair[1];
    glm::vec4 color=triangle.colorAxis>=0&&triangle.colorAxis<3?palette[triangle.colorAxis]:glm::vec4(236/255.F,239/255.F,241/255.F,1);
    if(highlight||triangle.colorAxis==-2)color={1,213/255.F,79/255.F,1};
    color.a=triangle.opacity;
    if(active!=GizmoPart::None&&!highlight)color.a*=.35F;
    if(triangle.shaded) {
        const auto normal=glm::cross(triangle.b-triangle.a,triangle.c-triangle.a);
        const float size=glm::length(normal);
        if(size>0)color=glm::vec4(glm::vec3(color)*(.72F+.28F*std::clamp(glm::dot(normal/size,glm::normalize(glm::vec3(.35F,.8F,.5F))),0.F,1.F)),color.a);
    }
    return color;
}
[[nodiscard]] inline std::vector<OverlayTriangle> buildGizmoOverlayTriangles(std::span<const Scene::GizmoTriangle> geometry,
    Scene::GizmoPart hovered,Scene::GizmoPart active,const glm::mat4& viewMatrix) {
    std::vector<const Scene::GizmoTriangle*> sorted;sorted.reserve(geometry.size());
    for(const auto& triangle:geometry)sorted.push_back(&triangle);
    // Painter's order preserves solid shape readability without writing scene depth.
    std::stable_sort(sorted.begin(),sorted.end(),[&](const auto* a,const auto* b){
        const bool ac=a->part==Scene::GizmoPart::Center,bc=b->part==Scene::GizmoPart::Center;
        if(ac!=bc)return !ac; // Centre drawn last, matching centre-first picking.
        return (viewMatrix*glm::vec4((a->a+a->b+a->c)/3.F,1)).z<(viewMatrix*glm::vec4((b->a+b->b+b->c)/3.F,1)).z;
    });
    std::vector<OverlayTriangle> result;result.reserve(sorted.size());
    for(const auto* t:sorted)result.push_back({t->a,t->b,t->c,gizmoPartColor(*t,hovered,active)});
    return result;
}
struct OverlayVertex final {float x,y,z,u,v;std::uint32_t color;};
inline constexpr std::size_t maximumOverlayTrianglesPerBatch=16384;
// The shared, tested upload path; no indices or 16-bit vertex addressing limits.
[[nodiscard]] inline std::vector<OverlayVertex> buildOverlayTriangleVertices(std::span<const OverlayTriangle> triangles) {
    std::vector<OverlayVertex> result;result.reserve(triangles.size()*3);
    for(const auto& t:triangles) {
        if(!Scene::GizmoGeometryDetail::finite(t.a)||!Scene::GizmoGeometryDetail::finite(t.b)||!Scene::GizmoGeometryDetail::finite(t.c))continue;
        if(!std::isfinite(t.color.r)||!std::isfinite(t.color.g)||!std::isfinite(t.color.b)||!std::isfinite(t.color.a)||t.color.a<=0)continue;
        const auto area=glm::cross(t.b-t.a,t.c-t.a);if(glm::dot(area,area)<=0)continue;
        const auto color=glm::clamp(t.color,glm::vec4(0),glm::vec4(1));
        const auto channel=[](float value){return static_cast<std::uint32_t>(value*255+.5F);};
        const auto packed=channel(color.r)|(channel(color.g)<<8)|(channel(color.b)<<16)|(channel(color.a)<<24);
        for(auto p:{t.a,t.b,t.c})result.push_back({p.x,p.y,p.z,0,0,packed});
    }
    return result;
}
} // namespace Arc::Rendering
