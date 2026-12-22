#include <Arc/Scripting/ScriptComponents.h>

namespace Arc::Scripting
{
namespace
{
Scene::DataComponents scriptFields(const Scene::Scene& scene,Scene::Entity entity)
{
    Scene::DataComponents result;
    if(scene.hasComponent<Scene::ScriptComponent>(entity))for(auto* script:scene.getComponent<Scene::ScriptComponent>(entity).instances())
        if(script->fields)result.instances[script->fields->type]=*script->fields;
    return result;
}
Scene::ScriptInstance* selectScript(Scene::Scene& scene,Scene::Entity entity,std::string_view type,Core::Uuid instance,std::string& error)
{
    Scene::ScriptInstance* selected=nullptr;
    if(scene.hasComponent<Scene::ScriptComponent>(entity))for(auto* script:scene.getComponent<Scene::ScriptComponent>(entity).instances())
        if(script->fields&&script->fields->type==type&&(!instance.isValid()||instance==script->instanceId)) {
            if(selected){error="Multiple instances: specify the component instance UUID";return nullptr;}selected=script;
        }
    if(!selected)error="Script component instance is missing";
    return selected;
}
}
bool ScriptComponentCatalog::add(Core::Uuid script,std::string_view metadata,std::string& error)
{return fields_.add(script,metadata,error);}
bool ScriptComponentCatalog::attach(Scene::Scene& scene,Scene::Entity entity,std::string_view type,std::string& error) const
{
    auto guard=scene.batchEntityChanges();const auto* definition=find(type);
    if(!definition||!scene.isAlive(entity)){error="Unknown script component type or entity";return false;}
    auto current=scriptFields(scene,entity);
    for(const auto& [id,value]:current.instances)if(const auto* other=find(id))
        if(std::find(other->excludes.begin(),other->excludes.end(),type)!=other->excludes.end()){error="Conflicting component: "+id;return false;}
    Scene::ScriptInstance instance;instance.scriptAsset=definition->asset;
    instance.fields=Scene::DataComponentInstance{definition->asset,definition->id,definition->version};
    if(!fields_.migrate(*instance.fields,error))return false;
    current.instances[definition->id]=*instance.fields;
    if(!fields_.available(current,type,error))return false;
    if(!scene.hasComponent<Scene::ScriptComponent>(entity))static_cast<Scene::ScriptInstance&>(scene.addComponent<Scene::ScriptComponent>(entity))=std::move(instance);
    else {auto& scripts=scene.getComponent<Scene::ScriptComponent>(entity);if(scripts.additional.size()>=63){error="At most 64 components per entity";return false;}scripts.additional.push_back(std::move(instance));}
    return true;
}
bool ScriptComponentCatalog::set(Scene::Scene& scene,Scene::Entity entity,std::string_view type,std::string_view field,std::string_view json,std::string& error,Core::Uuid instance) const
{
    auto* script=selectScript(scene,entity,type,instance,error);
    return script&&fields_.set(*script->fields,field,json,error);
}
bool ScriptComponentCatalog::remove(Scene::Scene& scene,Scene::Entity entity,std::string_view type,std::string& error,Core::Uuid instance) const
{
    auto guard=scene.batchEntityChanges();auto* script=selectScript(scene,entity,type,instance,error);if(!script)return false;
    const auto id=script->instanceId;auto all=scene.getComponent<Scene::ScriptComponent>(entity);
    std::size_t remaining=0;for(auto* s:all.instances())if(s->fields&&s->fields->type==type&&s->instanceId!=id)++remaining;
    if(!remaining)for(auto* s:all.instances())if(s->fields&&s->instanceId!=id)if(const auto* definition=find(s->fields->type))
        if(std::find(definition->requiresTypes.begin(),definition->requiresTypes.end(),type)!=definition->requiresTypes.end()){error="Component is required by "+definition->id;return false;}
    if(all.instanceId==id) {
        if(all.additional.empty())return scene.removeComponent<Scene::ScriptComponent>(entity);
        static_cast<Scene::ScriptInstance&>(all)=all.additional.front();all.additional.erase(all.additional.begin());
    } else std::erase_if(all.additional,[&](auto& value){return value.instanceId==id;});
    scene.getComponent<Scene::ScriptComponent>(entity)=std::move(all);return true;
}
bool ScriptComponentCatalog::validate(const Scene::Scene& scene,Scene::Entity entity,std::string& error) const
{
    auto all=scriptFields(scene,entity);
    if(scene.hasComponent<Scene::ScriptComponent>(entity))for(auto* script:scene.getComponent<Scene::ScriptComponent>(entity).instances())if(script->fields) {
        auto value=*script->fields;
        if(value.definition!=script->scriptAsset||!fields_.migrate(value,error)||!fields_.available(all,value.type,error))return false;
    }
    return true;
}
ScriptComponentCatalog loadScriptComponentCatalog(const std::filesystem::path& assetsRoot,const Assets::AssetRegistry& assets,std::vector<std::string>& diagnostics,ScriptModuleProvider modules)
{
    ScriptComponentCatalog catalog;std::error_code ec;const auto root=std::filesystem::weakly_canonical(assetsRoot,ec);
    if(ec){diagnostics.push_back("Assets root is unavailable");return catalog;}
    if(!modules)modules=[&](std::string_view name,ScriptSource& out,std::string& error){return loadProjectScriptModule(root,root/"Scripts",assets,name,out,error);};
    struct Definition {Core::Uuid asset;std::string metadata,type;};std::vector<Definition> definitions;std::map<std::string,unsigned> counts;
    for(const auto* record:assets.findByType(Assets::AssetType::Script)) {
        if(record->status==Assets::AssetImportStatus::Missing||record->status==Assets::AssetImportStatus::Failed)continue;
        const auto path=std::filesystem::weakly_canonical(root/record->relativePath,ec);const auto relative=path.lexically_relative(root);
        if(ec||relative.empty()||relative.is_absolute()||*relative.begin()=="..")continue;
        const auto size=std::filesystem::file_size(path,ec);if(ec||size>4*1024*1024)continue;
        std::ifstream input(path,std::ios::binary);const std::string text(std::istreambuf_iterator<char>{input},{});
        const auto schema=parseScriptParameterSchema(text,record->relativePath.generic_string(),modules);
        if(!schema){if(text.find("component")!=std::string::npos&&text.find("fields")!=std::string::npos)diagnostics.push_back(record->relativePath.generic_string()+": "+schema.error);continue;}
        if(schema.componentJson.empty())continue;
        Scene::DataComponentCatalog single;std::string error;if(!single.add(record->id,schema.componentJson,error)){diagnostics.push_back(error);continue;}
        const auto type=single.schemas().begin()->first;++counts[type];definitions.push_back({record->id,schema.componentJson,type});
    }
    for(const auto& definition:definitions) {
        if(counts[definition.type]!=1){diagnostics.push_back("Ambiguous script component type: "+definition.type);continue;}
        std::string error;if(!catalog.add(definition.asset,definition.metadata,error))diagnostics.push_back(error);
    }
    return catalog;
}
}
