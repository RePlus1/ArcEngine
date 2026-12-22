#include <Arc/Scene/DataComponent.h>
#include <Arc/Scene/Prefab.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Editor/LevelEditing.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/ScriptComponentAssets.h>
#include <Arc/Scripting/ScriptComponents.h>
#include <Arc/Editor/AssistantContext.h>
#include <Arc/Editor/AssistantPlan.h>
#include <Arc/Project/ProjectContext.h>
#include <nlohmann/json.hpp>
#include <iomanip>
#include <sstream>
namespace {
using ComponentJson=nlohmann::json;
ComponentJson healthMetadata(int version=1) {
 return {{"id","project.Health"},{"name","Health"},{"version",version},{"fields",{{{"id","hp"},{"type","number"},{"default",100},{"min",0},{"max",100}}}}};
}
std::string fixtureLua(const ComponentJson& value) {
 if(value.is_object()){std::string out="{";for(const auto& [key,child]:value.items())out+="["+ComponentJson(key).dump()+"]="+fixtureLua(child)+",";return out+"}";}
 if(value.is_array()){std::string out="{";for(const auto& child:value)out+=fixtureLua(child)+",";return out+"}";}return value.dump();
}
std::string componentSource(ComponentJson metadata=healthMetadata(),std::string behavior={}) {return "return {component="+fixtureLua(metadata)+(behavior.empty()?"":", "+behavior)+"}";}
struct UnifiedComponentFixture {
 std::filesystem::path root=std::filesystem::temp_directory_path()/("arc-unified-"+Arc::Core::Uuid::generate().toString());
 static Arc::Project::ProjectDefinition definition(){Arc::Project::ProjectDefinition d;d.projectId=Arc::Core::Uuid::generate();d.name="Unified";return d;}
 Arc::Project::ProjectContext project{definition(),root/"Game.arcproj"};Arc::Assets::AssetRegistry assets;Arc::Editor::EditorServices editor;
 Arc::Core::Uuid asset=Arc::Core::Uuid::generate();Arc::Scene::Entity entity;Arc::Editor::Assistant::ContextScope scope;
 UnifiedComponentFixture(){std::filesystem::create_directories(project.scriptsPath());std::filesystem::create_directories(project.settingsPath());std::ofstream(project.scriptsPath()/"Health.lua")<<componentSource();REQUIRE(assets.registerAsset(asset,Arc::Assets::AssetType::Script,"Scripts/Health.lua"));REQUIRE(assets.setImportStatus(asset,Arc::Assets::AssetImportStatus::Ready));REQUIRE(editor.configureProjectScripting(project,assets));entity=editor.editScene().createEntity();scope.entities={entity};scope.assets={asset};scope.includeReflection=true;}
 Arc::Editor::Assistant::PlanResult prepare(ComponentJson commands){auto context=Arc::Editor::Assistant::captureContext(project,editor,assets,scope);REQUIRE(context);Arc::AI::AIResponse r;r.text=ComponentJson{{"version",1},{"commands",commands}}.dump();return Arc::Editor::Assistant::preparePlan(r,*context.snapshot,project,editor,assets);}
};
}
TEST_CASE("Lua declares component metadata fields and behavior in one resource", "[custom-components][unified]") {
 using namespace Arc;const auto result=Scripting::parseScriptParameterSchema(componentSource(healthMetadata(),"take_damage=function(self,n) self.hp=self.hp-n end"));REQUIRE(result);CHECK_FALSE(result.componentJson.empty());CHECK(result.declarations.empty());
 auto bad=healthMetadata();bad["fields"][0]["default"]=-1;CHECK_FALSE(Scripting::parseScriptParameterSchema(componentSource(bad)));bad=healthMetadata();bad["fields"].push_back(bad["fields"][0]);CHECK_FALSE(Scripting::parseScriptParameterSchema(componentSource(bad)));
 CHECK_FALSE(Scripting::parseScriptParameterSchema(componentSource(healthMetadata(),"hp=40")));CHECK_FALSE(Scripting::parseScriptParameterSchema(componentSource(healthMetadata(),"parameters={{name='hp',type='number',default=40}}")));
 auto reserved=healthMetadata();reserved["fields"][0]["id"]="update";CHECK_FALSE(Scripting::parseScriptParameterSchema(componentSource(reserved)));auto empty=healthMetadata();empty["fields"]=ComponentJson::array();CHECK(Scripting::parseScriptParameterSchema(componentSource(empty)));CHECK_FALSE(Scripting::parseScriptParameterSchema("while true do end"));
}
TEST_CASE("self fields and queried component methods share one validated persisted value", "[custom-components][unified]") {
 using namespace Arc;Scene::Scene scene;auto entity=scene.createEntity();Sources sources;auto health=Core::Uuid::generate(),consumer=Core::Uuid::generate();
 sources.sources[health]=componentSource(healthMetadata(),"on_create=function(self) self.hp=90;self.temporary=7 end,take_damage=function(self,n) self.hp=self.hp-n end");
 sources.sources[consumer]="return {on_create=function(self) local h=Entity.get_component(Entity.id,'project.Health');assert(h.hp==90);h:take_damage(15);assert(h.get('hp')==75);assert(not h.set('hp',-1));assert(not pcall(function() h.hp=-1 end));h.hp=70;assert(h.hp==70) end}";
 auto& scripts=scene.addComponent<Scene::ScriptComponent>(entity);scripts.scriptAsset=health;Scene::ScriptInstance other;other.scriptAsset=consumer;scripts.additional.push_back(other);Scripting::ScriptEngine engine(scene,sources.provider());REQUIRE(engine.start());CHECK(engine.diagnostics().empty());REQUIRE(scripts.fields);CHECK(ComponentJson::parse(scripts.fields->values)["hp"]==70);CHECK_FALSE(scripts.parameters.contains("hp"));CHECK_FALSE(ComponentJson::parse(scripts.fields->values).contains("temporary"));
 auto text=Scene::SceneSerializer::serialize(scene);auto loaded=Scene::SceneSerializer::deserialize(text);REQUIRE(loaded);CHECK(Scene::SceneSerializer::serialize(*loaded.scene)==text);engine.stop();
}
TEST_CASE("Unified fields validate scalar vectors assets and preserve typed references", "[custom-components][unified]") {
 using namespace Arc;auto metadata=healthMetadata();metadata["fields"].push_back({{"id","title"},{"type","string"},{"default","hero"}});metadata["fields"].push_back({{"id","icon"},{"type","asset"},{"default",""}});metadata["fields"].push_back({{"id","alive"},{"type","bool"},{"default",true}});metadata["fields"].push_back({{"id","count"},{"type","integer"},{"default",1}});
 for(int n=2;n<=4;++n)metadata["fields"].push_back({{"id","v"+std::to_string(n)},{"type","vec"+std::to_string(n)},{"default",std::vector<int>(n,1)}});
 Scene::ScriptInstance instance;instance.scriptAsset=Core::Uuid::generate();auto schema=Scripting::parseScriptParameterSchema(componentSource(metadata));REQUIRE(schema);std::string error;REQUIRE(Scripting::prepareScriptComponent(instance,schema,error));Scene::DataComponentCatalog fields;REQUIRE(fields.add(instance.scriptAsset,schema.componentJson,error));auto asset=Core::Uuid::generate();
 REQUIRE(fields.set(*instance.fields,"title",ComponentJson(asset.toString()).dump(),error));CHECK(instance.fields->assetReferences.empty());REQUIRE(fields.set(*instance.fields,"icon",ComponentJson(asset.toString()).dump(),error));CHECK(instance.fields->assetReferences.at("icon")==asset);CHECK_FALSE(fields.set(*instance.fields,"v3","[1,2]",error));CHECK_FALSE(fields.set(*instance.fields,"count","1.5",error));
 Scene::Scene scene;auto e=scene.createEntity();static_cast<Scene::ScriptInstance&>(scene.addComponent<Scene::ScriptComponent>(e))=instance;auto restored=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));REQUIRE(restored);CHECK(restored.scene->getComponent<Scene::ScriptComponent>(e).fields->assetReferences.at("icon")==asset);
}
TEST_CASE("Unified field migrations are atomic and missing behavior preserves unknown values", "[custom-components][unified]") {
 using namespace Arc;Scene::ScriptInstance instance;instance.scriptAsset=Core::Uuid::generate();instance.parameters["hp"]=35.0;std::string error;auto v1=Scripting::parseScriptParameterSchema(componentSource());REQUIRE(Scripting::prepareScriptComponent(instance,v1,error));CHECK_FALSE(instance.parameters.contains("hp"));CHECK(ComponentJson::parse(instance.fields->values)["hp"]==35);
 auto values=ComponentJson::parse(instance.fields->values);values["unknown"]={{"keep",{1,2,3}}};instance.fields->values=values.dump();auto metadata=healthMetadata(2);metadata["fields"][0]["id"]="remaining";metadata["migrations"]={{{"from",1},{"rename",{{"hp","remaining"}}}}};auto v2=Scripting::parseScriptParameterSchema(componentSource(metadata));REQUIRE(v2);REQUIRE(Scripting::prepareScriptComponent(instance,v2,error));CHECK(instance.fields->version==2);CHECK(ComponentJson::parse(instance.fields->values)["remaining"]==35);
 auto before=*instance.fields;metadata["version"]=3;metadata.erase("migrations");auto bad=Scripting::parseScriptParameterSchema(componentSource(metadata));REQUIRE(bad);CHECK_FALSE(Scripting::prepareScriptComponent(instance,bad,error));CHECK(*instance.fields==before);CHECK_FALSE(Scripting::prepareScriptComponent(instance,Scripting::parseScriptParameterSchema("return {}"),error));CHECK(*instance.fields==before);
 Scene::Scene scene;auto e=scene.createEntity();static_cast<Scene::ScriptInstance&>(scene.addComponent<Scene::ScriptComponent>(e))=instance;auto text=Scene::SceneSerializer::serialize(scene);auto loaded=Scene::SceneSerializer::deserialize(text);REQUIRE(loaded);CHECK(Scene::SceneSerializer::serialize(*loaded.scene)==text);
}
TEST_CASE("Unified catalog enforces dependencies conflicts duplicates and scene borrow boundaries", "[custom-components][unified]") {
 using namespace Arc;Scripting::ScriptComponentCatalog catalog;std::string error;REQUIRE(catalog.add(Core::Uuid::generate(),healthMetadata().dump(),error));auto dep=healthMetadata();dep["id"]="project.Interaction";dep["requires"]={"project.Health"};REQUIRE(catalog.add(Core::Uuid::generate(),dep.dump(),error));auto conflict=healthMetadata();conflict["id"]="project.Dead";conflict["excludes"]={"project.Health"};REQUIRE(catalog.add(Core::Uuid::generate(),conflict.dump(),error));Scene::Scene scene;auto e=scene.createEntity();CHECK_FALSE(catalog.attach(scene,e,"project.Interaction",error));REQUIRE(catalog.attach(scene,e,"project.Health",error));CHECK_FALSE(catalog.attach(scene,e,"project.Dead",error));REQUIRE(catalog.attach(scene,e,"project.Interaction",error));CHECK_FALSE(catalog.remove(scene,e,"project.Health",error));{auto borrow=scene.borrowEntities();CHECK_THROWS(catalog.remove(scene,e,"project.Interaction",error));}REQUIRE(catalog.remove(scene,e,"project.Interaction",error));REQUIRE(catalog.attach(scene,e,"project.Health",error));CHECK_FALSE(catalog.set(scene,e,"project.Health","hp","50",error));auto id=scene.getComponent<Scene::ScriptComponent>(e).additional.front().instanceId;REQUIRE(catalog.set(scene,e,"project.Health","hp","50",error,id));
}
TEST_CASE("Unified fields survive prefab copy delete undo and independent identity", "[custom-components][unified]") {
 using namespace Arc;Scripting::ScriptComponentCatalog catalog;std::string error;REQUIRE(catalog.add(Core::Uuid::generate(),healthMetadata().dump(),error));Scene::Scene scene;auto root=scene.createEntity();REQUIRE(catalog.attach(scene,root,"project.Health",error));REQUIRE(catalog.set(scene,root,"project.Health","hp","35",error));auto text=Scene::SceneSerializer::serialize(scene);auto prefab=Scene::Prefab::capture(scene,root,error);REQUIRE(prefab);Scene::Scene target;auto a=prefab->instantiateSpatial(target,{0,0,0},error),b=prefab->instantiateSpatial(target,{1,0,0},error);REQUIRE(a);REQUIRE(b);CHECK(target.getComponent<Scene::ScriptComponent>(*a).instanceId!=target.getComponent<Scene::ScriptComponent>(*b).instanceId);CHECK(ComponentJson::parse(target.getComponent<Scene::ScriptComponent>(*a).fields->values)["hp"]==35);
 std::vector<Scene::Entity> copies;REQUIRE(Editor::duplicateSelection(scene,{root},1,{1,0,0},copies,error));CHECK(scene.getComponent<Scene::ScriptComponent>(copies.front()).fields->values==scene.getComponent<Scene::ScriptComponent>(root).fields->values);auto original=Scene::SceneSerializer::deserialize(text);REQUIRE(original);Editor::EditorServices editor(*original.scene);REQUIRE(editor.executeCommand(std::make_unique<Editor::DeleteEntityCommand>(root)));REQUIRE(editor.undo());CHECK(Scene::SceneSerializer::serialize(editor.editScene())==text);
}
TEST_CASE("AI uses ordinary component commands for Lua fields with preview undo and source guards", "[custom-components][unified][assistant]") {
 using namespace Arc;namespace A=Editor::Assistant;UnifiedComponentFixture f;ComponentJson add={{"id","component.add"},{"entities",{f.entity.id.toString()}},{"component","project.Health"}},set={{"id","entity.set_property"},{"entity",f.entity.id.toString()},{"component","project.Health"},{"property","hp"},{"value",45}};
 auto preview=f.prepare(ComponentJson::array({add,set}));INFO(preview.diagnostic.message);REQUIRE(preview);CHECK_FALSE(f.editor.editScene().hasComponent<Scene::ScriptComponent>(f.entity));REQUIRE(preview.plan->apply(f.project,f.editor,true).code==A::PlanError::None);CHECK(ComponentJson::parse(f.editor.editScene().getComponent<Scene::ScriptComponent>(f.entity).fields->values)["hp"]==45);REQUIRE(f.editor.undo());CHECK_FALSE(f.editor.editScene().hasComponent<Scene::ScriptComponent>(f.entity));REQUIRE(f.editor.redo());auto bad=set;bad["value"]=-1;CHECK_FALSE(f.prepare(ComponentJson::array({bad})));auto changed=set;changed["value"]=46;auto stale=f.prepare(ComponentJson::array({changed}));REQUIRE(stale);std::ofstream(f.project.scriptsPath()/"Health.lua")<<componentSource()<<"\n";CHECK(stale.plan->apply(f.project,f.editor,true).code==A::PlanError::Stale);f.scope.assets.clear();CHECK_FALSE(f.prepare(ComponentJson::array({set})));CHECK_FALSE(f.prepare(ComponentJson::array({{{"id","data.add"},{"entities",{f.entity.id.toString()}},{"component","project.Health"}}})));
}
TEST_CASE("AI proposes a complete Lua component in one reversible file", "[custom-components][unified][assistant]") {
 using namespace Arc;namespace A=Editor::Assistant;UnifiedComponentFixture f;auto newMetadata=healthMetadata();newMetadata["id"]="project.NewHealth";auto plan=f.prepare(ComponentJson::array({{{"id","script.propose"},{"path","Assets/Scripts/New.lua"},{"text",componentSource(newMetadata,"take_damage=function(self,n) self.hp=math.max(0,self.hp-n) end")}}}));INFO(plan.diagnostic.message);REQUIRE(plan);auto invalid=newMetadata;invalid["fields"][0]["default"]=-1;CHECK_FALSE(f.prepare(ComponentJson::array({{{"id","script.propose"},{"path","Assets/Scripts/Invalid.lua"},{"text",componentSource(invalid)}}})));REQUIRE(plan.plan->apply(f.project,f.editor,true).code==A::PlanError::None);CHECK(std::filesystem::exists(f.project.scriptsPath()/"New.lua"));REQUIRE(f.editor.undo());CHECK_FALSE(std::filesystem::exists(f.project.scriptsPath()/"New.lua"));REQUIRE(f.editor.redo());CHECK_FALSE(f.prepare(ComponentJson::array({{{"id","data.propose"},{"path","Assets/New.arccomponent"},{"text",healthMetadata().dump()}}})));
}
TEST_CASE("Lua component catalogs isolate identical UUIDs and reject duplicate type definitions", "[custom-components][unified]") {
 using namespace Arc;UnifiedComponentFixture a,b;REQUIRE(b.assets.unregisterAsset(b.asset));b.asset=a.asset;REQUIRE(b.assets.registerAsset(b.asset,Assets::AssetType::Script,"Scripts/Health.lua"));auto meta=healthMetadata();meta["fields"][0]["default"]=20;std::ofstream(b.project.scriptsPath()/"Health.lua")<<componentSource(meta);b.editor.refreshScriptComponents();std::string error;REQUIRE(a.editor.components().attach(a.editor.editScene(),a.entity,"project.Health",error));REQUIRE(b.editor.components().attach(b.editor.editScene(),b.entity,"project.Health",error));CHECK(ComponentJson::parse(a.editor.editScene().getComponent<Scene::ScriptComponent>(a.entity).fields->values)["hp"]==100);CHECK(ComponentJson::parse(b.editor.editScene().getComponent<Scene::ScriptComponent>(b.entity).fields->values)["hp"]==20);a.editor.closeProject();CHECK(a.editor.components().schemas().empty());CHECK_FALSE(b.editor.components().schemas().empty());auto other=Core::Uuid::generate();REQUIRE(b.assets.registerAsset(other,Assets::AssetType::Script,"Scripts/Other.lua"));std::ofstream(b.project.scriptsPath()/"Other.lua")<<componentSource();b.editor.refreshScriptComponents();CHECK(b.editor.components().schemas().empty());CHECK_FALSE(b.editor.componentDiagnostics().empty());
}
TEST_CASE("Retired standalone data requires migration rather than a parallel runtime path", "[custom-components][unified]") {
 using namespace Arc;Scene::Scene scene;auto e=scene.createEntity();auto text=Scene::SceneSerializer::serialize(scene);auto ext=ComponentJson::parse(Scene::serializeExtensions(scene,e));ext["data"].push_back({{"type","project.Health"},{"values",{{"hp",25}}}});std::ostringstream quoted;quoted<<"extensions "<<std::quoted(ext.dump());auto begin=text.find("extensions "),end=text.find('\n',begin);text.replace(begin,end-begin,quoted.str());auto result=Scene::SceneSerializer::deserialize(text);CHECK_FALSE(result);CHECK(result.message.find("migrated")!=std::string::npos);
}
TEST_CASE("C3 ordered duplicate scripts isolate errors reload enable state and messages", "[custom-components][c3]")
{
    using namespace Arc;Scene::Scene scene;auto e=scene.createEntity();Sources sources;
    const auto first=Core::Uuid::generate(),second=Core::Uuid::generate(),bad=Core::Uuid::generate();
    sources.sources[first]="return { update=function(self) local p=Transform.get_local_position(); Transform.set_local_position(Vec3(p.x*10+1,0,0)) end }";
    sources.sources[second]="return { update=function(self) local p=Transform.get_local_position(); Transform.set_local_position(Vec3(p.x*10+2,0,0)) end }";
    sources.sources[bad]="return {update=function(self) error('isolated') end}";
    auto& scripts=scene.addComponent<Scene::ScriptComponent>(e);scripts.scriptAsset=first;
    Scene::ScriptInstance b;b.scriptAsset=bad;scripts.additional.push_back(b);b={};b.scriptAsset=second;scripts.additional.push_back(b);
    Scripting::ScriptEngine engine(scene,sources.provider());REQUIRE(engine.start());engine.update(0.1);
    CHECK(scene.getComponent<Scene::TransformComponent>(e).translation.x==12);CHECK(engine.instanceCount()==3);
    scripts.additional[1].enabled=false;engine.update(0.1);CHECK(scene.getComponent<Scene::TransformComponent>(e).translation.x==121);
    scripts.additional[1].enabled=true;scene.getComponent<Scene::TransformComponent>(e).translation.x=0;
    engine.update(0.1);CHECK(scene.getComponent<Scene::TransformComponent>(e).translation.x==12);
    std::swap(static_cast<Scene::ScriptInstance&>(scripts),scripts.additional[1]);scene.getComponent<Scene::TransformComponent>(e).translation.x=0;
    engine.update(0.1);CHECK(scene.getComponent<Scene::TransformComponent>(e).translation.x==21);
    REQUIRE(engine.reload(scripts.instanceId));engine.stop();CHECK(engine.instanceCount()==0);
}

