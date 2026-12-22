#include <Arc/Scene/SceneSystems.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Assets/AssetRegistry.h>
#include <fstream>

TEST_CASE("A4 follow-up dense component queries survive swap removal and preserve scene snapshots", "[ecs-storage]")
{
    using namespace Arc::Scene;
    Scene scene;
    const auto a = scene.createEntityWithId({2, 1});
    const auto b = scene.createEntityWithId({2, 2});
    const auto c = scene.createEntityWithId({2, 3});
    scene.addComponent<CameraComponent>(c).orthographicHeight = 30;
    scene.addComponent<CameraComponent>(a).orthographicHeight = 10;
    scene.addComponent<CameraComponent>(b).orthographicHeight = 20;
    scene.addComponent<SpriteComponent>(b);
    {
        auto matches = scene.query<CameraComponent, SpriteComponent>();
        std::vector<Entity> actual;
        for (const auto entity : matches) actual.push_back(entity);
        CHECK(actual == std::vector{b});
        CHECK_THROWS_AS(scene.removeComponent<CameraComponent>(c), std::logic_error);
        CHECK_THROWS_AS(scene.destroyEntity(a), std::logic_error);
        CHECK_THROWS_AS(scene.addComponent<SpriteComponent>(a), std::logic_error);
    }
    REQUIRE(scene.removeComponent<CameraComponent>(c));
    CHECK(scene.getComponent<CameraComponent>(a).orthographicHeight == 10);
    CHECK(scene.getComponent<CameraComponent>(b).orthographicHeight == 20);
    const auto saved = SceneSerializer::deserialize(SceneSerializer::serialize(scene));
    REQUIRE(saved);
    CHECK(saved.scene->getComponent<CameraComponent>(b).orthographicHeight == 20);
    Scene copy = scene;
    REQUIRE(scene.destroyEntity(b));
    CHECK_FALSE(scene.hasComponent<CameraComponent>(b));
    CHECK(copy.hasComponent<CameraComponent>(b));
    Scene moved = std::move(copy);
    CHECK(moved.hasComponent<CameraComponent>(b));
    CHECK_FALSE(copy.hasComponent<CameraComponent>(b));
}

TEST_CASE("Dense component pools relocate script fields and remove all rows for a destroyed entity", "[ecs-storage]")
{
    using namespace Arc::Scene;
    Scene scene;
    const auto first = scene.createEntityWithId({6, 1});
    const auto last = scene.createEntityWithId({6, 2});
    scene.addComponent<ScriptComponent>(first);
    scene.addComponent<SpriteComponent>(first);
    auto& configured = scene.addComponent<ScriptComponent>(last);
    configured.fields.emplace();
    const Arc::Core::Uuid texture{6, 3};
    configured.fields->assetReferences["texture"] = texture;
    configured.additional.emplace_back();
    const auto instance = configured.additional.front().instanceId;
    scene.addComponent<AnimatorComponent>(last).legacyGraphView = true;
    REQUIRE(scene.scriptEntities() == std::vector{first, last});
    REQUIRE(scene.destroyEntity(first));
    CHECK_FALSE(scene.hasComponent<SpriteComponent>(first));
    CHECK_FALSE(scene.hasComponent<TransformComponent>(first));
    CHECK(scene.scriptEntities() == std::vector{last});
    const auto& relocated = scene.getComponent<ScriptComponent>(last);
    REQUIRE(relocated.fields);
    CHECK(relocated.fields->assetReferences.at("texture") == texture);
    REQUIRE(relocated.find(instance));
    {
        std::vector<Entity> matches;
        for (const auto entity : scene.query<ScriptComponent, AnimationGraphComponent>())
            matches.push_back(entity);
        CHECK(matches == std::vector{last});
    }
    REQUIRE(scene.removeComponent<ScriptComponent>(last));
    CHECK(scene.scriptEntities().empty());
}

TEST_CASE("A4 follow-up instance pools keep ten thousand records aligned and follow their owner", "[ecs-storage]")
{
    using namespace Arc::Scene;
    Scene scene;
    const auto owner = scene.createEntity("Field");
    auto& field = scene.addInstancePool(owner, {3, 1});
    field.reserve(10000);
    for (int i = 0; i < 10000; ++i)
        field.append({float(i), 0, 0}, {1, 0, 0, 0}, glm::vec3(float(i + 1)));
    REQUIRE(field.size() == 10000);
    REQUIRE(field.erase(4));
    CHECK(field.positions()[4].x == 9999);
    CHECK(field.scales()[4].x == 10000);
    Scene copy = scene;
    field.positions()[0].y = 1;
    REQUIRE(copy.findInstancePool(owner));
    CHECK(copy.findInstancePool(owner)->positions()[0].y == 0);
    REQUIRE(scene.destroyEntity(owner));
    CHECK_FALSE(scene.findInstancePool(owner));
    const auto loaded = SceneSerializer::deserialize(SceneSerializer::serialize(copy));
    REQUIRE(loaded);
    CHECK_FALSE(loaded.scene->findInstancePool(owner));
}

