#include <Arc/Physics/ScenePhysics.h>
#include <Arc/Physics/PhysicsWorld3D.h>
#include <Arc/Scene/ComponentRegistry.h>
#include <Arc/Scene/Prefab.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Editor/SceneCommands.h>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <thread>

namespace
{
using namespace Arc;
using Backend = Scene::PhysicsBackend;
constexpr double dt = 1.0 / 60;
Scene::Entity box3D(Scene::Scene& scene, glm::vec3 position = {}, bool dynamic = true)
{
    const auto e = scene.createEntity("Jolt box");
    scene.getComponent<Scene::TransformComponent>(e).translation = position;
    scene.addComponent<Scene::Collider3DComponent>(e);
    if (dynamic) scene.addComponent<Scene::RigidBody3DComponent>(e);
    return e;
}

Scene::Entity box2D(Scene::Scene& scene, glm::vec3 position = {}, bool dynamic = true)
{
    const auto e = scene.createEntity("Box2D box");
    scene.getComponent<Scene::TransformComponent>(e).translation = position;
    scene.addComponent<Scene::BoxCollider2DComponent>(e);
    if (dynamic) scene.addComponent<Scene::RigidBody2DComponent>(e).gravityScale = 1;
    return e;
}

}

TEST_CASE("Scene physics initializes only used worlds and restarts cleanly", "[physics][physics-lifecycle]")
{
    Scene::Scene scene;
    Physics::ScenePhysics physics(scene);
    std::string error;
    REQUIRE(physics.start(error));
    REQUIRE_FALSE(physics.hasWorld(Backend::Box2D));
    REQUIRE_FALSE(physics.hasWorld(Backend::Jolt));
    const auto oldSession = physics.session();
    physics.stop(); physics.stop();
    REQUIRE_FALSE(physics.session().isValid());
    REQUIRE_FALSE(physics.step(dt,error));
    REQUIRE_FALSE(physics.hasWorld(Backend::Box2D));

    REQUIRE(physics.start(error));
    REQUIRE(physics.session() != oldSession);
    REQUIRE_FALSE(physics.hasWorld(Backend::Box2D));
    REQUIRE_FALSE(physics.hasWorld(Backend::Jolt));
    REQUIRE(physics.step(dt,error));
    physics.stop();

    const auto e=box3D(scene);
    for(int run=0;run<12;++run) {
        REQUIRE(physics.start(error));
        REQUIRE(physics.hasWorld(Backend::Jolt));
        REQUIRE_FALSE(physics.hasWorld(Backend::Box2D));
        REQUIRE(physics.step(dt,error));
        physics.stop();
        REQUIRE(physics.events().empty());
    }
    REQUIRE(scene.getComponent<Scene::TransformComponent>(e).translation.y < 0);
}

TEST_CASE("Dual physics worlds isolate overlapping objects and gravity", "[physics][physics-lifecycle]")
{
    Scene::Scene scene;

    auto settings=scene.physicsSettings();settings.box2DGravity={0,-3,0};settings.joltGravity={0,4,0};
    REQUIRE(scene.setPhysicsSettings(settings));
    const auto a=box2D(scene),b=box3D(scene);
    Physics::ScenePhysics physics(scene);
    std::string error;
    REQUIRE(physics.start(error));
    for(int i=0;i<60;++i) {
        REQUIRE(physics.step(dt,error));
        REQUIRE(physics.events().empty());
    }
    REQUIRE(scene.getComponent<Scene::TransformComponent>(a).translation.y < -1);
    REQUIRE(scene.getComponent<Scene::TransformComponent>(b).translation.y > 1);
    REQUIRE(physics.bodyCount(Backend::Box2D)==1);
    REQUIRE(physics.bodyCount(Backend::Jolt)==1);
}

TEST_CASE("Both worlds preflight before either simulation advances", "[physics][physics-lifecycle]")
{
    Scene::Scene scene;
    const auto a=box2D(scene),b=box3D(scene,{5,0,0});
    Physics::ScenePhysics physics(scene);std::string error;
    REQUIRE(physics.start(error));
    const auto session=physics.session();
    scene.getComponent<Scene::Collider3DComponent>(b).size.x=0;
    REQUIRE_FALSE(physics.step(dt,error));
    REQUIRE(scene.getComponent<Scene::TransformComponent>(a).translation.y==0);
    REQUIRE_FALSE(physics.start(error));
    REQUIRE(physics.session()==session);
    REQUIRE(physics.bodyCount(Backend::Jolt)==1);
    scene.getComponent<Scene::Collider3DComponent>(b).size.x=1;
    scene.getComponent<Scene::BoxCollider2DComponent>(a).size.x=0;
    REQUIRE_FALSE(physics.step(dt,error));
    REQUIRE(scene.getComponent<Scene::TransformComponent>(b).translation.y==0);
    scene.getComponent<Scene::BoxCollider2DComponent>(a).size.x=1;
    REQUIRE(physics.step(dt,error));
    // Proves the rejected call didn't secretly advance the native Box2D body.
    REQUIRE(scene.getComponent<Scene::TransformComponent>(a).translation.y > -0.01F);
    REQUIRE(scene.getComponent<Scene::TransformComponent>(a).translation.y < 0);
}

