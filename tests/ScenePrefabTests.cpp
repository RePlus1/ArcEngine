#include <Arc/Assets/AssetScanner.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Audio/ProjectAudio.h>
#include <Arc/Project/ProjectService.h>
#include <Arc/Assets/AssetImporter.h>
#include <Arc/Assets/AssetDatabaseSerializer.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Scene/Prefab.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>

#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <set>
#include <limits>

TEST_CASE("Spatial mesh prefab validation matches legacy component roundtrips", "[prefab][model-loading]")
{
    using namespace Arc;
    const auto legacy=[](const Scene::Scene& scene) {
        try{return bool(Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene)));}
        catch(const std::exception&){return false;}
    };
    const auto validated=[](const Scene::Prefab& prefab) {
        std::string error;
        try{return prefab.validate(error);}
        catch(const std::exception&){return false;}
    };
    const float values[]={0,-0.0F,1,-2,1e-15F,1e15F,
        std::numeric_limits<float>::denorm_min(),std::numeric_limits<float>::min(),
        std::numeric_limits<float>::max(),std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()};
    for(const auto value:values)for(const auto slots:{0U,1U,1024U,1025U})for(const auto field:{0,1,2}) {
        Scene::Prefab prefab{Scene::Scene("Quoted \"scene\"\n"),{}};
        prefab.root=prefab.scene.createEntity("Root");
        auto child=prefab.scene.createEntity("Child \\ \"\n");
        REQUIRE(prefab.scene.setParent(child,prefab.root));
        auto& transform=prefab.scene.getComponent<Scene::TransformComponent>(child);
        if(field==0)transform.translation.x=value;
        else if(field==1)transform.scale.x=value;
        else transform.rotation.x=value;
        auto& mesh=prefab.scene.addComponent<Scene::MeshRendererComponent>(child);
        mesh.meshAsset=Core::Uuid::generate();mesh.materials.resize(slots);
        if(slots)mesh.materials[0]=Core::Uuid::generate();
        CHECK(validated(prefab)==legacy(prefab.scene));
    }
    // Every non-mesh native type must retain full persistence validation.
    const auto fallback=[&]<class Component>(auto corrupt) {
        Scene::Prefab prefab{Scene::Scene("Fallback"),{}};
        prefab.root=prefab.scene.createEntity();
        auto& component=prefab.scene.addComponent<Component>(prefab.root);
        CHECK(validated(prefab)==legacy(prefab.scene));
        corrupt(component);
        CHECK_FALSE(legacy(prefab.scene));
        CHECK_FALSE(validated(prefab));
    };
    fallback.template operator()<Scene::CameraComponent>([](auto& c){c.orthographicHeight=-1;});
    fallback.template operator()<Scene::SpriteComponent>([](auto& c){c.alphaMode=99;});
    fallback.template operator()<Scene::ScriptComponent>([](auto& c){c.parameters["bad"]=std::numeric_limits<double>::infinity();});
    fallback.template operator()<Scene::RigidBody2DComponent>([](auto& c){c.bodyType=99;});
    fallback.template operator()<Scene::BoxCollider2DComponent>([](auto& c){c.size.x=-1;});
    fallback.template operator()<Scene::RigidBody3DComponent>([](auto& c){c.bodyType=99;});
    fallback.template operator()<Scene::Collider3DComponent>([](auto& c){c.size.x=-1;});
    fallback.template operator()<Scene::CharacterControllerComponent>([](auto& c){c.radius=-1;});
}