TEST_CASE("A4 follow-up declared systems exchange Lua events at the frame boundary", "[ecs-storage]")
{
    using namespace Arc;
    const auto root = std::filesystem::temp_directory_path() / ("arc-ecs-system-" + Core::Uuid::generate().toString());
    Project::ProjectDefinition definition;
    definition.projectId = Core::Uuid::generate();
    definition.name = "Systems";
    const Project::ProjectContext project(definition, root / "Systems.arcproj");
    std::filesystem::create_directories(project.scriptsPath());
    std::ofstream(project.scriptsPath() / "Systems.lua") << R"lua(return {
        on_create=function() assert(Scene.emit_system_event("ready", "lua")) end,
        on_system_event=function(self, topic, sender, payload)
            if topic == "native" then assert(Scene.emit_system_event("ack", payload)) end
        end
    })lua";
    Assets::AssetRegistry assets;
    const auto script = Core::Uuid::generate();
    REQUIRE(assets.registerAsset(script, Assets::AssetType::Script, "Scripts/Systems.lua"));
    Scene::Scene scene;
    const auto owner = scene.createEntity("System Owner");
    scene.addComponent<Scene::ScriptComponent>(owner).scriptAsset = script;
    Scripting::ProjectScriptRuntime runtime(scene, project, assets);
    Scene::Entity spawned;
    bool luaReady = false;
    bool luaAck = false;
    REQUIRE(runtime.systems().add("Frame system", Scene::SystemPhase::Frame,
        {{typeid(Scene::ScriptComponent)}, {typeid(Scene::TransformComponent)}},
        [&](Scene::SystemContext& context) {
            for (const auto entity : context.query<Scene::ScriptComponent>())
                context.write<Scene::TransformComponent>(entity).translation.x += 1;
            for (const auto& event : context.events()) {
                if (event.topic == "ready" && event.source == owner.id && event.payload == "lua") luaReady = true;
                if (event.topic == "ack" && event.payload == "native-data") luaAck = true;
            }
            if (!spawned.id.isValid()) {
                spawned = context.commands().create("Deferred");
                CHECK(context.commands().add(spawned, Scene::CameraComponent{}));
                CHECK(context.emit({owner.id, "native", "native-data"}));
                CHECK_FALSE(scene.isAlive(spawned));
            }
        }));
    REQUIRE(runtime.start());
    runtime.update(.01);
    REQUIRE(scene.hasComponent<Scene::CameraComponent>(spawned));
    CHECK_FALSE(luaReady);
    runtime.update(.01);
    CHECK(luaReady);
    CHECK_FALSE(luaAck);
    runtime.update(.01);
    CHECK(luaAck);
    CHECK(scene.getComponent<Scene::TransformComponent>(owner).translation.x == 3);
    runtime.close();

    Scene::CommandBuffer rejected;
    const auto orphan = rejected.create("Orphan");
    REQUIRE(rejected.add(orphan, Scene::CameraComponent{}));
    REQUIRE(rejected.add(orphan, Scene::CameraComponent{}));
    std::string error;
    CHECK_FALSE(rejected.commit(scene, error));
    CHECK_FALSE(scene.isAlive(orphan));
}

TEST_CASE("A4 follow-up phase order is explicit and rejects undeclared access", "[ecs-storage]")
{
    using namespace Arc::Scene;
    Scene scene;
    const auto owner = scene.createEntity("Owner");
    scene.addComponent<CameraComponent>(owner);
    SystemSchedule schedule;
    std::vector<int> order;
    REQUIRE(schedule.add("After", SystemPhase::AfterPhysics, {}, [&](SystemContext&) { order.push_back(3); }));
    REQUIRE(schedule.add("Before one", SystemPhase::BeforePhysics, {{}, {typeid(CameraComponent)}}, [&](SystemContext& context) {
        context.write<CameraComponent>(owner).primary = true;
        CHECK_THROWS_AS(scene.destroyEntity(owner), std::logic_error);
        order.push_back(1);
    }));
    REQUIRE(schedule.add("Before two", SystemPhase::BeforePhysics, {{typeid(CameraComponent)}, {}}, [&](SystemContext& context) {
        CHECK(context.read<CameraComponent>(owner).primary);
        CHECK_THROWS_AS(context.write<CameraComponent>(owner), std::logic_error);
        order.push_back(2);
    }));
    std::vector<SystemEvent> events;
    CommandBuffer commands;
    std::string error;
    REQUIRE(schedule.run(SystemPhase::BeforePhysics, scene, .01, commands, {}, events, error));
    REQUIRE(schedule.run(SystemPhase::AfterPhysics, scene, .01, commands, {}, events, error));
    CHECK(order == std::vector{1, 2, 3});
}
