#pragma once

#include <Arc/Scene/Components.h>
#include <Arc/Scripting/ScriptEngine.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Arc::Scripting
{
enum class ScriptParameterType
{
    Boolean,
    Integer,
    Number,
    String,
    Vector2,
    Vector3,
    Asset,
    Entity
};

enum class ScriptParameterAssetType
{
    Any,
    Texture,
    Audio,
    Font,
    Script,
    Scene,
    Prefab
};

struct ScriptParameterDeclaration final
{
    std::string name;
    std::string displayName;
    ScriptParameterType type = ScriptParameterType::Number;
    Scene::ScriptParameterValue defaultValue = 0.0;
    std::optional<double> minimum;
    std::optional<double> maximum;
    ScriptParameterAssetType assetType = ScriptParameterAssetType::Any;
};

struct ScriptParameterSchemaResult final
{
    std::vector<ScriptParameterDeclaration> declarations;
    std::string error;
    // Empty for legacy scripts. The bounded metadata evaluator never calls gameplay callbacks.
    std::string componentJson;

    [[nodiscard]] explicit operator bool() const noexcept { return error.empty(); }
};

[[nodiscard]] ScriptParameterSchemaResult parseScriptParameterSchema(
    std::string_view source,
    std::string sourceName = "script.lua",
    ScriptModuleProvider moduleProvider = {});
[[nodiscard]] bool isValidScriptParameterValue(
    const ScriptParameterDeclaration& declaration,
    const Scene::ScriptParameterValue& value) noexcept;
[[nodiscard]] bool prepareScriptComponent(Scene::ScriptInstance& instance,
    const ScriptParameterSchemaResult& schema, std::string& error);
struct PreparedScriptComponent final
{
    std::shared_ptr<Scene::ScriptInstance> instance;
    std::shared_ptr<const Scene::DataComponentCatalog> fields;
    bool commit(Scene::Scene&, Scene::Entity) const;
};
PreparedScriptComponent prepareScriptComponentCopy(const Scene::ScriptInstance&,
    const ScriptParameterSchemaResult&, std::string& error);
std::shared_ptr<const Scene::ScriptComponent> scriptComponentSnapshot(const Scene::Scene&, Scene::Entity);
}
