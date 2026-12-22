#include <Arc/Project/ProjectSaveStore.h>
#include <nlohmann/json.hpp>
#include <chrono>
#include <fstream>
#include <algorithm>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#define Arc Win32GdiArc
#include <Windows.h>
#include <psapi.h>
#undef Arc
#pragma comment(lib,"psapi.lib")
#endif

TEST_CASE("Physics conversion previews batch failures and restores exact components", "[physics45][editor]")
{
    Editor::EditorServices editor;
    auto a=box2D(editor.editScene(),{1,2,3});auto b=box2D(editor.editScene(),{3,2,3});
    editor.editScene().getComponent<Scene::RigidBody2DComponent>(a).bullet=true;
    const auto before=Scene::SceneSerializer::serialize(editor.editScene());
    auto preview=Editor::previewPhysicsConversion(editor,{a,b},Editor::PhysicsBodyMode::JoltPlanar);
    REQUIRE(preview.supported);REQUIRE(preview.description.find("thickness 1")!=std::string::npos);
    REQUIRE(Scene::SceneSerializer::serialize(editor.editScene())==before);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{a,b},Editor::PhysicsBodyMode::JoltPlanar)));
    REQUIRE(editor.editScene().getComponent<Scene::RigidBody3DComponent>(a).planar);
    REQUIRE(editor.editScene().getComponent<Scene::RigidBody3DComponent>(a).planeDepth==3);
    REQUIRE(editor.editScene().getComponent<Scene::RigidBody3DComponent>(a).continuous);
    REQUIRE_FALSE(editor.editScene().hasComponent<Scene::BoxCollider2DComponent>(a));
    const auto after=Scene::SceneSerializer::serialize(editor.editScene());
    REQUIRE(editor.undo());REQUIRE(Scene::SceneSerializer::serialize(editor.editScene())==before);
    REQUIRE(editor.redo());REQUIRE(Scene::SceneSerializer::serialize(editor.editScene())==after);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{a,b},Editor::PhysicsBodyMode::Box2D)));
    REQUIRE(Scene::SceneSerializer::serialize(editor.editScene())==before);
    editor.editScene().getComponent<Scene::TransformComponent>(b).scale={1,2,1};
    const auto invalid=Scene::SceneSerializer::serialize(editor.editScene());
    REQUIRE_FALSE(Editor::previewPhysicsConversion(editor,{a,b},Editor::PhysicsBodyMode::Jolt3D).supported);
    REQUIRE_FALSE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{a,b},Editor::PhysicsBodyMode::Jolt3D)));
    REQUIRE(Scene::SceneSerializer::serialize(editor.editScene())==invalid);
    editor.editScene().getComponent<Scene::TransformComponent>(b).scale={1,1,1};
    REQUIRE(editor.enterPlayMode());
    REQUIRE_FALSE(Editor::previewPhysicsConversion(editor,{a},Editor::PhysicsBodyMode::Jolt3D).supported);
    REQUIRE_FALSE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{a},Editor::PhysicsBodyMode::Jolt3D)));
    REQUIRE(editor.stopPlayMode());
    REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{a},Editor::PhysicsBodyMode::Jolt3D)));
    auto& unsupported=editor.editScene().getComponent<Scene::Collider3DComponent>(a);unsupported.shape=3;unsupported.points={{0,0,0},{1,0,0},{0,1,0},{0,0,1}};
    REQUIRE_FALSE(Editor::previewPhysicsConversion(editor,{a},Editor::PhysicsBodyMode::Box2D).supported);
}

