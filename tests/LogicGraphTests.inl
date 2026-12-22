#include <Arc/Scripting/LogicGraph.h>
#include <Arc/Physics/ScenePhysics.h>
#include <catch2/generators/catch_generators.hpp>

namespace {
using GraphJson=nlohmann::json;
struct GraphFixture {
    Arc::Scene::Scene scene;
    Arc::Scene::Entity entity=scene.createEntity("Graph");
    Arc::Core::Uuid asset=Arc::Core::Uuid::generate();
    Sources sources;
    GraphFixture() {scene.addComponent<Arc::Scene::ScriptComponent>(entity).scriptAsset=asset;}
    void set(GraphJson nodes,int budget=256,int frameBudget=2048) {
        auto compiled=Arc::Scripting::compileLogicGraph(GraphJson{{"version",1},{"nodes",nodes},{"budget",budget},{"frame_budget",frameBudget}}.dump());
        REQUIRE(compiled); sources.sources[asset]=compiled.source;
    }
    bool output(const Arc::Scripting::ScriptEngine& engine,std::string_view text) {
        return std::any_of(engine.diagnostics().begin(),engine.diagnostics().end(),[&](const auto& d){return d.message.find(text)!=std::string::npos;});
    }
};
GraphJson graphEntry(std::string next,std::string event="on_create") {return {{"id","start"},{"type","event"},{"event",event},{"next",next}};}
}

TEST_CASE("Logic graph validates bounded versioned documents before execution", "[logic-graph]") {
    using namespace Arc::Scripting;
    const auto compiled=compileLogicGraph(defaultLogicGraph());REQUIRE(compiled);CHECK(validateScriptSyntax(compiled.source));
    CHECK(compileLogicGraph(logicGraphDocument(compiled.source)).source==compiled.source);
    CHECK(logicGraphDocument("return {}").empty());
    for(const auto& text:{"{}","{\"version\":2,\"nodes\":[]}","{\"version\":1,\"nodes\":{}}","not json"})CHECK_FALSE(compileLogicGraph(text));
    GraphJson graph={{"version",1},{"nodes",{graphEntry("missing")}}};CHECK_FALSE(compileLogicGraph(graph.dump()));
    graph["nodes"]={graphEntry(""),graphEntry("")};CHECK_FALSE(compileLogicGraph(graph.dump()));
    graph["nodes"]={graphEntry("wait"),{{"id","wait"},{"type","wait"},{"frames",0}}};CHECK_FALSE(compileLogicGraph(graph.dump()));
    graph["nodes"][1]["frames"]=1;graph["nodes"][1]["seconds"]=1;CHECK_FALSE(compileLogicGraph(graph.dump()));
    graph["nodes"]=GraphJson::array({graphEntry("")});graph["budget"]=0;CHECK_FALSE(compileLogicGraph(graph.dump()));
    graph["budget"]=256;graph["nodes"][0]["x"]="bad";CHECK_FALSE(compileLogicGraph(graph.dump()));
    CHECK_FALSE(compileLogicGraph(std::string(128*1024+1,' ')));
}

TEST_CASE("Logic graph events branch and native fields execute in edge order", "[logic-graph]") {
    GraphFixture f;
    f.scene.addComponent<Arc::Scene::SpriteComponent>(f.entity);
    f.set({graphEntry("read"),{{"id","read"},{"type","read"},{"component","Sprite"},{"field","billboard"},{"output","flag"},{"next","condition"}},
        {{"id","condition"},{"type","branch"},{"input","flag"},{"equals",false},{"yes","write"},{"no","wrong"}},
        {{"id","write"},{"type","write"},{"component","Transform"},{"field","translation3D"},{"value",{{"x",3},{"y",4},{"z",5}}},{"next","good"}},
        {{"id","good"},{"type","debug"},{"value","branch passed"}},{{"id","wrong"},{"type","debug"},{"value","wrong branch"}}});
    Arc::Scripting::ScriptEngine engine(f.scene,f.sources.provider());REQUIRE(engine.start());
    CHECK(f.scene.getComponent<Arc::Scene::TransformComponent>(f.entity).translation==glm::vec3(3,4,5));
    CHECK(f.output(engine,"branch passed"));CHECK_FALSE(f.output(engine,"wrong branch"));
}

