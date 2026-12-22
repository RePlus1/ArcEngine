#include <Arc/Runtime/InputState.h>
#include <Arc/Runtime/GameUi.h>
#include <Arc/Physics/PhysicsWorld2D.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scripting/ScriptEngine.h>
#include <Arc/Core/DeterministicRandom.h>
#include "../src/ArcScripting/ScriptRenderResources.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <fstream>
#include <unordered_map>
#include <vector>

namespace
{
class Sources final
{
public:
    Arc::Scripting::ScriptSourceProvider provider()
    {
        return [this](
                   const Arc::Core::Uuid id,
                   Arc::Scripting::ScriptSource& source,
                   std::string& error) {
            const auto found = sources.find(id);
            if (found == sources.end())
            {
                error = "missing test source";
                return false;
            }
            source = Arc::Scripting::ScriptSource{id, "test.lua", found->second};
            return true;
        };
    }

    std::unordered_map<Arc::Core::Uuid, std::string> sources;
};

class TestAudio final : public Arc::Scripting::ScriptAudioApi
{
public:
    bool play(const Arc::Core::Uuid asset, const float volume) override
    {
        played = asset;
        playedVolume = volume;
        return true;
    }

    void stop(const Arc::Core::Uuid asset) override { stopped = asset; }

    Arc::Core::Uuid played;
    Arc::Core::Uuid stopped;
    float playedVolume = -1.0F;
};
}

TEST_CASE("Deferred entity destruction closes subtrees tasks subscriptions and cached proxies", "[entity-destroy][scripting]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto root = scene.createEntity("Root"), child = scene.createEntity("Child"), observer = scene.createEntity("Observer");
    REQUIRE(scene.setParent(child, root));
    const auto targetAsset = Core::Uuid::generate(), observerAsset = Core::Uuid::generate();
    auto& rootScript = scene.addComponent<Scene::ScriptComponent>(root); rootScript.scriptAsset = targetAsset;
    rootScript.parameters["child"] = Scene::EntityReference{child.id};
    scene.addComponent<Scene::ScriptComponent>(child).scriptAsset = targetAsset;
    auto& observerScript = scene.addComponent<Scene::ScriptComponent>(observer); observerScript.scriptAsset = observerAsset;
    observerScript.parameters["target"] = Scene::EntityReference{root.id};
    Sources sources;
    sources.sources[targetAsset] = R"(return {
      parameters={{name='child',type='entity'}},
      on_create=function()
        assert(Events.subscribe('pulse'))
        Task.spawn(function() Task.wait_frames(2); print('task leaked') end)
      end,
      update=function()
        if Entity.name()=='Root' then
          assert(Entity.destroy(Entity.id) and Entity.destroy(Entity.id))
          assert(Entity.destroy(params.child))
          assert(Entity.alive() and Entity.alive(params.child))
        end
      end,
      on_message=function(self,name)
        print('message:'..name)
        assert(Entity.send(Entity.id,'must-be-cancelled',{}))
      end,
      on_event=function() print('pulse') end,
      on_disable=function() print('disable:'..Entity.name()) end,
      on_destroy=function()
        assert(Entity.alive() and not Entity.destroy(Entity.id))
        print('destroy:'..Entity.name())
      end
    })";
    sources.sources[observerAsset] = R"(return {
      parameters={{name='target',type='entity'}},
      on_create=function(self)
        self.proxy=Entity.get_component(params.target,'Transform')
        assert(Entity.send(params.target,'before-destroy',{}))
      end,
      update=function(self)
        self.frame=(self.frame or 0)+1
        assert(Events.publish('pulse',{}))
        if self.frame>1 then
          assert(not Entity.alive(params.target) and self.proxy.get_world_position()==nil)
          assert(Events.subscribe('new-a') and Events.subscribe('new-b'))
        end
      end
    })";
    Scripting::ScriptEngineConfig config; config.maximumEventSubscriptions = 2;
    Scripting::ScriptEngine engine(scene, sources.provider(), nullptr, nullptr, config);
    REQUIRE(engine.start());
    engine.update(.01);
    CHECK_FALSE(scene.isAlive(root)); CHECK_FALSE(scene.isAlive(child));
    CHECK(scene.isAlive(observer)); CHECK(engine.instanceCount() == 1);
    engine.update(.01); engine.update(.01); engine.stop();
    std::vector<std::string> output;
    for (const auto& d : engine.diagnostics())
    {
        INFO(d.message);
        CHECK(d.severity != Scripting::ScriptDiagnosticSeverity::Error);
        if (d.kind == Scripting::ScriptDiagnosticKind::Output)
            for (std::size_t i = 0; i < d.repeatCount; ++i) output.push_back(d.message);
    }
    for (const auto name : {"Root", "Child"})
    {
        CHECK(std::count(output.begin(), output.end(), std::string("destroy:") + name) == 1);
        CHECK(std::count(output.begin(), output.end(), std::string("disable:") + name) == 1);
    }
    CHECK(std::count(output.begin(), output.end(), "pulse") == 2);
    CHECK(std::count(output.begin(), output.end(), "message:before-destroy") == 1);
    CHECK(std::count(output.begin(), output.end(), "message:must-be-cancelled") == 0);
    CHECK(std::count(output.begin(), output.end(), "task leaked") == 0);
}

TEST_CASE("Destruction commits safely after create message trigger and UI callbacks", "[entity-destroy][scripting]")
{
    using namespace Arc;
    for (const std::string phase : {"create", "message", "trigger", "ui"})
    {
        Scene::Scene scene;
        const auto entity = scene.createEntity(), other = scene.createEntity();
        const auto asset = Core::Uuid::generate();
        auto& script = scene.addComponent<Scene::ScriptComponent>(entity); script.scriptAsset = asset;
        script.parameters["phase"] = phase;
        Sources sources;
        sources.sources[asset] = R"(return {
          parameters={{name='phase',type='string',default='create'}},
          on_create=function()
            if params.phase=='create' then assert(Entity.destroy(Entity.id) and Entity.alive())
            elseif params.phase=='message' then assert(Entity.send(Entity.id,'kill',{})) end
          end,
          on_message=function() assert(Entity.destroy(Entity.id) and Entity.alive()) end,
          on_trigger_enter=function() assert(Entity.destroy(Entity.id) and Entity.alive()) end,
          on_ui=function() if params.phase=='ui' then assert(Entity.destroy(Entity.id) and Entity.alive()) end end,
          on_destroy=function() print('destroyed') end
        })";
        Runtime::GameUi ui;
        Scripting::ScriptEngineConfig config; config.ui = &ui;
        Scripting::ScriptEngine engine(scene, sources.provider(), nullptr, nullptr, config);
        REQUIRE(engine.start());
        if (phase == "message") engine.update(.01);
        if (phase == "trigger") engine.collision(entity.id, other.id, true, true);
        if (phase == "ui") engine.drawUi();
        CHECK_FALSE(scene.isAlive(entity)); CHECK(scene.isAlive(other));
        CHECK(engine.instanceCount() == 0);
        engine.stop();
        REQUIRE(engine.diagnostics().size() == 1);
        CHECK(engine.diagnostics().front().message == "destroyed");
        CHECK(engine.diagnostics().front().repeatCount == 1);
    }
}

