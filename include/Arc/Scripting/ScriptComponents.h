#pragma once
#include <Arc/Scene/DataComponent.h>
#include <Arc/Scripting/ScriptParameterSchema.h>
#include <filesystem>

namespace Arc::Assets { class AssetRegistry; }
namespace Arc::Scripting
{
class ScriptComponentCatalog final
{
public:
    bool add(Core::Uuid script, std::string_view metadata, std::string& error);
    const Scene::DataComponentSchema* find(std::string_view type) const { return fields_.find(type); }
    const auto& schemas() const { return fields_.schemas(); }
    const Scene::DataComponentCatalog& fields() const { return fields_; }
    bool attach(Scene::Scene&, Scene::Entity, std::string_view type, std::string& error) const;
    bool remove(Scene::Scene&, Scene::Entity, std::string_view type, std::string& error, Core::Uuid instance = {}) const;
    bool set(Scene::Scene&, Scene::Entity, std::string_view type, std::string_view field,
        std::string_view json, std::string& error, Core::Uuid instance = {}) const;
    bool validate(const Scene::Scene&, Scene::Entity, std::string& error) const;
private:
    Scene::DataComponentCatalog fields_;
};
ScriptComponentCatalog loadScriptComponentCatalog(const std::filesystem::path& assetsRoot,
    const Assets::AssetRegistry&, std::vector<std::string>& diagnostics,
    ScriptModuleProvider modules = {});
}