TEST_CASE("Logic graph waits preserve flow variables and resume only after their deadline", "[logic-graph]") {
    GraphFixture f;
    f.set({graphEntry("wait"),{{"id","wait"},{"type","wait"},{"frames",2},{"next","seconds"}},
        {{"id","seconds"},{"type","wait"},{"seconds",0.1},{"next","done"}},{{"id","done"},{"type","debug"},{"value","resumed"}}});
    Arc::Scripting::ScriptEngine engine(f.scene,f.sources.provider());REQUIRE(engine.start());
    engine.update(0.01);engine.update(0.01);CHECK_FALSE(f.output(engine,"resumed"));
    engine.update(0.01);CHECK_FALSE(f.output(engine,"resumed"));
    engine.update(0.05);CHECK_FALSE(f.output(engine,"resumed"));engine.update(0.1);CHECK(f.output(engine,"resumed"));
}

TEST_CASE("Logic graph channels cancel pending work and stop closes tasks", "[logic-graph]") {
    GraphFixture f;
    auto nodes=GraphJson::array({graphEntry("wait"),{{"id","wait"},{"type","wait"},{"frames",2},{"next","done"}},
        {{"id","done"},{"type","debug"},{"value","should not run"}},
        {{"id","cancelEvent"},{"type","event"},{"event","update"},{"next","cancel"}},
        {{"id","cancel"},{"type","cancel"},{"channel","start"}}});
    f.set(nodes);Arc::Scripting::ScriptEngine engine(f.scene,f.sources.provider());REQUIRE(engine.start());
    for(int i=0;i<8;++i)engine.update(0.01);CHECK_FALSE(f.output(engine,"should not run"));
    engine.stop();CHECK_FALSE(engine.running());
    nodes.erase(nodes.begin()+3,nodes.end());f.set(nodes);REQUIRE(engine.start());engine.stop();
    for(int i=0;i<8;++i)engine.update(0.01);CHECK_FALSE(f.output(engine,"should not run"));
}

TEST_CASE("Logic graph errors identify nodes and follow explicit fallback without invalid writes", "[logic-graph]") {
    GraphFixture f;
    f.set({graphEntry("invalid"),{{"id","invalid"},{"type","write"},{"component","Transform"},{"field","quaternion"},{"value",{{"x",0},{"y",0},{"z",0},{"w",0}}},{"error","fallback"}},
        {{"id","fallback"},{"type","debug"},{"input","error"}}});
    Arc::Scripting::ScriptEngine engine(f.scene,f.sources.provider());REQUIRE(engine.start());
    CHECK(f.scene.getComponent<Arc::Scene::TransformComponent>(f.entity).scale==glm::vec3(1));CHECK(f.output(engine,"Invalid component field value"));
    f.set({graphEntry("missingField"),{{"id","missingField"},{"type","read"},{"component","Transform"},{"field","absent"},{"output","result"}}});
    REQUIRE(engine.reload(f.asset));CHECK(f.output(engine,"Logic graph node missingField"));
}

TEST_CASE("Logic graph cycles and aggregate event work obey execution budgets", "[logic-graph]") {
    GraphFixture f;f.set({graphEntry("loop"),{{"id","loop"},{"type","branch"},{"value",true},{"equals",true},{"yes","loop"},{"no",""}}},8);
    Arc::Scripting::ScriptEngine engine(f.scene,f.sources.provider());REQUIRE(engine.start());CHECK(f.output(engine,"node loop: execution budget exceeded"));
    f.set({graphEntry("done"),{{"id","second"},{"type","event"},{"event","on_create"},{"next","done"}},{{"id","done"},{"type","debug"},{"value","budget"}}},32,3);
    REQUIRE(engine.reload(f.asset));CHECK(f.output(engine,"execution budget exceeded"));
}

