#pragma once
#include <Arc/Scene/Scene.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_set>
#include <map>

namespace Arc::Scene
{
enum class EntityIconKind { Camera, DirectionalLight, PointLight, SpotLight, Origin };
struct EntityIcon final {
    Entity entity;
    EntityIconKind kind{};
    glm::vec4 rect{0}; // logical pixels: left, top, width, height
    float depth=0;
    bool primary=false, selected=false, enabled=true;
    bool pickable=true;
    glm::vec4 tint{1};
};
// Shared by drawing and picking. MeshRenderer presence never suppresses an icon.
inline std::vector<EntityIcon> editorEntityIcons(const Scene& scene, const CameraMatrices& camera,
    ViewportMetrics viewport, Core::Uuid selected={}, float size=32, bool visible=true,
    const ViewportFilter* filter=nullptr, std::span<const Core::Uuid> selection={},
    Core::Uuid preview={}, glm::vec4 accent={.25F,.64F,1.F,1.F})
{
    std::vector<EntityIcon> result;
    if (!visible || !std::isfinite(size) || size<=0 || size>256 || viewport.width<=0 || viewport.height<=0
        || !std::isfinite(viewport.pixelRatio) || viewport.pixelRatio<=0) return result;
    const std::unordered_set<Core::Uuid> highlights(selection.begin(),selection.end());
    const auto transforms=scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
    for (const auto entity:scene.borrowEntities()) {
        const bool cameraEntity=scene.hasComponent<CameraComponent>(entity);
        const bool lightEntity=scene.hasComponent<LightComponent>(entity);
        const bool hasCamera=cameraEntity && (!filter || filter->show(entity.id,ViewportHelper::CameraIcon));
        const bool hasLight=lightEntity && (!filter || filter->show(entity.id,ViewportHelper::LightIcon));
        const bool highlighted=entity.id==selected || entity.id==preview || highlights.contains(entity.id);
        const bool origin=filter && filter->visible(entity.id) && !cameraEntity && !lightEntity &&
            !scene.hasComponent<MeshRendererComponent>(entity) && !scene.hasComponent<SpriteComponent>(entity) &&
            (highlighted || filter->show(entity.id,ViewportHelper::Origin));
        if (!hasCamera && !hasLight && !origin) continue;
        const auto screen=worldToScreen(camera,viewport,glm::vec3(transforms.matrix(entity)[3]));
        if (!screen || screen->z<0 || screen->z>1) continue;
        const auto append=[&](EntityIconKind kind,float offset,bool primary,bool enabled) {
            const float side=origin?12.F:size;
            const glm::vec4 rect(screen->x+offset-side*.5F,screen->y-side*.5F,side,side);
            if (rect.x+side<0 || rect.y+side<0 || rect.x>viewport.width/viewport.pixelRatio || rect.y>viewport.height/viewport.pixelRatio) return;
            result.push_back({entity,kind,rect,screen->z,primary,origin?highlighted:(entity.id==selected || entity.id==preview),enabled,
                !filter || (origin ? filter->hit(entity.id,ViewportHelper::Origin) : filter->pickable(entity.id)),
                highlighted ? accent : glm::vec4(glm::vec3(accent),accent.a*.55F)});
        };
        if (origin) append(EntityIconKind::Origin,0,false,true);
        if (hasCamera) append(EntityIconKind::Camera,hasLight?-size*.55F:0,scene.getComponent<CameraComponent>(entity).primary,true);
        if (hasLight) { const auto& light=scene.getComponent<LightComponent>(entity);
            append(light.type==0?EntityIconKind::DirectionalLight:light.type==1?EntityIconKind::PointLight:EntityIconKind::SpotLight,
                hasCamera?size*.55F:0,false,light.enabled); }
    }
    // Far first for alpha compositing; reverse traversal picks the visible topmost icon.
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b) {
        if ((a.kind==EntityIconKind::Origin)!=(b.kind==EntityIconKind::Origin)) return a.kind==EntityIconKind::Origin;
        if(a.depth!=b.depth)return a.depth>b.depth;
        if(a.entity.id!=b.entity.id)return a.entity.id<b.entity.id;
        return a.kind<b.kind;
    });
    return result;
}
// Collapse only the render list. Picking retains every overlapping entity.
inline void mergeEditorOrigins(std::vector<EntityIcon>& icons)
{
    std::map<std::pair<long,long>,std::size_t> originSlots;
    std::size_t count=0;
    for (const auto& icon:icons) {
        if (icon.kind==EntityIconKind::Origin) {
            const auto key=std::pair{std::lround(icon.rect.x*4),std::lround(icon.rect.y*4)};
            auto [it,added]=originSlots.emplace(key,count);
            if (!added) {
                if (icon.selected || !icons[it->second].selected) icons[it->second]=icon;
                continue;
            }
        }
        icons[count++]=icon;
    }
    icons.resize(count);
}
inline bool editorIconContains(const EntityIcon& icon,glm::vec2 point)
{
    const auto half=glm::vec2(icon.rect.z,icon.rect.w)*.5F;
    const auto d=glm::abs(point-glm::vec2(icon.rect)-half);
    return icon.pickable && (icon.kind==EntityIconKind::Origin ? d.x+d.y<=half.x : d.x<=half.x && d.y<=half.y);
}
inline std::optional<Entity> pickEditorEntityIcon(std::span<const EntityIcon> icons,glm::vec2 point)
{
    if(!std::isfinite(point.x)||!std::isfinite(point.y))return {};
    for(auto it=icons.rbegin();it!=icons.rend();++it)
        if(editorIconContains(*it,point))return it->entity;
    return {};
}
// Logical pixels, same left/top/width/height convention as EntityIcon::rect.
inline std::vector<Entity> editorIconsInRect(std::span<const EntityIcon> icons, glm::vec4 rect)
{
    std::vector<Entity> result;
    if (!(rect.z>0 && rect.w>0)) return result;
    for (const auto& icon:icons) {
        const auto& r=icon.rect;
        const auto center=glm::vec2(r)+.5F*glm::vec2(r.z,r.w);
        if (icon.kind==EntityIconKind::Origin && !editorIconContains(icon,
            glm::clamp(center,glm::vec2(rect),glm::vec2(rect)+glm::vec2(rect.z,rect.w)))) continue;
        if (icon.pickable && r.x<=rect.x+rect.z && r.y<=rect.y+rect.w &&
            r.x+r.z>=rect.x && r.y+r.w>=rect.y &&
            (result.empty() || result.back()!=icon.entity)) result.push_back(icon.entity);
    }
    return result;
}
struct EntityIconLine final { glm::vec3 a,b; };
inline std::vector<EntityIconLine> editorLightRange(const LightComponent& light,const glm::mat4& world)
{
    if (!validLight(light)) return {};
    const glm::vec3 center(world[3]);
    const glm::vec3 axis=-glm::vec3(world[2]);
    if (light.type!=1 && !(glm::length(axis)>1.e-7F)) return {};
    std::vector<EntityIconLine> lines;
    if (light.type==0) {
        // Directional lights have no finite range.
        lines.push_back({center,center+glm::normalize(axis)});
        return lines;
    }
    const auto circle=[&](glm::vec3 origin,glm::vec3 x,glm::vec3 y,bool spokes) {
        constexpr int steps=48;
        auto last=origin+x;
        for (int i=1;i<=steps;++i) {
            const float angle=glm::radians(i*360.F/steps);
            const auto p=origin+x*std::cos(angle)+y*std::sin(angle);
            lines.push_back({last,p});
            if (spokes && i%(steps/4)==0) lines.push_back({center,p});
            last=p;
        }
    };
    if (light.type==1) {
        const glm::mat3 basis(light.range);
        for (int i=0;i<3;++i) circle(center,basis[i],basis[(i+1)%3],false);
    } else {
        const auto dir=glm::normalize(axis);
        const auto up=std::abs(dir.y)>.99F?glm::vec3(1,0,0):glm::vec3(0,1,0);
        const auto right=glm::normalize(glm::cross(dir,up));
        const auto angle=glm::radians(light.outerAngle);
        const float radius=light.range*std::sin(angle);
        circle(center+dir*(light.range*std::cos(angle)),right*radius,glm::cross(right,dir)*radius,true);
    }
    return lines;
}
inline std::vector<EntityIconLine> editorCameraFrustum(const CameraComponent& camera,const glm::mat4& world,
    float aspect,bool spatial=true)
{
    std::vector<EntityIconLine> lines;
    if(!validCamera(camera)||!std::isfinite(aspect)||aspect<=0)return lines;
    for(int c=0;c<4;++c)for(int r=0;r<4;++r)if(!std::isfinite(world[c][r]))return lines;
    std::array<glm::vec3,8> corners;
    for(unsigned end=0;end<2;++end) {
        const float distance=end?camera.farPlane:camera.nearPlane;
        const float half=camera.projectionMode==1?std::tan(camera.verticalFovRadians*.5F)*distance:camera.orthographicHeight*.5F;
        for(unsigned i=0;i<4;++i)corners[end*4+i]=glm::vec3(world*glm::vec4(i&1?half*aspect:-half*aspect,i&2?half:-half,spatial?-distance:0,1));
    }
    constexpr unsigned edges[][2]={{0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},{0,4},{1,5},{2,6},{3,7}};
    for(unsigned i=0;i<(spatial?12U:4U);++i)lines.push_back({corners[edges[i][0]],corners[edges[i][1]]});
    return lines;
}
}
