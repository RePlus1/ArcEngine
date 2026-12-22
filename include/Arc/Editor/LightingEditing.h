#pragma once
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/EditorCommand.h>
#include <Arc/Assets/Material.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Renderer/LightingFrame.h>
#include <fstream>
#include <array>

namespace Arc::Editor
{
enum class MaterialTarget { Mesh, Sprite };

class SetMaterialBindingCommand final : public IEditorCommand
{
public:
    SetMaterialBindingCommand(Scene::Entity entity, MaterialTarget target, std::size_t slot,
        Scene::MaterialBinding value, std::shared_ptr<std::string> error = {})
        : entity_(entity), target_(target), slot_(slot), after_(value), error_(std::move(error)) {}
    std::string_view label() const noexcept override { return "Edit Renderer Material"; }
    bool execute(EditorServices& services) override
    {
        if(!services.isEditing() || !after_.parameters.valid()) return fail("MATERIAL_PARAMETERS_INVALID");
        after_=canonical(after_);
        auto& scene=services.editScene();
        auto current=read(scene);
        if(!current || (before_ && *current!=*before_))return fail("MATERIAL_TARGET_CHANGED");
        auto candidate=scene;
        write(candidate,after_);
        if(services.projectContext() && services.projectAssets()) {
            std::string reason;
            if(!Assets::resolveSceneMaterials(candidate,services.projectContext()->assetsPath(),
                *services.projectAssets(),reason))return fail(reason);
        } else {
            if(after_.materialAsset.isValid() && after_.materialAsset!=current->materialAsset)
                return fail("MATERIAL_PROJECT_REQUIRED");
            for(auto id:Core::surfaceTextures(after_.parameters.apply({})))
                if(id.isValid())return fail("MATERIAL_PROJECT_REQUIRED");
        }
        before_=*current;
        write(scene,after_);
        if(error_)error_->clear();
        return true;
    }
    bool undo(EditorServices& services) override
    {
        if(!before_ || !services.isEditing() || read(services.editScene())!=after_)return false;
        write(services.editScene(),*before_);
        return true;
    }
private:
    // Match scene persistence and the empty slot returned after the last override is removed.
    static Scene::MaterialBinding canonical(Scene::MaterialBinding binding)
    {
        binding.parameters.values=binding.parameters.apply({});
        return binding;
    }
    bool fail(std::string reason){if(error_)*error_=std::move(reason);return false;}
    std::optional<Scene::MaterialBinding> read(const Scene::Scene& scene) const
    {
        if(!scene.isAlive(entity_))return {};
        if(target_==MaterialTarget::Sprite && slot_==0 && scene.hasComponent<Scene::SpriteComponent>(entity_))
            return canonical(scene.getComponent<Scene::SpriteComponent>(entity_).material);
        if(target_==MaterialTarget::Mesh && slot_<1024 && scene.hasComponent<Scene::MeshRendererComponent>(entity_))
            return canonical(scene.getComponent<Scene::MeshRendererComponent>(entity_).binding(slot_));
        return {};
    }
    void write(Scene::Scene& scene,const Scene::MaterialBinding& binding) const
    {
        if(target_==MaterialTarget::Sprite)scene.getComponent<Scene::SpriteComponent>(entity_).material=binding;
        else scene.getComponent<Scene::MeshRendererComponent>(entity_).setBinding(slot_,binding);
    }
    Scene::Entity entity_;
    MaterialTarget target_;
    std::size_t slot_;
    Scene::MaterialBinding after_;
    std::optional<Scene::MaterialBinding> before_;
    std::shared_ptr<std::string> error_;
};

template<class Component>
class SetLightingComponentCommand final : public IEditorCommand
{
    static_assert(std::is_same_v<Component,Scene::LightComponent>);
public:
    SetLightingComponentCommand(Scene::Entity entity,std::optional<Component> value,std::shared_ptr<std::string> error={})
        :entity_(entity),after_(std::move(value)),error_(std::move(error)){}
    std::string_view label()const noexcept override{return "Edit Lighting";}
    bool execute(EditorServices& services)override
    {
        if(!services.isEditing()||!services.editScene().isAlive(entity_))return fail("LIGHTING_CONTEXT_INVALID");
        auto& scene=services.editScene();
        if(prepared_&&read(scene)!=before_)return fail("LIGHTING_TARGET_CHANGED");
        {
            auto candidate=scene;replace(candidate,after_);
            std::string error;
            if(!Rendering::captureLighting(candidate,error))return fail(error);
        }
        if(!prepared_){before_=read(scene);prepared_=true;}
        replace(scene,after_);if(error_)error_->clear();return true;
    }
    bool undo(EditorServices& services)override
    {
        if(!prepared_||!services.isEditing()||!services.editScene().isAlive(entity_)||read(services.editScene())!=after_)return false;
        replace(services.editScene(),before_);return true;
    }
private:
    bool fail(std::string message){if(error_)*error_=std::move(message);return false;}
    std::optional<Component> read(const Scene::Scene& scene)const
    {return scene.hasComponent<Component>(entity_)?std::optional{scene.getComponent<Component>(entity_)}:std::nullopt;}
    void replace(Scene::Scene& scene,const std::optional<Component>& value)
    {
        if(!value){static_cast<void>(scene.removeComponent<Component>(entity_));return;}
        if(scene.hasComponent<Component>(entity_))scene.getComponent<Component>(entity_)=*value;
        else scene.addComponent<Component>(entity_,*value);
    }
    Scene::Entity entity_;std::optional<Component> before_,after_;
    std::shared_ptr<std::string> error_;bool prepared_=false;
};

class EditMaterialCommand final : public IEditorCommand
{
public:
    EditMaterialCommand(const Project::ProjectContext& project,Assets::AssetRegistry& assets,Core::Uuid material,
        Core::Uuid document,std::size_t generation,std::string expectedHash,Core::SurfaceMaterial value,
        std::shared_ptr<std::string> error={})
        :session_(project.sessionId()),assetsRoot_(project.assetsPath()),assets_(assets),id_(material),document_(document),
         generation_(generation),expected_(std::move(expectedHash)),value_(std::move(value)),error_(std::move(error)){}
    std::string_view label()const noexcept override{return "Edit Material";}
    bool execute(EditorServices& services)override
    {
        if(!Core::validSurfaceMaterial(value_))return fail("MATERIAL_PARAMETERS_INVALID");
        if(!context(services))return false;
        for(auto id:Core::surfaceTextures(value_))if(id.isValid()&&!assets_.isValidReference(id,Assets::AssetType::Texture))return fail("MATERIAL_TEXTURE_MISSING");
        if(!prepared_) {
            std::string error;auto current=Assets::loadMaterial(path_,error);if(!current)return fail(error);
            std::ifstream input(path_,std::ios::binary);std::array<char,32769> bytes;
            input.read(bytes.data(),bytes.size());const auto count=input.gcount();
            if(input.bad()||count>32768)return fail("MATERIAL_SOURCE_CHANGED");
            before_.assign(bytes.data(),static_cast<std::size_t>(count));
            if(Assets::AssetCache::hashText(before_)!=expected_)return fail("MATERIAL_SOURCE_CHANGED");
            after_=Core::serializeSurfaceMaterial(value_);prepared_=true;
        }
        return replace(services,after_);
    }
    bool undo(EditorServices& services)override{return prepared_&&replace(services,before_);}
private:
    bool fail(std::string message){if(error_)*error_=std::move(message);return false;}
    bool context(EditorServices& services)
    {
        if(!services.isEditing()||!services.projectContext()||services.projectContext()->sessionId()!=session_
            ||services.projectAssets()!=&assets_||services.documentId()!=document_||services.documentGeneration()!=generation_)
            return fail("MATERIAL_CONTEXT_STALE");
        const auto* record=assets_.find(id_);
        if(!record||record->type!=Assets::AssetType::Material||record->importer!="MaterialImporter"||record->importerVersion!=1)return fail("MATERIAL_RESOURCE_MISSING");
        std::error_code ec;const auto root=std::filesystem::canonical(assetsRoot_,ec);if(ec)return fail("MATERIAL_ROOT_MISSING");
        const auto path=std::filesystem::canonical(root/record->relativePath,ec);const auto relative=path.lexically_relative(root);
        if(ec||relative.empty()||relative.is_absolute()||*relative.begin()=="..")return fail("MATERIAL_PATH_OUTSIDE_PROJECT");
        const auto meta=Assets::AssetMetadataSerializer::load(Assets::AssetMetadataSerializer::metaPathFor(path));
        if(!meta||meta.metadata->id!=id_||meta.metadata->type!=Assets::AssetType::Material||meta.metadata->importer!="MaterialImporter"||meta.metadata->importerVersion!=1)return fail("MATERIAL_IDENTITY_CHANGED");
        path_=path;return true;
    }
    bool replace(EditorServices& services,const std::string& value)
    {
        if(!context(services))return false;
        std::string error;const auto hash=Assets::AssetCache::hashFile(path_,&error);
        if(!hash||*hash!=expected_)return fail("MATERIAL_SOURCE_CHANGED");
        if(!Core::writeTextFileAtomic(path_,value,&error))return fail(error);
        expected_=Assets::AssetCache::hashText(value);
        static_cast<void>(assets_.setImportStatus(id_,Assets::AssetImportStatus::NotImported));
        if(error_)error_->clear();return true;
    }
    Core::Uuid session_;std::filesystem::path assetsRoot_;Assets::AssetRegistry& assets_;Core::Uuid id_,document_;
    std::size_t generation_;std::string expected_,before_,after_;Core::SurfaceMaterial value_;
    std::shared_ptr<std::string> error_;std::filesystem::path path_;bool prepared_=false;
};
}
