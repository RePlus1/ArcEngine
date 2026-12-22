#pragma once

#include <Arc/Scene/Scene.h>
#include <any>
#include <functional>
#include <map>
#include <variant>

namespace Arc::Scene
{
using FieldValue = std::variant<bool, int, float, glm::vec2, glm::vec3, glm::vec4, Core::Uuid, std::vector<Core::Uuid>, std::vector<glm::vec3>>;
enum class FieldType { Boolean, Integer, Float, Vector2, Vector3, Vector4, AssetReference, AssetArray, Vector3Array };
struct FieldDescriptor final
{
    std::string id;
    FieldType type;
    FieldValue defaultValue;
    std::function<FieldValue(const void*)> read;
    // Validates a complete candidate before committing; failure leaves storage unchanged.
    std::function<bool(void*, const FieldValue&)> write;
};
struct RuntimeComponentDescriptor final
{
    std::string id;
    unsigned version = 1;
    std::vector<FieldDescriptor> fields;
    std::function<bool(const Scene&, Entity)> contains;
    std::function<const void*(const Scene&, Entity)> read;
    std::function<void*(Scene&, Entity)> write;
    std::function<bool(Scene&, Entity)> add;
    std::function<bool(Scene&, Entity)> remove;
    std::function<std::any(const void*)> capture;
    std::function<bool(void*, const std::any&)> restore;
    // Optional versioned persistence adapters. New native types use this entry point.
    std::function<std::string(const void*)> serialize;
    std::function<bool(void*,std::string_view)> deserialize;
    [[nodiscard]] const FieldDescriptor* findField(std::string_view id) const;
};
// One registry per project/session. Built-ins are immutable and shared; extensions
// are owned copies. Returned addresses survive registrations, expire with this object.
// Registration is setup-thread only; no concurrent mutation or global project state.
class ComponentRegistry final
{
public:
    [[nodiscard]] static const RuntimeComponentDescriptor* builtin(std::string_view id);
    [[nodiscard]] const RuntimeComponentDescriptor* find(std::string_view id) const;
    // Project IDs must start with project.; collisions and malformed contracts fail atomically.
    [[nodiscard]] bool registerProject(RuntimeComponentDescriptor descriptor, std::string& error);
private:
    std::map<std::string, RuntimeComponentDescriptor, std::less<>> extensions_;
};
}