TEST_CASE("Destroyed physics entities retire before the next simulation step", "[entity-destroy][physics]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto entity = scene.createEntity();
    scene.addComponent<Scene::RigidBody2DComponent>(entity);
    scene.addComponent<Scene::BoxCollider2DComponent>(entity);
    const auto asset = Core::Uuid::generate();
    scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset = asset;
    Sources sources;
    sources.sources[asset] = "return {fixed_update=function() assert(Entity.destroy(Entity.id)) end}";
    Physics::PhysicsWorld2D physics(scene);
    std::string error;
    REQUIRE(physics.start(error)); REQUIRE(physics.bodyCount() == 1);
    Scripting::ScriptEngine engine(scene, sources.provider());
    REQUIRE(engine.start()); engine.fixedUpdate(1.0 / 60);
    CHECK_FALSE(scene.isAlive(entity));
    REQUIRE(physics.step(1.0 / 60, error)); CHECK(physics.bodyCount() == 0);
    CHECK(engine.diagnostics().empty());
}

TEST_CASE("Target component proxies validate writes and survive target destruction", "[communication][scripting]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto owner = scene.createEntity("Owner"), parent = scene.createEntity("Parent"), target = scene.createEntity("Target");
    scene.getComponent<Scene::TransformComponent>(parent).scale = {2, 3, 4};
    scene.getComponent<Scene::TransformComponent>(target).rotation = glm::angleAxis(.5F, glm::vec3(0, 1, 0));
    REQUIRE(scene.setParent(target, parent));
    scene.addComponent<Scene::SpriteComponent>(target);
    scene.addComponent<Scene::CameraComponent>(target);
    const auto asset = Core::Uuid::generate();
    auto& script = scene.addComponent<Scene::ScriptComponent>(owner); script.scriptAsset = asset;
    script.parameters["target"] = Scene::EntityReference{target.id};
    Sources sources;
    sources.sources[asset] = R"(return {
      parameters={{name='target',type='entity'}},
      on_create=function(self)
        assert(Entity.alive() and Entity.name()=='Owner' and Entity.has_component('Transform'))
        assert(Entity.alive(params.target) and Entity.has_component(params.target,'Transform'))
        assert(Entity.get_component(params.target,'Script')==nil)
        self.transform=Entity.get_component(params.target,'Transform')
        assert(self.transform.set_world_position(Vec3(10,20,30)))
        local p=self.transform.get_world_position(); p.x=999
        assert(Entity.get_world_position(params.target).x==10)
        assert(not self.transform.set_local_rotation(Quaternion(0,0,0,0)))
        assert(not Entity.set_world_position(params.target,Vec3(0/0,1,2)))
        assert(Entity.get_world_position(params.target).x==10)
        local sprite=Entity.get_component(params.target,'Sprite')
        assert(sprite.set_tint(.2,.3,.4,1))
        local tint=sprite.get_tint(); tint.r=99
        assert(sprite.get_tint().r<1)
        local camera=Entity.get_component(params.target,'Camera')
        assert(camera.set_clipping(.1,100))
        assert(camera.set_projection(1) and camera.get_projection()==1)
        assert(not camera.set_projection(9))
      end,
      update=function(self)
        if not Entity.alive(params.target) then
          assert(self.transform.get_world_position()==nil)
          assert(not self.transform.set_world_position(Vec3(1,2,3)))
          assert(Entity.get_component(params.target,'Transform')==nil)
          Transform.set_local_position(Vec3(42,0,0))
        end
      end
    })";
    Scripting::ScriptEngine engine(scene, sources.provider());
    REQUIRE(engine.start());
    for (const auto& d : engine.diagnostics()) INFO(d.message);
    CHECK(glm::length(glm::vec3(scene.worldTransform(target)[3]) - glm::vec3(10,20,30)) < 1e-4F);
    CHECK(scene.getComponent<Scene::CameraComponent>(target).projectionMode == 1);
    REQUIRE(scene.destroyEntity(target));
    engine.update(.01);
    CHECK(scene.getComponent<Scene::TransformComponent>(owner).translation.x == 42);
    for (const auto& d : engine.diagnostics())
    { INFO(d.message); CHECK(d.severity != Scripting::ScriptDiagnosticSeverity::Error); }
}

TEST_CASE("Queued entity messages and events copy data and defer callback replies", "[communication][scripting]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto sender = scene.createEntity("Sender"), first = scene.createEntity("First"), second = scene.createEntity("Second");
    const auto senderAsset = Core::Uuid::generate(), receiverAsset = Core::Uuid::generate();
    auto& component = scene.addComponent<Scene::ScriptComponent>(sender); component.scriptAsset = senderAsset;
    component.parameters["target"] = Scene::EntityReference{first.id};
    scene.addComponent<Scene::ScriptComponent>(first).scriptAsset = receiverAsset;
    scene.addComponent<Scene::ScriptComponent>(second).scriptAsset = receiverAsset;
    Sources sources;
    sources.sources[senderAsset] = R"(return {
      parameters={{name='target',type='entity'}},
      on_create=function(self) Events.subscribe('ack') end,
      update=function(self)
        if self.sent then return end; self.sent=true
        local data={nested={value=1}, integer=9223372036854775807}
        assert(Entity.send(params.target,'hit',data))
        data.nested.value=999
        assert(Events.publish('alarm',data))
        data.nested.value=0
      end,
      on_event=function(self,name,data,sender)
        assert(name=='ack' and sender==params.target)
        Transform.set_local_position(Vec3(0,0,42))
      end
    })";
    sources.sources[receiverAsset] = R"(return {
      on_create=function(self) assert(Events.subscribe('alarm')) end,
      on_message=function(self,name,data,sender)
        assert(name=='hit' and Entity.alive(sender))
        assert(data.integer==9223372036854775807)
        Transform.set_local_position(Vec3(data.nested.value,0,0))
        assert(Events.publish('ack',{}))
      end,
      on_event=function(self,name,data,sender)
        local p=Transform.get_local_position(); p.y=data.nested.value
        Transform.set_local_position(p); data.nested.value=-1
        assert(Events.unsubscribe(name))
      end
    })";
    Scripting::ScriptEngine engine(scene, sources.provider());
    REQUIRE(engine.start());
    CHECK(scene.getComponent<Scene::TransformComponent>(first).translation == glm::vec3(0));
    engine.update(.01);
    CHECK(scene.getComponent<Scene::TransformComponent>(first).translation == glm::vec3(1,999,0));
    CHECK(scene.getComponent<Scene::TransformComponent>(second).translation == glm::vec3(0,999,0));
    CHECK(scene.getComponent<Scene::TransformComponent>(sender).translation.z == 0);
    engine.update(.01);
    CHECK(scene.getComponent<Scene::TransformComponent>(sender).translation.z == 42);
    for (const auto& d : engine.diagnostics()) INFO(d.message);
    CHECK(engine.diagnostics().empty());
}