TEST_CASE("Entity references survive scene IO and remap only internal prefab targets", "[communication][serialization]")
{
    using namespace Arc;
    Scene::Scene scene;
    auto root = scene.createEntity("Root"), child = scene.createEntity("Child");
    REQUIRE(scene.setParent(child, root));
    const auto external = Core::Uuid::generate();
    auto& script = scene.addComponent<Scene::ScriptComponent>(root);
    script.parameters["child"] = Scene::EntityReference{child.id};
    script.parameters["self"] = Scene::EntityReference{root.id};
    script.parameters["outside"] = Scene::EntityReference{external};
    script.parameters["asset"] = child.id;
    const auto text = Scene::SceneSerializer::serialize(scene);
    auto loaded = Scene::SceneSerializer::deserialize(text);
    REQUIRE(loaded);
    CHECK(Scene::SceneSerializer::serialize(*loaded.scene) == text);
    CHECK(std::get<Scene::EntityReference>(loaded.scene->getComponent<Scene::ScriptComponent>(root).parameters.at("child")).id == child.id);
    std::string error;
    auto prefab = Scene::Prefab::capture(scene, root, error);
    REQUIRE(prefab);
    auto decoded = Scene::PrefabSerializer::deserialize(Scene::PrefabSerializer::serialize(*prefab), error);
    REQUIRE(decoded);
    Scene::Scene target;
    const auto a = decoded->instantiate(target, {}, error), b = decoded->instantiate(target, {}, error);
    REQUIRE(a); REQUIRE(b);
    const auto& pa = target.getComponent<Scene::ScriptComponent>(*a).parameters;
    const auto& pb = target.getComponent<Scene::ScriptComponent>(*b).parameters;
    const auto ca = std::get<Scene::EntityReference>(pa.at("child")).id;
    const auto cb = std::get<Scene::EntityReference>(pb.at("child")).id;
    CHECK(ca != cb); CHECK(ca != child.id);
    CHECK(target.getComponent<Scene::TransformComponent>({ca}).parent == a->id);
    CHECK(target.getComponent<Scene::TransformComponent>({cb}).parent == b->id);
    CHECK(std::get<Scene::EntityReference>(pa.at("self")).id == a->id);
    CHECK(std::get<Scene::EntityReference>(pa.at("outside")).id == external);
    CHECK(std::get<Core::Uuid>(pa.at("asset")) == child.id);
}

namespace
{
using namespace Arc;
struct ProjectFixture
{
    std::filesystem::path root = std::filesystem::temp_directory_path()
        / ("arc-scene-prefab-" + Core::Uuid::generate().toString());
    Project::ProjectContext project{[] {
        Project::ProjectDefinition definition;
        definition.projectId = Core::Uuid::generate();
        definition.name = "Scene Prefab Tests";
        return definition;
    }(), root / "Test.arcproj"};
    Assets::AssetRegistry assets;
    ProjectFixture()
    {
        // Retain source fixtures under the configured D-drive TEMP; no extra build directory.
        std::filesystem::create_directories(project.scriptsPath());
        std::filesystem::create_directories(project.scenesPath());
    }
    Core::Uuid script(const char* name, const std::string& text)
    {
        std::ofstream(project.scriptsPath() / name) << text;
        auto id = Core::Uuid::generate();
        REQUIRE(assets.registerAsset(id, Assets::AssetType::Script, std::filesystem::path("Scripts") / name));
        return id;
    }
    Core::Uuid scene(const char* name, const Scene::Scene& scene)
    {
        REQUIRE(Scene::SceneSerializer::save(scene, project.scenesPath() / name));
        auto id = Core::Uuid::generate();
        REQUIRE(assets.registerAsset(id, Assets::AssetType::Scene, std::filesystem::path("Scenes") / name));
        return id;
    }
};
Scene::Scene scriptedScene(const char* name, Core::Uuid script)
{
    Scene::Scene scene(name);
    auto entity = scene.createEntity("Controller");
    scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset = script;
    return scene;
}
struct AudioSpy : Scripting::ScriptAudioApi
{
    int active = 0, cleared = 0, stopped = 0;
    bool paused = false;
    bool play(Core::Uuid, float) override { ++active; return true; }
    void stop(Core::Uuid) override { ++stopped; active = 0; }
    void stopAll() override { active = 0; ++cleared; }
    void setPaused(bool value) override { paused = value; }
};
}