TEST_CASE("Collider backend conversion never invents a rigid body", "[physics][collider-ownership]")
{
    Editor::EditorServices editor;auto& scene=editor.editScene();auto e=box2D(scene,{},false);
    const auto initial=Scene::SceneSerializer::serialize(scene);
    REQUIRE_FALSE(Editor::previewPhysicsConversion(editor,{e},Editor::PhysicsBodyMode::JoltPlanar).supported);
    REQUIRE(Scene::SceneSerializer::serialize(scene)==initial);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{e},Editor::PhysicsBodyMode::Jolt3D)));
    REQUIRE(scene.hasComponent<Scene::Collider3DComponent>(e));REQUIRE_FALSE(scene.hasComponent<Scene::RigidBody3DComponent>(e));
    REQUIRE_FALSE(Editor::previewPhysicsConversion(editor,{e},Editor::PhysicsBodyMode::Jolt3D).supported);
    REQUIRE_FALSE(Editor::previewPhysicsConversion(editor,{e},Editor::PhysicsBodyMode::JoltPlanar).supported);
    const auto converted=Scene::SceneSerializer::serialize(scene);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::RemoveComponentCommand>(e,"Collider3D")));
    REQUIRE_FALSE(scene.hasComponent<Scene::RigidBody3DComponent>(e));REQUIRE_FALSE(scene.hasComponent<Scene::Collider3DComponent>(e));
    REQUIRE(editor.undo());REQUIRE(Scene::SceneSerializer::serialize(scene)==converted);
    REQUIRE(editor.undo());REQUIRE(Scene::SceneSerializer::serialize(scene)==initial);
    REQUIRE(editor.redo());REQUIRE(Scene::SceneSerializer::serialize(scene)==converted);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{e},Editor::PhysicsBodyMode::Box2D)));
    REQUIRE_FALSE(scene.hasComponent<Scene::RigidBody2DComponent>(e));REQUIRE(Scene::SceneSerializer::serialize(scene)==initial);
}

TEST_CASE("Adding Collider3D keeps static collision without inventing a rigid body", "[physics][editor][collider-ownership]")
{
    Editor::EditorServices editor;auto& scene=editor.editScene();auto e=scene.createEntity("Collider owner");
    const auto before=Scene::SceneSerializer::serialize(scene);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::AddComponentCommand>(e,"Collider3D")));
    REQUIRE(scene.hasComponent<Scene::Collider3DComponent>(e));REQUIRE_FALSE(scene.hasComponent<Scene::RigidBody3DComponent>(e));
    const auto added=Scene::SceneSerializer::serialize(scene);
    REQUIRE(editor.undo());REQUIRE(Scene::SceneSerializer::serialize(scene)==before);
    REQUIRE(editor.redo());REQUIRE(Scene::SceneSerializer::serialize(scene)==added);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::RemoveComponentCommand>(e,"Collider3D")));
    REQUIRE_FALSE(scene.hasComponent<Scene::Collider3DComponent>(e));REQUIRE_FALSE(scene.hasComponent<Scene::RigidBody3DComponent>(e));
    REQUIRE(editor.undo());REQUIRE(Scene::SceneSerializer::serialize(scene)==added);
    REQUIRE(editor.redo());REQUIRE_FALSE(scene.hasComponent<Scene::Collider3DComponent>(e));
    auto& existing=scene.addComponent<Scene::RigidBody3DComponent>(e);existing.bodyType=2;existing.linearVelocity={1,2,3};
    const auto body=existing;
    REQUIRE(editor.executeCommand(std::make_unique<Editor::AddComponentCommand>(e,"Collider3D")));
    REQUIRE(scene.getComponent<Scene::RigidBody3DComponent>(e)==body);
    REQUIRE(editor.undo());REQUIRE(scene.getComponent<Scene::RigidBody3DComponent>(e)==body);
    REQUIRE(editor.redo());REQUIRE(scene.getComponent<Scene::RigidBody3DComponent>(e)==body);
    auto loaded=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));REQUIRE(loaded);
    REQUIRE(loaded.scene->getComponent<Scene::RigidBody3DComponent>(e)==body);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::RemoveComponentCommand>(e,"RigidBody3D")));
    REQUIRE_FALSE(scene.hasComponent<Scene::RigidBody3DComponent>(e));REQUIRE(scene.hasComponent<Scene::Collider3DComponent>(e));
}