TEST_CASE("Communication sample connects a dead zone camera door messages and scene events", "[communication][sample]")
{
    using namespace Arc;
    const auto assets = std::filesystem::path(ARC_TEST_SOURCE_DIR) / "examples/CommunicationSample/Assets";
    auto loaded = Scene::SceneSerializer::load(assets / "Scenes/Communication.arcscene");
    REQUIRE(loaded);
    auto& scene = *loaded.scene;
    Sources sources;
    Scene::Entity player{}, camera{}, door{};
    for (const auto entity : scene.entities())
    {
        const auto name = scene.entityName(entity);
        const auto filename = name == "Player" ? "Player.lua" : name == "Door" ? "Door.lua" : "DeadZoneCamera.lua";
        if (name == "Player") player = entity;
        else if (name == "Door") door = entity;
        else camera = entity;
        std::ifstream file(assets / "Scripts" / filename);
        REQUIRE(file);
        sources.sources[scene.getComponent<Scene::ScriptComponent>(entity).scriptAsset]
            = std::string(std::istreambuf_iterator<char>(file), {});
    }
    Runtime::InputState input;
    Scripting::ScriptEngine engine(scene, sources.provider(), &input);
    REQUIRE(engine.start());
    const auto position = [&](Scene::Entity e) { return scene.getComponent<Scene::TransformComponent>(e).translation; };
    scene.getComponent<Scene::TransformComponent>(player).translation.x = 1;
    engine.update(.1);
    CHECK(position(camera).x == 0);
    scene.getComponent<Scene::TransformComponent>(player).translation.x = 6;
    engine.update(.1);
    CHECK(position(camera).x > 0); CHECK(position(camera).x < 4);
    input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::E, false});
    engine.update(.1); input.beginFrame(); engine.update(.1);
    CHECK(position(door).y > 0);
    CHECK(scene.getComponent<Scene::SpriteComponent>(player).tint.g == 1);
    input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::R, false});
    engine.update(.1); input.beginFrame();
    const auto raised = position(door).y;
    engine.update(.1);
    CHECK(position(door).y < raised);
    scene.getComponent<Scene::TransformComponent>(player).translation.x = 100;
    for (int frame = 0; frame < 60; ++frame) engine.update(1.0 / 60);
    CHECK(position(camera).x <= 20); CHECK(position(camera).x > 19);
    CHECK(position(camera).z == 8);
    input.beginFrame();
    input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::X, false});
    engine.update(.01);
    CHECK_FALSE(scene.isAlive(door));
    CHECK(engine.instanceCount() == 2);
    for (const auto& d : engine.diagnostics()) INFO(d.message);
    CHECK(engine.diagnostics().empty());
}

TEST_CASE("Initial and newly spawned peers can receive directed on create messages", "[communication][scripting]")
{
    using namespace Arc;
    for (const bool spawned : {false, true})
    {
        Scene::Scene scene;
        Sources sources;
        Scripting::ScriptEngine engine(scene, sources.provider());
        if (spawned) REQUIRE(engine.start());
        const auto sender = scene.createEntity(), receiver = scene.createEntity();
        const auto a = Core::Uuid::generate(), b = Core::Uuid::generate();
        auto& script = scene.addComponent<Scene::ScriptComponent>(sender); script.scriptAsset = a;
        script.parameters["target"] = Scene::EntityReference{receiver.id};
        scene.addComponent<Scene::ScriptComponent>(receiver).scriptAsset = b;
        sources.sources[a] = R"(return {parameters={{name='target',type='entity'}},
          on_create=function() assert(Entity.send(params.target,'ready',{})) end})";
        sources.sources[b] = R"(return {on_create=function(self) self.ready=true end,
          on_message=function(self,name) assert(self.ready and name=='ready');Transform.set_local_position(Vec3(1,0,0)) end})";
        if (!spawned) REQUIRE(engine.start());
        engine.update(.01);
        CHECK(scene.getComponent<Scene::TransformComponent>(receiver).translation.x == 1);
        CHECK(engine.diagnostics().empty());
    }
}

TEST_CASE("Message limits and reload stop cleanup preserve scene isolation", "[communication][scripting]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto sender = scene.createEntity("Sender"), receiver = scene.createEntity("Receiver");
    const auto a = Core::Uuid::generate(), b = Core::Uuid::generate();
    auto& script = scene.addComponent<Scene::ScriptComponent>(sender); script.scriptAsset = a;
    script.parameters["target"] = Scene::EntityReference{receiver.id};
    scene.addComponent<Scene::ScriptComponent>(receiver).scriptAsset = b;
    Sources sources;
    sources.sources[a] = R"(return {
      parameters={{name='target',type='entity'}},
      update=function(self)
        self.frame=(self.frame or 0)+1
        if self.frame==1 then
          assert(not Entity.send(params.target,'bad',{fn=function() end}))
          assert(not Entity.send(params.target,'bad',{v=0/0}))
          local cycle={}; cycle.self=cycle
          assert(not Entity.send(params.target,'bad',cycle))
          assert(Entity.send(params.target,'hit',{}))
          assert(not Entity.send(params.target,'full',{}))
        elseif self.frame==2 then assert(Events.publish('go',{})) end
      end
    })";
    sources.sources[b] = R"(return {
      on_create=function(self) assert(Events.subscribe('go')) end,
      on_message=function(self)
        local p=Transform.get_local_position();p.x=p.x+1;Transform.set_local_position(p)
        assert(Entity.send(Entity.id,'hit',{}))
      end,
      on_event=function(self)
        local p=Transform.get_local_position();p.y=p.y+1;Transform.set_local_position(p)
        assert(Entity.send(Entity.id,'hit',{}))
      end,
      on_destroy=function() assert(not Events.publish('go',{})) end
    })";
    Scripting::ScriptEngineConfig config; config.maximumPendingMessages = 1;
    Scene::Scene isolated = scene;
    Scripting::ScriptEngine engine(scene, sources.provider(), nullptr, nullptr, config);
    Scripting::ScriptEngine other(isolated, sources.provider(), nullptr, nullptr, config);
    REQUIRE(engine.start()); REQUIRE(other.start());
    engine.update(.01);
    CHECK(scene.getComponent<Scene::TransformComponent>(receiver).translation.x == 1);
    CHECK(isolated.getComponent<Scene::TransformComponent>(receiver).translation == glm::vec3(0));
    REQUIRE(engine.reload(b));
    // The old recipient generation cannot consume queue space after a reload.
    engine.update(.01);
    CHECK(scene.getComponent<Scene::TransformComponent>(receiver).translation == glm::vec3(1,1,0));
    engine.stop(); REQUIRE(engine.start()); engine.update(.01);
    CHECK(scene.getComponent<Scene::TransformComponent>(receiver).translation == glm::vec3(2,1,0));
    for (const auto& d : engine.diagnostics()) CHECK(d.severity != Scripting::ScriptDiagnosticSeverity::Error);
}