TEST_CASE("Spatial mixed project survives save reopen prefab reparent play reload and same UUID session isolation", "[spatial][acceptance]")
{
    using namespace Arc;
    ProjectFixture a,b;
    const auto prepare=[&](ProjectFixture& f) {
        const auto source=std::filesystem::path(ARC_TEST_SOURCE_DIR);
        std::filesystem::copy(source/"examples/SampleGame/Assets",f.project.assetsPath(),std::filesystem::copy_options::recursive);
        for(const auto* name:{"SpatialController.lua","SpatialController.lua.meta"})
            std::filesystem::copy_file(source/"tests/spatial"/name,f.project.scriptsPath()/name);
        for(const auto* name:{"SpatialDepthSample.arcscene","SpatialDepthSample.arcscene.meta"})
            std::filesystem::copy_file(source/"tests/spatial"/name,f.project.scenesPath()/name);
        REQUIRE(Assets::AssetScanner(f.project.assetsPath(),f.assets).scan().succeeded());
    };
    prepare(a);prepare(b);
    Project::ProjectContext contextB(a.project.definition(),b.root/"Same UUID.arcproj");
    REQUIRE(contextB.definition().projectId==a.project.definition().projectId);
    REQUIRE(contextB.sessionId()!=a.project.sessionId());
    const Scene::Entity root{*Core::Uuid::parse("60000000-0000-0000-0000-000000000002")};
    const Scene::Entity child{*Core::Uuid::parse("60000000-0000-0000-0000-000000000004")};
    const Scene::Entity camera{*Core::Uuid::parse("60000000-0000-0000-0000-000000000001")};
    auto loaded=Scene::SceneSerializer::load(a.project.scenesPath()/"SpatialDepthSample.arcscene");REQUIRE(loaded);
    Editor::EditorServices editor(std::move(*loaded.scene));
    REQUIRE(editor.configureProjectScripting(a.project,a.assets));
    const auto canonical=Scene::SceneSerializer::serialize(editor.editScene());
    std::string error;
    REQUIRE(editor.saveSceneAs(a.project.scenesPath()/"Reopened.arcscene",&error));
    REQUIRE(editor.openScene(a.project.scenesPath()/"Reopened.arcscene",&error));
    CHECK(Scene::SceneSerializer::serialize(editor.editScene())==canonical);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::ReparentEntityCommand>(child,std::nullopt,Scene::Scene::AttachmentRule::KeepWorld)));
    REQUIRE(editor.undo());REQUIRE(editor.redo());REQUIRE(editor.undo());
    CHECK(Scene::SceneSerializer::serialize(editor.editScene())==canonical);
    auto prefab=Scene::Prefab::capture(editor.editScene(),root,error);REQUIRE(prefab);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::InstantiatePrefabCommand>(*prefab,glm::vec3(8,1,2))));
    const auto withInstance=Scene::SceneSerializer::serialize(editor.editScene());
    REQUIRE(editor.undo());REQUIRE(editor.redo());CHECK(Scene::SceneSerializer::serialize(editor.editScene())==withInstance);
    REQUIRE(editor.undo());
    REQUIRE(editor.enterPlayMode());REQUIRE(editor.pausePlayMode());
    for(int i=0;i<60;++i)REQUIRE(editor.stepPlayMode());
    auto* runtime=editor.runtimeScene();REQUIRE(runtime);
    CHECK(std::abs(runtime->getComponent<Scene::TransformComponent>(root).translation.x)>0.1F);
    const auto expected=runtime->worldTransform(root)*runtime->localTransform(child);
    for(int c=0;c<4;++c)for(int r=0;r<4;++r)CHECK(std::abs(expected[c][r]-runtime->worldTransform(child)[c][r])<1e-5F);
    editor.handleGameInput(Runtime::KeyPressedEvent{Runtime::KeyCode::P});
    editor.handleGameInput(Runtime::KeyReleasedEvent{Runtime::KeyCode::P});REQUIRE(editor.stepPlayMode());
    CHECK(editor.runtimeScene()->getComponent<Scene::CameraComponent>(camera).projectionMode==0);
    editor.handleGameInput(Runtime::KeyPressedEvent{Runtime::KeyCode::R});
    editor.handleGameInput(Runtime::KeyReleasedEvent{Runtime::KeyCode::R});REQUIRE(editor.stepPlayMode());
    CHECK(editor.runtimeScene()->getComponent<Scene::CameraComponent>(camera).projectionMode==1);
    REQUIRE(editor.stopPlayMode());CHECK(Scene::SceneSerializer::serialize(editor.editScene())==canonical);
    auto sa=Scene::SceneSerializer::load(a.project.scenesPath()/"SpatialDepthSample.arcscene");
    auto sb=Scene::SceneSerializer::load(b.project.scenesPath()/"SpatialDepthSample.arcscene");REQUIRE(sa);REQUIRE(sb);
    Scripting::ProjectScriptRuntime ra(*sa.scene,a.project,a.assets),rb(*sb.scene,contextB,b.assets);
    REQUIRE(ra.start());REQUIRE(rb.start());ra.update(0.25);
    CHECK(sa.scene->getComponent<Scene::TransformComponent>(root).translation.x!=sb.scene->getComponent<Scene::TransformComponent>(root).translation.x);
    const auto paused=Scene::SceneSerializer::serialize(*sa.scene);rb.update(0.1);CHECK(Scene::SceneSerializer::serialize(*sa.scene)==paused);
    ra.close();rb.close();
}