TEST_CASE("Physics worlds activate on first use and reject live backend replacement", "[physics45]")
{
    Scene::Scene scene;Physics::ScenePhysics world(scene);std::string error;
    REQUIRE(world.start(error));REQUIRE_FALSE(world.hasWorld(Backend::Box2D));REQUIRE_FALSE(world.hasWorld(Backend::Jolt));
    REQUIRE(Physics::PhysicsWorld3D::activeResources().worlds==0);
    REQUIRE(world.raycast(Backend::Jolt,{0,2,0},{0,-4,0}).empty());
    const auto a=box2D(scene,{0,3,0});REQUIRE(world.step(dt,error));
    REQUIRE(world.hasWorld(Backend::Box2D));REQUIRE_FALSE(world.hasWorld(Backend::Jolt));
    REQUIRE(Physics::PhysicsWorld3D::activeResources().workers==0);
    const auto b=box3D(scene,{2,3,0});REQUIRE(world.step(dt,error));
    REQUIRE(world.hasWorld(Backend::Jolt));REQUIRE(Physics::PhysicsWorld3D::activeResources().worlds==1);
    REQUIRE(scene.removeComponent<Scene::RigidBody2DComponent>(a));REQUIRE(scene.removeComponent<Scene::BoxCollider2DComponent>(a));
    scene.addComponent<Scene::RigidBody3DComponent>(a);scene.addComponent<Scene::Collider3DComponent>(a);
    const auto position=scene.getComponent<Scene::TransformComponent>(b).translation;
    REQUIRE_FALSE(world.step(dt,error));REQUIRE(error.find("cannot change")!=std::string::npos);
    REQUIRE(scene.getComponent<Scene::TransformComponent>(b).translation==position);
    world.stop();REQUIRE(Physics::PhysicsWorld3D::activeResources().worlds==0);REQUIRE(Physics::PhysicsWorld3D::activeResources().workers==0);
}

TEST_CASE("Physics saves declare compatible world and entity ownership without native handles", "[physics45][save]")
{
    Project::ProjectDefinition definition;definition.projectId=Core::Uuid::generate();definition.name="Physics Save";
    const auto root=std::filesystem::temp_directory_path()/("arc-physics-save-"+Core::Uuid::generate().toString());
    std::filesystem::create_directories(root);Project::ProjectContext project(definition,root/"Game.arcproj");Project::ProjectSaveStore saves(project);
    Scene::Scene scene;const auto a=box2D(scene);std::string error;
    Project::SaveValues values{{"x",2.0}},loaded{{"sentinel",true}};
    const auto oldContract=Physics::ScenePhysics::saveContract(scene);
    REQUIRE(saves.save("slot",values,error,oldContract));REQUIRE(saves.load("slot",loaded,error,oldContract));REQUIRE(loaded==values);
    scene.addComponent<Scene::BoxCollider2DComponent>(scene.createEntity());
    REQUIRE(saves.load("slot",loaded,error,Physics::ScenePhysics::saveContract(scene)));
    REQUIRE(scene.removeComponent<Scene::RigidBody2DComponent>(a));REQUIRE(scene.removeComponent<Scene::BoxCollider2DComponent>(a));
    scene.addComponent<Scene::RigidBody3DComponent>(a);scene.addComponent<Scene::Collider3DComponent>(a);
    loaded={{"sentinel",true}};REQUIRE_FALSE(saves.load("slot",loaded,error,Physics::ScenePhysics::saveContract(scene)));
    REQUIRE((loaded==Project::SaveValues{{"sentinel",true}}));
    REQUIRE(saves.save("legacy",values,error));REQUIRE(saves.load("legacy",loaded,error,oldContract,true));
    REQUIRE_FALSE(saves.load("legacy",loaded,error,Physics::ScenePhysics::saveContract(scene),false));
    std::ifstream input(root/".arc/Saves/slot.json");nlohmann::json json;input>>json;REQUIRE(json.at("formatVersion")==2);
    REQUIRE(json.at("physicsContract").get<std::string>().find("Box2D")!=std::string::npos);
    REQUIRE(json.dump().find("native")==std::string::npos);
    auto loadedScene=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));REQUIRE(loadedScene);
    REQUIRE(Physics::ScenePhysics::saveContract(*loadedScene.scene)==Physics::ScenePhysics::saveContract(scene));
}