TEST_CASE("C3 messages and event subscriptions are per script instance", "[custom-components][c3]")
{
    using namespace Arc;Scene::Scene scene;auto e=scene.createEntity();Sources sources;auto asset=Core::Uuid::generate();
    sources.sources[asset]="return {on_create=function(self) Events.subscribe('ping') end, update=function(self) Events.publish('ping') end, on_event=function(self) local p=Transform.get_local_position();Transform.set_local_position(Vec3(p.x+1,0,0)) end}";
    auto& scripts=scene.addComponent<Scene::ScriptComponent>(e);scripts.scriptAsset=asset;Scene::ScriptInstance other;other.scriptAsset=asset;scripts.additional.push_back(other);
    Scripting::ScriptEngine engine(scene,sources.provider());REQUIRE(engine.start());engine.update(0.1);
    CHECK(scene.getComponent<Scene::TransformComponent>(e).translation.x==4);
    scripts.additional.clear();engine.update(0.1);CHECK(engine.instanceCount()==1);
    CHECK(scene.getComponent<Scene::TransformComponent>(e).translation.x==5);engine.stop();
}

TEST_CASE("C3 reloading one duplicate preserves the other instance state and tags diagnostics", "[custom-components][c3]")
{
    using namespace Arc;Scene::Scene scene;auto e=scene.createEntity();Sources sources;const auto asset=Core::Uuid::generate();
    sources.sources[asset]=R"(local count=0
      return { parameters={{name='axis',type='integer',default=1,min=1,max=2}},
        update=function(self) count=count+1;local p=Transform.get_local_position();if params.axis==1 then p.x=count else p.y=count end;Transform.set_local_position(p) end })";
    auto& scripts=scene.addComponent<Scene::ScriptComponent>(e);scripts.scriptAsset=asset;Scene::ScriptInstance other;other.scriptAsset=asset;other.parameters["axis"]=std::int64_t(2);scripts.additional.push_back(other);
    Scripting::ScriptEngine engine(scene,sources.provider());REQUIRE(engine.start());engine.update(0.1);engine.update(0.1);
    REQUIRE(engine.reload(scripts.instanceId));engine.update(0.1);CHECK(scene.getComponent<Scene::TransformComponent>(e).translation==glm::vec3(1,3,0));
    sources.sources[asset]="return { update=function(self) error('one failure per instance') end }";REQUIRE(engine.reload(asset));engine.update(0.1);
    REQUIRE(engine.diagnostics().size()==2);CHECK(engine.diagnostics()[0].scriptInstance!=engine.diagnostics()[1].scriptInstance);
    engine.stop();
}

