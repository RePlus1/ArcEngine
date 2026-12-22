#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Scripting/ScriptComponents.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Runtime/InputState.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace
{
class ScriptProjectRoots final
{
public:
    ScriptProjectRoots()
        : root_(std::filesystem::temp_directory_path()
              / ("arcengine-script-projects-"
                  + Arc::Core::Uuid::generate().toString()))
    {
        std::filesystem::create_directories(root_);
    }

    ~ScriptProjectRoots()
    {
        std::error_code error;
        // Retain the fixture: directory cleanup requires explicit user approval.
    }

    Arc::Project::ProjectContext createContext(
        const std::string& directory,
        const std::string& name) const
    {
        Arc::Project::ProjectDefinition definition;
        definition.projectId = Arc::Core::Uuid::generate();
        definition.name = name;
        Arc::Project::ProjectContext context(
            definition, root_ / directory / (name + ".arcproj"));
        std::filesystem::create_directories(context.scriptsPath());
        return context;
    }

    static void writeScript(
        const Arc::Project::ProjectContext& context,
        const std::string& text)
    {
        std::ofstream output(
            context.scriptsPath() / "Shared.lua",
            std::ios::binary | std::ios::trunc);
        output << text;
    }

private:
    std::filesystem::path root_;
};

Arc::Scene::Entity addScript(
    Arc::Scene::Scene& scene,
    const Arc::Core::Uuid scriptId)
{
    const auto entity = scene.createEntity("Scripted");
    scene.addComponent<Arc::Scene::ScriptComponent>(entity).scriptAsset = scriptId;
    return entity;
}

std::string positionScript(const int x)
{
    return "return { update = function(self, dt) "
        "Transform.set_local_position(Vec3(" + std::to_string(x) + ", 0, Transform.get_local_position().z)) end }\n";
}
}

TEST_CASE("Project script runtimes isolate identical asset IDs and reload state",
    "[project][scripting][isolation]")
{
    using namespace Arc;
    ScriptProjectRoots roots;
    const Project::ProjectContext projectA = roots.createContext("A", "ProjectA");
    const Project::ProjectContext projectB = roots.createContext("B", "ProjectB");
    REQUIRE(projectA.definition().projectId != projectB.definition().projectId);
    REQUIRE(projectA.sessionId() != projectB.sessionId());

    const Core::Uuid sharedScriptId = Core::Uuid::generate();
    Assets::AssetRegistry assetsA;
    Assets::AssetRegistry assetsB;
    REQUIRE(assetsA.registerAsset(
        sharedScriptId, Assets::AssetType::Script, "Scripts/Shared.lua"));
    REQUIRE(assetsB.registerAsset(
        sharedScriptId, Assets::AssetType::Script, "Scripts/Shared.lua"));
    ScriptProjectRoots::writeScript(projectA, positionScript(1));
    ScriptProjectRoots::writeScript(projectB, positionScript(2));

    Scene::Scene sceneA("A");
    Scene::Scene sceneB("B");
    const Scene::Entity entityA = addScript(sceneA, sharedScriptId);
    const Scene::Entity entityB = addScript(sceneB, sharedScriptId);
    Scripting::ProjectScriptRuntime runtimeA(sceneA, projectA, assetsA);
    Scripting::ProjectScriptRuntime runtimeB(sceneB, projectB, assetsB);
    REQUIRE(runtimeA.start());
    REQUIRE(runtimeB.start());
    runtimeA.update(1.0 / 60.0);
    runtimeB.update(1.0 / 60.0);
    REQUIRE(sceneA.getComponent<Scene::TransformComponent>(entityA).translation.x == 1.0F);
    REQUIRE(sceneB.getComponent<Scene::TransformComponent>(entityB).translation.x == 2.0F);

    ScriptProjectRoots::writeScript(projectA, positionScript(3));
    REQUIRE(runtimeA.reload(sharedScriptId));
    runtimeA.update(1.0 / 60.0);
    runtimeB.update(1.0 / 60.0);
    REQUIRE(sceneA.getComponent<Scene::TransformComponent>(entityA).translation.x == 3.0F);
    REQUIRE(sceneB.getComponent<Scene::TransformComponent>(entityB).translation.x == 2.0F);

    runtimeA.close();
    REQUIRE_FALSE(runtimeA.running());
    REQUIRE(runtimeA.instanceCount() == 0);
    REQUIRE(runtimeB.running());
    runtimeB.close();
}