TEST_CASE("Lua tasks wait cancel and obey frame resume budgets", "[scripting][tasks]")
{
    using namespace Arc;
    Scene::Scene scene("Tasks");
    const auto entity = scene.createEntity("Worker");
    const auto id = Core::Uuid::generate();
    scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset = id;
    Sources sources;
    sources.sources[id] = R"(
        return {on_create = function()
            local cancelled = Task.spawn(function() Transform.set_local_position(Vec3(99, 99, Transform.get_local_position().z)) end)
            assert(Task.cancel(cancelled))
            Task.spawn(function()
                Transform.set_local_position(Vec3(1, 0, Transform.get_local_position().z))
                Task.wait_frames(2)
                Transform.set_local_position(Vec3(2, 0, Transform.get_local_position().z))
                Task.wait_seconds(0.5)
                Transform.set_local_position(Vec3(3, 0, Transform.get_local_position().z))
            end)
            Task.spawn(function() Transform.set_local_position(Vec3(Transform.get_local_position().x + (0), Transform.get_local_position().y + (1), Transform.get_local_position().z)) end)
        end}
    )";
    Scripting::ScriptEngineConfig config;
    config.maximumTaskResumesPerFrame = 1;
    Scripting::ScriptEngine engine(scene, sources.provider(), nullptr, nullptr, config);
    REQUIRE(engine.start());
    auto position = [&]() { return scene.getComponent<Scene::TransformComponent>(entity).translation; };
    engine.fixedUpdate(0.1);
    REQUIRE(position().x == 0);
    engine.update(0.1);
    INFO((engine.diagnostics().empty() ? "" : engine.diagnostics().back().message));
    REQUIRE(position().x == 1);
    engine.update(0.1);
    REQUIRE(position().y == 1);
    engine.update(0.1);
    REQUIRE(position().x == 2);
    engine.update(0.25);
    REQUIRE(position().x == 2);
    engine.update(0.25);
    REQUIRE(position().x == 3);
    engine.stop();
    engine.update(10);
    REQUIRE(position().x == 3);
}

TEST_CASE("Lua tasks are discarded on reload and entity destruction", "[scripting][tasks]")
{
    using namespace Arc;
    Scene::Scene scene("Tasks");
    const auto entity = scene.createEntity("Worker");
    const auto id = Core::Uuid::generate();
    scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset = id;
    Sources sources;
    sources.sources[id] = R"(return {on_create = function()
        Task.spawn(function() Task.wait_frames(2); Transform.set_local_position(Vec3(99, 0, Transform.get_local_position().z)) end)
    end})";
    Scripting::ScriptEngine engine(scene, sources.provider());
    REQUIRE(engine.start());
    engine.update(0.1);
    sources.sources[id] = "return {}";
    REQUIRE(engine.reload(id));
    engine.update(1);
    engine.update(1);
    REQUIRE(scene.getComponent<Scene::TransformComponent>(entity).translation.x == 0);
    REQUIRE(scene.destroyEntity(entity));
    engine.update(1);
    REQUIRE(engine.instanceCount() == 0);
}

TEST_CASE("Lua scheduled code cannot escape execution and memory limits", "[scripting][tasks][limits]")
{
    using namespace Arc;
    Scene::Scene scene("Limits");
    const auto entity = scene.createEntity("Worker");
    const auto id = Core::Uuid::generate();
    scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset = id;
    Sources sources;
    SECTION("instruction budget")
    {
        sources.sources[id] = "return {on_create=function() Task.spawn(function() while true do end end) end}";
    }
    SECTION("memory budget")
    {
        sources.sources[id] = "return {on_create=function() Task.spawn(function() local s=string.rep('x', 8*1024*1024) end) end}";
    }
    Scripting::ScriptEngineConfig config;
    config.maximumMemoryBytes = 1024 * 1024;
    Scripting::ScriptEngine engine(scene, sources.provider(), nullptr, nullptr, config);
    REQUIRE(engine.start());
    engine.update(0.1);
    REQUIRE_FALSE(engine.diagnostics().empty());
    REQUIRE(engine.diagnostics().back().kind == Scripting::ScriptDiagnosticKind::Limit);
    engine.stop();
}

TEST_CASE("Lua task count limit rejects excess tasks", "[scripting][tasks][limits]")
{
    using namespace Arc;
    Scene::Scene scene("Limits");
    const auto entity = scene.createEntity("Worker");
    const auto id = Core::Uuid::generate();
    scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset = id;
    Sources sources;
    sources.sources[id] = R"(return {on_create=function()
        Task.spawn(function() end); Task.spawn(function() end)
    end})";
    Scripting::ScriptEngineConfig config;
    config.maximumTasksPerInstance = 1;
    Scripting::ScriptEngine engine(scene, sources.provider(), nullptr, nullptr, config);
    REQUIRE(engine.start());
    REQUIRE_FALSE(engine.diagnostics().empty());
    REQUIRE(engine.diagnostics().back().message.find("task count limit") != std::string::npos);
}

TEST_CASE("Removed planar Transform APIs stay absent and unified edits preserve untouched axes", "[scripting][spatial][api-migration]")
{
    using namespace Arc;Scene::Scene scene;const auto entity=scene.createEntity();
    auto& t=scene.getComponent<Scene::TransformComponent>(entity);t.translation.z=8;t.scale.z=4;
    const auto asset=Core::Uuid::generate();scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset=asset;Sources sources;
    sources.sources[asset]=R"(return {on_create=function()
        for _,name in ipairs({'get_position','set_position','translate','get_rotation','set_rotation','get_scale','set_scale','legacy_deprecated'}) do
            assert(Transform[name]==nil,name..' should be removed')
        end
        local p=Transform.get_local_position();p.x=3;p.y=5;assert(Transform.set_local_position(p))
        local scale=Transform.get_local_scale();scale.x=5;scale.y=6;assert(Transform.set_local_scale(scale))
        assert(Transform.set_local_euler(Vec3(0.8,0,0.5)))
        assert(not pcall(Transform.set_local_position, {x=1,y=2}))
    end})";
    Scripting::ScriptEngine engine(scene,sources.provider());REQUIRE(engine.start());CHECK(engine.diagnostics().empty());
    CHECK(t.translation==glm::vec3(3,5,8));CHECK(t.scale==glm::vec3(5,6,4));
    CHECK(glm::length(t.rotation-glm::quat(glm::vec3(.8F,0,.5F)))<1e-5F);
}

TEST_CASE("Unified Lua spatial values are copied validated and local world writes respect parents", "[scripting][spatial]")
{
    using namespace Arc;Scene::Scene scene;const auto parent=scene.createEntity(),child=scene.createEntity();
    scene.getComponent<Scene::TransformComponent>(parent).translation={10,20,30};
    REQUIRE(scene.setParent(child,parent));const auto asset=Core::Uuid::generate();
    scene.addComponent<Scene::ScriptComponent>(child).scriptAsset=asset;
    Sources sources;sources.sources[asset]=R"(local initial=Vec3(1,2,3)
    return {parameters={{name='offset',type='vec3',default=initial}},on_create=function()
        local p=Transform.get_local_position();p.x=99;assert(Transform.get_local_position().x==0)
        assert(Transform.set_local_position(Vec3(params.offset.x,params.offset.y,params.offset.z)))
        assert(Transform.get_world_position().z==33)
        assert(Transform.set_world_position(Vec3(14,25,36)))
        assert(Transform.get_local_position().x==4)
        assert(Transform.set_local_scale(Vec3(2,3,4)))
        assert(Transform.set_world_scale(Vec3(5,6,7)))
        assert(Transform.set_local_rotation(Quaternion(0,0,0,2)))
        assert(Transform.set_world_euler(Vec3(0,0.5,0)))
        local q=Transform.get_world_rotation();q.y=99
        assert(Transform.get_world_rotation().y<1)
        assert(not pcall(function() Transform.set_local_position(Vec3(0/0,0,0)) end))
        assert(not pcall(function() Transform.set_local_rotation(Quaternion(0,0,0,0)) end))
        assert(not pcall(function() Transform.set_local_position({x=1,y=2}) end))
    end})";
    Scripting::ScriptEngine engine(scene,sources.provider());REQUIRE(engine.start());
    for(const auto& d:engine.diagnostics())INFO(d.message);
    REQUIRE(engine.diagnostics().empty());
    const auto& t=scene.getComponent<Scene::TransformComponent>(child);
    CHECK(t.translation==glm::vec3(4,5,6));CHECK(t.scale==glm::vec3(5,6,7));CHECK(std::abs(t.rotation.y-std::sin(0.25F))<1e-5F);
}