TEST_CASE("Scene requests replace the VM only after callbacks and clean old resources", "[scene-flow]")
{
    using namespace Arc;
    ProjectFixture f;
    const auto bScript = f.script("B.lua", R"(return {
        on_create=function() assert(not Input.is_key_down('D')); Transform.set_local_position(Vec3(7, 0, Transform.get_local_position().z)) end,
        update=function() Transform.set_local_position(Vec3(Transform.get_local_position().x + (1), Transform.get_local_position().y + (0), Transform.get_local_position().z)) end
    })");
    const auto target = f.scene("B.arcscene", scriptedScene("B", bScript));
    const auto sound = Core::Uuid::generate().toString();
    const auto aScript = f.script("A.lua", "return { on_create=function() assert(Audio.play('" + sound + "',1)); "
        "Task.spawn(function() Task.wait_frames(20); error('stale coroutine') end) end, "
        "update=function() assert(Scene.load('" + target.toString() + "')); Transform.set_local_position(Vec3(99, 0, Transform.get_local_position().z)) end, "
        "on_destroy=function() assert(not Scene.load('" + target.toString() + "')); Audio.stop('" + sound + "') end }");
    auto scene = scriptedScene("A", aScript);
    const auto original = scene.entities().front();
    Runtime::InputState input;
    input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::D});
    AudioSpy audio;
    Scripting::ProjectScriptRuntime runtime(scene, f.project, f.assets, &input, &audio);
    int prepared = 0, committed = 0;
    runtime.setSceneTransitionHooks([&](const Scene::Scene& candidate, std::string&) {
        REQUIRE(candidate.name() == "B"); REQUIRE(scene.name() == "A");
        REQUIRE(scene.getComponent<Scene::TransformComponent>(original).translation.x == 99);
        REQUIRE(audio.active == 1); ++prepared; return true;
    }, [&](bool replaced) { REQUIRE(replaced); input = {}; ++committed; });
    REQUIRE(runtime.start());
    runtime.setPaused(true);
    runtime.update(0.1);
    REQUIRE(prepared == 1);
    REQUIRE(committed == 1);
    REQUIRE(scene.name() == "B");
    REQUIRE_FALSE(scene.isAlive(original));
    REQUIRE(runtime.sceneGeneration() == 1);
    REQUIRE(audio.active == 0);
    REQUIRE(audio.stopped == 1);
    REQUIRE(audio.cleared == 1);
    REQUIRE(audio.paused);
    REQUIRE(scene.getComponent<Scene::TransformComponent>(scene.entities().front()).translation.x == 7);
    for (int i = 0; i < 30; ++i) runtime.update(0.1);
    REQUIRE(runtime.diagnostics().empty());
    runtime.close();
    REQUIRE_FALSE(runtime.requestScene(target));
}

