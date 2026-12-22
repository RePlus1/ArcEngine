#include <Arc/Assets/Material.h>
#include "IblStorage.h"
#include <Arc/Assets/BuiltinPrimitives.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <fstream>

namespace Arc::Assets
{
std::optional<Core::SurfaceMaterial> loadMaterial(const std::filesystem::path& path,std::string& error)
{
    std::error_code ec;const auto size=std::filesystem::file_size(path,ec);
    if(ec||size>32768){error="MATERIAL_FILE_INVALID: missing or exceeds 32 KiB";return {};}
    std::ifstream input(path,std::ios::binary);const std::string text(std::istreambuf_iterator<char>{input},{});
    if(!input||text.size()>32768){error="MATERIAL_READ_FAILED";return {};}
    return Core::parseSurfaceMaterial(text,error);
}
std::optional<SceneMaterialResources> resolveSceneMaterials(const Scene::Scene& scene,
    const std::filesystem::path& assets,const AssetRegistry& registry,std::string& error)
{
    try {
        SceneMaterialResources result;std::set<Core::Uuid> references;
        if (const auto id=scene.environmentSettings().ibl.texture; id.isValid()) {
            if (!registry.isValidReference(id, AssetType::Texture))
                throw std::runtime_error("IBL_TEXTURE_INVALID: "+id.toString());
            IblStorage::observe(assets,*registry.find(id));
            result.textures.insert(id);
        }
        // Player, editor and package validation share this texture set. Retain disabled sky drafts.
        if (const auto sky = scene.environmentSettings().sky.texture; sky.isValid()) {
            if (!registry.isValidReference(sky, AssetType::Texture))
                throw std::runtime_error("SKY_TEXTURE_INVALID: " + sky.toString());
            IblStorage::observe(assets,*registry.find(sky));
            result.textures.insert(sky);
        }
        for(auto entity:scene.borrowEntities()) {
            if(scene.hasComponent<Scene::MeshRendererComponent>(entity)
                && !Scene::validMeshRenderer(scene.getComponent<Scene::MeshRendererComponent>(entity)))
                throw std::runtime_error("MATERIAL_SLOT_INVALID");
            visitMaterialBindings(scene,entity,[&](const Scene::MaterialBinding& binding) {
                if(!binding.parameters.valid())throw std::runtime_error("MATERIAL_PARAMETERS_INVALID");
                if(binding.materialAsset.isValid())references.insert(binding.materialAsset);
                for(auto id:Core::surfaceTextures(binding.parameters.apply({})))if(id.isValid())result.textures.insert(id);
            });
        }
        const auto root=std::filesystem::canonical(assets);
        for(auto id:references) {
            if(id==builtinPrimitiveMaterialId()){result.modelMaterials.insert(id);continue;}
            const auto* record=registry.find(id);
            if(!record||record->type!=AssetType::Material||record->status==AssetImportStatus::Missing||record->status==AssetImportStatus::Failed)
                throw std::runtime_error("MATERIAL_RESOURCE_MISSING: "+id.toString());
            if(record->importer!="MaterialImporter"){result.modelMaterials.insert(id);continue;}
            if(record->importerVersion!=1)throw std::runtime_error("MATERIAL_IMPORTER_VERSION_UNSUPPORTED");
            const auto path=std::filesystem::canonical(root/record->relativePath);const auto relative=path.lexically_relative(root);
            if(relative.empty()||relative.is_absolute()||*relative.begin()=="..")throw std::runtime_error("MATERIAL_PATH_OUTSIDE_PROJECT");
            const auto meta=AssetMetadataSerializer::load(AssetMetadataSerializer::metaPathFor(path));
            if(!meta||meta.metadata->id!=id||meta.metadata->type!=AssetType::Material||meta.metadata->importer!="MaterialImporter")
                throw std::runtime_error("MATERIAL_IDENTITY_CHANGED");
            auto material=loadMaterial(path,error);if(!material)return {};
            for(auto texture:Core::surfaceTextures(*material))if(texture.isValid())result.textures.insert(texture);
            result.materials.emplace(id,std::move(*material));
        }
        for(auto id:result.textures) {
            const auto* texture=registry.find(id);
            if(!texture||texture->type!=AssetType::Texture||texture->status==AssetImportStatus::Missing||texture->status==AssetImportStatus::Failed)
                throw std::runtime_error("MATERIAL_TEXTURE_MISSING: "+id.toString());
        }
        error.clear();return result;
    }catch(const std::exception& e){error=e.what();return {};}
}
}