TEST_CASE("Lua scripts run isolated lifecycle callbacks", "[scripting]")
{
    Arc::Scene::Scene scene("Scripts");
    const auto first = scene.createEntity("First");
    const auto second = scene.createEntity("Second");
    const auto scriptId = Arc::Core::Uuid::generate();

    auto& firstScript = scene.addComponent<Arc::Scene::ScriptComponent>(first);
    firstScript.scriptAsset = scriptId;
    firstScript.parameters["speed"] = 2.0;
    auto& secondScript = scene.addComponent<Arc::Scene::ScriptComponent>(second);
    secondScript.scriptAsset = scriptId;
    secondScript.parameters["speed"] = 3.0;

    Sources sources;
    sources.sources[scriptId] = R"(
        return {
            on_create = function(self)
                self.updates = 0
                Transform.set_local_position(Vec3(params.speed, 1, Transform.get_local_position().z))
            end,
            update = function(self, dt)
                self.updates = self.updates + 1
                Transform.set_local_position(Vec3(Transform.get_local_position().x + (params.speed * dt), Transform.get_local_position().y + (0), Transform.get_local_position().z))
            end
        }
    )";

    Arc::Scripting::ScriptEngine engine(scene, sources.provider());
    REQUIRE(engine.start());
    REQUIRE(engine.instanceCount() == 2);
    engine.update(0.5);

    CHECK(scene.getComponent<Arc::Scene::TransformComponent>(first).translation
        == glm::vec3{3.0F, 1.0F,0});
    CHECK(scene.getComponent<Arc::Scene::TransformComponent>(second).translation
        == glm::vec3{4.5F, 1.0F,0});
    CHECK(engine.diagnostics().empty());
    engine.stop();
    CHECK_FALSE(engine.running());
}

TEST_CASE("Lua parameter schemas merge validated scene overrides with defaults", "[scripting][parameters]")
{
    Arc::Scene::Scene scene("Declared Parameters");
    const auto entity = scene.createEntity("Configured");
    const auto scriptId = Arc::Core::Uuid::generate();
    auto& script = scene.addComponent<Arc::Scene::ScriptComponent>(entity);
    script.scriptAsset = scriptId;
    script.parameters["speed"] = 5.0;
    script.parameters["lives"] = std::string("wrong type");
    script.parameters["stale"] = 99.0;

    Sources sources;
    sources.sources[scriptId] = R"(
        return {
            parameters = {
                { name = "speed", type = "number", default = 2, min = 0, max = 10 },
                { name = "lives", type = "integer", default = 3, min = 1, max = 9 },
                { name = "direction", type = "vec2", default = { 1, 2 } }
            },
            on_create = function(self)
                assert(params.stale == nil)
                Transform.set_local_position(Vec3(params.speed, params.lives, Transform.get_local_position().z))
                Transform.set_local_position(Vec3(Transform.get_local_position().x + (params.direction.x), Transform.get_local_position().y + (params.direction.y), Transform.get_local_position().z))
            end
        }
    )";

    Arc::Scripting::ScriptEngine engine(scene, sources.provider());
    REQUIRE(engine.start());
    CHECK(scene.getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{6.0F, 5.0F,0});
    CHECK(engine.diagnostics().empty());
}

TEST_CASE("Lua VM starts stops and restarts without script instances", "[scripting][vm]")
{
    Arc::Scene::Scene scene("Empty VM");
    Sources sources;
    Arc::Scripting::ScriptEngine engine(scene, sources.provider());

    REQUIRE(engine.start());
    CHECK(engine.running());
    CHECK(engine.instanceCount() == 0);
    CHECK_FALSE(engine.start());

    engine.stop();
    CHECK_FALSE(engine.running());
    REQUIRE(engine.start());
    CHECK(engine.running());
    engine.stop();
}

TEST_CASE("Lua VM reports source and compile failures", "[scripting][vm]")
{
    SECTION("missing source")
    {
        Arc::Scene::Scene scene("Missing Source");
        const auto entity = scene.createEntity("Missing");
        scene.addComponent<Arc::Scene::ScriptComponent>(entity).scriptAsset
            = Arc::Core::Uuid::generate();
        Sources sources;
        Arc::Scripting::ScriptEngine engine(scene, sources.provider());

        CHECK_FALSE(engine.start());
        REQUIRE(engine.diagnostics().size() == 1);
        CHECK(engine.diagnostics().front().kind
            == Arc::Scripting::ScriptDiagnosticKind::Source);
        engine.stop();
    }

    SECTION("compile failure")
    {
        Arc::Scene::Scene scene("Compile Failure");
        const auto entity = scene.createEntity("Broken");
        const auto scriptId = Arc::Core::Uuid::generate();
        scene.addComponent<Arc::Scene::ScriptComponent>(entity).scriptAsset = scriptId;
        Sources sources;
        sources.sources[scriptId] = "return { update = function(";
        Arc::Scripting::ScriptEngine engine(scene, sources.provider());

        CHECK_FALSE(engine.start());
        REQUIRE(engine.diagnostics().size() == 1);
        CHECK(engine.diagnostics().front().kind
            == Arc::Scripting::ScriptDiagnosticKind::Compile);
        engine.stop();
    }
}

TEST_CASE("Lua lifecycle follows the documented order", "[scripting][lifecycle]")
{
    Arc::Scene::Scene scene("Lifecycle Contract");
    const auto entity = scene.createEntity("Lifecycle Entity");
    const auto scriptId = Arc::Core::Uuid::generate();
    scene.addComponent<Arc::Scene::ScriptComponent>(entity).scriptAsset = scriptId;

    Sources sources;
    sources.sources[scriptId] = R"(
        return {
            on_create = function(self) print("create") end,
            on_enable = function(self) print("enable") end,
            fixed_update = function(self, dt) print("fixed") end,
            update = function(self, dt) print("update") end,
            on_disable = function(self) print("disable") end,
            on_destroy = function(self) print("destroy") end
        }
    )";

    Arc::Scripting::ScriptEngine engine(scene, sources.provider());
    REQUIRE(engine.start());
    engine.fixedUpdate(1.0 / 60.0);
    engine.update(1.0 / 60.0);
    engine.stop();

    std::vector<std::string> output;
    for (const auto& diagnostic : engine.diagnostics())
    {
        if (diagnostic.kind == Arc::Scripting::ScriptDiagnosticKind::Output)
            output.push_back(diagnostic.message);
    }
    CHECK(output == std::vector<std::string>{
        "create", "enable", "fixed", "update", "disable", "destroy"});
}