TEST_CASE("Invalid scene targets preserve the active scene and report diagnostics", "[scene-flow]")
{
    using namespace Arc;
    ProjectFixture f;
    auto script = f.script("Active.lua", "return {update=function() Transform.set_local_position(Vec3(Transform.get_local_position().x + (1), Transform.get_local_position().y + (0), Transform.get_local_position().z)) end}");
    auto scene = scriptedScene("Active", script);
    const auto entity = scene.entities().front();
    const auto invalid = Core::Uuid::generate();
    REQUIRE(f.assets.registerAsset(invalid, Assets::AssetType::Scene, "Scenes/Broken.arcscene"));
    std::ofstream(f.project.scenesPath() / "Broken.arcscene") << "broken";
    AudioSpy audio;
    Scripting::ProjectScriptRuntime runtime(scene, f.project, f.assets, nullptr, &audio);
    REQUIRE(runtime.start());
    REQUIRE_FALSE(runtime.requestScene(script));
    REQUIRE(runtime.requestScene(invalid));
    runtime.update(0.1);
    REQUIRE(scene.name() == "Active");
    REQUIRE(runtime.running());
    REQUIRE(runtime.sceneGeneration() == 0);
    REQUIRE(audio.cleared == 0);
    REQUIRE_FALSE(runtime.diagnostics().empty());
    const auto good = f.scene("Good.arcscene", Scene::Scene("Good"));
    runtime.setSceneTransitionHooks([](const Scene::Scene&, std::string& error) {
        error = "texture upload failed"; return false;
    }, {});
    REQUIRE(runtime.requestScene(good));
    runtime.update(0.1);
    REQUIRE(scene.isAlive(entity));
    REQUIRE(scene.getComponent<Scene::TransformComponent>(entity).translation.x == 2);
    const auto badScript = f.script("Bad.lua", "return { broken = ");
    const auto badScriptScene = f.scene("BadScript.arcscene", scriptedScene("BadScript", badScript));
    REQUIRE(runtime.requestScene(badScriptScene));
    runtime.update(0.1);
    REQUIRE(scene.name() == "Active");
    REQUIRE(audio.cleared == 0);
    runtime.setSceneTransitionHooks({}, {});
    REQUIRE(runtime.requestScene(good));
    runtime.close();
    runtime.update(0.1);
    REQUIRE(scene.name() == "Active");
}

TEST_CASE("Scene requests resolve identical UUIDs within their project", "[scene-flow][isolation]")
{
    using namespace Arc;
    ProjectFixture a, b;
    const auto id = Core::Uuid::generate();
    REQUIRE(Scene::SceneSerializer::save(Scene::Scene("Project A"), a.project.scenesPath() / "Shared.arcscene"));
    REQUIRE(Scene::SceneSerializer::save(Scene::Scene("Project B"), b.project.scenesPath() / "Shared.arcscene"));
    for (auto* f : {&a, &b}) REQUIRE(f->assets.registerAsset(id, Assets::AssetType::Scene, "Scenes/Shared.arcscene"));
    Scene::Scene sceneA("Old A"), sceneB("Old B");
    Scripting::ProjectScriptRuntime runtimeA(sceneA, a.project, a.assets), runtimeB(sceneB, b.project, b.assets);
    REQUIRE(runtimeA.start()); REQUIRE(runtimeB.start());
    REQUIRE(runtimeA.requestScene(id)); REQUIRE(runtimeB.requestScene(id));
    runtimeA.update(0); runtimeB.update(0);
    REQUIRE(sceneA.name() == "Project A"); REQUIRE(sceneB.name() == "Project B");
}

