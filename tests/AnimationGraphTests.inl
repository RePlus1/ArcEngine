#include <Arc/Animation/AnimationGraphSystem.h>
#include <Arc/Scripting/ScriptEngine.h>
#include <catch2/catch_approx.hpp>

namespace {
using Arc::Core::Uuid;
using namespace Arc::Animation;
constexpr Uuid IdleState{0, 1}, RunState{0, 2}, JumpState{0, 3};
constexpr Uuid BaseTexture{1, 1}, IdleTexture{1, 2}, RunTexture{1, 3}, JumpTexture{1, 4};

std::shared_ptr<Flipbook> graphFlipbook()
{
    return std::make_shared<Flipbook>(Flipbook{{
        {"Idle", true, {{IdleTexture, .25}}, {{0, "idle", ""}}},
        {"Run", true, {{RunTexture, .25}, {IdleTexture, .25}}, {{0, "run", ""}}},
        {"Jump", false, {{JumpTexture, .5}}, {{0, "jump", ""}}}
    }});
}

AnimationGraph graphForSprite()
{
    AnimationGraph graph;
    graph.defaultState = IdleState;
    graph.parameters = {{"moving", ParameterType::Boolean, false},
        {"speed", ParameterType::Number, 0.0}, {"jump", ParameterType::Trigger, false}};
    graph.states = {{IdleState, "Idle", std::string("Idle")}, {RunState, "Run", std::string("Run")},
        {JumpState, "Jump", std::string("Jump")}};
    graph.transitions = {
        {IdleState, RunState, {{"moving"}, {"speed", Comparison::Greater, 1.0}}, 1},
        {IdleState, JumpState, {{"jump"}}, 10},
        {RunState, JumpState, {{"jump"}}, 10},
        {JumpState, IdleState, {}, 0, 0, 1.0}
    };
    return graph;
}

AnimationGraph graphForSkeleton(Uuid clip)
{
    AnimationGraph graph;
    graph.defaultState = IdleState;
    graph.states = {{IdleState, "Motion", SkeletalState{clip}}};
    return graph;
}

std::shared_ptr<Arc::Assets::ModelAsset> graphModel()
{
    auto fixture = skeletalTestFixture();
    std::string error;
    auto model = fixture.load(error);
    INFO(error);
    REQUIRE(model);
    return std::make_shared<Arc::Assets::ModelAsset>(std::move(*model));
}
}

TEST_CASE("A3 samples imported glTF TRS and publishes an in-place pose", "[animation-a3]")
{
    auto model = graphModel();
    auto& clip = model->animations.front();
    const auto& skeleton = model->skeletons.front();
    clip.channels.push_back({0, ChannelPath::Translation, Interpolation::Linear,
        {0, 1}, {{0, 0, 0, 0}, {10, 2, -6, 0}}});
    auto graph = graphForSkeleton(clip.id);
    AnimationGraphPlayer player;
    std::string error;
    REQUIRE(player.bind(graph, model, skeleton.id, {}, error));
    REQUIRE(player.seek(.25));
    auto pose = player.pose(error);
    REQUIRE(pose);
    CHECK(pose->local[3].translation.y == Catch::Approx(1.25));
    CHECK(pose->local[3].scale.x == Catch::Approx(1.15625));
    CHECK(pose->local[3].rotation.w == Catch::Approx(1));
    CHECK(pose->local[0].translation == glm::vec3(0, .5F, 0));
    CHECK(pose->local[1].translation == skeleton.nodes[1].rest.translation);
    CHECK(pose->revision == skeletonRevision(skeleton));
    player.setPaused(true);
    REQUIRE(player.advance(.5));
    CHECK(player.playback().time == .25);
    player.setPaused(false);
    REQUIRE(player.setSpeed(2));
    REQUIRE(player.advance(.375));
    CHECK(player.playback().time == 0);
    REQUIRE(player.seek(1));
    pose = player.pose(error);
    REQUIRE(pose);
    CHECK(pose->local[3].scale.x == Catch::Approx(2));
    CHECK(pose->local[3].rotation.z == Catch::Approx(.70710678));

    // glTF LINEAR rotations take the shortest quaternion path.
    auto linear = std::make_shared<Arc::Assets::ModelAsset>(*model);
    auto& rotation = linear->animations.front().channels[1];
    rotation.interpolation = Interpolation::Linear;
    rotation.values[1] *= -1;
    graph.states[0].loop = false;
    REQUIRE(player.bind(graph, linear, skeleton.id, 3, error));
    REQUIRE(player.advance(.5));
    pose = player.pose(error);
    REQUIRE(pose);
    CHECK(pose->local[3].rotation.z == Catch::Approx(std::sin(glm::pi<double>() / 8)));
    const auto evaluated = EvaluatedSkinPose::build(skeleton, *pose, error);
    REQUIRE(evaluated);
    CHECK(evaluated->modelTransforms()[3][3].x == Catch::Approx(0));
    CHECK(evaluated->modelTransforms()[3][3].z == Catch::Approx(0));
    CHECK(evaluated->modelTransforms()[3][3].y == Catch::Approx(2.5));
    REQUIRE(player.advance(5));
    CHECK(player.playback().finished);
    CHECK(player.playback().time == 1);

    auto malformed = std::make_shared<Arc::Assets::ModelAsset>(*linear);
    malformed->animations.front().channels[0].times = {1, 0};
    CHECK_FALSE(player.bind(graph, malformed, skeleton.id, {}, error));
    CHECK(player.playback().finished);
}