TEST_CASE("C3 failed source recovery and closing removed instances release all runtime state", "[custom-components][c3]")
{
    using namespace Arc;Scene::Scene scene;auto e=scene.createEntity();Sources sources;const auto asset=Core::Uuid::generate();
    sources.sources[asset]="invalid lua !";auto& scripts=scene.addComponent<Scene::ScriptComponent>(e);scripts.scriptAsset=asset;
    Scripting::ScriptEngine engine(scene,sources.provider());CHECK_FALSE(engine.start());CHECK(engine.instanceCount()==0);
    sources.sources[asset]="return {on_destroy=function(self) print('closed instance') end}";REQUIRE(engine.reload(scripts.instanceId));REQUIRE(engine.instanceCount()==1);
    REQUIRE(scene.removeComponent<Scene::ScriptComponent>(e));engine.stop();CHECK(engine.instanceCount()==0);
    CHECK(std::any_of(engine.diagnostics().begin(),engine.diagnostics().end(),[](auto& d){return d.message=="closed instance";}));
}


TEST_CASE("Unified duplicate instances and cached cross-component handles remain isolated across reload", "[custom-components][unified]") {
 using namespace Arc;Sources sources;Scene::Scene scene;auto e=scene.createEntity();auto asset=Core::Uuid::generate(),observer=Core::Uuid::generate();std::string error;Scripting::ScriptComponentCatalog catalog;REQUIRE(catalog.add(asset,healthMetadata().dump(),error));REQUIRE(catalog.attach(scene,e,"project.Health",error));REQUIRE(catalog.attach(scene,e,"project.Health",error));auto& scripts=scene.getComponent<Scene::ScriptComponent>(e);auto second=scripts.additional.front().instanceId;REQUIRE(catalog.set(scene,e,"project.Health","hp","50",error,second));
 sources.sources[asset]=componentSource(healthMetadata(),"leak=function(self) return function() Transform.set_local_position(Vec3(999,0,0)) end end");
 sources.sources[observer]="return {on_create=function(self) self.cached=Entity.get_component(Entity.id,'project.Health','"+second.toString()+"');self.leaked=self.cached:leak() end,update=function(self) assert(self.cached.hp==nil);assert(not self.cached.set('hp',0));assert(not pcall(self.leaked));local fresh=Entity.get_component(Entity.id,'project.Health','"+second.toString()+"');fresh.hp=60 end}";
 Scene::ScriptInstance other;other.scriptAsset=observer;scripts.additional.push_back(other);Scripting::ScriptEngine engine(scene,sources.provider());REQUIRE(engine.start());REQUIRE(engine.reload(second));engine.update(0.1);CHECK(engine.diagnostics().empty());CHECK(ComponentJson::parse(scripts.fields->values)["hp"]==100);CHECK(ComponentJson::parse(scripts.additional.front().fields->values)["hp"]==60);CHECK(scene.getComponent<Scene::TransformComponent>(e).translation.x==0);engine.stop();
}