TEST_CASE("Physics ownership conflicts and invalid root transforms are rejected", "[physics][physics-lifecycle]")
{
    Scene::Scene scene;const auto e=box3D(scene);std::string error;
    REQUIRE(Physics::ScenePhysics::preflight(scene,error));
    scene.addComponent<Scene::BoxCollider2DComponent>(e);
    REQUIRE_FALSE(Physics::ScenePhysics::preflight(scene,error));
    REQUIRE(error.find("Jolt box")!=std::string::npos);
    REQUIRE(scene.removeComponent<Scene::BoxCollider2DComponent>(e));
    scene.addComponent<Scene::RigidBody2DComponent>(e);
    REQUIRE_FALSE(Physics::ScenePhysics::preflight(scene,error));
    REQUIRE(scene.removeComponent<Scene::RigidBody2DComponent>(e));
    scene.getComponent<Scene::TransformComponent>(e).parent=scene.createEntity().id;
    REQUIRE_FALSE(Physics::ScenePhysics::preflight(scene,error));
    scene.getComponent<Scene::TransformComponent>(e).parent.reset();
    scene.getComponent<Scene::TransformComponent>(e).scale={1,2,1};
    REQUIRE_FALSE(Physics::ScenePhysics::preflight(scene,error));
}

TEST_CASE("Physics events carry source and session after both world writebacks", "[physics][physics-lifecycle]")
{
    Scene::Scene scene;
    const auto a=box2D(scene), b=box3D(scene,{5,0,0});
    box2D(scene,{0,-0.9F,0},false);box3D(scene,{5,-0.9F,0},false);
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));
    REQUIRE(physics.step(dt,error));
    bool boxEvent=false,joltEvent=false;const auto thread=std::this_thread::get_id();
    physics.dispatchEvents([&](const Physics::CollisionEvent& e){
        REQUIRE(std::this_thread::get_id()==thread);
        REQUIRE(e.session==physics.session());
        REQUIRE(e.began);
        boxEvent |= e.backend==Backend::Box2D;
        joltEvent |= e.backend==Backend::Jolt;
        REQUIRE(scene.getComponent<Scene::TransformComponent>(a).translation.y!=0);
        REQUIRE(scene.getComponent<Scene::TransformComponent>(b).translation.y!=0);
    });
    REQUIRE(boxEvent);REQUIRE(joltEvent);
    const auto count=scene.entityCount();
    physics.dispatchEvents([&](const auto&){
        REQUIRE_THROWS_AS(scene.createEntity(),std::logic_error);
        REQUIRE(physics.defer([&](Scene::Scene& candidate,std::string&){static_cast<void>(candidate.destroyEntity(a));return true;}));
        REQUIRE(scene.entityCount()==count);
    });
    REQUIRE(physics.step(dt,error));
    REQUIRE_FALSE(scene.isAlive(a));
    physics.stop();
    int callbacks=0;physics.dispatchEvents([&](const auto&){++callbacks;});REQUIRE(callbacks==0);
}

TEST_CASE("Deferred invalid physics changes roll back and stop cancels event delivery", "[physics][physics-lifecycle]")
{
    Scene::Scene scene;const auto e=box3D(scene);
    box3D(scene,{0,-0.9F,0},false);
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));
    REQUIRE(physics.defer([&](Scene::Scene& candidate,std::string&){candidate.getComponent<Scene::Collider3DComponent>(e).size.x=0;return true;}));
    REQUIRE_FALSE(physics.step(dt,error));
    REQUIRE(scene.getComponent<Scene::Collider3DComponent>(e).size.x==1);
    REQUIRE(physics.step(dt,error));
    int callbacks=0;physics.dispatchEvents([&](const auto&){++callbacks;physics.stop();});
    REQUIRE(callbacks==1);REQUIRE_FALSE(physics.running());REQUIRE(physics.events().empty());
}