TEST_CASE("Lua diagnostics capture source locations and suppress repeated output", "[scripting][diagnostics]")
{
    Arc::Scene::Scene scene("Diagnostics");
    const auto entity = scene.createEntity("Noisy");
    const auto scriptId = Arc::Core::Uuid::generate();
    scene.addComponent<Arc::Scene::ScriptComponent>(entity).scriptAsset = scriptId;
    Sources sources;
    sources.sources[scriptId] = R"(
        return {
            update = function(self, dt)
                print("repeated")
            end
        }
    )";
    Arc::Scripting::ScriptEngine engine(scene, sources.provider());
    REQUIRE(engine.start());
    engine.update(0.01);
    engine.update(0.01);
    REQUIRE(engine.diagnostics().size() == 1);
    CHECK(engine.diagnostics().front().repeatCount == 2);

    Sources brokenSources;
    brokenSources.sources[scriptId] = R"(
        return { update = function(self, dt)
            error("located failure")
        end }
    )";
    Arc::Scene::Scene brokenScene("Located");
    const auto brokenEntity = brokenScene.createEntity();
    brokenScene.addComponent<Arc::Scene::ScriptComponent>(brokenEntity).scriptAsset
        = scriptId;
    Arc::Scripting::ScriptEngine broken(brokenScene, brokenSources.provider());
    REQUIRE(broken.start());
    broken.update(0.01);
    REQUIRE(broken.diagnostics().size() == 1);
    CHECK(broken.diagnostics().front().line > 0);
    CHECK_FALSE(broken.diagnostics().front().stackTrace.empty());
    CHECK(broken.diagnostics().front().stackTrace.find("stack traceback")
        != std::string::npos);
}

TEST_CASE("Lua creation failure prevents enable and update callbacks", "[scripting][lifecycle]")
{
    Arc::Scene::Scene scene("Failed Lifecycle");
    const auto entity = scene.createEntity("Broken Entity");
    const auto scriptId = Arc::Core::Uuid::generate();
    scene.addComponent<Arc::Scene::ScriptComponent>(entity).scriptAsset = scriptId;

    Sources sources;
    sources.sources[scriptId] = R"(
        return {
            on_create = function(self) error("creation failed") end,
            on_enable = function(self) print("unexpected enable") end,
            update = function(self, dt) print("unexpected update") end,
            on_destroy = function(self) print("unexpected destroy") end
        }
    )";

    Arc::Scripting::ScriptEngine engine(scene, sources.provider());
    REQUIRE(engine.start());
    engine.update(0.016);
    engine.stop();

    REQUIRE(engine.diagnostics().size() == 1);
    CHECK(engine.diagnostics().front().kind
        == Arc::Scripting::ScriptDiagnosticKind::Runtime);
    CHECK(engine.diagnostics().front().callback == "on_create");
}

TEST_CASE("Lua sandbox rejects dangerous libraries and limits loops", "[scripting][safety]")
{
    Arc::Scene::Scene scene("Sandbox");
    const auto entity = scene.createEntity("Limited");
    const auto scriptId = Arc::Core::Uuid::generate();
    auto& script = scene.addComponent<Arc::Scene::ScriptComponent>(entity);
    script.scriptAsset = scriptId;

    Sources sources;
    sources.sources[scriptId] = R"(
        return {
            on_create = function(self)
                assert(os == nil and io == nil and package == nil and debug == nil)
            end,
            update = function(self, dt)
                while true do end
            end
        }
    )";

    Arc::Scripting::ScriptEngineConfig config;
    config.instructionLimitPerCallback = 2'000;
    Arc::Scripting::ScriptEngine engine(
        scene, sources.provider(), nullptr, nullptr, config);
    REQUIRE(engine.start());
    engine.update(0.016);
    REQUIRE_FALSE(engine.diagnostics().empty());
    CHECK(engine.diagnostics().back().kind
        == Arc::Scripting::ScriptDiagnosticKind::Limit);
}

TEST_CASE("Failed Lua hot reload keeps the previous instance running", "[scripting][reload]")
{
    Arc::Scene::Scene scene("Reload");
    const auto entity = scene.createEntity("Reloaded");
    const auto scriptId = Arc::Core::Uuid::generate();
    scene.addComponent<Arc::Scene::ScriptComponent>(entity).scriptAsset = scriptId;

    Sources sources;
    sources.sources[scriptId] = R"(
        return { update = function(self, dt) Transform.set_local_position(Vec3(Transform.get_local_position().x + (1), Transform.get_local_position().y + (0), Transform.get_local_position().z)) end }
    )";
    Arc::Scripting::ScriptEngine engine(scene, sources.provider());
    REQUIRE(engine.start());
    engine.update(0.1);

    sources.sources[scriptId] = "return { update = function(";
    CHECK_FALSE(engine.reload(scriptId));
    engine.update(0.1);
    CHECK(scene.getComponent<Arc::Scene::TransformComponent>(entity).translation.x
        == 2.0F);
    CHECK(engine.instanceCount() == 1);
}

TEST_CASE("Lua safe APIs expose bounded entity transform input and audio access", "[scripting][api]")
{
    Arc::Scene::Scene scene("Safe API");
    const auto entity = scene.createEntity("Controlled");
    scene.addComponent<Arc::Scene::SpriteComponent>(entity);
    const auto scriptId = Arc::Core::Uuid::generate();
    const auto audioId = Arc::Core::Uuid::generate();
    auto& script = scene.addComponent<Arc::Scene::ScriptComponent>(entity);
    script.scriptAsset = scriptId;
    script.parameters["sound"] = audioId;

    Arc::Runtime::InputState input;
    input.handleEvent(Arc::Runtime::KeyPressedEvent{Arc::Runtime::KeyCode::F12, false});
    input.handleEvent(Arc::Runtime::MouseButtonPressedEvent{
        Arc::Runtime::MouseButton::Left});
    input.handleEvent(Arc::Runtime::MouseMovedEvent{12.0F, 34.0F, 2.0F, -3.0F});
    input.handleEvent(Arc::Runtime::MouseWheelEvent{0.0F, 1.0F});

    Sources sources;
    sources.sources[scriptId] = R"(
        return {
            on_create = function(self)
                assert(Entity.alive() and Entity.name() == "Controlled")
                assert(Entity.has_component("Transform"))
                assert(Entity.has_component("Sprite"))
                assert(Entity.has_component("Script"))
                assert(not Entity.has_component("Camera"))
                assert(not Entity.has_component("Unknown"))
                assert(Transform.set_local_position(Vec3(3, 4, Transform.get_local_position().z)))
                assert(Transform.set_local_euler(Vec3(0, 0, 0.5)))
                assert(Transform.set_local_scale(Vec3(2, 3, Transform.get_local_scale().z)))
                assert(not pcall(Transform.set_local_euler,Vec3(0,0,0 / 0)))
            end,
            update = function(self, dt)
                assert(Input.is_key_down("F12"))
                assert(Input.was_key_pressed("F12"))
                assert(not Input.was_key_released("F12"))
                assert(Input.is_mouse_button_down("Left"))
                assert(Input.was_mouse_button_pressed("Left"))
                local x, y = Input.mouse_position()
                local dx, dy = Input.mouse_delta()
                local wx, wy = Input.mouse_wheel()
                assert(x == 12 and y == 34 and dx == 2 and dy == -3)
                assert(wx == 0 and wy == 1)
                assert(Audio.play(params.sound, 2))
                assert(Audio.stop(params.sound))
            end
        }
    )";

    TestAudio audio;
    Arc::Scripting::ScriptEngine engine(
        scene, sources.provider(), &input, &audio);
    REQUIRE(engine.start());
    engine.update(0.016);

    const auto& transform = scene.getComponent<Arc::Scene::TransformComponent>(entity);
    CHECK(transform.translation == glm::vec3{3.0F, 4.0F,0});
    CHECK(transform.rotation2D() == 0.5F);
    CHECK(transform.scale == glm::vec3{2.0F, 3.0F,1});
    CHECK(audio.played == audioId);
    CHECK(audio.stopped == audioId);
    CHECK(audio.playedVolume == 1.0F);
    CHECK(engine.diagnostics().empty());
}