TEST_CASE("Animation pose request keeps its asset and clock after the player ends", "[render-snapshot][animation-a3]")
{
    auto model = graphModel();
    const auto skeleton = model->skeletons.front().id;
    const auto graph = graphForSkeleton(model->animations.front().id);
    std::optional<AnimationGraphPlayer::PoseSample> request;
    std::string error;
    {
        AnimationGraphPlayer player;
        REQUIRE(player.bind(graph, model, skeleton, {}, error));
        REQUIRE(player.seek(.25));
        request = player.capturePose();
        REQUIRE(request);
        REQUIRE(player.seek(.75));
    }
    model.reset();
    const auto pose = request->sample(error);
    REQUIRE(pose);
    CHECK(pose->local[3].translation.y == Catch::Approx(1.25));
}

TEST_CASE("A3 sprite state resolution is typed, prioritized and per instance", "[animation-a3]")
{
    const auto graph = graphForSprite();
    const auto asset = graphFlipbook();
    AnimationGraphPlayer a, b;
    std::string error;
    REQUIRE(a.bind(graph, asset, error));
    REQUIRE(b.bind(graph, asset, error));
    CHECK_FALSE(a.setBoolean("speed", true));
    CHECK_FALSE(a.setNumber("speed", std::numeric_limits<double>::infinity()));
    CHECK_FALSE(a.trigger("moving"));
    REQUIRE(a.setBoolean("moving", true));
    REQUIRE(a.setNumber("speed", 2));
    REQUIRE(a.trigger("jump"));
    REQUIRE(a.advance(.125));
    CHECK(a.playback().state == JumpState);
    CHECK(a.sprite().texture == JumpTexture);
    REQUIRE(a.events().size() == 1);
    CHECK(a.events()[0].name == "jump");
    CHECK(b.playback().state == IdleState);
    REQUIRE(a.advance(2)); // Finished; evaluate the exit at the next tick.
    CHECK(a.playback().finished);
    REQUIRE(a.advance(.125));
    CHECK(a.playback().state == IdleState);
    REQUIRE(a.advance(.125));
    CHECK(a.playback().state == RunState); // The higher-priority trigger was consumed.
    CHECK(a.sprite().texture == RunTexture);

    auto tie = graph;
    tie.transitions[0].priority = 10;
    REQUIRE(a.bind(tie, asset, error));
    REQUIRE(a.setBoolean("moving", true));
    REQUIRE(a.setNumber("speed", 2));
    REQUIRE(a.trigger("jump"));
    REQUIRE(a.advance(.125));
    CHECK(a.playback().state == RunState);
    REQUIRE(a.advance(.125));
    CHECK(a.playback().state == JumpState); // Losing transition leaves its trigger pending.
    auto invalid = graph;
    invalid.transitions[0].fadeSeconds = .2;
    CHECK_FALSE(a.bind(invalid, asset, error));
    invalid = graph;
    invalid.transitions[0].conditions[0].value = 1.0;
    CHECK_FALSE(a.bind(invalid, asset, error));
    CHECK(a.playback().state == JumpState);
}

