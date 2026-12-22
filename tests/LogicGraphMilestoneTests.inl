#include <Arc/Assets/AssetScanner.h>
#include <Arc/Project/ProjectSerializer.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include "../src/ArcScripting/LogicGraphBindings.h"

namespace {
GraphJson milestoneNodes() {
    return {graphEntry("write"),
        {{"id","write"},{"type","write"},{"component","Transform"},{"field","translation3D"},{"value",{{"x",7},{"y",0},{"z",0}}},{"next","wait"}},
        {{"id","wait"},{"type","wait"},{"frames",1},{"next","invalid"}},
        {{"id","invalid"},{"type","write"},{"component","Transform"},{"field","quaternion"},{"value",{{"x",0},{"y",0},{"z",0},{"w",0}}},{"error","fallback"}},
        {{"id","fallback"},{"type","write"},{"component","Transform"},{"field","translation3D"},{"value",{{"x",9},{"y",0},{"z",0}}},{"next","done"}},
        {{"id","done"},{"type","debug"},{"value","0.8 export passed"}},
        {{"id","enabled"},{"type","event"},{"event","on_enable"},{"next","enableLog"}},{{"id","enableLog"},{"type","debug"},{"value","enabled"}},
        {{"id","fixedEvent"},{"type","event"},{"event","fixed_update"},{"next","fixedLog"}},{{"id","fixedLog"},{"type","debug"},{"input","event"}}};
}
}

TEST_CASE("Logic IR resolves jumps entries constants and source mapping without layout metadata", "[logic-graph][logic-ir]") {
    using namespace Arc::Scripting;
    const auto document=GraphJson{{"version",1},{"nodes",milestoneNodes()}};
    auto compiled=compileLogicGraph(document.dump());REQUIRE(compiled);
    REQUIRE(compiled.program.instructions.size()==10);CHECK(compiled.program.entries==std::vector<std::size_t>{0,6,8});
    CHECK(compiled.program.instructions[0].opcode==LogicOpcode::Event);CHECK(compiled.program.instructions[0].next==1);
    CHECK(compiled.program.instructions[3].node=="invalid");CHECK(compiled.program.instructions[3].error==4);CHECK(compiled.program.instructions[5].next==LogicGraphEnd);
    CHECK(compiled.source.find("byId")==std::string::npos);CHECK(compiled.source.find("n.type")==std::string::npos);
    auto moved=document;moved["nodes"][0]["x"]=900;moved["nodes"][0]["y"]=300;
    const auto other=compileLogicGraph(moved.dump());REQUIRE(other);
    for(std::size_t i=0;i<compiled.program.instructions.size();++i)CHECK(compiled.program.instructions[i].operands==other.program.instructions[i].operands);
    moved["nodes"][1]["type"]="ai";const auto reserved=compileLogicGraph(moved.dump());CHECK_FALSE(reserved);CHECK(reserved.error.find("stage 19")!=std::string::npos);CHECK(reserved.program.instructions.empty());
}

TEST_CASE("Logic observations retain latest structured values per node within fixed bounds", "[logic-graph][logic-ir]") {
    using namespace Arc;GraphFixture f;
    f.set({graphEntry("value","update"),{{"id","value"},{"type","debug"},{"input","event"}}});
    Scripting::ScriptEngine engine(f.scene,f.sources.provider());REQUIRE(engine.start());
    for(int i=1;i<=300;++i)engine.update(i*0.001);
    REQUIRE(engine.diagnostics().size()==1);const auto& diagnostic=engine.diagnostics().front();
    CHECK(diagnostic.kind==Scripting::ScriptDiagnosticKind::GraphObservation);CHECK(diagnostic.callback=="value");CHECK(diagnostic.repeatCount==300);
    auto snapshot=GraphJson::parse(diagnostic.message.substr(diagnostic.message.find('{')));CHECK(snapshot["value"].get<double>()==0.3);CHECK(snapshot["variables"]["event"].get<double>()==0.3);
    sol::state lua;lua.open_libraries(sol::lib::base);auto table=lua.create_table();table["self"]=table;table["huge"]=std::string(20000,'a');
    const auto bounded=Scripting::graphSnapshot(sol::make_object(lua,table));CHECK(bounded.size()<=4096);CHECK_NOTHROW(GraphJson::parse(bounded));
    table["self"]=sol::nil; // release this test's explicit reference cycle
}