TEST_CASE("Project runtime delivers Jolt source metadata and defers collision destruction", "[physics-lifecycle][project][scripting]")
{
    using namespace Arc;
    ScriptProjectRoots roots;const auto project=roots.createContext("Jolt","Jolt");
    Assets::AssetRegistry assets;const auto script=Core::Uuid::generate();
    REQUIRE(assets.registerAsset(script,Assets::AssetType::Script,"Scripts/Shared.lua"));
    Scene::Scene scene;auto settings=scene.physicsSettings();REQUIRE(scene.setPhysicsSettings(settings));
    const auto body=addScript(scene,script);
    scene.addComponent<Scene::RigidBody3DComponent>(body);
    scene.addComponent<Scene::Collider3DComponent>(body);
    const auto ground=scene.createEntity("Ground");scene.addComponent<Scene::Collider3DComponent>(ground);
    scene.getComponent<Scene::TransformComponent>(ground).translation.y=-0.9F;
    ScriptProjectRoots::writeScript(project,
        "return { on_collision_enter=function(self,other,source) "
        "assert(source.backend=='Jolt' and #source.session==36); "
        "assert(Entity.destroy(other)); end }");
    Scripting::ProjectScriptRuntime runtime(scene,project,assets);
    REQUIRE(runtime.start());runtime.fixedUpdate(1.0/60);
    REQUIRE(runtime.running());REQUIRE(runtime.diagnostics().empty());REQUIRE_FALSE(scene.isAlive(ground));
    runtime.fixedUpdate(1.0/60);REQUIRE(runtime.running());
    runtime.close();runtime.close();REQUIRE_FALSE(runtime.running());
}

TEST_CASE("Compound runtime Lua queries and callbacks identify owning body and child", "[compound-collision][scripting]")
{
    using namespace Arc;
    for(bool jolt:{false,true}) {
        ScriptProjectRoots roots;const auto project=roots.createContext("Compound","Compound");
        Assets::AssetRegistry assets;const auto script=Core::Uuid::generate();
        REQUIRE(assets.registerAsset(script,Assets::AssetType::Script,"Scripts/Shared.lua"));
        Scene::Scene scene;const auto root=addScript(scene,script),child=scene.createEntity("Child"),ground=scene.createEntity("Ground");
        REQUIRE(scene.setParent(child,root));scene.getComponent<Scene::TransformComponent>(child).translation.x=2;
        scene.getComponent<Scene::TransformComponent>(ground).translation={2,-.9F,0};
        if(jolt){scene.addComponent<Scene::RigidBody3DComponent>(root);scene.addComponent<Scene::Collider3DComponent>(child);scene.addComponent<Scene::Collider3DComponent>(ground);}
        else {scene.addComponent<Scene::RigidBody2DComponent>(root);scene.addComponent<Scene::BoxCollider2DComponent>(child);scene.addComponent<Scene::BoxCollider2DComponent>(ground);}
        ScriptProjectRoots::writeScript(project,
            "return { on_create=function(self) local hits=Physics.raycast_world('"+std::string(jolt?"Jolt":"Box2D")+"',Vec3(2,4,0),Vec3(0,-8,0)); "
            "assert(hits[1].entity=='"+root.id.toString()+"' and hits[1].collider=='"+child.id.toString()+"'); end, "
            "on_collision_enter=function(self,other,source) assert(source.self_collider=='"+child.id.toString()+"'); "
            "assert(source.other_collider=='"+ground.id.toString()+"' and other=='"+ground.id.toString()+"'); "
            "Transform.set_local_position(Vec3(25,2,0)); end }");
        Scripting::ProjectScriptRuntime runtime(scene,project,assets);REQUIRE(runtime.start());runtime.fixedUpdate(1.0/60);
        CHECK(runtime.running());CHECK(runtime.diagnostics().empty());CHECK(scene.getComponent<Scene::TransformComponent>(root).translation.x==25);
        runtime.close();
    }
}

