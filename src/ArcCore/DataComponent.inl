// Included by SceneSerializer.cpp to keep the existing incremental build graph.
#include <nlohmann/json.hpp>
#include <algorithm>
#include <functional>
#include <set>

namespace Arc::Scene
{
namespace
{
using DataJson = nlohmann::json;
bool dataValueValid(const DataField& f, const DataJson& value)
{
    if (f.type == "bool") return value.is_boolean();
    if (f.type == "string") return value.is_string() && value.get_ref<const std::string&>().size() <= 65536;
    if (f.type == "asset") return value.is_string() && (value == "" || Core::Uuid::parse(value.get<std::string>()).has_value());
    auto number = [&](const DataJson& n) { return n.is_number() && std::isfinite(n.get<double>())
        && n.get<double>() >= f.minimum && n.get<double>() <= f.maximum; };
    if (f.type == "integer") return value.is_number_integer() && number(value)
        && (!value.is_number_unsigned() || value.get<std::uint64_t>() <= std::uint64_t(INT64_MAX));
    if (f.type == "number") return number(value);
    const auto count = f.type == "vec2" ? 2 : f.type == "vec3" ? 3 : f.type == "vec4" ? 4 : 0;
    return count && value.is_array() && value.size() == count && std::all_of(value.begin(), value.end(), number);
}
bool dataId(std::string_view id)
{
    return !id.empty() && id.size() <= 128 && std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
    });
}
DataJson parameterJson(const ScriptParameterValue& value)
{
    DataJson out{{"kind", value.index()}};
    std::visit([&](const auto& v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, glm::vec2>) out["value"] = {v.x,v.y};
        else if constexpr (std::is_same_v<T, glm::vec3>) out["value"] = {v.x,v.y,v.z};
        else if constexpr (std::is_same_v<T, Core::Uuid>) out["value"] = v.isValid() ? v.toString() : "";
        else if constexpr (std::is_same_v<T, EntityReference>) out["value"] = v.id.isValid() ? v.id.toString() : "";
        else out["value"] = v;
    }, value);
    return out;
}
ScriptParameterValue parameterValue(const DataJson& j)
{
    const auto& v = j.at("value");
    switch(j.at("kind").get<int>()) {
    case 0: return v.get<bool>();
    case 1: return v.get<std::int64_t>();
    case 2: { auto n=v.get<double>(); if(!std::isfinite(n))throw std::runtime_error("Nonfinite parameter"); return n; }
    case 3: return v.get<std::string>();
    case 4: { if(v.size()!=2)throw std::runtime_error("Invalid vec2"); glm::vec2 x(v.at(0).get<float>(),v.at(1).get<float>()); if(!std::isfinite(x.x)||!std::isfinite(x.y))throw std::runtime_error("Nonfinite vec2");return x; }
    case 5: { if(v.size()!=3)throw std::runtime_error("Invalid vec3"); glm::vec3 x(v.at(0).get<float>(),v.at(1).get<float>(),v.at(2).get<float>()); if(!std::isfinite(x.x)||!std::isfinite(x.y)||!std::isfinite(x.z))throw std::runtime_error("Nonfinite vec3");return x; }
    case 6: case 7: {
        const auto text=v.get<std::string>(); const auto id=Core::Uuid::parse(text);
        if(!text.empty()&&!id)throw std::runtime_error("Invalid reference");
        if(j.at("kind")==6)return id.value_or(Core::Uuid{});
        return EntityReference{id.value_or(Core::Uuid{})};
    }
    default: throw std::runtime_error("Unknown parameter type");
    }
}
}

const DataComponentSchema* DataComponentCatalog::find(std::string_view type) const
{ const auto i=schemas_.find(type);return i==schemas_.end()?nullptr:&i->second; }