TEST_CASE("Logic lifecycle execution preserves entry and shutdown ordering", "[logic-graph][logic-lifecycle]") {
    using namespace Arc;GraphFixture f;
    GraphJson nodes=GraphJson::array();
    for(const auto& entry:std::vector<std::pair<std::string,std::string>>{{"create1","on_create"},{"create2","on_create"},{"enable","on_enable"},{"fixed","fixed_update"},{"update","update"},{"disable","on_disable"},{"destroy","on_destroy"}}) {
        nodes.push_back({{"id",entry.first+"Entry"},{"type","event"},{"event",entry.second},{"next",entry.first}});
        nodes.push_back({{"id",entry.first},{"type","debug"},{"value",entry.first}});
    }
    f.set(nodes);Scripting::ScriptEngine engine(f.scene,f.sources.provider());REQUIRE(engine.start());engine.fixedUpdate(0.01);engine.update(0.02);engine.stop();
    std::vector<std::string> actual;for(const auto& d:engine.diagnostics())if(d.kind==Scripting::ScriptDiagnosticKind::GraphObservation)actual.push_back(d.callback);
    CHECK(actual==std::vector<std::string>{"create1","create2","enable","fixed","update","disable","destroy"});
}

TEST_CASE("Logic scene and Prefab files reopen with remapped targets and Editor Play restores state", "[logic-graph][logic-lifecycle]") {
    using namespace Arc;
    const auto root=std::filesystem::temp_directory_path()/("arc-logic-lifecycle-"+Core::Uuid::generate().toString());
    Project::ProjectDefinition definition;definition.projectId=Core::Uuid::generate();definition.name="Logic lifecycle";
    Project::ProjectContext project(definition,root/"Logic.arcproj");std::filesystem::create_directories(project.scriptsPath());std::filesystem::create_directories(project.scenesPath());
    auto nodes=milestoneNodes();nodes[1]["target_input"]="params.child";nodes[3]["target_input"]="params.child";nodes[4]["target_input"]="params.child";
    const auto compiled=Scripting::compileLogicGraph(GraphJson{{"version",1},{"nodes",nodes}}.dump());REQUIRE(compiled);
    {std::ofstream file(project.scriptsPath()/"Flow.lua",std::ios::binary);file<<compiled.source;}
    Assets::AssetRegistry assets;Assets::AssetScanner scanner(project.assetsPath(),assets);REQUIRE(scanner.scan().succeeded());
    const auto* script=assets.find(std::filesystem::path("Scripts/Flow.lua"));REQUIRE(script);
    Scene::Scene source("Logic lifecycle");const auto parent=source.createEntity("Graph"),child=source.createEntity("Child");REQUIRE(source.setParent(child,parent));
    auto& instance=source.addComponent<Scene::ScriptComponent>(parent);instance.scriptAsset=script->id;instance.parameters["child"]=Scene::EntityReference{child.id};
    std::string error;const auto sceneFile=project.scenesPath()/"Flow.arcscene";REQUIRE(Scene::SceneSerializer::save(source,sceneFile,&error));
    auto loaded=Scene::SceneSerializer::load(sceneFile);REQUIRE(loaded);const auto original=Scene::SceneSerializer::serialize(*loaded.scene);
    const auto prefab=Scene::Prefab::capture(*loaded.scene,parent,error);REQUIRE(prefab);const auto prefabFile=project.assetsPath()/"Flow.arcprefab";REQUIRE(Scene::PrefabSerializer::save(*prefab,prefabFile,error));
    auto reopened=Scene::PrefabSerializer::load(prefabFile,error);REQUIRE(reopened);Scene::Scene target;
    const auto copy=reopened->instantiate(target,{},error);REQUIRE(copy);const auto& copied=target.getComponent<Scene::ScriptComponent>(*copy);
    const auto childCopy=std::get<Scene::EntityReference>(copied.parameters.at("child")).id;CHECK(childCopy!=child.id);CHECK(copied.instanceId!=instance.instanceId);
    Scripting::ProjectScriptRuntime prefabRuntime(target,project,assets);REQUIRE(prefabRuntime.start());for(int i=0;i<5;++i)prefabRuntime.update(1.0/60);
    CHECK(target.getComponent<Scene::TransformComponent>({childCopy}).translation.x==9);CHECK(target.getComponent<Scene::TransformComponent>(*copy).translation.x==0);prefabRuntime.close();
    Editor::EditorServices editor(*loaded.scene);REQUIRE(editor.configureProjectScripting(project,assets));
    for(int run=0;run<2;++run) {
        REQUIRE(editor.enterPlayMode());REQUIRE(editor.runtimeScene());CHECK(editor.runtimeScene()->getComponent<Scene::TransformComponent>(child).translation.x==7);
        REQUIRE(editor.pausePlayMode());CHECK(editor.runtimeScene()->getComponent<Scene::TransformComponent>(child).translation.x==7);
        REQUIRE(editor.stepPlayMode());REQUIRE(editor.resumePlayMode());for(int i=0;i<5;++i)REQUIRE(editor.tickRuntime());
        CHECK(editor.runtimeScene()->getComponent<Scene::TransformComponent>(child).translation.x==9);
        for(const auto& d:editor.scriptDiagnostics())CHECK(d.severity!=Scripting::ScriptDiagnosticSeverity::Error);
        REQUIRE(editor.stopPlayMode());CHECK(Scene::SceneSerializer::serialize(editor.editScene())==original);
    }
    editor.closeProject();
}