TEST_CASE("Physics rejects invalid timesteps and live world reconfiguration", "[physics][physics-lifecycle]")
{
    Scene::Scene scene;const auto e=box3D(scene);
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));
    for(double seconds:{0.0,-1.0,0.11,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()})
        REQUIRE_FALSE(physics.step(seconds,error));
    REQUIRE(scene.getComponent<Scene::TransformComponent>(e).translation.y==0);
    auto settings=scene.physicsSettings();settings.joltGravity.y=5;REQUIRE(scene.setPhysicsSettings(settings));
    REQUIRE_FALSE(physics.step(dt,error));
    physics.stop();REQUIRE(physics.start(error));REQUIRE(physics.step(dt,error));
    REQUIRE(scene.getComponent<Scene::TransformComponent>(e).translation.y>0);
}

TEST_CASE("Backend conversion is rejected during live steps and deferred transactions", "[physics][physics-lifecycle]")
{
    Scene::Scene scene;const auto e=box2D(scene);
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));
    const auto convert=[e](Scene::Scene& candidate,std::string&) {
        static_cast<void>(candidate.removeComponent<Scene::RigidBody2DComponent>(e));
        static_cast<void>(candidate.removeComponent<Scene::BoxCollider2DComponent>(e));
        candidate.addComponent<Scene::RigidBody3DComponent>(e);candidate.addComponent<Scene::Collider3DComponent>(e);return true;
    };
    REQUIRE(physics.defer(convert));REQUIRE_FALSE(physics.step(dt,error));
    REQUIRE(scene.hasComponent<Scene::BoxCollider2DComponent>(e));REQUIRE_FALSE(scene.hasComponent<Scene::Collider3DComponent>(e));
    REQUIRE(physics.step(dt,error));
    REQUIRE(convert(scene,error));REQUIRE_FALSE(physics.step(dt,error));REQUIRE_FALSE(physics.start(error));
    physics.stop();REQUIRE(physics.start(error));REQUIRE(physics.step(dt,error));
    REQUIRE(physics.bodyCount(Backend::Box2D)==0);REQUIRE(physics.bodyCount(Backend::Jolt)==1);
}

TEST_CASE("Jolt sessions with identical UUIDs remain independent and survive peer shutdown", "[physics][physics-lifecycle]")
{
    Scene::Scene a;const auto e=box3D(a);
    Scene::Scene b=a;
    Physics::ScenePhysics first(a),second(b);std::string error;
    REQUIRE(first.start(error));REQUIRE(second.start(error));REQUIRE(first.session()!=second.session());
    REQUIRE(first.step(dt,error));
    REQUIRE(b.getComponent<Scene::TransformComponent>(e).translation.y==0);
    first.stop();REQUIRE(second.step(dt,error));
    REQUIRE(b.getComponent<Scene::TransformComponent>(e).translation.y<0);
    Scene::Scene destination=std::move(b);second.rebindScene(destination);
    REQUIRE(second.step(dt,error));
    REQUIRE(destination.getComponent<Scene::TransformComponent>(e).translation.y < -0.005F);
}

TEST_CASE("Jolt contact lifetime survives body replacement and retirement", "[physics][physics-lifecycle]")
{
    Scene::Scene scene;
    const auto falling=box3D(scene),ground=box3D(scene,{0,-0.9F,0},false);
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));
    REQUIRE(physics.step(dt,error));REQUIRE(physics.events().size()==1);REQUIRE(physics.events().front().began);
    scene.getComponent<Scene::RigidBody3DComponent>(falling).gravityScale=0;
    REQUIRE(physics.step(dt,error));REQUIRE(physics.events().empty());
    REQUIRE(scene.destroyEntity(ground));REQUIRE(physics.step(dt,error));
    REQUIRE(physics.events().size()==1);REQUIRE_FALSE(physics.events().front().began);
    REQUIRE(physics.bodyCount(Backend::Jolt)==1);
}