bool DataComponentCatalog::add(Core::Uuid asset, std::string_view text, std::string& error)
{
    try {
        if(!asset.isValid()||text.size()>1024*1024)throw std::runtime_error("Invalid definition asset or size");
        const auto j=DataJson::parse(text);
        DataComponentSchema s; s.asset=asset;s.id=j.at("id").get<std::string>();s.name=j.value("name",s.id);
        if(!j.at("version").is_number_unsigned() || j.at("version").get<std::uint64_t>()>100000)throw std::runtime_error("Invalid schema version");
        s.version=j.at("version").get<unsigned>();
        if(!s.id.starts_with("project.")||!dataId(s.id)||!s.version||schemas_.contains(s.id))throw std::runtime_error("Invalid or duplicate project type ID");
        for(const auto& [id,old]:schemas_)if(old.asset==asset)throw std::runtime_error("Duplicate definition UUID");
        const auto& fields=j.at("fields");if(!fields.is_array()||fields.size()>128)throw std::runtime_error("Expected at most 128 fields");
        std::set<std::string> ids;
        for(const auto& item:fields) {
            DataField f;f.id=item.at("id");f.name=item.value("name",f.id);f.type=item.at("type");
            f.minimum=item.value("min",f.minimum);f.maximum=item.value("max",f.maximum);f.defaultJson=item.at("default").dump();
            if(!dataId(f.id)||!ids.insert(f.id).second||!std::isfinite(f.minimum)||!std::isfinite(f.maximum)||f.minimum>f.maximum||!dataValueValid(f,item.at("default")))throw std::runtime_error("Invalid field/default/range: "+f.id);
            s.fields.push_back(std::move(f));
        }
        s.requiresTypes=j.value("requires",std::vector<std::string>{});s.excludes=j.value("excludes",std::vector<std::string>{});
        for(const auto& list:{s.requiresTypes,s.excludes})for(const auto& id:list)if(!dataId(id)||id==s.id)throw std::runtime_error("Invalid dependency/exclusion");
        std::set<unsigned> versions;
        if(j.contains("migrations"))for(const auto& m:j.at("migrations")) {
            DataMigration migration;migration.from=m.at("from");
            migration.rename=m.value("rename",decltype(migration.rename){});migration.remove=m.value("remove",std::vector<std::string>{});
            if(!migration.from||migration.from>=s.version||!versions.insert(migration.from).second)throw std::runtime_error("Invalid migration chain");
            s.migrations.push_back(std::move(migration));
        }
        schemas_.emplace(s.id,std::move(s));error.clear();return true;
    } catch(const std::exception& e){error=e.what();return false;}
}