TEST_CASE("Logic graph source strings cannot inject Lua and runtime validates embedded graph", "[logic-graph]") {
    GraphFixture f;const std::string text="中文\n\"; error('injected') -- \\ ";
    f.set({graphEntry("print"),{{"id","print"},{"type","debug"},{"value",text}}});
    Arc::Scripting::ScriptEngine engine(f.scene,f.sources.provider());REQUIRE(engine.start());
    REQUIRE(engine.diagnostics().size()==1);const auto& message=engine.diagnostics().front().message;
    CHECK(GraphJson::parse(message.substr(message.find('{'))).at("value").get<std::string>()==text);
    CHECK(std::none_of(engine.diagnostics().begin(),engine.diagnostics().end(),[](const auto& d){return d.severity==Arc::Scripting::ScriptDiagnosticSeverity::Error;}));
    engine.stop();f.sources.sources[f.asset]="-- ARC_LOGIC_GRAPH_V1 {\"version\":1,\"nodes\":[]}\nprint('unvalidated body')\nreturn {}";
    static_cast<void>(engine.start());CHECK(f.output(engine,"Expected 1..256 nodes"));CHECK_FALSE(f.output(engine,"unvalidated body"));
}

TEST_CASE("Logic graph invokes registered ordinary script component methods", "[logic-graph]") {
    using namespace Arc;GraphFixture f;
    const auto health=Core::Uuid::generate();const auto source=componentSource(healthMetadata(),"damage=function(self,amount) self.hp=self.hp-amount; return self.hp end");
    Scripting::ScriptComponentCatalog catalog;std::string error;REQUIRE(catalog.add(health,Scripting::parseScriptParameterSchema(source).componentJson,error));
    REQUIRE(catalog.attach(f.scene,f.entity,"project.Health",error));f.sources.sources[health]=source;
    f.set({graphEntry("call"),{{"id","call"},{"type","call"},{"component","project.Health"},{"method","damage"},{"value",25},{"output","hp"},{"next","branch"}},
        {{"id","branch"},{"type","branch"},{"input","hp"},{"equals",75},{"yes","done"},{"no",""}},{{"id","done"},{"type","debug"},{"value","script action passed"}}});
    Scripting::ScriptEngineConfig config;config.components=&catalog;Scripting::ScriptEngine engine(f.scene,f.sources.provider(),nullptr,nullptr,config);
    REQUIRE(engine.start());CHECK(f.output(engine,"script action passed"));
}

TEST_CASE("Logic graph physical queries use the existing worlds and expose unavailable runtime errors", "[logic-graph]") {
    using namespace Arc;GraphFixture f;
    const auto world=GENERATE(std::string("Box2D"),std::string("Jolt"));
    if(world=="Box2D")f.scene.addComponent<Scene::BoxCollider2DComponent>(f.entity);else f.scene.addComponent<Scene::Collider3DComponent>(f.entity);
    auto graph=GraphJson::array({graphEntry("query"),{{"id","query"},{"type","raycast"},{"world",world},{"origin",{{"x",-2},{"y",0},{"z",0}}},{"delta",{{"x",4},{"y",0},{"z",0}}},{"output","hits"},{"next","condition"}},
        {{"id","condition"},{"type","branch"},{"input","hits_hit"},{"equals",true},{"yes","point"},{"no",""}},
        {{"id","point"},{"type","overlap"},{"world",world},{"origin",{{"x",0},{"y",0},{"z",0}}},{"output","points"},{"next","pointCondition"}},
        {{"id","pointCondition"},{"type","branch"},{"input","points_count"},{"equals",1},{"yes","done"},{"no",""}},
        {{"id","done"},{"type","debug"},{"value","queried"}}});
    f.set(graph);Physics::ScenePhysics physics(f.scene);std::string error;REQUIRE(physics.start(error));
    Scripting::ScriptEngineConfig config;config.physics=&physics;Scripting::ScriptEngine engine(f.scene,f.sources.provider(),nullptr,nullptr,config);
    REQUIRE(engine.start());CHECK(f.output(engine,"queried"));engine.stop();physics.stop();
    static_cast<void>(engine.start());CHECK(f.output(engine,"node query"));CHECK(f.output(engine,"Physics runtime is unavailable"));
}

