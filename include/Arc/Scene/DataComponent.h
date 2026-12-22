#pragma once
#include <Arc/Scene/Scene.h>
#include <map>
#include <limits>

namespace Arc::Scene
{
struct DataField final
{
    std::string id, name, type, defaultJson;
    double minimum = -std::numeric_limits<double>::max();
    double maximum = std::numeric_limits<double>::max();
};
struct DataMigration final
{
    unsigned from = 0;
    std::map<std::string, std::string, std::less<>> rename;
    std::vector<std::string> remove;
};
struct DataComponentSchema final
{
    Core::Uuid asset;
    std::string id, name;
    unsigned version = 1;
    std::vector<DataField> fields;
    std::vector<DataMigration> migrations;
    std::vector<std::string> requiresTypes, excludes;
};
// Each project/runtime owns its own catalog. Never register project data globally.
class DataComponentCatalog final
{
public:
    bool add(Core::Uuid asset, std::string_view json, std::string& error);
    const DataComponentSchema* find(std::string_view type) const;
    const auto& schemas() const { return schemas_; }
    bool migrate(DataComponentInstance& instance, std::string& error) const;
    bool available(const DataComponents& data, std::string_view type, std::string& error) const;
    bool set(DataComponentInstance& instance, std::string_view field, std::string_view json, std::string& error) const;
    std::optional<std::string> get(const DataComponentInstance& instance, std::string_view field) const;
private:
    std::map<std::string, DataComponentSchema, std::less<>> schemas_;
};
// Versioned scene extension block. Parser commits only after full validation.
std::string serializeExtensions(const Scene& scene, Entity entity);
bool deserializeExtensions(Scene& scene, Entity entity, std::string_view text, std::string& error);
}