TEST_CASE("A3 crossfade moves the destination clock and emits only destination markers", "[animation-a3]")
{
    auto model = graphModel();
    auto fast = model->animations.front();
    fast.id = Uuid(2, 2);
    fast.duration = 2;
    fast.channels = {{3, ChannelPath::Translation, Interpolation::Linear, {0, 2}, {{0, 5, 0, 0}, {0, 9, 0, 0}}}};
    model->animations.push_back(fast);
    auto graph = graphForSkeleton(model->animations.front().id);
    auto& original = std::get<SkeletalState>(graph.states[0].clip);
    original.markers = {{0, "enter", ""}, {.25, "foot", ""}, {.75, "old_only", ""}};
    auto run = original;
    run.markers = {{0, "run", ""}, {.25, "run_foot", ""}};
    run.speedBlend = SpeedBlend{fast.id, "speed", 1, 5};
    graph.states.push_back({RunState, "Run", run});
    graph.parameters = {{"speed", ParameterType::Number, 0.0}, {"moving", ParameterType::Boolean, false}};
    graph.transitions = {{IdleState, RunState, {{"moving"}}, 1, 1}};
    std::string error;
    AnimationGraphPlayer player;
    REQUIRE(player.bind(graph, model, model->skeletons.front().id, {}, error));
    REQUIRE(player.advance(.5));
    REQUIRE(player.events().size() == 2);
    REQUIRE(player.setBoolean("moving", true));
    REQUIRE(player.setNumber("speed", 3));
    REQUIRE(player.advance(.5));
    auto pose = player.pose(error);
    REQUIRE(pose);
    CHECK(player.playback().fadingFrom == IdleState);
    CHECK(player.playback().fadeWeight == .5);
    CHECK(pose->local[3].translation.y == Catch::Approx(2.625)); // Source at 0, target halfway through both clips.
    REQUIRE(player.events().size() == 2);
    CHECK(player.events().back().name == "run_foot");
    REQUIRE(player.seek(.25));
    CHECK_FALSE(player.playback().fadingFrom.isValid());
    CHECK(player.events().empty());
    REQUIRE(player.advance(.25));
    CHECK(player.events().empty()); // The marker at the seek point is not replayed.
    REQUIRE(player.play(RunState, true));
    REQUIRE(player.advance(1000.5));
    REQUIRE(player.events().size() == 256);
    CHECK(player.events()[0].cycle == 0);
    CHECK(player.events()[2].cycle == 1);
    CHECK(player.droppedEvents() == 1746);
}

TEST_CASE("A3 skeletal marker boundaries are consistent across frame partitions", "[animation-a3]")
{
    auto model = graphModel();
    auto graph = graphForSkeleton(model->animations.front().id);
    std::get<SkeletalState>(graph.states[0].clip).markers = {{0, "entry", ""}, {.3, "contact", ""}};
    std::string error;
    AnimationGraphPlayer partitioned, single;
    for (auto* player : {&partitioned, &single})
        REQUIRE(player->bind(graph, model, model->skeletons.front().id, {}, error));
    REQUIRE(partitioned.advance(.1));
    REQUIRE(partitioned.events().size() == 1);
    REQUIRE(partitioned.advance(.2));
    REQUIRE(partitioned.events().size() == 1);
    CHECK(partitioned.events()[0].name == "contact");
    REQUIRE(single.advance(.3));
    REQUIRE(single.events().size() == 2);
    CHECK(single.events()[1].name == "contact");
    REQUIRE(partitioned.advance(.7));
    REQUIRE(single.advance(.7));
    for (const auto* player : {&partitioned, &single}) {
        CHECK(player->playback().time == 0);
        REQUIRE(player->events().size() == 1);
        CHECK(player->events()[0].cycle == 1);
    }
}

