#include <Arc/Scripting/ScriptParameterSchema.h>
#include "LuaMemoryBudget.h"

#include <sol/sol.hpp>
#include <Arc/Scene/DataComponent.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <set>
#include <map>
#include <utility>

namespace Arc::Scripting
{
namespace
{
void schemaLimitHook(lua_State* state, lua_Debug*)
{
    lua_sethook(state, schemaLimitHook, LUA_MASKCOUNT, 1);
    luaL_error(state, "parameter schema instruction limit exceeded");
}

ScriptParameterSchemaResult failure(std::string message)
{
    return {{}, std::move(message)};
}

std::optional<ScriptParameterType> parameterType(const std::string_view name)
{
    if (name == "boolean") return ScriptParameterType::Boolean;
    if (name == "integer") return ScriptParameterType::Integer;
    if (name == "number") return ScriptParameterType::Number;
    if (name == "string") return ScriptParameterType::String;
    if (name == "vec3") return ScriptParameterType::Vector3;
    if (name == "vec2") return ScriptParameterType::Vector2;
    if (name == "asset") return ScriptParameterType::Asset;
    if (name == "entity") return ScriptParameterType::Entity;
    return std::nullopt;
}

std::optional<ScriptParameterAssetType> assetType(const std::string_view name)
{
    if (name.empty() || name == "Any") return ScriptParameterAssetType::Any;
    if (name == "Texture") return ScriptParameterAssetType::Texture;
    if (name == "Audio") return ScriptParameterAssetType::Audio;
    if (name == "Font") return ScriptParameterAssetType::Font;
    if (name == "Script") return ScriptParameterAssetType::Script;
    if (name == "Prefab") return ScriptParameterAssetType::Prefab;
    if (name == "Scene") return ScriptParameterAssetType::Scene;
    return std::nullopt;
}

bool validName(const std::string_view name)
{
    if (name.empty() || name.size() > 64
        || !((name.front() >= 'A' && name.front() <= 'Z')
            || (name.front() >= 'a' && name.front() <= 'z')
            || name.front() == '_'))
    {
        return false;
    }
    for (const char character : name.substr(1))
    {
        if (!((character >= 'A' && character <= 'Z')
            || (character >= 'a' && character <= 'z')
            || (character >= '0' && character <= '9') || character == '_'))
        {
            return false;
        }
    }
    return true;
}

std::optional<Scene::ScriptParameterValue> defaultValue(
    const ScriptParameterType type,
    const sol::object& value)
{
    switch (type)
    {
    case ScriptParameterType::Boolean:
        if (value.is<bool>()) return value.as<bool>();
        break;
    case ScriptParameterType::Integer:
        if (value.is<double>())
        {
            const double number = value.as<double>();
            if (std::isfinite(number) && std::floor(number) == number
                && number >= static_cast<double>(std::numeric_limits<std::int64_t>::min())
                && number <= static_cast<double>(std::numeric_limits<std::int64_t>::max()))
            {
                return static_cast<std::int64_t>(number);
            }
        }
        break;
    case ScriptParameterType::Number:
        if (value.is<double>() && std::isfinite(value.as<double>()))
            return value.as<double>();
        break;
    case ScriptParameterType::String:
        if (value.is<std::string>()) return value.as<std::string>();
        break;
    case ScriptParameterType::Vector2:
        if (value.is<sol::table>())
        {
            const sol::table table = value.as<sol::table>();
            const sol::optional<double> x = table[1];
            const sol::optional<double> y = table[2];
            if (x && y && std::isfinite(*x) && std::isfinite(*y))
                return glm::vec2{static_cast<float>(*x), static_cast<float>(*y)};
        }
        break;
    case ScriptParameterType::Vector3:
        if (value.is<sol::table>()) {
            const auto table=value.as<sol::table>();
            sol::optional<float> x=table["x"],y=table["y"],z=table["z"];
            if(!x)x=table.get<sol::optional<float>>(1);
            if(!y)y=table.get<sol::optional<float>>(2);
            if(!z)z=table.get<sol::optional<float>>(3);
            if(x&&y&&z&&std::isfinite(*x)&&std::isfinite(*y)&&std::isfinite(*z)) return glm::vec3(*x,*y,*z);
        }
        break;
    case ScriptParameterType::Entity:
        if (value.get_type() == sol::type::nil) return Scene::EntityReference{};
        if (value.is<std::string>() && value.as<std::string>().empty()) return Scene::EntityReference{};
        break;
    case ScriptParameterType::Asset:
        if (value.is<std::string>())
        {
            const std::string text = value.as<std::string>();
            if (text.empty()) return Core::Uuid{};
            const auto id = Core::Uuid::parse(text);
            if (id) return *id;
        }
        break;
    }
    return std::nullopt;
}
nlohmann::json componentMetadata(const sol::object& object, unsigned depth=0)
{
    using Json=nlohmann::json;
    if(depth>12)throw std::runtime_error("Component metadata is too deeply nested");
    switch(object.get_type()) {
    case sol::type::boolean:return object.as<bool>();
    case sol::type::number:{const auto value=object.as<double>();if(!std::isfinite(value))throw std::runtime_error("Nonfinite component metadata");
        sol::stack::push(object.lua_state(),object);const bool integer=lua_isinteger(object.lua_state(),-1);const auto number=lua_tointeger(object.lua_state(),-1);lua_pop(object.lua_state(),1);
        return integer?Json(static_cast<std::int64_t>(number)):Json(value);}
    case sol::type::string:return object.as<std::string>();
    case sol::type::table:{auto table=object.as<sol::table>();bool array=true;std::size_t count=0;
        for(const auto& pair:table){if(++count>1024)throw std::runtime_error("Component metadata table exceeds limit");if(!pair.first.is<int>()||pair.first.as<int>()<1||pair.first.as<int>()>int(table.size()))array=false;}
        auto value=array?Json::array():Json::object();
        if(array)for(std::size_t i=1;i<=table.size();++i)value.push_back(componentMetadata(table[i].get<sol::object>(),depth+1));
        else for(const auto& pair:table){if(!pair.first.is<std::string>())throw std::runtime_error("Metadata keys must be strings");value[pair.first.as<std::string>()]=componentMetadata(pair.second,depth+1);}
        return value;}
    default:throw std::runtime_error("Component metadata must contain only data");
    }
}
nlohmann::json scriptFieldJson(const Scene::ScriptParameterValue& value)
{
    return std::visit([](const auto& value)->nlohmann::json {
        using T=std::decay_t<decltype(value)>;
        if constexpr(std::is_same_v<T,glm::vec2>)return {value.x,value.y};
        else if constexpr(std::is_same_v<T,glm::vec3>)return {value.x,value.y,value.z};
        else if constexpr(std::is_same_v<T,Core::Uuid>)return value.isValid()?value.toString():"";
        else if constexpr(std::is_same_v<T,Scene::EntityReference>)return value.id.isValid()?value.id.toString():"";
        else return value;
    },value);
}

}

ScriptParameterSchemaResult parseScriptParameterSchema(
    const std::string_view source,
    std::string sourceName,
    ScriptModuleProvider moduleProvider)
{
    LuaMemoryBudget memory{0, 32 * 1024 * 1024, false};
    sol::state lua(sol::default_at_panic, budgetAllocate, &memory);
    lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
    sol::environment environment(lua, sol::create);
    const sol::table globals = lua.globals();
    for (const char* name : {"assert", "error", "ipairs", "pairs", "tonumber", "tostring", "type"})
        environment[name] = globals[name];
    environment["math"] = globals["math"];
    environment["string"] = globals["string"];
    environment["table"] = globals["table"];
    environment.set_function("Vec3",[&lua](float x,float y,float z){
        auto value=lua.create_table();value["x"]=x;value["y"]=y;value["z"]=z;return value;
    });
    environment.set_function("Quaternion",[&lua](float x,float y,float z,float w){
        auto value=lua.create_table();value["x"]=x;value["y"]=y;value["z"]=z;value["w"]=w;return value;
    });

    std::map<std::string, sol::table> modules;
    std::set<std::string> loading;
    environment.set_function("require", [&](const std::string& name) -> sol::table {
        if (const auto found = modules.find(name); found != modules.end()) return found->second;
        if (loading.contains(name) || loading.size() >= 32)
            throw sol::error("Cyclic module dependency or module depth limit exceeded");
        ScriptSource moduleSource;
        std::string error;
        if (!moduleProvider || !moduleProvider(name, moduleSource, error))
            throw sol::error(error.empty() ? "Project modules are unavailable" : error);
        if (moduleSource.text.size() > 4 * 1024 * 1024)
            throw sol::error("Module source size limit exceeded");
        loading.insert(name);
        auto loadedModule = lua.load(moduleSource.text, moduleSource.name, sol::load_mode::text);
        if (!loadedModule.valid())
        {
            loading.erase(name);
            throw sol::error(loadedModule.get<sol::error>().what());
        }
        sol::protected_function chunk = loadedModule;
        sol::set_environment(environment, chunk);
        auto result = chunk();
        loading.erase(name);
        if (!result.valid()) throw sol::error(result.get<sol::error>().what());
        if (!result.get<sol::object>().is<sol::table>())
            throw sol::error("Module must return a table");
        return modules.emplace(name, result.get<sol::table>()).first->second;
    });

    sol::load_result loaded = lua.load(source, sourceName, sol::load_mode::text);
    if (!loaded.valid())
    {
        const sol::error error = loaded;
        return failure(error.what());
    }
    sol::protected_function chunk = loaded;
    sol::set_environment(environment, chunk);
    lua_sethook(lua.lua_state(), schemaLimitHook, LUA_MASKCOUNT, 100'000);
    memory.enforcing = true;
    sol::protected_function_result executed = chunk();
    memory.enforcing = false;
    lua_sethook(lua.lua_state(), nullptr, 0, 0);
    if (!executed.valid())
    {
        const sol::error error = executed;
        return failure(error.what());
    }
    const sol::optional<sol::table> module = executed;
    if (!module)
        return failure("Script must return a module table");
    ScriptParameterSchemaResult result;
    const sol::object component=(*module)["component"];
    if(component.valid()&&component.get_type()!=sol::type::nil) {
        try {
            auto metadata=componentMetadata(component);
            if(!metadata.is_object())return failure("component must be a declaration table");
            if(!metadata.contains("fields"))metadata["fields"]=nlohmann::json::array();
            if(metadata.contains("migrations"))for(auto& migration:metadata["migrations"])
                if(migration.contains("rename")&&migration["rename"].empty())migration["rename"]=nlohmann::json::object();
            for(auto& field:metadata["fields"]) {
                if(field["type"]=="boolean")field["type"]="bool";
                const auto id=field.at("id").get<std::string>();
                static constexpr std::string_view reserved[]={"component","parameters","get","set","on_create","on_enable","on_disable","on_destroy","update","fixed_update","on_ui","on_collision_enter","on_collision_exit","on_trigger_enter","on_trigger_exit","on_character_state","on_character_jump","on_character_land","on_message","on_event"};
                if(std::find(std::begin(reserved),std::end(reserved),id)!=std::end(reserved)||(*module)[id].get<sol::object>().get_type()!=sol::type::nil)return failure("Component field collides with module member: "+id);
                if(field["type"]=="vec2"||field["type"]=="vec3"||field["type"]=="vec4") {
                    auto& value=field["default"];if(value.is_object()){auto array=nlohmann::json::array();for(auto key:{"x","y","z","w"})if(value.contains(key))array.push_back(value.at(key));value=std::move(array);}
                }
            }
            result.componentJson=metadata.dump();Scene::DataComponentCatalog catalog;std::string error;
            if(!catalog.add(Core::Uuid(1,1),result.componentJson,error))return failure(error);
        }catch(const std::exception& error){return failure(error.what());}
    }
    const sol::object schemaObject = (*module)["parameters"];
    if (!schemaObject.valid() || schemaObject.get_type() == sol::type::nil)return result;
    if(!result.componentJson.empty())return failure("Declare component fields in component.fields, not a second parameters list");
    if (!schemaObject.is<sol::table>())return failure("Module parameters must be an array table");

    std::set<std::string, std::less<>> names;
    const sol::table schema = schemaObject.as<sol::table>();
    if (schema.size() > 256)
        return failure("Parameter declaration count exceeds 256");
    for (std::size_t index = 1; index <= schema.size(); ++index)
    {
        const sol::object entryObject = schema[index];
        if (!entryObject.is<sol::table>())
            return failure("Parameter declaration must be a table");
        const sol::table entry = entryObject.as<sol::table>();
        const sol::optional<std::string> name = entry["name"];
        const sol::optional<std::string> typeName = entry["type"];
        if (!name || !validName(*name) || !names.emplace(*name).second)
            return failure("Parameter name is invalid or duplicated");
        const auto type = typeName ? parameterType(*typeName) : std::nullopt;
        if (!type)
            return failure("Parameter type is invalid for " + *name);
        const sol::object rawDefault = entry["default"];
        const auto initial = defaultValue(*type, rawDefault);
        if (!initial)
            return failure("Parameter default has the wrong type for " + *name);

        ScriptParameterDeclaration declaration;
        declaration.name = *name;
        declaration.displayName = entry.get_or<std::string>("label", *name);
        declaration.type = *type;
        declaration.defaultValue = *initial;
        if (*type == ScriptParameterType::Integer || *type == ScriptParameterType::Number)
        {
            const sol::optional<double> minimum = entry["min"];
            const sol::optional<double> maximum = entry["max"];
            if ((minimum && !std::isfinite(*minimum))
                || (maximum && !std::isfinite(*maximum))
                || (minimum && maximum && *minimum > *maximum))
            {
                return failure("Parameter range is invalid for " + *name);
            }
            if (*type == ScriptParameterType::Integer
                && ((minimum && std::floor(*minimum) != *minimum)
                    || (maximum && std::floor(*maximum) != *maximum)))
            {
                return failure("Integer parameter range must use whole numbers for " + *name);
            }
            if (minimum) declaration.minimum = *minimum;
            if (maximum) declaration.maximum = *maximum;
        }
        if (*type == ScriptParameterType::Asset)
        {
            const auto parsedAssetType = assetType(entry.get_or<std::string>("asset_type", "Any"));
            if (!parsedAssetType)
                return failure("Parameter asset_type is invalid for " + *name);
            declaration.assetType = *parsedAssetType;
        }
        if (!isValidScriptParameterValue(declaration, declaration.defaultValue))
            return failure("Parameter default is outside its range for " + *name);
        result.declarations.push_back(std::move(declaration));
    }
    return result;
}

bool isValidScriptParameterValue(
    const ScriptParameterDeclaration& declaration,
    const Scene::ScriptParameterValue& value) noexcept
{
    double numeric = 0.0;
    switch (declaration.type)
    {
    case ScriptParameterType::Boolean:
        return std::holds_alternative<bool>(value);
    case ScriptParameterType::Integer:
        if (const auto* integer = std::get_if<std::int64_t>(&value))
            numeric = static_cast<double>(*integer);
        else return false;
        break;
    case ScriptParameterType::Number:
        if (const auto* number = std::get_if<double>(&value)) numeric = *number;
        else return false;
        break;
    case ScriptParameterType::String:
        return std::holds_alternative<std::string>(value);
    case ScriptParameterType::Vector2:
        if (const auto* vector = std::get_if<glm::vec2>(&value))
            return std::isfinite(vector->x) && std::isfinite(vector->y);
        return false;
    case ScriptParameterType::Vector3:
        if(const auto* v=std::get_if<glm::vec3>(&value)) return std::isfinite(v->x)&&std::isfinite(v->y)&&std::isfinite(v->z);
        return false;
    case ScriptParameterType::Asset:
        return std::holds_alternative<Core::Uuid>(value);
    case ScriptParameterType::Entity:
        return std::holds_alternative<Scene::EntityReference>(value);
    }
    return std::isfinite(numeric)
        && (!declaration.minimum || numeric >= *declaration.minimum)
        && (!declaration.maximum || numeric <= *declaration.maximum);
}
}

bool Arc::Scripting::prepareScriptComponent(Scene::ScriptInstance& instance,const ScriptParameterSchemaResult& schema,std::string& error)
{
    if(!schema)return false;
    if(schema.componentJson.empty()) {
        if(instance.fields){error="Script no longer declares its persisted component type";return false;}return true;
    }
    Scene::DataComponentCatalog catalog;
    if(!catalog.add(instance.scriptAsset,schema.componentJson,error))return false;
    const auto& definition=catalog.schemas().begin()->second;
    auto candidate=instance;
    if(!candidate.fields)candidate.fields=Scene::DataComponentInstance{instance.scriptAsset,definition.id,definition.version};
    if(!catalog.migrate(*candidate.fields,error))return false;
    if(!instance.fields)for(const auto& field:definition.fields)if(const auto old=candidate.parameters.find(field.id);old!=candidate.parameters.end()) {
        if(!catalog.set(*candidate.fields,field.id,scriptFieldJson(old->second).dump(),error))return false;
        candidate.parameters.erase(old);
    }
    instance=std::move(candidate);return true;
}

Arc::Scripting::PreparedScriptComponent Arc::Scripting::prepareScriptComponentCopy(const Scene::ScriptInstance& instance,const ScriptParameterSchemaResult& schema,std::string& error)
{
    PreparedScriptComponent result;result.instance=std::make_shared<Scene::ScriptInstance>(instance);
    if(!prepareScriptComponent(*result.instance,schema,error))return {};
    if(!schema.componentJson.empty()) {
        auto catalog=std::make_shared<Scene::DataComponentCatalog>();if(!catalog->add(instance.scriptAsset,schema.componentJson,error))return {};
        result.fields=std::move(catalog);
    }
    return result;
}
bool Arc::Scripting::PreparedScriptComponent::commit(Scene::Scene& scene,Scene::Entity entity) const
{
    if(!instance||!scene.hasComponent<Scene::ScriptComponent>(entity))return false;
    auto* live=scene.getComponent<Scene::ScriptComponent>(entity).find(instance->instanceId);
    if(!live||live->scriptAsset!=instance->scriptAsset)return false;
    live->fields=instance->fields;live->parameters=instance->parameters;return true;
}
std::shared_ptr<const Arc::Scene::ScriptComponent> Arc::Scripting::scriptComponentSnapshot(const Scene::Scene& scene,Scene::Entity entity)
{return std::make_shared<Scene::ScriptComponent>(scene.getComponent<Scene::ScriptComponent>(entity));}