TEST_CASE("Prefab instances remap hierarchies and preserve component and asset data", "[prefab]")
{
    using namespace Arc;
    Scene::Scene source;
    const auto root = source.createEntity("Root"), child = source.createEntity("Child");
    const auto unrelated = source.createEntity("Unrelated");
    REQUIRE(source.setParent(child, root));
    source.getComponent<Scene::TransformComponent>(child).translation = {1, 2, 0};
    const auto texture = Core::Uuid::generate();
    source.addComponent<Scene::SpriteComponent>(child).textureAsset = texture;
    source.addComponent<Scene::RigidBody2DComponent>(root).bullet = true;
    source.addComponent<Scene::BoxCollider2DComponent>(root).size = {2, 3};
    source.addComponent<Scene::ScriptComponent>(child).parameters["audio"] = texture;
    std::string error;
    const auto prefab = Scene::Prefab::capture(source, root, error);
    REQUIRE(prefab);
    REQUIRE(prefab->scene.entityCount() == 2);
    REQUIRE_FALSE(prefab->scene.isAlive(unrelated));
    Scene::Scene target;
    const auto a = prefab->instantiate(target, {5, 6}, error), b = prefab->instantiate(target, {-5, 0}, error);
    REQUIRE(a); REQUIRE(b); REQUIRE(*a != *b);
    REQUIRE(target.entityCount() == 4);
    REQUIRE(target.getComponent<Scene::TransformComponent>(*a).translation == glm::vec3(5, 6,0));
    REQUIRE(target.getComponent<Scene::RigidBody2DComponent>(*a).bullet);
    int children = 0;
    for (auto entity : target.entities())
        if (target.entityName(entity) == "Child")
        {
            ++children;
            const auto& t = target.getComponent<Scene::TransformComponent>(entity);
            REQUIRE((t.parent == a->id || t.parent == b->id));
            REQUIRE(t.translation == glm::vec3(1, 2,0));
            REQUIRE(target.getComponent<Scene::SpriteComponent>(entity).textureAsset == texture);
            REQUIRE(std::get<Core::Uuid>(target.getComponent<Scene::ScriptComponent>(entity).parameters.at("audio")) == texture);
        }
    REQUIRE(children == 2);
    const auto text = Scene::PrefabSerializer::serialize(*prefab);
    REQUIRE(Scene::PrefabSerializer::deserialize(text, error));
    REQUIRE_FALSE(Scene::PrefabSerializer::deserialize("ARC_PREFAB 99\n", error));
    auto invalid = *prefab;
    static_cast<void>(invalid.scene.createEntity("Second Root"));
    const auto before = target.entityCount();
    REQUIRE_FALSE(invalid.instantiate(target, {}, error));
    REQUIRE(target.entityCount() == before);
    REQUIRE(source.entityCount() == 3);
}