TEST_CASE("Scene transitions keep the old runtime on backend failure and adopt prepared Jolt worlds", "[physics-lifecycle][project][scripting]")
{
    using namespace Arc;
    ScriptProjectRoots roots;const auto project=roots.createContext("Transition","Transition");
    Assets::AssetRegistry assets;
    const auto invalidId=Core::Uuid::generate(),validId=Core::Uuid::generate();
    REQUIRE(assets.registerAsset(invalidId,Assets::AssetType::Scene,"Scenes/Invalid.arcscene"));
    REQUIRE(assets.registerAsset(validId,Assets::AssetType::Scene,"Scenes/Valid.arcscene"));
    Scene::Scene candidate("New");const auto body=candidate.createEntity("Falling");
    const Scene::EnvironmentSettings nextEnvironment{{.1F,.2F,.3F},4,true};
    REQUIRE(candidate.setEnvironmentSettings(nextEnvironment));
    candidate.addComponent<Scene::RigidBody3DComponent>(body);candidate.addComponent<Scene::Collider3DComponent>(body);
    candidate.addComponent<Scene::BoxCollider2DComponent>(body);
    std::filesystem::create_directories(project.assetsPath()/"Scenes");std::string error;
    REQUIRE(Scene::SceneSerializer::save(candidate,project.assetsPath()/"Scenes/Invalid.arcscene",&error));
    REQUIRE(candidate.removeComponent<Scene::BoxCollider2DComponent>(body));
    auto settings=candidate.physicsSettings();REQUIRE(candidate.setPhysicsSettings(settings));
    REQUIRE(Scene::SceneSerializer::save(candidate,project.assetsPath()/"Scenes/Valid.arcscene",&error));
    Scene::Scene scene("Original");const auto original=scene.createEntity("Original entity");
    scene.addComponent<Scene::RigidBody2DComponent>(original).gravityScale=1;
    scene.addComponent<Scene::BoxCollider2DComponent>(original);
    Scripting::ProjectScriptRuntime runtime(scene,project,assets);
    const Scene::EnvironmentSettings originalEnvironment{{.3F,.4F,.5F},2,true};
    REQUIRE(scene.setEnvironmentSettings(originalEnvironment));
    REQUIRE(runtime.start());REQUIRE(runtime.requestScene(invalidId));runtime.update(1.0/60);
    CHECK(scene.environmentSettings()==originalEnvironment);
    REQUIRE(runtime.running());REQUIRE(scene.name()=="Original");REQUIRE(scene.isAlive(original));REQUIRE(runtime.sceneGeneration()==0);
    runtime.fixedUpdate(1.0/60);REQUIRE(scene.getComponent<Scene::TransformComponent>(original).translation.y<0);
    REQUIRE(runtime.requestScene(validId));runtime.update(1.0/60);
    REQUIRE(runtime.running());REQUIRE(scene.name()=="New");REQUIRE(runtime.sceneGeneration()==1);
    CHECK(scene.environmentSettings()==nextEnvironment);
    REQUIRE_FALSE(scene.isAlive(original));REQUIRE(scene.isAlive(body));
    runtime.fixedUpdate(1.0/60);REQUIRE(scene.getComponent<Scene::TransformComponent>(body).translation.y<0);
    REQUIRE(runtime.diagnostics().empty());runtime.close();
}