TEST_CASE("Lua sprite tint changes stay inside the current scene and reject invalid colors", "[scripting][api]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto caller=scene.createEntity("Controller"), target=scene.createEntity("Key"), plain=scene.createEntity("Plain");
    const auto asset=Core::Uuid::generate();
    scene.addComponent<Scene::ScriptComponent>(caller).scriptAsset=asset;
    scene.addComponent<Scene::SpriteComponent>(target);
    Sources sources;
    sources.sources[asset]="local target='"+target.id.toString()+"'\nlocal plain='"+plain.id.toString()+R"('
        return {on_create=function()
            assert(Scene.set_sprite_tint(target,0.2,0.9,0.5,0))
            assert(not Scene.set_sprite_tint(target,0/0,0,0,1))
            assert(not Scene.set_sprite_tint(target,0,0,0,2))
            assert(not Scene.set_sprite_tint(plain,1,1,1,1))
            assert(not Scene.set_sprite_tint('not-a-uuid',1,1,1,1))
            assert(not Scene.set_sprite_tint('ffffffff-ffff-ffff-ffff-ffffffffffff',1,1,1,1))
        end}
    )";
    Scripting::ScriptEngine engine(scene,sources.provider());REQUIRE(engine.start());
    REQUIRE(engine.diagnostics().empty());REQUIRE(scene.getComponent<Scene::SpriteComponent>(target).tint.a==0);
}

TEST_CASE("Lua safe APIs reject invalid audio and release destroyed entities", "[scripting][api]")
{
    Arc::Scene::Scene scene("Safe API failures");
    const auto entity = scene.createEntity("Temporary");
    const auto scriptId = Arc::Core::Uuid::generate();
    scene.addComponent<Arc::Scene::ScriptComponent>(entity).scriptAsset = scriptId;

    Sources sources;
    sources.sources[scriptId] = R"(
        return {
            on_create = function(self)
                assert(not Audio.play("not-a-uuid", 1))
                assert(not Audio.stop("not-a-uuid"))
            end
        }
    )";

    Arc::Scripting::ScriptEngine engine(scene, sources.provider());
    REQUIRE(engine.start());
    CHECK(engine.instanceCount() == 1);
    REQUIRE(engine.diagnostics().size() == 2);
    CHECK(engine.diagnostics()[0].kind
        == Arc::Scripting::ScriptDiagnosticKind::AudioUnavailable);
    CHECK(engine.diagnostics()[1].kind
        == Arc::Scripting::ScriptDiagnosticKind::AudioUnavailable);

    REQUIRE(scene.destroyEntity(entity));
    engine.update(0.016);
    CHECK(engine.instanceCount() == 0);
}

TEST_CASE("Late script loading preserves snapshots across provider mutations", "[scripting][lifecycle][snapshot]")
{
    using namespace Arc;
    Scene::Scene scene;
    const Core::Uuid a{0x45,1},b{0x45,2},c{0x45,3};
    Scene::Entity entity;
    bool appended=false;
    std::unordered_map<Core::Uuid,int> requests;
    Scripting::ScriptEngine engine(scene,[&](Core::Uuid id,Scripting::ScriptSource& source,std::string&) {
        ++requests[id];
        if(id==a&&!appended) {
            appended=true;
            static_cast<void>(scene.createEntity("Provider-created peer"));
            Scene::ScriptInstance added;added.scriptAsset=c;
            scene.getComponent<Scene::ScriptComponent>(entity).additional.push_back(added);
        }
        source={id,"late.lua","return {update=function() end}"};
        return true;
    });
    REQUIRE(engine.start());
    entity=scene.createEntity("Late owner");
    auto& scripts=scene.addComponent<Scene::ScriptComponent>(entity);
    scripts.scriptAsset=a;
    Scene::ScriptInstance second;second.scriptAsset=b;scripts.additional.push_back(second);
    engine.update(0.01);
    REQUIRE(appended);CHECK(scene.entityCount()==2);
    CHECK(engine.instanceCount()==2);CHECK(requests[c]==0);
    engine.update(0.01);
    CHECK(engine.instanceCount()==3);CHECK(requests[c]==1);
    const auto stableRequests=requests;
    for(int i=0;i<3;++i) {engine.fixedUpdate(0.01);engine.update(0.01);}
    CHECK(requests==stableRequests);
    REQUIRE(scene.destroyEntity(entity));
    engine.update(0.01);
    CHECK(engine.instanceCount()==0);
    CHECK(engine.diagnostics().empty());
}

TEST_CASE("Provider can attach a script to a later existing entity in the same tick", "[scripting][lifecycle][snapshot]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto first=scene.createEntityWithId({0x99,1}),later=scene.createEntityWithId({0x99,2});
    const Core::Uuid a{0x98,1},b{0x98,2};
    bool attached=false;
    Scripting::ScriptEngine engine(scene,[&](Core::Uuid id,Scripting::ScriptSource& source,std::string&) {
        if(id==a&&!attached) {
            attached=true;scene.addComponent<Scene::ScriptComponent>(later).scriptAsset=b;
        }
        source={id,"attach.lua","return {update=function() end}"};return true;
    });
    REQUIRE(engine.start());
    scene.addComponent<Scene::ScriptComponent>(first).scriptAsset=a;
    engine.update(0.01);
    CHECK(attached);CHECK(engine.instanceCount()==2);CHECK(engine.diagnostics().empty());
    REQUIRE(scene.removeComponent<Scene::ScriptComponent>(later));
    engine.update(0.01);CHECK(engine.instanceCount()==1);
    scene.addComponent<Scene::ScriptComponent>(later).scriptAsset=b;
    engine.update(0.01);CHECK(engine.instanceCount()==2);
}

#include "ComponentExtensionTests.inl"
#include "LogicGraphTests.inl"
#include "LogicGraphMilestoneTests.inl"