TEST_CASE("Prefab assets import edit save recover and instantiate with stable undo IDs", "[prefab][editor][assets]")
{
    using namespace Arc;
    ProjectFixture f;
    Editor::EditorServices editor;
    const auto root = editor.editScene().createEntity("Template");
    editor.editScene().addComponent<Scene::SpriteComponent>(root).size = {2, 2};
    REQUIRE(editor.selectEntity(root));
    const auto path = f.project.assetsPath() / "Template.arcprefab";
    std::string error;
    REQUIRE(editor.saveSelectedPrefab(path, error));
    Assets::AssetRegistry assets;
    REQUIRE(Assets::AssetScanner(f.project.assetsPath(), assets).scan().succeeded());
    const auto* asset = assets.find("Template.arcprefab");
    REQUIRE(asset); REQUIRE(asset->type == Assets::AssetType::Prefab);
    const auto id = asset->id;
    std::string database;
    REQUIRE(Assets::AssetDatabaseSerializer::serialize(assets, database));
    const auto restoredDatabase = Assets::AssetDatabaseSerializer::deserialize(database);
    REQUIRE(restoredDatabase);
    REQUIRE(restoredDatabase.records->front().type == Assets::AssetType::Prefab);
    const auto importers = Assets::AssetImporterRegistry::createDefaults();
    const auto* importer = importers.find("PrefabImporter", 1, Assets::AssetType::Prefab);
    REQUIRE(importer);
    REQUIRE(importer->import({path, {}}).succeeded);
    REQUIRE(editor.openScene(path, &error)); REQUIRE(editor.isPrefabDocument());
    REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(root, "Sprite", "size", glm::vec2(4, 5))));
    REQUIRE(editor.saveScene(&error));
    auto prefab = Scene::PrefabSerializer::load(path, error);
    REQUIRE(prefab);
    REQUIRE(prefab->scene.getComponent<Scene::SpriteComponent>(root).size == glm::vec2(4, 5));
    REQUIRE(Assets::AssetScanner(f.project.assetsPath(), assets).scan().succeeded());
    REQUIRE(assets.find("Template.arcprefab")->id == id);
    editor.setRecoveryPath(f.root / "recovery.arcscene");
    REQUIRE(editor.executeCommand(std::make_unique<Editor::RenameEntityCommand>(root, "Recovered")));
    REQUIRE(editor.writeRecovery(&error));
    Editor::EditorServices recovery;
    recovery.setRecoveryPath(f.root / "recovery.arcscene");
    REQUIRE(recovery.recoverScene()); REQUIRE(recovery.isPrefabDocument());
    REQUIRE(recovery.editScene().entityName(root) == "Recovered");
    Editor::EditorServices instances;
    auto command = std::make_unique<Editor::InstantiatePrefabCommand>(*prefab, glm::vec2(3, 4));
    auto* view = command.get();
    REQUIRE(instances.executeCommand(std::move(command)));
    const auto instance = *view->root();
    REQUIRE(instances.undo()); REQUIRE_FALSE(instances.editScene().isAlive(instance));
    REQUIRE(instances.redo()); REQUIRE(instances.editScene().isAlive(instance));
    REQUIRE(instances.editScene().getComponent<Scene::TransformComponent>(instance).translation == glm::vec3(3, 4,0));
}

TEST_CASE("Runtime prefab spawning is deferred and activates new scripts once", "[prefab][scene-flow]")
{
    using namespace Arc;
    ProjectFixture f;
    const auto childScript = f.script("Child.lua", "return {on_create=function() Transform.set_local_position(Vec3(Transform.get_local_position().x + (0), Transform.get_local_position().y + (1), Transform.get_local_position().z)) end}");
    auto prototype = scriptedScene("Spawned", childScript);
    const auto root = prototype.entities().front();
    std::string error;
    const auto prefab = Scene::Prefab::capture(prototype, root, error);
    REQUIRE(prefab);
    const auto path = f.project.assetsPath() / "Thing.arcprefab";
    REQUIRE(Scene::PrefabSerializer::save(*prefab, path, error));
    const auto prefabId = Core::Uuid::generate();
    REQUIRE(f.assets.registerAsset(prefabId, Assets::AssetType::Prefab, "Thing.arcprefab"));
    const auto controller = f.script("Spawner.lua", "return { on_create=function(self) self.spawned=false end, "
        "update=function(self) if not self.spawned then assert(Prefab.spawn('" + prefabId.toString()
        + "',3,4) ~= ''); self.spawned=true end end }");
    auto scene = scriptedScene("Spawning", controller);
    const auto original = scene.entities().front();
    Scripting::ProjectScriptRuntime runtime(scene, f.project, f.assets);
    REQUIRE(runtime.start());
    runtime.update(0.1);
    REQUIRE(scene.entityCount() == 2);
    REQUIRE(runtime.instanceCount() == 1);
    runtime.update(0.1);
    REQUIRE(runtime.instanceCount() == 2);
    for (auto entity : scene.entities())
        if (entity != original) REQUIRE(scene.getComponent<Scene::TransformComponent>(entity).translation == glm::vec3(3, 5,0));
    runtime.update(0.1);
    REQUIRE(scene.entityCount() == 2);
    REQUIRE(runtime.diagnostics().empty());
}

