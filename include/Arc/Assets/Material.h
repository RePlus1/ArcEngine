#pragma once
#include <Arc/Core/SurfaceMaterial.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Scene/Scene.h>
#include <filesystem>
#include <map>
#include <set>

namespace Arc::Assets
{
std::optional<Core::SurfaceMaterial> loadMaterial(const std::filesystem::path&,std::string& error);
struct SceneMaterialResources
{
    std::map<Core::Uuid,Core::SurfaceMaterial> materials;
    std::set<Core::Uuid> textures, modelMaterials;
};
// Read-only project-scoped resolution. No imports, GPU work or registry writes.
std::optional<SceneMaterialResources> resolveSceneMaterials(const Scene::Scene&,
    const std::filesystem::path& assets,const AssetRegistry&,std::string& error);
template<class Visitor>
void visitMaterialBindings(const Scene::Scene& scene, Scene::Entity entity, Visitor visit)
{
    if(scene.hasComponent<Scene::SpriteComponent>(entity))
        visit(scene.getComponent<Scene::SpriteComponent>(entity).material);
    if(scene.hasComponent<Scene::MeshRendererComponent>(entity)) {
        const auto& mesh=scene.getComponent<Scene::MeshRendererComponent>(entity);
        visit(mesh.legacyDefault);
        for(auto id:mesh.materials) if(id.isValid()) visit(Scene::MaterialBinding{id,{}});
        for(const auto& [slot,parameters]:mesh.overrides) visit(Scene::MaterialBinding{{},parameters});
    }
}
inline std::set<Core::Uuid> materialDependencies(const Scene::Scene& scene, Scene::Entity entity)
{
    std::set<Core::Uuid> ids;
    visitMaterialBindings(scene,entity,[&](const Scene::MaterialBinding& binding){
        if(binding.materialAsset.isValid())ids.insert(binding.materialAsset);
        for(auto id:Core::surfaceTextures(binding.parameters.apply({})))if(id.isValid())ids.insert(id);
    });
    return ids;
}
}
