#include <Arc/Editor/SceneCommands.h>
#include <Arc/Assets/AssetRegistry.h>
#include "LevelEditing.inl"

#include <Arc/Editor/EditorServices.h>

#include <algorithm>
#include <utility>
#include "PhysicsConversion.inl"
#include "ModelCollision.inl"
#include "TransformSpaceCommand.inl"

namespace Arc::Editor
{
bool SetSceneEnvironmentCommand::execute(EditorServices& services)
{
    if (!services.isEditing()) return false;
    auto& scene = services.editScene();
    if (before_ && scene.environmentSettings() != *before_) return false;
    const auto previous = scene.environmentSettings();
    const auto validTexture=[&](Core::Uuid id) {
        auto* record=services.projectAssets()?services.projectAssets()->find(id):nullptr;
        return record && record->type==Assets::AssetType::Texture
            && record->status!=Assets::AssetImportStatus::Missing && record->status!=Assets::AssetImportStatus::Failed;
    };
    const auto ibl=after_.ibl.texture;
    if (ibl.isValid() && ibl!=previous.ibl.texture
        && !validTexture(ibl))
        return false;
    if (after_.useIbl && after_.lightingTexture()!=previous.lightingTexture()
        && !validTexture(after_.lightingTexture()))
        return false;
    const auto sky = after_.sky.texture;
    if (sky.isValid() && (sky != previous.sky.texture || (after_.sky.enabled && !previous.sky.enabled))
        && !validTexture(sky))
        return false;
    if (previous == after_ || !scene.setEnvironmentSettings(after_)) return false;
    before_ = previous;
    return true;
}

bool SetSceneEnvironmentCommand::undo(EditorServices& services)
{
    return services.isEditing() && before_ && services.editScene().environmentSettings() == after_
        && services.editScene().setEnvironmentSettings(*before_);
}

bool SetScenePhysicsSettingsCommand::execute(EditorServices& services)
{
    if (!services.isEditing() || !Scene::validPhysicsSettings(after_)) return false;
    auto& scene = services.editScene();
    if (!before_) before_ = scene.physicsSettings();
    return scene.setPhysicsSettings(after_);
}

bool SetScenePhysicsSettingsCommand::undo(EditorServices& services)
{
    return services.isEditing() && before_ && services.editScene().setPhysicsSettings(*before_);
}

bool SetTransformCommand::execute(EditorServices& services) {return services.editScene().setTransform(entity_,after_);}
bool SetTransformCommand::undo(EditorServices& services) {return services.editScene().setTransform(entity_,before_);}
bool ReparentEntityCommand::execute(EditorServices& services)
{
    auto& scene = services.editScene();
    if (!scene.isAlive(entity_)) return false;
    if (after_) return scene.setTransform(entity_, *after_);
    const auto before = scene.getComponent<Scene::TransformComponent>(entity_);
    if (!scene.setParent(entity_, parent_, rule_)) return false;
    before_ = before;
    after_ = scene.getComponent<Scene::TransformComponent>(entity_);
    return true;
}
bool ReparentEntityCommand::undo(EditorServices& services)
{
    return before_ && services.editScene().setTransform(entity_, *before_);
}

CreateEntityCommand::CreateEntityCommand(std::string name, std::optional<Scene::Entity> parent)
    : name_(std::move(name)), parent_(parent)
{
}

bool CreateEntityCommand::execute(EditorServices& services)
{
    auto& scene = services.editScene();
    if (parent_ && !scene.isAlive(*parent_)) return false;
    if (parent_)
    {
        try { static_cast<void>(scene.worldTransform(*parent_)); }
        catch (const std::exception&) { return false; }
    }
    if (entity_.has_value())
    {
        if (scene.isAlive(*entity_))
            return false;
        static_cast<void>(scene.createEntityWithId(entity_->id, name_));
    }
    else
    {
        entity_ = scene.createEntity(name_);
    }
    if (parent_) static_cast<void>(scene.setParent(*entity_, parent_));
    return true;
}

bool CreateEntityCommand::undo(EditorServices& services)
{
    if (!entity_.has_value())
        return false;
    return services.editScene().destroyEntity(*entity_);
}

RenameEntityCommand::RenameEntityCommand(Scene::Entity entity, std::string name)
    : entity_(entity), newName_(std::move(name))
{
}

bool RenameEntityCommand::execute(EditorServices& services)
{
    auto& scene = services.editScene();
    if (!scene.isAlive(entity_))
        return false;
    if (!oldName_.has_value())
        oldName_ = scene.entityName(entity_);
    scene.setEntityName(entity_, newName_);
    return true;
}

bool RenameEntityCommand::undo(EditorServices& services)
{
    auto& scene = services.editScene();
    if (!oldName_.has_value() || !scene.isAlive(entity_))
        return false;
    scene.setEntityName(entity_, *oldName_);
    return true;
}

DeleteEntityCommand::DeleteEntityCommand(const Scene::Entity entity)
    : entity_(entity)
{
}

bool DeleteEntityCommand::execute(EditorServices& services)
{
    auto& scene = services.editScene();
    if (!scene.isAlive(entity_))
        return false;
    if (!captured_)
    {
        std::vector<Scene::Entity> subtree{entity_};
        for (std::size_t index = 0; index < subtree.size(); ++index)
        {
            for (const Scene::Entity candidate : scene.borrowEntities())
            {
                const auto& transform =
                    scene.getComponent<Scene::TransformComponent>(candidate);
                if (transform.parent == subtree[index].id)
                    subtree.push_back(candidate);
            }
        }

        deletedEntities_.reserve(subtree.size());
        for (const Scene::Entity current : subtree)
        {
            EntitySnapshot snapshot;
            snapshot.entity = current;
            snapshot.name = scene.entityName(current);
            snapshot.transform = scene.getComponent<Scene::TransformComponent>(current);
            if (scene.hasComponent<Scene::CameraComponent>(current))
                snapshot.camera = scene.getComponent<Scene::CameraComponent>(current);
            if (scene.hasComponent<Scene::MeshRendererComponent>(current))
                snapshot.mesh=scene.getComponent<Scene::MeshRendererComponent>(current);
            if (scene.hasComponent<Scene::SkeletonComponent>(current))
                snapshot.skeleton = scene.getComponent<Scene::SkeletonComponent>(current);
            if (scene.hasComponent<Scene::AnimatorComponent>(current))
                snapshot.animator = scene.getComponent<Scene::AnimatorComponent>(current);
            if (scene.hasComponent<Scene::BoneAttachmentComponent>(current))
                snapshot.boneAttachment = scene.getComponent<Scene::BoneAttachmentComponent>(current);
            if (scene.hasComponent<Scene::LightComponent>(current)) snapshot.light=scene.getComponent<Scene::LightComponent>(current);
            if (scene.hasComponent<Scene::RigidBody3DComponent>(current))
                snapshot.rigidBody3D=scene.getComponent<Scene::RigidBody3DComponent>(current);
            if (scene.hasComponent<Scene::CharacterControllerComponent>(current))
                snapshot.character=scene.getComponent<Scene::CharacterControllerComponent>(current);
            if (scene.hasComponent<Scene::Collider3DComponent>(current))
                snapshot.collider3D=scene.getComponent<Scene::Collider3DComponent>(current);
            if (scene.hasComponent<Scene::SpriteComponent>(current))
                snapshot.sprite = scene.getComponent<Scene::SpriteComponent>(current);
            if (scene.hasComponent<Scene::ScriptComponent>(current))
                snapshot.script = scene.getComponent<Scene::ScriptComponent>(current);
            if (scene.hasComponent<Scene::RigidBody2DComponent>(current))
                snapshot.rigidBody2D = scene.getComponent<Scene::RigidBody2DComponent>(current);
            if (scene.hasComponent<Scene::BoxCollider2DComponent>(current))
                snapshot.boxCollider2D = scene.getComponent<Scene::BoxCollider2DComponent>(current);
            deletedEntities_.push_back(std::move(snapshot));
        }

        const auto selected = services.selectedEntity();
        if (selected.has_value())
        {
            const auto found = std::ranges::find(
                subtree, selected->id, &Scene::Entity::id);
            if (found != subtree.end())
                selectedEntity_ = *selected;
        }
        captured_ = true;
    }
    return scene.destroyEntity(entity_);
}

bool DeleteEntityCommand::undo(EditorServices& services)
{
    if (!captured_ || deletedEntities_.empty())
        return false;

    auto& scene = services.editScene();
    if (std::ranges::any_of(deletedEntities_, [&scene](const EntitySnapshot& snapshot) {
            return scene.isAlive(snapshot.entity);
        }))
    {
        return false;
    }

    auto batch = scene.batchEntityChanges(deletedEntities_.size());
    for (const EntitySnapshot& snapshot : deletedEntities_)
    {
        const Scene::Entity restored =
            scene.createEntityWithId(snapshot.entity.id, snapshot.name);
        scene.getComponent<Scene::TransformComponent>(restored) = snapshot.transform;
        if (snapshot.camera.has_value())
            scene.addComponent<Scene::CameraComponent>(restored, *snapshot.camera);
        if (snapshot.mesh.has_value())
            scene.addComponent<Scene::MeshRendererComponent>(restored,*snapshot.mesh);
        if (snapshot.skeleton)
            scene.addComponent<Scene::SkeletonComponent>(restored, *snapshot.skeleton);
        if (snapshot.animator)
            scene.addComponent<Scene::AnimatorComponent>(restored, *snapshot.animator);
        if (snapshot.boneAttachment)
            scene.addComponent<Scene::BoneAttachmentComponent>(restored, *snapshot.boneAttachment);
        if (snapshot.light) scene.addComponent<Scene::LightComponent>(restored,*snapshot.light);
        if (snapshot.rigidBody3D.has_value())
            scene.addComponent<Scene::RigidBody3DComponent>(restored,*snapshot.rigidBody3D);
        if (snapshot.character.has_value())
            scene.addComponent<Scene::CharacterControllerComponent>(restored,*snapshot.character);
        if (snapshot.collider3D.has_value())
            scene.addComponent<Scene::Collider3DComponent>(restored,*snapshot.collider3D);
        if (snapshot.sprite.has_value())
            scene.addComponent<Scene::SpriteComponent>(restored, *snapshot.sprite);
        if (snapshot.rigidBody2D.has_value())
            scene.addComponent<Scene::RigidBody2DComponent>(restored, *snapshot.rigidBody2D);
        if (snapshot.boxCollider2D.has_value())
            scene.addComponent<Scene::BoxCollider2DComponent>(restored, *snapshot.boxCollider2D);
        if (snapshot.script.has_value())
            scene.addComponent<Scene::ScriptComponent>(restored, *snapshot.script);
    }
    batch.finish();
    if (selectedEntity_.has_value())
        static_cast<void>(services.selectEntity(*selectedEntity_));
    return true;
}

AddComponentCommand::AddComponentCommand(Scene::Entity entity, std::string componentId)
    : entity_(entity), componentId_(std::move(componentId))
{
}

bool AddComponentCommand::execute(EditorServices& services)
{
    auto& scene = services.editScene();
    const auto* component = ReflectionRegistry::findComponent(componentId_);
    const bool addingCharacter=componentId_=="CharacterController";
    const bool addingBody=componentId_=="RigidBody3D"||componentId_=="Collider3D"||componentId_=="RigidBody2D"||componentId_=="BoxCollider2D";
    if(addingCharacter&&(scene.hasComponent<Scene::RigidBody3DComponent>(entity_)||scene.hasComponent<Scene::Collider3DComponent>(entity_)
        ||scene.hasComponent<Scene::RigidBody2DComponent>(entity_)||scene.hasComponent<Scene::BoxCollider2DComponent>(entity_)))return false;
    if(addingBody&&scene.hasComponent<Scene::CharacterControllerComponent>(entity_))return false;
    if(!scene.isAlive(entity_)||component==nullptr||!component->add(scene,entity_))return false;
    return true;
}

bool AddComponentCommand::undo(EditorServices& services)
{
    auto& scene = services.editScene();
    const auto* component = ReflectionRegistry::findComponent(componentId_);
    if(!scene.isAlive(entity_)||component==nullptr||!component->remove(scene,entity_))return false;
    return true;
}

RemoveComponentCommand::RemoveComponentCommand(Scene::Entity entity, std::string componentId)
    : entity_(entity), componentId_(std::move(componentId))
{
}

bool RemoveComponentCommand::execute(EditorServices& services)
{
    auto& scene = services.editScene();
    const auto* component = ReflectionRegistry::findComponent(componentId_);
    if (!scene.isAlive(entity_) || component == nullptr || !component->contains(scene, entity_))
        return false;
    if (!captured_)
    {
        const void* instance = component->read(scene, entity_);
        componentSnapshot_ = component->capture(instance);
        captured_ = true;
    }
    return component->remove(scene, entity_);
}

bool RemoveComponentCommand::undo(EditorServices& services)
{
    auto& scene = services.editScene();
    const auto* component = ReflectionRegistry::findComponent(componentId_);
    if (!captured_ || component == nullptr
        || !scene.isAlive(entity_) || !component->add(scene, entity_))
    {
        return false;
    }

    if (!component->restore(component->write(scene, entity_), componentSnapshot_))
    {
        static_cast<void>(component->remove(scene, entity_));
        return false;
    }
    return true;
}

SetReflectedPropertyCommand::SetReflectedPropertyCommand(
    const Scene::Entity entity,
    std::string componentId,
    std::string propertyId,
    PropertyValue value)
    : entity_(entity)
    , componentId_(std::move(componentId))
    , propertyId_(std::move(propertyId))
    , newValue_(std::move(value))
{
}

bool SetReflectedPropertyCommand::execute(EditorServices& services)
{
    auto& scene = services.editScene();
    if (!scene.isAlive(entity_))
        return false;

    const auto* component = ReflectionRegistry::findComponent(componentId_);
    if (component == nullptr || !component->contains(scene, entity_))
        return false;
    const auto* property = component->findProperty(propertyId_);
    if (property == nullptr)
        return false;

    void* instance = component->write(scene, entity_);
    if (!oldValue_.has_value())
        oldValue_ = property->read(instance);
    return write(services, newValue_);
}

bool SetReflectedPropertyCommand::undo(EditorServices& services)
{
    if (!oldValue_.has_value())
        return false;
    return write(services, *oldValue_);
}

bool SetReflectedPropertyCommand::write(EditorServices& services, const PropertyValue& value)
{
    auto& scene = services.editScene();
    if (!scene.isAlive(entity_))
        return false;
    const auto* component = ReflectionRegistry::findComponent(componentId_);
    if (component == nullptr || !component->contains(scene, entity_))
        return false;
    const auto* property = component->findProperty(propertyId_);
    if (property && componentId_ == "Transform")
    {
        auto candidate = scene.getComponent<Scene::TransformComponent>(entity_);
        return property->write(&candidate, value) && scene.setTransform(entity_, candidate);
    }
    return property != nullptr && property->write(component->write(scene, entity_), value);
}

SetScriptParameterCommand::SetScriptParameterCommand(
    const Scene::Entity entity,
    std::string name,
    std::optional<Scene::ScriptParameterValue> value, Core::Uuid instanceId)
    : instanceId_(instanceId), entity_(entity), name_(std::move(name)), newValue_(std::move(value))
{
}

bool SetScriptParameterCommand::execute(EditorServices& services)
{
    auto& scene = services.editScene();
    if (!scene.isAlive(entity_) || name_.empty()
        || !scene.hasComponent<Scene::ScriptComponent>(entity_))
    {
        return false;
    }
    auto& scripts = scene.getComponent<Scene::ScriptComponent>(entity_);
    auto* instance = instanceId_.isValid() ? scripts.find(instanceId_) : &scripts;
    if (!instance) return false;
    auto& parameters = instance->parameters;
    const auto found = parameters.find(name_);
    const std::optional<Scene::ScriptParameterValue> current = found == parameters.end()
        ? std::nullopt
        : std::optional(found->second);
    if (!oldValueCaptured_)
    {
        oldValue_ = current;
        oldValueCaptured_ = true;
    }
    if (current == newValue_)
        return false;
    return write(services, newValue_);
}

bool SetScriptParameterCommand::undo(EditorServices& services)
{
    return oldValueCaptured_ && write(services, oldValue_);
}

bool SetScriptParameterCommand::write(
    EditorServices& services,
    const std::optional<Scene::ScriptParameterValue>& value)
{
    auto& scene = services.editScene();
    if (!scene.isAlive(entity_)
        || !scene.hasComponent<Scene::ScriptComponent>(entity_))
    {
        return false;
    }
    auto& scripts = scene.getComponent<Scene::ScriptComponent>(entity_);
    auto* instance = instanceId_.isValid() ? scripts.find(instanceId_) : &scripts;
    if (!instance) return false;
    auto& parameters = instance->parameters;
    if (value.has_value())
        parameters[name_] = *value;
    else
        parameters.erase(name_);
    return true;
}
}