TEST_CASE("Prefab bulk commit releases source borrows and respects borrowed targets", "[prefab][scene][traversal]")
{
    using namespace Arc;
    Scene::Scene source;
    auto root = source.createEntityWithId({1, 1});
    auto child = source.createEntityWithId({1, 2});
    REQUIRE(source.setParent(child, root));
    std::string error;
    auto prefab = Scene::Prefab::capture(source, root, error);
    REQUIRE(prefab);
    const auto original = Scene::SceneSerializer::serialize(source);
    {
        auto borrowed = source.borrowEntities();
        REQUIRE_THROWS_AS(prefab->instantiate(source, {0, 0}, error), std::logic_error);
        REQUIRE(Scene::SceneSerializer::serialize(source) == original);
    }
    REQUIRE(prefab->instantiate(source, {0, 0}, error));
    REQUIRE(source.borrowEntities().size() == 4);
    // This alias was valid before borrowing existed; no source guard may survive commit.
    REQUIRE(prefab->instantiate(prefab->scene, {0, 0}, error));
    REQUIRE(prefab->scene.borrowEntities().size() == 4);
}

TEST_CASE("SampleGame switches scenes spawns prefabs and returns with fresh resources", "[scene-flow][prefab][sample]")
{
    using namespace Arc;
    Project::ProjectService project;
    REQUIRE(project.open(std::filesystem::path(ARC_TEST_SOURCE_DIR) / "examples/SampleGame/SampleGame.arcproj"));
    Assets::AssetRegistry assets;
    REQUIRE(Assets::AssetScanner(project.context()->assetsPath(), assets).scan().succeeded());
    auto loaded = Scene::SceneSerializer::load(project.context()->scenesPath() / "SceneFlowA.arcscene");
    REQUIRE(loaded);
    Runtime::InputState input;
    Audio::ProjectAudio audio(*project.context(), assets, true);
    Scripting::ProjectScriptRuntime runtime(*loaded.scene, *project.context(), assets, &input, &audio);
    runtime.setSceneTransitionHooks({}, [&](bool replaced) { if (replaced) input = {}; });
    REQUIRE(runtime.start());
    REQUIRE(audio.activeSoundCount() == 1);
    input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::N});
    runtime.update(1.0 / 60);
    REQUIRE(loaded.scene->name() == "SampleGame Scene B");
    REQUIRE(runtime.sceneGeneration() == 1);
    REQUIRE(audio.activeSoundCount() == 0);
    runtime.update(1.0 / 60);
    runtime.fixedUpdate(1.0 / 60);
    runtime.update(1.0 / 60);
    bool spawned = false;
    for (auto entity : loaded.scene->entities()) spawned |= loaded.scene->entityName(entity) == "Spawned Pickup";
    REQUIRE(spawned);
    REQUIRE(audio.activeSoundCount() == 1);
    for (const auto& diagnostic : runtime.diagnostics())
    { INFO(diagnostic.message); REQUIRE(diagnostic.severity == Scripting::ScriptDiagnosticSeverity::Info); }
    input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::N});
    runtime.update(1.0 / 60);
    REQUIRE(loaded.scene->name() == "SampleGame Scene A");
    REQUIRE(runtime.sceneGeneration() == 2);
    REQUIRE(loaded.scene->entityCount() == 2);
    REQUIRE(audio.activeSoundCount() == 1);
    runtime.close();
    REQUIRE(audio.activeSoundCount() == 0);
}