bool DataComponentCatalog::migrate(DataComponentInstance& instance, std::string& error) const
{
    try {
        const auto* schema=find(instance.type);
        if(!schema||schema->asset!=instance.definition)throw std::runtime_error("Missing component definition: "+instance.type);
        if(!instance.version||instance.version>schema->version)throw std::runtime_error("Unsupported component version");
        auto candidate=instance;auto values=DataJson::parse(instance.values);
        if(!values.is_object())throw std::runtime_error("Expected component field object");
        while(candidate.version<schema->version) {
            const auto m=std::find_if(schema->migrations.begin(),schema->migrations.end(),[&](auto& v){return v.from==candidate.version;});
            if(m==schema->migrations.end())throw std::runtime_error("Missing explicit migration");
            for(const auto& [from,to]:m->rename)if(values.contains(from)) {
                if(values.contains(to))throw std::runtime_error("Migration field collision");
                values[to]=values.at(from);values.erase(from);
                if(auto ref=candidate.assetReferences.find(from);ref!=candidate.assetReferences.end()) {
                    candidate.assetReferences[to]=ref->second;candidate.assetReferences.erase(ref);
                }
            }
            for(const auto& id:m->remove){values.erase(id);candidate.assetReferences.erase(id);}
            ++candidate.version;
        }
        for(const auto& f:schema->fields) {
            if(!values.contains(f.id))values[f.id]=DataJson::parse(f.defaultJson);
            if(!dataValueValid(f,values.at(f.id)))throw std::runtime_error("Invalid field value: "+f.id);
            candidate.assetReferences.erase(f.id);
            if(f.type=="asset")if(auto id=Core::Uuid::parse(values.at(f.id).get<std::string>()))candidate.assetReferences[f.id]=*id;
        }
        candidate.values=values.dump();instance=std::move(candidate);error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}
bool DataComponentCatalog::available(const DataComponents& data,std::string_view type,std::string& error) const
{
    std::set<std::string> visiting, checked;
    std::function<bool(std::string_view)> visit=[&](std::string_view id) {
        if(checked.contains(std::string(id)))return true;
        const auto found=data.instances.find(id);const auto* schema=find(id);
        if(found==data.instances.end()||!schema){error="Missing required definition/instance: "+std::string(id);return false;}
        if(!visiting.insert(std::string(id)).second){error="Cyclic component dependencies";return false;}
        auto value=found->second;if(!migrate(value,error))return false;
        for(const auto& dependency:schema->requiresTypes)if(!visit(dependency))return false;
        for(const auto& excluded:schema->excludes)if(data.instances.contains(excluded)){error="Conflicting component: "+excluded;return false;}
        visiting.erase(std::string(id));checked.insert(std::string(id));return true;
    };
    return visit(type);
}
bool DataComponentCatalog::set(DataComponentInstance& instance,std::string_view field,std::string_view text,std::string& error) const
{
    try {
        auto candidate=instance;if(!migrate(candidate,error))return false;
        const auto* schema=find(candidate.type);
        const auto f=std::find_if(schema->fields.begin(),schema->fields.end(),[&](auto& v){return v.id==field;});
        if(f==schema->fields.end())throw std::runtime_error("Unknown field ID");
        if(text.size()>65536)throw std::runtime_error("Field value exceeds size limit");
        const auto value=DataJson::parse(text);if(!dataValueValid(*f,value))throw std::runtime_error("Field type/range mismatch");
        auto values=DataJson::parse(candidate.values);values[std::string(field)]=value;candidate.values=values.dump();
        candidate.assetReferences.erase(std::string(field));
        if(f->type=="asset")if(auto id=Core::Uuid::parse(value.get<std::string>()))candidate.assetReferences[std::string(field)]=*id;
        instance=std::move(candidate);return true;
    }catch(const std::exception& e){error=e.what();return false;}
}
std::optional<std::string> DataComponentCatalog::get(const DataComponentInstance& instance,std::string_view field) const
{
    auto candidate=instance;std::string error;if(!migrate(candidate,error))return {};
    const auto* s=find(candidate.type);if(std::none_of(s->fields.begin(),s->fields.end(),[&](auto& f){return f.id==field;}))return {};
    return DataJson::parse(candidate.values).at(std::string(field)).dump();
}

std::string serializeExtensions(const Scene& scene,Entity entity)
{
    if (!scene.hasComponent<ScriptComponent>(entity)) return R"({"data":[],"scripts":[]})";
    DataJson j{{"scripts",DataJson::array()},{"data",DataJson::array()}};
    for(auto* script:scene.getComponent<ScriptComponent>(entity).instances()) {
        DataJson params=DataJson::object();for(auto& [name,value]:script->parameters)params[name]=parameterJson(value);
        DataJson item{{"id",script->instanceId.toString()},{"asset",script->scriptAsset.isValid()?script->scriptAsset.toString():""},{"enabled",script->enabled},{"parameters",params}};
        if(script->fields) {
            DataJson references=DataJson::object();for(const auto& [field,asset]:script->fields->assetReferences)references[field]=asset.toString();
            item["component"]={{"type",script->fields->type},{"version",script->fields->version},{"values",DataJson::parse(script->fields->values)},{"references",references}};
        }
        j["scripts"].push_back(std::move(item));
    }
    return j.dump();
}
bool deserializeExtensions(Scene& scene,Entity entity,std::string_view text,std::string& error)
{
    try {
        if(text.size()>8*1024*1024)throw std::runtime_error("Extension exceeds size limit");
        const auto j=DataJson::parse(text);const auto& scripts=j.at("scripts");const auto& data=j.at("data");
        if(!scripts.is_array()||scripts.size()>64||!data.is_array()||!data.empty())throw std::runtime_error("Standalone data components must be migrated into Lua components");
        ScriptComponent component;std::set<Core::Uuid> ids;
        for(const auto& item:scripts) {
            ScriptInstance value;const auto id=Core::Uuid::parse(item.at("id").get<std::string>());
            if(!id||!ids.insert(*id).second)throw std::runtime_error("Invalid/duplicate script instance ID");
            value.instanceId=*id;const auto asset=item.at("asset").get<std::string>();
            const auto uuid=Core::Uuid::parse(asset);if(!asset.empty()&&!uuid)throw std::runtime_error("Invalid script asset");
            value.scriptAsset=uuid.value_or(Core::Uuid{});value.enabled=item.at("enabled").get<bool>();
            if(!item.at("parameters").is_object()||item.at("parameters").size()>1024)throw std::runtime_error("Invalid script parameters");
            for(auto& [name,param]:item.at("parameters").items())value.parameters.emplace(name,parameterValue(param));
            if(item.contains("component")) {
                const auto& field=item.at("component");
            DataComponentInstance state;state.type=field.at("type");const auto definitionId=std::optional(value.scriptAsset);
            if(!definitionId||!dataId(state.type)||!state.type.starts_with("project.")||!field.at("version").is_number_unsigned()||!field.at("values").is_object())throw std::runtime_error("Invalid data instance");
            state.definition=*definitionId;state.version=field.at("version");state.values=field.at("values").dump();
            if(field.contains("references")) {
                if(!field.at("references").is_object()||field.at("references").size()>1024)throw std::runtime_error("Invalid reference map");
                for(const auto& [fieldId,reference]:field.at("references").items()) {
                    const auto resource=Core::Uuid::parse(reference.get<std::string>());
                    if(!resource||!field.at("values").contains(fieldId)||field.at("values").at(fieldId)!=reference)throw std::runtime_error("Invalid preserved asset reference");
                    state.assetReferences.emplace(fieldId,*resource);
                }
            }
                if(!state.definition.isValid()||!state.version)throw std::runtime_error("Invalid script component state");
                value.fields=std::move(state);
            }
            if(ids.size()==1)static_cast<ScriptInstance&>(component)=std::move(value);else component.additional.push_back(std::move(value));
        }
        if(scripts.empty()!=!scene.hasComponent<ScriptComponent>(entity))throw std::runtime_error("Legacy script marker mismatch");
        if(!scripts.empty()) {
            const auto& legacy=scene.getComponent<ScriptComponent>(entity);
            if(legacy.scriptAsset!=component.scriptAsset||legacy.enabled!=component.enabled||legacy.parameters!=component.parameters)throw std::runtime_error("First script extension differs from legacy slot");
            scene.getComponent<ScriptComponent>(entity)=std::move(component);
        }
        error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}
}