TEST_CASE("A3 runtime follows CharacterController and skins only explicitly bound instances", "[animation-a3]")
{
    using namespace Arc;
    auto model = graphModel();
    std::string error;
    const auto prefab = Assets::modelPrefab(*model, error);
    REQUIRE(prefab);
    Scene::Scene scene;
    const auto a = prefab->instantiateSpatial(scene, {0, 1, 0}, error);
    const auto b = prefab->instantiateSpatial(scene, {2, 1, 0}, error);
    REQUIRE(a);
    REQUIRE(b);
    auto& controller = scene.addComponent<Scene::CharacterControllerComponent>(*a);
    controller.mode = 1;
    const auto floor = scene.createEntity("Floor");
    scene.getComponent<Scene::TransformComponent>(floor).translation.y = -.5F;
    scene.addComponent<Scene::Collider3DComponent>(floor).size = {30, 1, 30};
    Physics::ScenePhysics physics(scene);
    REQUIRE(physics.start(error));
    for (int i = 0; i < 60; ++i) REQUIRE(physics.step(1.0 / 60, error));
    REQUIRE(physics.characterState(*a).ground == Physics::CharacterGroundState::Grounded);
    REQUIRE(physics.moveCharacterPlanar(*a, {1, 0}, false, error));
    for (int i = 0; i < 15; ++i) REQUIRE(physics.step(1.0 / 60, error));
    REQUIRE(physics.characterState(*a).velocity.x > .5F);

    Scripting::ScriptEngineConfig config;
    config.physics = &physics;
    Scripting::ScriptEngine engine(scene, {}, nullptr, nullptr, config);
    REQUIRE(engine.start());
    auto graph = graphForSkeleton(model->animations.front().id);
    graph.states.push_back({RunState, "Run", SkeletalState{model->animations.front().id}});
    graph.parameters = {{"speed", ParameterType::Number, 0.0}, {"grounded", ParameterType::Boolean, false},
        {"movementMode", ParameterType::Number, 0.0}};
    graph.transitions = {{IdleState, RunState, {{"speed", Comparison::Greater, .5}, {"grounded"},
        {"movementMode", Comparison::Equal, 1.0}}, 1}};
    auto& system = engine.animationGraphs();
    REQUIRE(system.bindSkeleton(*a, graph, model, model->skeletons.front().id, {}, error));
    REQUIRE(system.bindSkeleton(*b, graph, model, model->skeletons.front().id, {}, error));
    const auto beforeGraph = scene.worldTransform(*a);
    REQUIRE(system.setPaused(*b, true));
    engine.update(.25);
    CHECK(system.player(*a)->playback().state == RunState);
    CHECK(system.player(*b)->playback().state == IdleState);
    CHECK(scene.worldTransform(*a) == beforeGraph);
    REQUIRE(system.skinPoses().size() == 2);
    for (const auto& skin : system.skinPoses()) {
        REQUIRE(skin.prepared);
        const auto& palette = skin.prepared->palette();
        REQUIRE(palette.positions.size() == 2);
        CHECK(palette.positions[1][3].y == Catch::Approx(skin.owner == a->id ? .25 : 0).margin(1e-5));
        const auto& mesh = scene.getComponent<Scene::MeshRendererComponent>({skin.entity});
        CHECK(skin.owner == mesh.skeletonOwner);
    }
    REQUIRE(scene.removeComponent<Scene::SkeletonComponent>(*a));
    engine.update(.25);
    CHECK_FALSE(system.player(*a));
    REQUIRE(system.skinPoses().size() == 1);
    CHECK(system.skinPoses()[0].owner == b->id);
    engine.stop();
    CHECK(system.skinPoses().empty());
}