namespace Arc::Editor
{
InstantiatePrefabCommand::InstantiatePrefabCommand(Scene::Prefab prefab, glm::vec2 position)
    : prefab_(std::move(prefab)), position_(position, 0)
{
    if (prefab_.scene.isAlive(prefab_.root))
        position_.z = prefab_.scene.getComponent<Scene::TransformComponent>(prefab_.root).translation.z;
}
InstantiatePrefabCommand::InstantiatePrefabCommand(Scene::Prefab prefab, glm::vec3 position)
    : prefab_(std::move(prefab)), position_(position) {}
InstantiatePrefabCommand::InstantiatePrefabCommand(Scene::Prefab prefab,glm::vec3 position,std::optional<Scene::Entity> parent)
    :prefab_(std::move(prefab)),position_(position),parent_(parent),explicitParent_(true){}
bool InstantiatePrefabCommand::execute(EditorServices& services)
{
    std::string error;
    if(prefab_.collection) {
        if(parent_||services.isPrefabDocument())return false;
        if(!collectionAfter_) {
            collectionBefore_=services.editScene();auto candidate=*collectionBefore_;collectionSelection_=services.selectedEntities();
            root_=prefab_.instantiateSpatial(candidate,position_,error);if(!root_)return false;
            for(auto e:candidate.entities())if(!collectionBefore_->isAlive(e)&&!candidate.getComponent<Scene::TransformComponent>(e).parent)collectionResult_.push_back(e);
            collectionAfter_=std::move(candidate);
        }
        if(Scene::SceneSerializer::serialize(services.editScene())!=Scene::SceneSerializer::serialize(*collectionBefore_))return false;
        try {services.editScene()=*collectionAfter_;}catch(...){return false;}
        static_cast<void>(services.selectEntities(collectionResult_));return true;
    }
    if (!snapshot_)
    {
        selection_ = services.selectedEntity();
        if (!explicitParent_&&services.isPrefabDocument()) parent_ = selection_ ? selection_ : services.prefabRoot();
        if (parent_)
        {
            try { static_cast<void>(services.editScene().worldTransform(*parent_)); }
            catch (const std::exception&) { return false; }
        }
        root_ = prefab_.instantiateSpatial(services.editScene(), position_, error);
        if (!root_) return false;
        snapshot_ = Scene::Prefab::capture(services.editScene(), *root_, error);
    }
    else
    {
        if (parent_)
        {
            try { static_cast<void>(services.editScene().worldTransform(*parent_)); }
            catch (const std::exception&) { return false; }
        }
        if (!snapshot_->instantiateSpatial(services.editScene(), position_, error, true)) return false;
    }
    if (parent_) static_cast<void>(services.editScene().setParent(*root_, parent_));
    static_cast<void>(services.selectEntity(root_));
    return true;
}
bool InstantiatePrefabCommand::undo(EditorServices& services)
{
    if(prefab_.collection){if(!collectionBefore_||Scene::SceneSerializer::serialize(services.editScene())!=Scene::SceneSerializer::serialize(*collectionAfter_))return false;try{services.editScene()=*collectionBefore_;}catch(...){return false;}static_cast<void>(services.selectEntities(collectionSelection_));return true;}
    if (!root_ || !services.editScene().destroyEntity(*root_)) return false;
    static_cast<void>(services.selectEntity(selection_ && services.editScene().isAlive(*selection_) ? selection_ : std::nullopt));
    return true;
}
}
