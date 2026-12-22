#pragma once
#include <Arc/Renderer/EditorMeshGeometry.h>
#include <Arc/Renderer/MeshBounds.h>
#include <Arc/Scene/EditorEntityIcons.h>
#include <functional>

namespace Arc::Rendering
{
// The caller resolves only the current Scene viewport/document and validates
// the mesh binding. No reference to scene data survives this synchronous query.
using MeshLookup=std::function<std::optional<MeshBoundsSnapshot>(Core::Uuid)>;

namespace Picking
{
inline bool eligible(const Scene::Scene& scene,Scene::Entity e,const Scene::ViewportFilter* filter)
{
    return scene.isAlive(e) && (!filter || (filter->visible(e.id) && filter->pickable(e.id)));
}

inline bool intersects(const Assets::ModelBounds& bounds,glm::dvec3 o,glm::dvec3 d,double end)
{
    double start=0;
    for(int i=0;i<3;++i) {
        if(d[i]==0) {
            if(o[i]<bounds.minimum[i] || o[i]>bounds.maximum[i]) return false;
            continue;
        }
        double a=(bounds.minimum[i]-o[i])/d[i],b=(bounds.maximum[i]-o[i])/d[i];
        if(a>b) std::swap(a,b);
        start=std::max(start,a);
        end=std::min(end,b);
        if(start>end) return false;
    }
    return true;
}

inline std::optional<double> distance(const MeshBoundsSnapshot& mesh,const Scene::WorldRay& ray)
{
    if(mesh.skinned) return Assets::intersectModelBounds(mesh.localBounds,mesh.meshToWorld,ray);
    auto geometry=mesh.geometry.lock();
    if(!geometry || !Animation::invertibleAffine(mesh.meshToWorld)) return {};
    const auto inverse=glm::inverse(glm::dmat4(mesh.meshToWorld));
    const glm::dvec3 o(inverse*glm::dvec4(ray.origin,1));
    // Keep the world ray parameter even under mirrored/nonuniform scale.
    const glm::dvec3 d(inverse*glm::dvec4(ray.direction,0));
    double best=std::numeric_limits<double>::infinity();
    if(!intersects(mesh.localBounds,o,d,best)) return {};
    for(std::size_t block=0;block<geometry->blocks.size();++block) {
        if(!intersects(geometry->blocks[block],o,d,best)) continue;
        const auto begin=block*EditorMeshGeometry::blockSize;
        const auto end=std::min(begin+EditorMeshGeometry::blockSize,geometry->indices.size());
        const auto vertex=[&](std::size_t i){return glm::dvec3(geometry->positions[geometry->indices[i]]);};
        for(auto i=begin;i<end;i+=3) {
            if(!mesh.skippedPrimitives.empty() && std::ranges::any_of(mesh.skippedPrimitives,[&](auto slot){
                const auto& starts=geometry->primitiveStarts;
                return slot<starts.size()-1 && i>=starts[slot] && i<starts[slot+1];
            })) continue;
            const auto a=vertex(i),u=vertex(i+1)-a,v=vertex(i+2)-a;
            const auto p=glm::cross(d,v),s=o-a;
            const auto det=glm::dot(u,p);
            if(det==0) continue;
            const auto x=glm::dot(s,p)/det;
            if(x<0 || x>1) continue;
            const auto q=glm::cross(s,u);
            const auto y=glm::dot(d,q)/det;
            if(y<0 || x+y>1) continue;
            const auto t=glm::dot(v,q)/det;
            if(t>=0 && t<best) best=t;
        }
    }
    if(!std::isfinite(best)) return {};
    return best;
}

inline std::optional<double> spriteDistance(const Scene::SpriteComponent& sprite,const glm::mat4& world,
    const glm::mat4& view,const Scene::WorldRay& ray)
{
    if(!Scene::validSprite(sprite)) return {};
    const auto model=Scene::spriteModel(sprite,world,view);
    if(glm::determinant(model)==0 || (sprite.depthMode==1 && !sprite.doubleSided &&
        glm::dot(ray.direction,glm::cross(glm::vec3(model[0]),glm::vec3(model[1])))>=0)) return {};
    const auto inverse=glm::inverse(model);
    const glm::vec3 o(inverse*glm::vec4(ray.origin,1)),d(inverse*glm::vec4(ray.direction,0));
    if(std::abs(d.z)<1e-7F) return {};
    const float t=-o.z/d.z;
    const auto local=o+t*d;
    if(t<0 || std::abs(local.x)>.5F || std::abs(local.y)>.5F) return {};
    return t;
}
}

// point in top-left logical pixels. Only the menu requests ancestor expansion.
inline std::vector<Scene::Entity> editorPickCandidates(const Scene::Scene& scene,
    const Scene::CameraMatrices& camera,Scene::ViewportMetrics viewport,glm::vec2 point,
    const Scene::ViewportFilter* filter,std::span<const Scene::EntityIcon> icons,
    const MeshLookup& lookup,bool includeParents)
{
    const auto ray=Scene::screenToWorldRay(camera,viewport,point);
    if(!ray || point.x<0 || point.y<0 || point.x*viewport.pixelRatio>=viewport.width
        || point.y*viewport.pixelRatio>=viewport.height) return {};
    struct Hit { Scene::Entity entity; double distance; bool overlay; int layer; };
    std::vector<Hit> hits;
    const auto transforms=scene.synchronizeWorldTransforms(Scene::Scene::WorldTransformUpdate::ReuseUnchanged);
    for(auto e:scene.borrowEntities()) {
        if(!Picking::eligible(scene,e,filter)) continue;
        const auto add=[&](std::optional<double> t,bool overlay=false,int layer=0) {
            if(!t || !std::isfinite(*t)) return;
            const auto p=Scene::worldToScreen(camera,viewport,ray->origin+ray->direction*float(*t));
            if(p && p->z>=0 && p->z<=1) hits.push_back({e,*t,overlay,layer});
        };
        if(scene.hasComponent<Scene::SpriteComponent>(e)) {
            const auto& sprite=scene.getComponent<Scene::SpriteComponent>(e);
            add(Picking::spriteDistance(sprite,transforms.matrix(e),camera.view,*ray),sprite.depthMode==0,sprite.layer);
        }
        if(lookup && scene.hasComponent<Scene::MeshRendererComponent>(e)
            && scene.getComponent<Scene::MeshRendererComponent>(e).enabled)
            if(auto mesh=lookup(e.id)) add(Picking::distance(*mesh,*ray));
    }
    std::sort(hits.begin(),hits.end(),[](const Hit& a,const Hit& b) {
        if(a.overlay!=b.overlay) return a.overlay;
        if(a.overlay) return a.layer!=b.layer ? a.layer>b.layer : a.entity.id>b.entity.id;
        return a.distance!=b.distance ? a.distance<b.distance : a.entity.id<b.entity.id;
    });
    std::vector<Scene::Entity> result;
    std::unordered_set<Core::Uuid> seen;
    const auto append=[&](Scene::Entity e){
        if(Picking::eligible(scene,e,filter) && seen.insert(e.id).second) result.push_back(e);
    };
    const auto markers=[&](bool origins){
        for(auto it=icons.rbegin();it!=icons.rend();++it)
            if((it->kind==Scene::EntityIconKind::Origin)==origins && Scene::editorIconContains(*it,point)
                && (!filter || !origins || filter->hit(it->entity.id,Scene::ViewportHelper::Origin))) append(it->entity);
    };
    markers(false);
    for(const auto& hit:hits) append(hit.entity);
    markers(true);
    if(includeParents && !result.empty()) {
        auto direct=std::move(result);
        result.clear();
        seen.clear();
        auto e=direct.front();
        std::unordered_set<Core::Uuid> chain;
        while(scene.isAlive(e) && chain.insert(e.id).second) {
            append(e);
            const auto parent=scene.getComponent<Scene::TransformComponent>(e).parent;
            if(!parent) break;
            e={*parent};
        }
        for(auto hit:direct) append(hit);
    }
    return result;
}

inline std::optional<Assets::ModelBounds> editorPreviewBounds(const Scene::Scene& scene,Scene::Entity target,
    const Scene::ViewportFilter* filter,const MeshLookup& lookup)
{
    if(!Picking::eligible(scene,target,filter)) return {};
    std::optional<Assets::ModelBounds> result;
    const auto extend=[&](const Assets::ModelBounds& b) {
        if(!result) result=b;
        result->minimum=glm::min(result->minimum,b.minimum);
        result->maximum=glm::max(result->maximum,b.maximum);
    };
    const auto transforms=scene.synchronizeWorldTransforms(Scene::Scene::WorldTransformUpdate::ReuseUnchanged);
    const auto entities=scene.borrowEntities();
    for(auto e:entities) {
        if(!Picking::eligible(scene,e,filter)) continue;
        auto cursor=e;
        for(std::size_t i=0;i<entities.size() && cursor!=target;++i) {
            const auto parent=scene.getComponent<Scene::TransformComponent>(cursor).parent;
            if(!parent || !scene.isAlive({*parent})) break;
            cursor={*parent};
        }
        if(cursor!=target) continue;
        if(lookup && scene.hasComponent<Scene::MeshRendererComponent>(e)
            && scene.getComponent<Scene::MeshRendererComponent>(e).enabled)
            if(auto mesh=lookup(e.id);mesh && (mesh->skinned || !mesh->geometry.expired())) extend(mesh->worldBounds);
        if(scene.hasComponent<Scene::SpriteComponent>(e)) {
            const auto& sprite=scene.getComponent<Scene::SpriteComponent>(e);
            const glm::vec3 half(glm::abs(sprite.size)*.5F,0);
            if(auto b=transformedMeshBounds({-half,half},transforms.matrix(e))) extend(*b);
        }
    }
    return result;
}
}