TEST_CASE("A3 Lua graph controls and callbacks coexist with legacy Animator", "[animation-a3]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto graphEntity = scene.createEntity("Graph");
    const auto legacyEntity = scene.createEntity("Legacy");
    scene.addComponent<Scene::SpriteComponent>(graphEntity).textureAsset = BaseTexture;
    scene.addComponent<Scene::SpriteComponent>(legacyEntity).textureAsset = BaseTexture;
    scene.addComponent<Scene::AnimatorComponent>(legacyEntity).animationAsset = Uuid(9, 1);
    scene.addComponent<Scene::ScriptComponent>(graphEntity).scriptAsset = Uuid(9, 2);
    Scripting::ScriptEngineConfig config;
    auto asset = graphFlipbook();
    asset->clips.back().markers.push_back({.1, "stale_after_seek", ""});
    config.animations = [&](Uuid, std::string&) { return asset; };
    config.initializeAnimationGraphs = [&](Scene::Scene&, AnimationGraphSystem& graphs) {
        std::string error;
        REQUIRE(graphs.bindSprite(graphEntity, graphForSprite(), asset, error));
    };
    std::vector<Animation::Event> events;
    config.animationEvent = [&](Uuid entity, const Animation::Event& event) {
        if (entity == graphEntity.id) events.push_back(event);
    };
    Scripting::ScriptEngine engine(scene, [](Uuid id, Scripting::ScriptSource& source, std::string&) {
        source = {id, "A3.lua", R"lua(return {
            on_create=function(self)
                assert(Animation.sample().state == 'Idle')
                assert(Animation.set_bool('moving', true))
                assert(Animation.set_number('speed', 2))
                assert(Animation.trigger('jump'))
            end,
            on_animation_event=function(self, event)
                if event.name == 'jump' then
                    assert(Animation.sample().state == 'Jump')
                    assert(Animation.seek(.25))
                    assert(Animation.set_paused(true))
                end
            end
        })lua"};
        return true;
    }, nullptr, nullptr, config);
    auto& system = engine.animationGraphs();
    std::string error;
    REQUIRE(engine.start());
    engine.fixedUpdate(.125);
    CHECK(events.empty());
    CHECK(scene.getComponent<Scene::SpriteComponent>(legacyEntity).textureAsset == IdleTexture);
    engine.update(.125);
    REQUIRE(events.size() == 1);
    CHECK(events.front().name == "jump");
    CHECK(scene.getComponent<Scene::SpriteComponent>(graphEntity).textureAsset == JumpTexture);
    engine.update(1);
    CHECK(events.size() == 1);
    REQUIRE(system.player(graphEntity));
    CHECK(system.player(graphEntity)->playback().time == .25);
    REQUIRE(system.bindSprite(legacyEntity, graphForSprite(), asset, error));
    REQUIRE(system.play(legacyEntity, JumpState));
    engine.fixedUpdate(.125);
    CHECK(scene.getComponent<Scene::SpriteComponent>(legacyEntity).textureAsset == JumpTexture);
    REQUIRE(system.unbind(legacyEntity));
    CHECK(scene.getComponent<Scene::SpriteComponent>(legacyEntity).textureAsset == BaseTexture);
    engine.fixedUpdate(.125);
    CHECK(scene.getComponent<Scene::SpriteComponent>(legacyEntity).textureAsset == IdleTexture);
    CHECK(std::ranges::none_of(engine.diagnostics(), [](const auto& diagnostic) {
        return diagnostic.severity == Scripting::ScriptDiagnosticSeverity::Error;
    }));
    engine.stop();
    CHECK_FALSE(system.player(graphEntity));
    CHECK(scene.getComponent<Scene::SpriteComponent>(graphEntity).textureAsset == BaseTexture);
    CHECK(scene.getComponent<Scene::SpriteComponent>(legacyEntity).textureAsset == BaseTexture);
}

TEST_CASE("A3 EditorServices installs graphs on the Play copy and clears them on Stop", "[animation-a3]")
{
    using namespace Arc;
    A1Fixture project;
    Scene::Scene scene;
    const auto sprite = scene.createEntity("Preview");
    scene.addComponent<Scene::SpriteComponent>(sprite).textureAsset = BaseTexture;
    Editor::EditorServices editor(std::move(scene));
    const auto authored = Scene::SceneSerializer::serialize(editor.editScene());
    auto asset = std::make_shared<Flipbook>(project.data);
    REQUIRE(editor.configureProjectScripting(project.project, project.assets,
        [&](Scene::Scene& runtime, AnimationGraphSystem& system) {
            CHECK(&runtime != &editor.editScene());
            std::string error;
            REQUIRE(system.bindSprite(sprite, graphForSprite(), asset, error));
            REQUIRE(system.play(sprite, RunState));
        }));
    CHECK_FALSE(editor.runtimeAnimationGraphs());
    REQUIRE(editor.enterPlayMode());
    REQUIRE(editor.runtimeAnimationGraphs());
    const auto* player = editor.runtimeAnimationGraphs()->player(sprite);
    REQUIRE(player);
    CHECK(player->playback().state == RunState);
    CHECK(editor.runtimeScene()->getComponent<Scene::SpriteComponent>(sprite).textureAsset == project.textures[0]);
    REQUIRE(editor.stopPlayMode());
    CHECK_FALSE(editor.runtimeAnimationGraphs());
    CHECK(Scene::SceneSerializer::serialize(editor.editScene()) == authored);
}
