#pragma once

#include <Arc/Editor/EditorCommand.h>
#include <Arc/Editor/Reflection.h>
#include <Arc/Scene/Components.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scene/Prefab.h>

#include <any>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Arc::Editor
{
enum class PhysicsBodyMode { Box2D, JoltPlanar, Jolt3D };
struct PhysicsConversionPreview final
{
    bool supported = false;
    std::string description;
};
[[nodiscard]] PhysicsConversionPreview previewPhysicsConversion(
    EditorServices& services, const std::vector<Scene::Entity>& entities, PhysicsBodyMode target);

class ConvertPhysicsCommand final : public IEditorCommand
{
public:
    ConvertPhysicsCommand(std::vector<Scene::Entity> entities, PhysicsBodyMode target)
        : entities_(std::move(entities)), target_(target) {}
    [[nodiscard]] std::string_view label() const noexcept override { return "Convert Physics Backend"; }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;
private:
    std::vector<Scene::Entity> entities_;
    PhysicsBodyMode target_;
    std::optional<Scene::Scene> before_, after_;
};

class SetSceneEnvironmentCommand final : public IEditorCommand
{
public:
    explicit SetSceneEnvironmentCommand(Scene::EnvironmentSettings value) : after_(value) {}
    std::string_view label() const noexcept override { return "Set Scene Environment"; }
    bool execute(EditorServices& services) override;
    bool undo(EditorServices& services) override;
private:
    Scene::EnvironmentSettings after_;
    std::optional<Scene::EnvironmentSettings> before_;
};

class SetScenePhysicsSettingsCommand final : public IEditorCommand
{
public:
    explicit SetScenePhysicsSettingsCommand(Scene::PhysicsSettings settings) : after_(settings) {}
    [[nodiscard]] std::string_view label() const noexcept override { return "Set Scene Physics Worlds"; }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;
private:
    Scene::PhysicsSettings after_;
    std::optional<Scene::PhysicsSettings> before_;
};

class CreateEntityCommand final : public IEditorCommand
{
public:
    explicit CreateEntityCommand(std::string name = "Entity", std::optional<Scene::Entity> parent = std::nullopt);

    [[nodiscard]] std::string_view label() const noexcept override { return "Create Entity"; }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;
    [[nodiscard]] std::optional<Scene::Entity> createdEntity() const noexcept { return entity_; }

private:
    std::string name_;
    std::optional<Scene::Entity> entity_;
    std::optional<Scene::Entity> parent_;
};

class RenameEntityCommand final : public IEditorCommand
{
public:
    RenameEntityCommand(Scene::Entity entity, std::string name);

    [[nodiscard]] std::string_view label() const noexcept override { return "Rename Entity"; }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;

private:
    Scene::Entity entity_;
    std::string newName_;
    std::optional<std::string> oldName_;
};

class SetTransformCommand final : public IEditorCommand
{
public:
    SetTransformCommand(Scene::Entity entity,Scene::TransformComponent before,Scene::TransformComponent after)
        : entity_(entity),before_(before),after_(after) {}
    [[nodiscard]] std::string_view label() const noexcept override {return "Transform Entity";}
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;
private:
    Scene::Entity entity_;Scene::TransformComponent before_,after_;
};

class ReparentEntityCommand final : public IEditorCommand
{
public:
    ReparentEntityCommand(Scene::Entity entity, std::optional<Scene::Entity> parent,
        Scene::Scene::AttachmentRule rule = Scene::Scene::AttachmentRule::KeepLocal)
        : entity_(entity), parent_(parent), rule_(rule) {}
    [[nodiscard]] std::string_view label() const noexcept override { return "Reparent Entity"; }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;
private:
    Scene::Entity entity_;
    std::optional<Scene::Entity> parent_;
    Scene::Scene::AttachmentRule rule_;
    std::optional<Scene::TransformComponent> before_, after_;
};

class DeleteEntityCommand final : public IEditorCommand
{
public:
    explicit DeleteEntityCommand(Scene::Entity entity);

    [[nodiscard]] std::string_view label() const noexcept override { return "Delete Entity"; }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;

private:
    struct EntitySnapshot final
    {
        Scene::Entity entity;
        std::string name;
        Scene::TransformComponent transform;
        std::optional<Scene::CameraComponent> camera;
        std::optional<Scene::SpriteComponent> sprite;
        std::optional<Scene::MeshRendererComponent> mesh;
        std::optional<Scene::SkeletonComponent> skeleton;
        std::optional<Scene::AnimatorComponent> animator;
        std::optional<Scene::BoneAttachmentComponent> boneAttachment;
        std::optional<Scene::LightComponent> light;
        std::optional<Scene::ScriptComponent> script;
        std::optional<Scene::RigidBody2DComponent> rigidBody2D;
        std::optional<Scene::BoxCollider2DComponent> boxCollider2D;
        std::optional<Scene::RigidBody3DComponent> rigidBody3D;
        std::optional<Scene::Collider3DComponent> collider3D;
        std::optional<Scene::CharacterControllerComponent> character;
    };

    Scene::Entity entity_;
    std::vector<EntitySnapshot> deletedEntities_;
    std::optional<Scene::Entity> selectedEntity_;
    bool captured_ = false;
};

class InstantiatePrefabCommand final : public IEditorCommand
{
public:
    InstantiatePrefabCommand(Scene::Prefab prefab, glm::vec2 position = {});
    InstantiatePrefabCommand(Scene::Prefab prefab, glm::vec3 position);
    InstantiatePrefabCommand(Scene::Prefab prefab, glm::vec3 position,std::optional<Scene::Entity> parent);
    [[nodiscard]] std::string_view label() const noexcept override { return explicitParent_?"Paste Entity":"Instantiate Prefab"; }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;
    [[nodiscard]] std::optional<Scene::Entity> root() const noexcept { return root_; }
private:
    Scene::Prefab prefab_;
    glm::vec3 position_;
    std::optional<Scene::Prefab> snapshot_;
    std::optional<Scene::Entity> root_;
    std::optional<Scene::Entity> selection_;
    std::optional<Scene::Entity> parent_;
    bool explicitParent_=false;
    std::optional<Scene::Scene> collectionBefore_,collectionAfter_;
    std::vector<Scene::Entity> collectionSelection_,collectionResult_;
};

class AddComponentCommand final : public IEditorCommand
{
public:
    AddComponentCommand(Scene::Entity entity, std::string componentId);

    [[nodiscard]] std::string_view label() const noexcept override { return "Add Component"; }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;

private:
    Scene::Entity entity_;
    std::string componentId_;
};

class RemoveComponentCommand final : public IEditorCommand
{
public:
    RemoveComponentCommand(Scene::Entity entity, std::string componentId);

    [[nodiscard]] std::string_view label() const noexcept override { return "Remove Component"; }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;

private:
    Scene::Entity entity_;
    std::string componentId_;
    std::any componentSnapshot_;
    bool captured_ = false;
};

class SetReflectedPropertyCommand final : public IEditorCommand
{
public:
    SetReflectedPropertyCommand(
        Scene::Entity entity,
        std::string componentId,
        std::string propertyId,
        PropertyValue value);

    [[nodiscard]] std::string_view label() const noexcept override { return "Set Property"; }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;

private:
    [[nodiscard]] bool write(EditorServices& services, const PropertyValue& value);

    Scene::Entity entity_;
    std::string componentId_;
    std::string propertyId_;
    PropertyValue newValue_;
    std::optional<PropertyValue> oldValue_;
};

class SetScriptParameterCommand final : public IEditorCommand
{
public:
    SetScriptParameterCommand(
        Scene::Entity entity,
        std::string name,
        std::optional<Scene::ScriptParameterValue> value, Core::Uuid instanceId = {});

    [[nodiscard]] std::string_view label() const noexcept override
    {
        return "Set Script Parameter";
    }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;

private:
    [[nodiscard]] bool write(
        EditorServices& services,
        const std::optional<Scene::ScriptParameterValue>& value);

    Core::Uuid instanceId_;
    Scene::Entity entity_;
    std::string name_;
    std::optional<Scene::ScriptParameterValue> newValue_;
    std::optional<Scene::ScriptParameterValue> oldValue_;
    bool oldValueCaptured_ = false;
};
}