TEST_CASE("Lua day cycle updates only the live scene and rejects invalid ambient writes", "[scripting][scene-settings]")
{
    using namespace Arc;
    Scene::Scene edit;
    const auto e=edit.createEntity();
    const auto id=Core::Uuid::generate();
    edit.addComponent<Scene::ScriptComponent>(e).scriptAsset=id;
    Sources sources;
    sources.sources[id]=R"(
        return {
            on_create=function()
                local env=Scene.environment
                assert(not env.is_enabled())
                assert(env.get_ambient_intensity()==1)
                assert(env.get_source()=="none" and env.get_ibl_texture()=="")
                assert(not env.set_source("sky") and not env.set_source("texture"))
                assert(not env.set_source("bad") and env.get_source()=="none")
                assert(env.set_source("solid") and env.is_enabled())
                assert(env.set_source("none") and not env.is_enabled())
                assert(env.set_ibl_intensity(2) and not env.set_ibl_intensity(-1))
                assert(env.get_ibl_intensity()==2 and not env.set_ibl_rotation(0/0))
                assert(env.set_ibl_rotation(-55) and env.get_ibl_rotation()==-55)
                assert(env.get_ibl_sync() and env.set_ibl_sync(false) and not env.get_ibl_sync())
                assert(not env.is_skybox_enabled() and env.get_skybox_texture()=="")
                assert(not env.set_skybox_enabled(true))
                assert(env.set_skybox_rotation(-90) and env.get_skybox_rotation()==-90)
                assert(not env.set_skybox_rotation(361))
                assert(not env.is_shadow_enabled() and env.set_shadow_enabled(true))
                assert(env.set_shadow_distance(12) and env.set_shadow_bias(0.5))
                assert(not env.set_shadow_distance(0) and not env.set_shadow_bias(0/0))
                assert(not env.set_shadow_enabled(1) and env.is_shadow_enabled())
                assert(env.get_shadow_distance()==12 and env.get_shadow_bias()==0.5)
                assert(not env.is_background_overridden())
                assert(env.get_exposure_ev()==0 and env.get_tone_mapping()=="none")
                assert(env.set_background_color(0.25,0.5,1) and env.is_background_overridden())
                assert(not env.set_background_color(0,0,1.1) and env.get_background_color().r==0.25)
                assert(env.set_background_override(false) and not env.is_background_overridden())
                assert(not env.set_background_override(1))
                assert(env.set_exposure_ev(-2) and env.set_tone_mapping("reinhard"))
                assert(not env.set_exposure_ev(0/0) and not env.set_exposure_ev("1"))
                assert(not env.set_exposure_ev(11) and not env.set_tone_mapping("unknown"))
                assert(env.get_exposure_ev()==-2 and env.get_tone_mapping()=="reinhard")
                assert(not env.is_enabled())
                assert(env.set_ambient_color(0.25, 0.5, 1))
                local c=env.get_ambient_color()
                assert(c.r==0.25 and c.g==0.5 and c.b==1)
                c.r=999
                assert(not env.set_ambient_color(1, -1, 2))
                assert(not env.set_ambient_color(1, 2))
                assert(not env.set_ambient_intensity("2"))
                assert(not env.set_ambient_intensity(0/0))
                assert(not env.set_ambient_intensity(1001))
                assert(env.get_ambient_color().r==0.25 and env.get_ambient_intensity()==1)
                assert(env.set_enabled(false) and not env.is_enabled())
            end,
            update=function(self,dt)
                assert(Scene.environment.set_ambient_intensity(0.5+0.5*math.cos(dt)))
            end
        })";
    auto runtime=edit;
    Scripting::ScriptEngine engine(runtime,sources.provider());
    const bool started=engine.start();
    INFO((engine.diagnostics().empty() ? "" : engine.diagnostics().back().message));
    REQUIRE(started);REQUIRE(engine.diagnostics().empty());
    CHECK_FALSE(runtime.environmentSettings().enabled);
    engine.update(.25);
    REQUIRE(engine.diagnostics().empty());
    CHECK(runtime.environmentSettings().enabled);
    CHECK(std::abs(runtime.environmentSettings().ambientIntensity-(.5+.5*std::cos(.25)))<1e-5);
    CHECK(runtime.environmentSettings().ambientColor==glm::vec3(.25F,.5F,1));
    CHECK(runtime.environmentSettings().display.exposureEV==-2);
    CHECK(runtime.environmentSettings().display.toneMapping==Scene::ToneMapping::Reinhard);
    CHECK(edit.environmentSettings()==Scene::EnvironmentSettings{});
}

TEST_CASE("Lua reference matches real globals and component proxy tables", "[lua-contract]")
{
    using namespace Arc;
    Scene::Scene scene;
    auto entity = scene.createEntity();
    auto spatial = scene.createEntity();
    scene.addComponent<Scene::RigidBody3DComponent>(spatial);
    scene.addComponent<Scene::Collider3DComponent>(spatial);
    scene.addComponent<Scene::RigidBody2DComponent>(entity);
    scene.addComponent<Scene::BoxCollider2DComponent>(entity);
    scene.addComponent<Scene::CameraComponent>(entity);
    scene.addComponent<Scene::SpriteComponent>(entity);
    scene.addComponent<Scene::LightComponent>(entity);
    scene.addComponent<Scene::MeshRendererComponent>(entity);
    auto& script = scene.addComponent<Scene::ScriptComponent>(entity);
    script.scriptAsset = Core::Uuid::generate();
    script.parameters["spatial"] = spatial.id.toString();
    Sources sources;
    std::ifstream input(std::filesystem::path(__FILE__).parent_path() / "lua/PublicApi.lua");
    REQUIRE(input);
    sources.sources[script.scriptAsset] = std::string(std::istreambuf_iterator<char>{input}, {});
    Core::DeterministicRandom random;
    Scripting::ScriptEngineConfig config;
    config.replayRandom = &random;
    config.replayExternal = [](std::string_view) { return std::optional<std::string>("verified"); };
    Scripting::ScriptEngine engine(scene, sources.provider(), nullptr, nullptr, config);
    REQUIRE(engine.start());
    INFO((engine.diagnostics().empty() ? "" : engine.diagnostics().back().message));
    REQUIRE(engine.diagnostics().empty());
}

TEST_CASE("Lua slot two overrides never leak into slot one or a cached dead proxy", "[lua-contract]")
{
    using namespace Arc;
    Scene::Scene scene;
    auto entity = scene.createEntity();
    auto target = scene.createEntity();
    auto& mesh = scene.addComponent<Scene::MeshRendererComponent>(target);
    mesh.meshAsset = Core::Uuid::generate();
    auto& script = scene.addComponent<Scene::ScriptComponent>(entity);
    script.scriptAsset = Core::Uuid::generate();
    script.parameters["target"] = target.id.toString();
    Scripting::ScriptEngineConfig config;
    auto resources = std::make_shared<Scripting::ScriptRenderResources>();
    const auto shared = Core::Uuid::generate();
    resources->defaults[mesh.meshAsset] = {shared,shared};
    resources->materials[shared].roughness = .25F;
    config.renderResources = resources;
    Sources sources;
    sources.sources[script.scriptAsset] = R"lua(
        return {
          on_create=function(self)
            assert(Replay==nil)
            local m=Entity.get_component(params.target,"MeshRenderer")
            assert(m.slot_count()==2 and m.get_material(2)=="")
            assert(m.set_parameter(2,"roughness",.75))
            assert(m.get_parameter(2,"roughness")==.75 and m.get_parameter(1,"roughness")==.25)
            assert(m.reset_parameter(2,"roughness") and m.get_parameter(2,"roughness")==.25)
            self.cached=m
          end,
          update=function(self)
            assert(self.cached.slot_count()==0 and self.cached.get_material(1)==nil)
            assert(not self.cached.set_parameter(2,"roughness",.5))
            assert(not self.cached.set_enabled(true))
          end
        }
    )lua";
    Scripting::ScriptEngine engine(scene, sources.provider(), nullptr, nullptr, config);
    REQUIRE(engine.start());
    REQUIRE(scene.getComponent<Scene::MeshRendererComponent>(target).overrides.empty());
    REQUIRE(scene.destroyEntity(target));
    engine.update(.01);
    INFO((engine.diagnostics().empty() ? "" : engine.diagnostics().back().message));
    REQUIRE(engine.diagnostics().empty());
}