TEST_CASE("Physics settings and engine components persist without native handles", "[physics][physics-lifecycle]")
{
    Scene::Scene scene;const auto e=box3D(scene,{1,2,3});
    auto settings=scene.physicsSettings();settings.joltGravity={1,-4,2};REQUIRE(scene.setPhysicsSettings(settings));
    const auto text=Scene::SceneSerializer::serialize(scene);
    const auto loaded=Scene::SceneSerializer::deserialize(text);REQUIRE(loaded);
    REQUIRE(loaded.scene->physicsSettings()==settings);
    REQUIRE(loaded.scene->getComponent<Scene::Collider3DComponent>(e)==scene.getComponent<Scene::Collider3DComponent>(e));
    auto copy=*loaded.scene;copy.getComponent<Scene::Collider3DComponent>(e).size.x=2;
    REQUIRE(scene.getComponent<Scene::Collider3DComponent>(e).size.x==1);
    const auto* descriptor=Scene::ComponentRegistry::builtin("RigidBody3D");REQUIRE(descriptor);
    auto body=scene.getComponent<Scene::RigidBody3DComponent>(e);
    REQUIRE_FALSE(descriptor->deserialize(&body,R"({"version":999})"));
    REQUIRE_FALSE(descriptor->deserialize(&body,R"({"version":1.5,"type":2,"velocity":[0,0,0],"gravity":1})"));
    REQUIRE_FALSE(descriptor->deserialize(&body,R"({"version":1,"type":2.5,"velocity":[0,0,0],"gravity":1})"));
    REQUIRE(body==scene.getComponent<Scene::RigidBody3DComponent>(e));
    std::string error;const auto prefab=Scene::Prefab::capture(scene,e,error);REQUIRE(prefab);
    Scene::Scene target;REQUIRE(prefab->instantiate(target,{0,0},error));
    REQUIRE(target.hasComponent<Scene::Collider3DComponent>(target.entities().front()));
    REQUIRE(target.hasComponent<Scene::RigidBody3DComponent>(target.entities().front()));
    const auto legacy=Scene::SceneSerializer::deserialize("ARC_SCENE 8\nname \"Old\"\nentity_count 0\n");
    REQUIRE(legacy);REQUIRE(legacy.scene->physicsSettings()==Scene::PhysicsSettings{});
}

TEST_CASE("Editor dual world Play pause single step Stop preserves the edit snapshot", "[physics-lifecycle][editor]")
{
    Project::ProjectDefinition definition;definition.projectId=Core::Uuid::generate();definition.name="Physics lifecycle";
    const Project::ProjectContext project(definition,std::filesystem::path(ARC_TEST_SOURCE_DIR)/"tests/fixtures/ScriptProject/EditorLifecycle.arcproj");
    Assets::AssetRegistry assets;Editor::EditorServices editor;

    const auto a=box2D(editor.editScene()),b=box3D(editor.editScene(),{5,0,0});
    REQUIRE(editor.configureProjectScripting(project,assets));
    for(int run=0;run<3;++run) {
        REQUIRE(editor.enterPlayMode());REQUIRE(editor.tickRuntime(dt));
        const auto first=editor.runtimeScene()->getComponent<Scene::TransformComponent>(a).translation.y;
        const auto second=editor.runtimeScene()->getComponent<Scene::TransformComponent>(b).translation.y;
        REQUIRE(first<0);REQUIRE(second<0);
        REQUIRE(editor.pausePlayMode());REQUIRE_FALSE(editor.tickRuntime(dt));
        REQUIRE(editor.runtimeScene()->getComponent<Scene::TransformComponent>(a).translation.y==first);
        REQUIRE(editor.stepPlayMode());
        REQUIRE(editor.runtimeScene()->getComponent<Scene::TransformComponent>(a).translation.y<first);
        REQUIRE(editor.runtimeScene()->getComponent<Scene::TransformComponent>(b).translation.y<second);
        REQUIRE(editor.stopPlayMode());REQUIRE(editor.runtimeScene()==nullptr);
        REQUIRE(editor.editScene().getComponent<Scene::TransformComponent>(a).translation.y==0);
        REQUIRE(editor.editScene().getComponent<Scene::TransformComponent>(b).translation.y==0);
    }
    editor.editScene().addComponent<Scene::BoxCollider2DComponent>(b);
    REQUIRE_FALSE(editor.enterPlayMode());
    REQUIRE(editor.isEditing());REQUIRE(editor.runtimeScene()==nullptr);
    REQUIRE_FALSE(editor.scriptDiagnostics().empty());
    REQUIRE(editor.scriptDiagnostics().front().message.find("backend conflict")!=std::string::npos);
    REQUIRE(editor.editScene().removeComponent<Scene::BoxCollider2DComponent>(b));
    auto repaired=editor.editScene();REQUIRE(editor.replaceEditScene(std::move(repaired)));
    REQUIRE(editor.enterPlayMode());REQUIRE(editor.scriptDiagnostics().empty());REQUIRE(editor.stopPlayMode());
}

#include "ScenePhysicsFeaturesTests.inl"
#include "ScenePhysicsAcceptanceTests.inl"
#include "SceneCharacterTests.inl"
#include "SceneCharacterStep34Tests.inl"
#include "SceneCharacterAcceptanceTests.inl"
#include "PlatformCollisionShapesTests.inl"
#include "CompoundCollisionTests.inl"
#include "PlanarCompoundCollisionTests.inl"
#include "Collider3DGeometryTests.inl"
#include "Collider3DRotationTests.inl"