TEST_CASE("Project modules isolate caches and reject unsafe cyclic or missing imports",
    "[project][scripting][modules]")
{
    using namespace Arc;
    ScriptProjectRoots roots;
    const auto a = roots.createContext("ModulesA", "ModulesA");
    const auto b = roots.createContext("ModulesB", "ModulesB");
    Assets::AssetRegistry assetsA, assetsB;
    const auto entry = Core::Uuid::generate();
    const auto helper = Core::Uuid::generate();
    for (auto* assets : {&assetsA, &assetsB})
    {
        REQUIRE(assets->registerAsset(entry, Assets::AssetType::Script, "Scripts/Shared.lua"));
        REQUIRE(assets->registerAsset(helper, Assets::AssetType::Script, "Scripts/Helper.lua"));
    }
    auto writeHelper = [&](const Project::ProjectContext& context, const std::string& source) {
        std::ofstream output(context.scriptsPath() / "Helper.lua");
        output << source;
    };
    const std::string code = R"(
        local helper = require('Helper')
        assert(helper == require('Helper'))
        return {update=function()
            helper.value = helper.value + 1
            Transform.set_local_position(Vec3(helper.value, 0, Transform.get_local_position().z))
        end}
    )";
    ScriptProjectRoots::writeScript(a, code);
    ScriptProjectRoots::writeScript(b, code);
    writeHelper(a, "return {value=10}");
    writeHelper(b, "return {value=20}");
    Scene::Scene sceneA("A"), sceneB("B");
    const auto entityA = addScript(sceneA, entry);
    const auto entityA2 = addScript(sceneA, entry);
    const auto entityB = addScript(sceneB, entry);
    Scripting::ProjectScriptRuntime runtimeA(sceneA, a, assetsA), runtimeB(sceneB, b, assetsB);
    REQUIRE(runtimeA.start());
    REQUIRE(runtimeB.start());
    runtimeA.update(0.1);
    runtimeB.update(0.1);
    REQUIRE(sceneA.getComponent<Scene::TransformComponent>(entityA).translation.x == 11);
    REQUIRE(sceneA.getComponent<Scene::TransformComponent>(entityA2).translation.x == 11);
    REQUIRE(sceneB.getComponent<Scene::TransformComponent>(entityB).translation.x == 21);
    writeHelper(a, "return {value=30}");
    REQUIRE(runtimeA.reload(helper));
    runtimeA.update(0.1);
    REQUIRE(sceneA.getComponent<Scene::TransformComponent>(entityA).translation.x == 31);
    for (const std::string name : {"../Helper", "C:/Helper", "Missing", "Helper..bad"})
    {
        ScriptProjectRoots::writeScript(a, "local m=require('" + name + "'); return {}");
        REQUIRE_FALSE(runtimeA.reload(entry));
    }
    ScriptProjectRoots::writeScript(a, code);
    writeHelper(a, "return require('Helper')");
    REQUIRE_FALSE(runtimeA.reload(entry));
    runtimeA.update(0.1);
    REQUIRE(sceneA.getComponent<Scene::TransformComponent>(entityA).translation.x == 32);
    runtimeA.close();
    writeHelper(a, "return {value=40}");
    Scripting::ProjectScriptRuntime reopened(sceneA, a, assetsA);
    REQUIRE(reopened.start());
    reopened.update(0.1);
    REQUIRE(sceneA.getComponent<Scene::TransformComponent>(entityA).translation.x == 41);
}

TEST_CASE("Project script runtime rejects sources outside the project script root",
    "[project][scripting][paths]")
{
    using namespace Arc;
    ScriptProjectRoots roots;
    const Project::ProjectContext project = roots.createContext("Unsafe", "Unsafe");
    const Core::Uuid scriptId = Core::Uuid::generate();
    Assets::AssetRegistry assets;
    REQUIRE(assets.registerAsset(
        scriptId, Assets::AssetType::Script, "Outside.lua"));
    {
        std::ofstream output(project.assetsPath() / "Outside.lua", std::ios::binary);
        output << positionScript(5);
    }
    Scene::Scene scene("Unsafe");
    static_cast<void>(addScript(scene, scriptId));
    Scripting::ProjectScriptRuntime runtime(scene, project, assets);
    REQUIRE_FALSE(runtime.start());
    REQUIRE(runtime.diagnostics().size() == 1);
    CHECK(runtime.diagnostics().front().project
        == project.definition().projectId);
    CHECK(runtime.diagnostics().front().projectSession == project.sessionId());
    REQUIRE(runtime.diagnostics().front().message.find("script root")
        != std::string::npos);
    runtime.close();
}