TEST_CASE("Generate standalone 0.8 logic graph export fixture", "[.logic-graph-fixture]") {
    using namespace Arc;
    const char* destination=std::getenv("ARC_LOGIC_GRAPH_EXPORT_PROJECT");REQUIRE(destination);
    const auto path=std::filesystem::path(destination);REQUIRE(path.is_absolute());
    Project::ProjectDefinition definition;definition.projectId=Core::Uuid::generate();definition.name="Logic Graph 0.8";
    Project::ProjectContext context(definition,path);std::filesystem::create_directories(context.scriptsPath());std::filesystem::create_directories(context.scenesPath());std::filesystem::create_directories(context.settingsPath());
    const auto compiled=Scripting::compileLogicGraph(GraphJson{{"version",1},{"nodes",milestoneNodes()}}.dump());REQUIRE(compiled);
    {std::ofstream file(context.scriptsPath()/"Flow.lua",std::ios::binary);file<<compiled.source;}
    Assets::AssetRegistry assets;Assets::AssetScanner scanner(context.assetsPath(),assets);REQUIRE(scanner.scan().succeeded());const auto* script=assets.find(std::filesystem::path("Scripts/Flow.lua"));REQUIRE(script);
    Scene::Scene scene("Logic Graph 0.8");const auto camera=scene.createEntity("Camera");scene.addComponent<Scene::CameraComponent>(camera).primary=true;scene.getComponent<Scene::TransformComponent>(camera).translation.x=9;
    const auto entity=scene.createEntity("Logic graph");scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset=script->id;scene.addComponent<Scene::SpriteComponent>(entity).tint={0.3F,0.8F,0.4F,1};
    std::string error;REQUIRE(Scene::SceneSerializer::save(scene,context.scenesPath()/"Flow.arcscene",&error));
    const auto prefab=Scene::Prefab::capture(scene,entity,error);REQUIRE(prefab);REQUIRE(Scene::PrefabSerializer::save(*prefab,context.assetsPath()/"Flow.arcprefab",error));
    REQUIRE(scanner.scan().succeeded());const auto* startup=assets.find(std::filesystem::path("Scenes/Flow.arcscene"));REQUIRE(startup);definition.startupScene=startup->id;
    REQUIRE(Project::ProjectSerializer::saveAtomic(definition,path,&error));
}
