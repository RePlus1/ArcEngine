#pragma once

#include <Arc/Core/Uuid.h>
#include <Arc/Scene/ComponentRegistry.h>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <any>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Arc::Assets
{
enum class AssetType;
}

namespace Arc::Editor
{
using PropertyValue = Scene::FieldValue;
using PropertyType = Scene::FieldType;

struct PropertyDescriptor final
{
    std::string id;
    std::string displayName;
    PropertyType type;
    std::optional<Assets::AssetType> assetType;
    std::function<PropertyValue(const void*)> read;
    std::function<bool(void*, const PropertyValue&)> write;
};

struct ComponentDescriptor final
{
    std::string id;
    std::string displayName;
    std::function<bool(const Scene::Scene&, Scene::Entity)> contains;
    std::function<const void*(const Scene::Scene&, Scene::Entity)> read;
    std::function<void*(Scene::Scene&, Scene::Entity)> write;
    std::function<bool(Scene::Scene&, Scene::Entity)> add;
    std::function<bool(Scene::Scene&, Scene::Entity)> remove;
    std::function<std::any(const void*)> capture;
    std::function<bool(void*, const std::any&)> restore;
    std::vector<PropertyDescriptor> properties;

    [[nodiscard]] const PropertyDescriptor* findProperty(std::string_view propertyId) const;
};

class ReflectionRegistry final
{
public:
    [[nodiscard]] static const std::vector<ComponentDescriptor>& components();
    [[nodiscard]] static const ComponentDescriptor* findComponent(std::string_view componentId);
};
}