TEST_CASE("Project input mappings stay isolated and malformed settings report diagnostics",
    "[project][scripting][input]")
{
    using namespace Arc;
    ScriptProjectRoots roots;
    const auto a = roots.createContext("InputA", "InputA");
    const auto b = roots.createContext("InputB", "InputB");
    std::filesystem::create_directories(a.settingsPath());
    std::filesystem::create_directories(b.settingsPath());
    const auto id = Core::Uuid::generate();
    Assets::AssetRegistry assets;
    REQUIRE(assets.registerAsset(id, Assets::AssetType::Script, "Scripts/Shared.lua"));
    const std::string code = R"(
        return {update = function()
            if Input.is_action_down('Go') then
                assert(Input.was_action_pressed('Go'))
                Transform.set_local_position(Vec3(Input.get_axis('Horizontal'), 0, Transform.get_local_position().z))
            elseif Input.was_action_released('Go') then
                Transform.set_local_position(Vec3(0, 1, Transform.get_local_position().z))
            end
        end}
    )";
    roots.writeScript(a, code);
    roots.writeScript(b, code);
    auto writeMapping = [](const Project::ProjectContext& project, const char* key) {
        std::ofstream(project.settingsPath() / "Input.json")
            << "{\"version\":1,\"actions\":{\"Go\":[\"" << key
            << "\"],\"Back\":[\"K\"]},\"axes\":{\"Horizontal\":{\"negative\":\"Back\",\"positive\":\"Go\"}}}";
    };
    writeMapping(a, "J");
    writeMapping(b, "L");
    Runtime::InputState input;
    Scene::Scene sceneA("A"), sceneB("B");
    const auto entityA = addScript(sceneA, id), entityB = addScript(sceneB, id);
    Scripting::ProjectScriptRuntime runtimeA(sceneA, a, assets, &input);
    Scripting::ProjectScriptRuntime runtimeB(sceneB, b, assets, &input);
    REQUIRE(runtimeA.start());
    REQUIRE(runtimeB.start());
    input.beginFrame();
    input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::J});
    runtimeA.update(0.1);
    runtimeB.update(0.1);
    REQUIRE(sceneA.getComponent<Scene::TransformComponent>(entityA).translation.x == 1);
    REQUIRE(sceneB.getComponent<Scene::TransformComponent>(entityB).translation.x == 0);
    REQUIRE(runtimeA.diagnostics().empty());
    input.beginFrame();
    input.handleEvent(Runtime::WindowFocusLostEvent{});
    runtimeA.update(0.1);
    REQUIRE(sceneA.getComponent<Scene::TransformComponent>(entityA).translation.y == 1);
    runtimeA.close();
    std::ofstream(a.settingsPath() / "Input.json") << "{broken";
    Scripting::ProjectScriptRuntime invalid(sceneA, a, assets, &input);
    REQUIRE_FALSE(invalid.start());
    REQUIRE_FALSE(invalid.running());
    REQUIRE(invalid.diagnostics().size() == 1);
    REQUIRE(invalid.diagnostics().front().callback == "input_mapping");
    REQUIRE(invalid.diagnostics().front().projectSession == a.sessionId());
}