TEST_CASE("Jolt stacked shapes remain stable and release every simulation resource", "[physics45]")
{
    Scene::Scene scene;auto floor=box3D(scene,{0,-0.5F,0},false);scene.getComponent<Scene::Collider3DComponent>(floor).size={10,1,10};
    std::vector<Scene::Entity> boxes;
    for(int i=0;i<6;++i) {auto e=box3D(scene,{0,0.5F+i*1.02F,0});scene.getComponent<Scene::RigidBody3DComponent>(e).fixedRotation=true;boxes.push_back(e);}
    Physics::ScenePhysics world(scene);std::string error;REQUIRE(world.start(error));
    for(int i=0;i<1800;++i)REQUIRE(world.step(dt,error));
    for(std::size_t i=0;i<boxes.size();++i) {
        const auto p=scene.getComponent<Scene::TransformComponent>(boxes[i]).translation;
        REQUIRE(std::abs(p.y-(0.5F+float(i)))<0.12F);REQUIRE(std::abs(p.x)<0.02F);REQUIRE(std::abs(p.z)<0.02F);
    }
    world.stop();REQUIRE(Physics::PhysicsWorld3D::activeResources().worlds==0);REQUIRE(Physics::PhysicsWorld3D::activeResources().workers==0);
}

TEST_CASE("Measure Physics single and dual world fixed step and lifecycle costs", "[.physics-performance]")
{
    using Clock=std::chrono::steady_clock;
    const char* destination=std::getenv("ARC_PHYSICS_METRICS");REQUIRE(destination);REQUIRE(std::filesystem::path(destination).is_absolute());
    nlohmann::json report={{"schema",1},{"units","milliseconds"},{"bodiesPerWorld",100},{"warmupSteps",120},{"measuredStepsPerRun",600},{"runs",5},{"modes",nlohmann::json::object()}};
    const auto percentile=[](std::vector<double> values,double p){std::sort(values.begin(),values.end());return values[std::min(values.size()-1,std::size_t(p*double(values.size()-1)))];};
    for(int mode=0;mode<3;++mode) {
        std::vector<double> steps,starts,stops;std::uint64_t peakPrivate=0;
        for(int run=0;run<5;++run) {
            Scene::Scene scene;
            for(int backend=0;backend<2;++backend)if(mode==2||mode==backend) {
                auto floor=backend?box3D(scene,{0,-0.5F,0},false):box2D(scene,{0,-0.5F,0},false);
                if(backend)scene.getComponent<Scene::Collider3DComponent>(floor).size={30,1,30};else scene.getComponent<Scene::BoxCollider2DComponent>(floor).size={30,1};
                for(int i=0;i<100;++i) {glm::vec3 p{float(i%10)*2-9,1+float(i/10)*1.1F,0};if(backend)box3D(scene,p);else box2D(scene,p);}
            }
            Physics::ScenePhysics world(scene);std::string error;auto begin=Clock::now();REQUIRE(world.start(error));starts.push_back(std::chrono::duration<double,std::milli>(Clock::now()-begin).count());
            REQUIRE(world.hasWorld(Backend::Box2D)==(mode!=1));REQUIRE(world.hasWorld(Backend::Jolt)==(mode!=0));
            REQUIRE(Physics::PhysicsWorld3D::activeResources().worlds==(mode==0?0U:1U));
            if(mode==0)REQUIRE(Physics::PhysicsWorld3D::activeResources().workers==0);
            for(int i=0;i<720;++i) {begin=Clock::now();const bool ok=world.step(dt,error);auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();REQUIRE(ok);if(i>=120)steps.push_back(elapsed);}
#ifdef _WIN32
            PROCESS_MEMORY_COUNTERS_EX memory{};REQUIRE(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory)));
            peakPrivate=std::max(peakPrivate,static_cast<std::uint64_t>(memory.PrivateUsage));
#endif
            begin=Clock::now();world.stop();stops.push_back(std::chrono::duration<double,std::milli>(Clock::now()-begin).count());
            REQUIRE(Physics::PhysicsWorld3D::activeResources().worlds==0);REQUIRE(Physics::PhysicsWorld3D::activeResources().workers==0);
        }
        report["modes"][mode==0?"Box2D":mode==1?"Jolt":"Mixed"]={{"stepP50",percentile(steps,.5)},{"stepP95",percentile(steps,.95)},
            {"startP50",percentile(starts,.5)},{"startP95",percentile(starts,.95)},{"stopP50",percentile(stops,.5)},{"stopP95",percentile(stops,.95)},
            {"processPrivateBytes",peakPrivate},{"unusedJoltWorkers",0},{"resourcesAfterStop",0}};
    }
    std::ofstream output(destination);REQUIRE(output);output<<report.dump(2)<<'\n';
}
