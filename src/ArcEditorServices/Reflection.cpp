#include <Arc/Editor/Reflection.h>

#include <Arc/Assets/Asset.h>
#include <Arc/Scene/Components.h>

#include <utility>
#include <type_traits>

namespace Arc::Editor
{
namespace
{
template<typename Component, typename Value>
PropertyDescriptor property(
    std::string id,
    std::string displayName,
    const PropertyType type,
    Value Component::* member,
    const std::optional<Assets::AssetType> assetType = std::nullopt)
{
    return PropertyDescriptor{
        std::move(id),
        std::move(displayName),
        type,
        assetType,
        [member](const void* component) -> PropertyValue {
            return static_cast<const Component*>(component)->*member;
        },
        [member](void* component, const PropertyValue& value) {
            const auto* typedValue = std::get_if<Value>(&value);
            if (typedValue == nullptr)
                return false;
            Component candidate = *static_cast<Component*>(component);
            candidate.*member = *typedValue;
            if constexpr (std::is_same_v<Component, Scene::RigidBody2DComponent>)
                if (!Scene::validRigidBody2D(candidate)) return false;
            if constexpr (std::is_same_v<Component, Scene::BoxCollider2DComponent>)
                if (!Scene::validBoxCollider2D(candidate)) return false;
            if constexpr (std::is_same_v<Component, Scene::TransformComponent>)
            {
                if (!Scene::validTransform(candidate)) return false;
                candidate.rotation = Scene::canonicalRotation(candidate.rotation);
            }
            if constexpr (std::is_same_v<Component, Scene::CameraComponent>)
                if (!Scene::validCamera(candidate)) return false;
            if constexpr (std::is_same_v<Component, Scene::SpriteComponent>)
                if (!Scene::validSprite(candidate)) return false;
            *static_cast<Component*>(component) = std::move(candidate);
            return true;
        }};
}

template<typename Component>
ComponentDescriptor component(
    std::string id,
    std::string displayName,
    std::vector<PropertyDescriptor> properties)
{
    return ComponentDescriptor{
        std::move(id),
        std::move(displayName),
        [](const Scene::Scene& scene, const Scene::Entity entity) {
            return scene.hasComponent<Component>(entity);
        },
        [](const Scene::Scene& scene, const Scene::Entity entity) -> const void* {
            return &scene.getComponent<Component>(entity);
        },
        [](Scene::Scene& scene, const Scene::Entity entity) -> void* {
            return &scene.getComponent<Component>(entity);
        },
        [](Scene::Scene& scene, const Scene::Entity entity) {
            if (scene.hasComponent<Component>(entity))
                return false;
            scene.addComponent<Component>(entity);
            return true;
        },
        [](Scene::Scene& scene, const Scene::Entity entity) {
            return scene.removeComponent<Component>(entity);
        },
        [](const void* instance) -> std::any {
            return *static_cast<const Component*>(instance);
        },
        [](void* instance, const std::any& snapshot) {
            const auto* component = std::any_cast<Component>(&snapshot);
            if (component == nullptr)
                return false;
            *static_cast<Component*>(instance) = *component;
            return true;
        },
        std::move(properties)};
}

PropertyDescriptor planarProperty(std::string id, std::string name, bool scale)
{
    return {std::move(id), std::move(name), PropertyType::Vector2, {},
        [scale](const void* p) -> PropertyValue {
            const auto& t = *static_cast<const Scene::TransformComponent*>(p);
            return glm::vec2(scale ? t.scale : t.translation);
        },
        [scale](void* p, const PropertyValue& v) {
            const auto* value = std::get_if<glm::vec2>(&v);
            auto candidate = *static_cast<Scene::TransformComponent*>(p);
            if (!value || (scale && !candidate.planar())) return false;
            auto& target = scale ? candidate.scale : candidate.translation;
            target.x = value->x; target.y = value->y;
            if (!Scene::validTransform(candidate)) return false;
            *static_cast<Scene::TransformComponent*>(p) = candidate; return true;
        }};
}
PropertyDescriptor rotationProperty(bool quaternion)
{
    return {quaternion ? "quaternion" : "rotation", quaternion ? "Quaternion (x y z w)" : "Rotation (radians)",
        quaternion ? PropertyType::Vector4 : PropertyType::Float, {},
        [quaternion](const void* p) -> PropertyValue {
            const auto& t = *static_cast<const Scene::TransformComponent*>(p);
            if (quaternion) return glm::vec4(t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w);
            return t.rotation2D();
        },
        [quaternion](void* p, const PropertyValue& v) {
            auto t = *static_cast<Scene::TransformComponent*>(p);
            if (quaternion) {
                const auto* q = std::get_if<glm::vec4>(&v); if (!q) return false;
                t.rotation = glm::quat(q->w,q->x,q->y,q->z);
            } else {
                const auto* a = std::get_if<float>(&v); if (!a || !std::isfinite(*a) || !t.planar()) return false;
                t.setRotation2D(*a);
            }
            if (!Scene::validTransform(t)) return false;
            t.rotation = Scene::canonicalRotation(t.rotation);
            *static_cast<Scene::TransformComponent*>(p) = t; return true;
        }};
}

PropertyDescriptor eulerProperty()
{
    return {"eulerDegrees","Rotation XYZ (degrees)",PropertyType::Vector3,{},
        [](const void* p)->PropertyValue {return glm::degrees(glm::eulerAngles(static_cast<const Scene::TransformComponent*>(p)->rotation));},
        [](void* p,const PropertyValue& value) {
            const auto* angles=std::get_if<glm::vec3>(&value);if(!angles)return false;
            const auto a=glm::radians(*angles);auto t=*static_cast<Scene::TransformComponent*>(p);
            t.rotation=glm::angleAxis(a.z,glm::vec3(0,0,1))*glm::angleAxis(a.y,glm::vec3(0,1,0))*glm::angleAxis(a.x,glm::vec3(1,0,0));
            if(!Scene::validTransform(t))return false;t.rotation=Scene::canonicalRotation(t.rotation);
            *static_cast<Scene::TransformComponent*>(p)=t;return true;
        }};
}

std::vector<ComponentDescriptor> makeComponents()
{
    using Scene::CameraComponent;
    using Scene::SpriteComponent;
    using Scene::ScriptComponent;
    using Scene::TransformComponent;

    std::vector<ComponentDescriptor> result;
    result.push_back(component<TransformComponent>(
        "Transform",
        "Transform",
        {
            planarProperty("translation", "Position XY", false),
            rotationProperty(false),
            PropertyDescriptor{"rotationDegrees","Rotation Z (degrees)",PropertyType::Float,{},
                [](const void* p)->PropertyValue {return glm::degrees(static_cast<const TransformComponent*>(p)->rotation2D());},
                [](void* p,const PropertyValue& v){const auto* angle=std::get_if<float>(&v);if(!angle)return false;return rotationProperty(false).write(p,glm::radians(*angle));}},
            planarProperty("scale", "Scale XY", true),
            property("translation3D", "Position XYZ", PropertyType::Vector3, &TransformComponent::translation),
            rotationProperty(true),
            eulerProperty(),
            property("scale3D", "Scale XYZ", PropertyType::Vector3, &TransformComponent::scale),
        }));
    result.push_back(component<CameraComponent>(
        "Camera",
        "Camera",
        {
            property("orthographicHeight", "Orthographic Height", PropertyType::Float, &CameraComponent::orthographicHeight),
            property("nearPlane", "Near Plane", PropertyType::Float, &CameraComponent::nearPlane),
            property("farPlane", "Far Plane", PropertyType::Float, &CameraComponent::farPlane),
            property("projectionMode", "Projection (0 ortho, 1 perspective)", PropertyType::Integer, &CameraComponent::projectionMode),
            property("verticalFovRadians", "Vertical FOV (radians)", PropertyType::Float, &CameraComponent::verticalFovRadians),
            property("primary", "Primary", PropertyType::Boolean, &CameraComponent::primary),
            property("clearColor", "Clear Color", PropertyType::Vector4, &CameraComponent::clearColor),
        }));
    result.push_back(component<SpriteComponent>(
        "Sprite",
        "Sprite",
        {
            property("texture", "Texture", PropertyType::AssetReference,
                &SpriteComponent::textureAsset, Assets::AssetType::Texture),
            property("tint", "Tint", PropertyType::Vector4, &SpriteComponent::tint),
            property("size", "Size", PropertyType::Vector2, &SpriteComponent::size),
            property("layer", "Layer", PropertyType::Integer, &SpriteComponent::layer),
            property("depthMode", "Depth (0 layer, 1 world)", PropertyType::Integer, &SpriteComponent::depthMode),
            property("alphaMode", "Alpha (0 opaque, 1 cutout, 2 blend)", PropertyType::Integer, &SpriteComponent::alphaMode),
            property("alphaCutoff", "Alpha Cutoff", PropertyType::Float, &SpriteComponent::alphaCutoff),
            property("doubleSided", "Double Sided", PropertyType::Boolean, &SpriteComponent::doubleSided),
            property("billboard", "Billboard", PropertyType::Boolean, &SpriteComponent::billboard),
            property("castShadows", "Cast Shadows", PropertyType::Boolean, &SpriteComponent::castShadows),
            property("receiveShadows", "Receive Shadows", PropertyType::Boolean, &SpriteComponent::receiveShadows),
            property("billboardLock", "Billboard Lock", PropertyType::Integer, &SpriteComponent::billboardLock),
            property("billboardAxis", "Billboard Axis", PropertyType::Vector3, &SpriteComponent::billboardAxis),
            property("uvRect", "UV Rectangle", PropertyType::Vector4, &SpriteComponent::uvRect),
        }));
    result.push_back(component<ScriptComponent>(
        "Script",
        "Script",
        {
            property("script", "Script", PropertyType::AssetReference,
                &ScriptComponent::scriptAsset, Assets::AssetType::Script),
            property("enabled", "Enabled", PropertyType::Boolean, &ScriptComponent::enabled),
        }));
    result.push_back(component<Scene::RigidBody2DComponent>("RigidBody2D", "RigidBody2D", {
        property("bodyType", "Type (0 static, 1 kinematic, 2 dynamic)", PropertyType::Integer, &Scene::RigidBody2DComponent::bodyType),
        property("linearVelocity", "Linear Velocity", PropertyType::Vector2, &Scene::RigidBody2DComponent::linearVelocity),
        property("gravityScale", "Gravity Scale", PropertyType::Float, &Scene::RigidBody2DComponent::gravityScale),
        property("linearDamping", "Linear Damping", PropertyType::Float, &Scene::RigidBody2DComponent::linearDamping),
        property("fixedRotation", "Fixed Rotation", PropertyType::Boolean, &Scene::RigidBody2DComponent::fixedRotation),
        property("bullet", "Bullet", PropertyType::Boolean, &Scene::RigidBody2DComponent::bullet)
    }));
    result.push_back(component<Scene::BoxCollider2DComponent>("BoxCollider2D", "BoxCollider2D", {
        property("shape", "Shape", PropertyType::Integer, &Scene::BoxCollider2DComponent::shape),
        property("radius", "Radius", PropertyType::Float, &Scene::BoxCollider2DComponent::radius),
        property("halfHeight", "Half Height", PropertyType::Float, &Scene::BoxCollider2DComponent::halfHeight),
        property("size", "Size", PropertyType::Vector2, &Scene::BoxCollider2DComponent::size),
        property("offset", "Offset", PropertyType::Vector2, &Scene::BoxCollider2DComponent::offset),
        property("density", "Density", PropertyType::Float, &Scene::BoxCollider2DComponent::density),
        property("friction", "Friction", PropertyType::Float, &Scene::BoxCollider2DComponent::friction),
        property("restitution", "Restitution", PropertyType::Float, &Scene::BoxCollider2DComponent::restitution),
        property("trigger", "Trigger", PropertyType::Boolean, &Scene::BoxCollider2DComponent::trigger),
        property("category", "Category Bits", PropertyType::Integer, &Scene::BoxCollider2DComponent::category),
        property("mask", "Mask Bits", PropertyType::Integer, &Scene::BoxCollider2DComponent::mask)
    }));
    {
        const auto* runtime=Scene::ComponentRegistry::builtin("MeshRenderer");
        ComponentDescriptor mesh;mesh.id=runtime->id;mesh.displayName="Mesh Renderer";
        for(const auto& field:runtime->fields)mesh.properties.push_back({field.id,field.id,field.type,
            field.id=="mesh"?std::optional<Assets::AssetType>(Assets::AssetType::Mesh):std::nullopt,field.read,field.write});
        result.push_back(std::move(mesh));
    }
    // Inspector labels and virtual planar/Euler controls stay editor-owned.
    for(const auto* id:{"RigidBody3D","Collider3D","CharacterController","Animator","Light"}) {
        const auto* runtime=Scene::ComponentRegistry::builtin(id);
        ComponentDescriptor component;component.id=id;component.displayName=id;
        for(const auto& field:runtime->fields)component.properties.push_back({field.id,field.id,field.type,
            field.id=="mesh"?std::optional<Assets::AssetType>(Assets::AssetType::CollisionMesh):field.id=="animation"?std::optional<Assets::AssetType>(Assets::AssetType::Flipbook):
            field.id=="material"?std::optional<Assets::AssetType>(Assets::AssetType::Material):
            field.type==Scene::FieldType::AssetReference?std::optional<Assets::AssetType>(Assets::AssetType::Texture):std::nullopt,field.read,field.write});
        result.push_back(std::move(component));
    }
    // Canonical fields and lifecycle operations consume the runtime contract.
    for (auto& descriptor : result) {
        const auto* runtime = Scene::ComponentRegistry::builtin(descriptor.id);
        if (!runtime) continue;
        descriptor.contains=runtime->contains; descriptor.read=runtime->read;
        descriptor.write=runtime->write; descriptor.add=runtime->add;
        descriptor.remove=runtime->remove; descriptor.capture=runtime->capture;
        descriptor.restore=runtime->restore;
        for (auto& field:descriptor.properties) if(const auto* source=runtime->findField(field.id)) {
            field.type=source->type;field.read=source->read;field.write=source->write;
        }
    }
    return result;
}
}

const PropertyDescriptor* ComponentDescriptor::findProperty(const std::string_view propertyId) const
{
    for (const auto& property : properties)
    {
        if (property.id == propertyId)
            return &property;
    }
    return nullptr;
}

const std::vector<ComponentDescriptor>& ReflectionRegistry::components()
{
    static const std::vector<ComponentDescriptor> descriptors = makeComponents();
    return descriptors;
}

const ComponentDescriptor* ReflectionRegistry::findComponent(const std::string_view componentId)
{
    for (const auto& component : components())
    {
        if (component.id == componentId)
            return &component;
    }
    return nullptr;
}
}