TEST_CASE("Lua common planar APIs route explicitly while legacy velocity remains Box2D only", "[physics23][scripting]")
{
    using namespace Arc;ScriptProjectRoots roots;const auto project=roots.createContext("PlanarApi","PlanarApi");
    Assets::AssetRegistry assets;const auto script=Core::Uuid::generate();REQUIRE(assets.registerAsset(script,Assets::AssetType::Script,"Scripts/Shared.lua"));
    ScriptProjectRoots::writeScript(project,R"(
return {on_create=function(self)
  local world=Physics2D.get_backend()
  local hits=Physics2D.raycast_xy(-2,0,4,0)
  assert(#hits==1 and hits[1].backend==world and #hits[1].session==36)
  assert(Physics.set_velocity(1,0)==(world=="Box2D"))
  assert(Box2D.raycast_world==nil)
  assert(Physics2D.set_velocity(2,0))
  local x,y=Physics2D.get_velocity();assert(x==2 and y==0)
  assert(Physics2D.set_gravity_scale(0));assert(Physics2D.set_filter(1,65535));assert(Physics2D.set_sensor(false))
  assert(not Physics2D.capabilities().joints)
  assert(not pcall(function() Physics2D.require_capability("joints") end))
  assert(not pcall(function() Physics.raycast_world("Other",Vec3(0,0,0),Vec3(1,0,0)) end))
  if world=="Jolt" then assert(Physics3D.get_velocity().z==0)
  else assert(not pcall(function() Physics3D.get_velocity() end)) end
end}
)");
    Scene::Scene scene;auto settings=scene.physicsSettings();REQUIRE(scene.setPhysicsSettings(settings));
    const auto a=addScript(scene,script),b=addScript(scene,script);
    scene.addComponent<Scene::RigidBody2DComponent>(a);scene.addComponent<Scene::BoxCollider2DComponent>(a);
    auto& body=scene.addComponent<Scene::RigidBody3DComponent>(b);body.planar=true;body.planeDepth=1;
    scene.getComponent<Scene::TransformComponent>(b).translation.z=1;scene.addComponent<Scene::Collider3DComponent>(b);
    Scripting::ProjectScriptRuntime runtime(scene,project,assets);REQUIRE(runtime.start());REQUIRE(runtime.diagnostics().empty());
    for(int i=0;i<60;++i)runtime.fixedUpdate(1.0/60);
    REQUIRE(runtime.diagnostics().empty());REQUIRE(scene.getComponent<Scene::TransformComponent>(a).translation.x>1.9F);
    REQUIRE(scene.getComponent<Scene::TransformComponent>(b).translation.x>1.9F);REQUIRE(scene.getComponent<Scene::TransformComponent>(b).translation.z==1);
    runtime.close();
}

TEST_CASE("C5 shipped composition sample preserves Editor Play snapshots saves and scene transitions", "[custom-components][c5][project]")
{
    using namespace Arc;ScriptProjectRoots roots;auto project=roots.createContext("Composition","Composition");
    const auto source=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples/ComponentSample";
    std::filesystem::copy(source/"Assets",project.assetsPath(),std::filesystem::copy_options::recursive|std::filesystem::copy_options::overwrite_existing);
    std::filesystem::create_directories(project.settingsPath());std::filesystem::copy_file(source/"Settings/Input.json",project.settingsPath()/"Input.json");
    Assets::AssetRegistry assets;Assets::AssetScanner scanner(project.assetsPath(),assets);REQUIRE(scanner.scan().succeeded());
    const auto* sceneAsset=assets.find(std::filesystem::path("Scenes/Composition.arcscene"));REQUIRE(sceneAsset);
    auto loaded=Scene::SceneSerializer::load(project.assetsPath()/sceneAsset->relativePath);REQUIRE(loaded);
    const auto original=Scene::SceneSerializer::serialize(*loaded.scene);const Scene::Entity hero{*Core::Uuid::parse("80000000-0000-0000-0000-000000000002")};
    Editor::EditorServices editor(*loaded.scene);REQUIRE(editor.configureProjectScripting(project,assets));REQUIRE(editor.enterPlayMode());
    REQUIRE(editor.runtimeScene());    const auto fields=[&](const std::string& type)->const Scene::DataComponentInstance& {for(const auto* script:editor.runtimeScene()->getComponent<Scene::ScriptComponent>(hero).instances())if(script->fields&&script->fields->type==type)return *script->fields;throw std::runtime_error("Missing script fields");};
    CHECK(editor.components().fields().get(fields("project.Health"),"hp")=="75.0");CHECK(editor.components().fields().get(fields("project.Inventory"),"keys")=="1");CHECK(editor.components().fields().get(fields("project.Interaction"),"doorOpen")=="true");
    REQUIRE(editor.stopPlayMode());CHECK(Scene::SceneSerializer::serialize(editor.editScene())==original);
    CHECK(std::filesystem::exists(project.root()/".arc/Saves/component-sample.json"));
    Scripting::ProjectScriptRuntime runtime(*loaded.scene,project,assets);REQUIRE(runtime.start());CHECK(runtime.instanceCount()==3);
    REQUIRE(runtime.requestScene(sceneAsset->id));runtime.update(0.02);CHECK(runtime.sceneGeneration()==1);CHECK(runtime.instanceCount()==3);
    for(const auto& diagnostic:runtime.diagnostics())CHECK(diagnostic.severity!=Scripting::ScriptDiagnosticSeverity::Error);
    runtime.close();CHECK(runtime.instanceCount()==0);editor.closeProject();CHECK(editor.components().schemas().empty());
}

TEST_CASE("C3 a missing script instance cannot stop healthy siblings and can recover in place", "[custom-components][c3][project]")
{
    using namespace Arc;ScriptProjectRoots roots;auto project=roots.createContext("Partial","Partial");Assets::AssetRegistry assets;
    const auto good=Core::Uuid::generate(),missing=Core::Uuid::generate();
    REQUIRE(assets.registerAsset(good,Assets::AssetType::Script,"Scripts/Good.lua"));REQUIRE(assets.registerAsset(missing,Assets::AssetType::Script,"Scripts/Missing.lua"));
    std::ofstream(project.scriptsPath()/"Good.lua")<<positionScript(7);
    Scene::Scene scene;auto entity=addScript(scene,good);Scene::ScriptInstance other;other.scriptAsset=missing;scene.getComponent<Scene::ScriptComponent>(entity).additional.push_back(other);
    Scripting::ProjectScriptRuntime runtime(scene,project,assets);REQUIRE(runtime.start());CHECK(runtime.instanceCount()==1);CHECK_FALSE(runtime.diagnostics().empty());
    runtime.update(0.02);CHECK(scene.getComponent<Scene::TransformComponent>(entity).translation.x==7);
    std::ofstream(project.scriptsPath()/"Missing.lua")<<"return { update=function(self) local p=Transform.get_local_position();Transform.set_local_position(Vec3(p.x,3,0)) end }";
    REQUIRE(runtime.reload(other.instanceId));CHECK(runtime.instanceCount()==2);runtime.update(0.02);
    CHECK(scene.getComponent<Scene::TransformComponent>(entity).translation==glm::vec3(7,3,0));runtime.close();CHECK(runtime.instanceCount()==0);
}