TEST_CASE("Logic graph lifecycle callbacks isolate instances and cancel on disable and reload", "[logic-graph]") {
    using namespace Arc;GraphFixture f;
    f.set({graphEntry("wait"),{{"id","wait"},{"type","wait"},{"frames",3},{"next","leak"}},{{"id","leak"},{"type","debug"},{"value","old work leaked"}},
        {{"id","disabled"},{"type","event"},{"event","on_disable"},{"next","disabledLog"}},{{"id","disabledLog"},{"type","debug"},{"value","disabled"}},
        {{"id","destroyed"},{"type","event"},{"event","on_destroy"},{"next","destroyedLog"}},{{"id","destroyedLog"},{"type","debug"},{"value","destroyed"}}});
    Scripting::ScriptEngine engine(f.scene,f.sources.provider());REQUIRE(engine.start());
    f.scene.getComponent<Scene::ScriptComponent>(f.entity).enabled=false;engine.update(0.016);
    CHECK(f.output(engine,"disabled"));CHECK(f.output(engine,"destroyed"));
    for(int i=0;i<8;++i)engine.update(0.016);CHECK_FALSE(f.output(engine,"old work leaked"));
    f.scene.getComponent<Scene::ScriptComponent>(f.entity).enabled=true;engine.update(0.016);
    f.set({graphEntry("fresh"),{{"id","fresh"},{"type","debug"},{"value","new graph"}}});REQUIRE(engine.reload(f.asset));
    for(int i=0;i<8;++i)engine.update(0.016);CHECK(f.output(engine,"new graph"));CHECK_FALSE(f.output(engine,"old work leaked"));
    const auto other=f.scene.createEntity("Other");f.scene.addComponent<Scene::ScriptComponent>(other).scriptAsset=f.asset;
    engine.update(0.016);CHECK(engine.instanceCount()==2);
}

TEST_CASE("Logic graph named events preserve filtering payloads and fixed update order", "[logic-graph]") {
    using namespace Arc;GraphFixture f;
    f.set({graphEntry("fixed","fixed_update"),{{"id","fixed"},{"type","debug"},{"input","event"}},
        {{"id","pulse"},{"type","event"},{"event","on_event"},{"name","pulse"},{"next","eventCondition"}},
        {{"id","eventCondition"},{"type","branch"},{"input","event.amount"},{"equals",12},{"yes","done"},{"no",""}},
        {{"id","done"},{"type","debug"},{"value","event received"}}});
    const auto sender=f.scene.createEntity("Sender");const auto asset=Core::Uuid::generate();f.scene.addComponent<Scene::ScriptComponent>(sender).scriptAsset=asset;
    f.sources.sources[asset]="return {update=function(self) if not self.sent then assert(Events.publish('pulse',{amount=12})); assert(Events.publish('other',{amount=12})); self.sent=true end end}";
    Scripting::ScriptEngine engine(f.scene,f.sources.provider());REQUIRE(engine.start());engine.fixedUpdate(0.125);engine.update(0.016);engine.update(0.016);
    std::string report;for(const auto& diagnostic:engine.diagnostics())report+=diagnostic.callback+": "+diagnostic.message+"\n";INFO(report);
    CHECK(f.output(engine,"0.125"));CHECK(f.output(engine,"event received"));
    CHECK(std::count_if(engine.diagnostics().begin(),engine.diagnostics().end(),[](const auto& d){return d.message.find("event received")!=std::string::npos;})==1);
}
