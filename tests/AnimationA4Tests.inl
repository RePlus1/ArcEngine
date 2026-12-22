#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Animation/AnimationGraphSystem.h>
#include <Arc/Animation/BoneAttachment.h>
#include <Arc/Editor/AnimationGraphEditing.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scene/ComponentRegistry.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include "models/SkeletalFixture.h"
#include <catch2/catch_approx.hpp>
#include <iomanip>
#include <sstream>

TEST_CASE("Unified Animator migrates v19 graphs and leaves a single serialized playback component", "[animation-a4]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto entity = scene.createEntity("Legacy");
    const Core::Uuid oldFlipbook{6, 1}, graph{6, 2}, initial{6, 3};
    scene.addComponent<Scene::AnimatorComponent>(entity).animationAsset = oldFlipbook;
    auto legacy = Scene::SceneSerializer::serialize(scene);
    legacy.replace(0, legacy.find('\n'), "ARC_SCENE 19");
    const auto animationLine = legacy.find("Animator 1 ");
    REQUIRE(animationLine != std::string::npos);
    const auto oldData = nlohmann::json{{"version", 1}, {"animation", oldFlipbook.toString()},
        {"initialState", 1}, {"speed", 2.0}, {"paused", true}, {"loopMode", 2}}.dump();
    std::ostringstream oldLine;
    oldLine << "Animator 1 " << std::quoted(oldData);
    legacy.replace(animationLine, legacy.find('\n', animationLine) - animationLine, oldLine.str());
    const auto extension = legacy.find("extensions ");
    REQUIRE(extension != std::string::npos);
    const auto graphData = nlohmann::json{{"version", 1}, {"graph", graph.toString()}, {"state", initial.toString()},
        {"booleans", {{"moving", true}}}, {"numbers", {{"speed", 2.5}}}}.dump();
    std::ostringstream oldGraph;
    oldGraph << "AnimationGraph 1 " << std::quoted(graphData) << "\nBoneAttachment 0\n";
    legacy.insert(extension, oldGraph.str());
    auto migrated = Scene::SceneSerializer::deserialize(legacy);
    INFO(migrated.message);
    REQUIRE(migrated);
    const auto& animator = migrated.scene->getComponent<Scene::AnimatorComponent>(entity);
    CHECK(animator.animationAsset == graph);
    CHECK(animator.initialGraphState == initial);
    CHECK(animator.boolOverrides.at("moving"));
    CHECK(animator.numberOverrides.at("speed") == 2.5);
    CHECK_FALSE(Scene::ComponentRegistry::builtin("AnimationGraph"));
    const auto serialized = Scene::SceneSerializer::serialize(*migrated.scene);
    CHECK(serialized.find("\nAnimationGraph ") == std::string::npos);
    auto roundTrip = Scene::SceneSerializer::deserialize(serialized);
    REQUIRE(roundTrip);
    CHECK(roundTrip.scene->getComponent<Scene::AnimatorComponent>(entity).animationAsset == graph);
    CHECK(Assets::animatorFieldApplies(Assets::AssetType::Flipbook, "initialState"));
    CHECK_FALSE(Assets::animatorFieldApplies(Assets::AssetType::Flipbook, "initialGraphState"));
    CHECK(Assets::animatorFieldApplies(Assets::AssetType::AnimationGraph, "initialGraphState"));
    CHECK_FALSE(Assets::animatorFieldApplies(Assets::AssetType::AnimationGraph, "speed"));
}

TEST_CASE("A4 graph resource commands preserve layout, scene defaults and project runtime playback", "[animation-a4]")
{
    using namespace Arc;
    const auto root = std::filesystem::temp_directory_path() / ("arc-a4-" + Core::Uuid::generate().toString());
    Project::ProjectDefinition definition;
    definition.name = "A4";
    definition.projectId = Core::Uuid::generate();
    Project::ProjectContext project(definition, root / "A4.arcproj");
    std::filesystem::create_directories(project.assetsPath());
    std::ofstream(project.assetsPath() / "Frame.png") << "texture identity for CPU playback";
    Assets::AssetRegistry assets;
    Assets::AssetScanner scanner(project.assetsPath(), assets);
    REQUIRE(scanner.scan().succeeded());
    const auto texture = assets.find("Frame.png")->id;
    const auto flipPath = project.assetsPath() / "Motion.arcflipbook";
    std::ofstream(flipPath) << Assets::serializeFlipbook({{
        {"Idle", true, {{texture, .25}}, {}}, {"Run", true, {{texture, .25}}, {}},
        {"Jump", false, {{texture, .25}}, {}}}});
    REQUIRE(scanner.scan().succeeded());
    Assets::AnimationGraphAsset asset;
    asset.source = assets.find("Motion.arcflipbook")->id;
    const Core::Uuid idle{1, 1}, run{1, 2}, jump{1, 3};
    asset.graph.defaultState = idle;
    asset.graph.states = {{idle, "Idle", std::string("Idle")}, {run, "Run", std::string("Run")}, {jump, "Jump", std::string("Jump")}};
    asset.graph.parameters = {{"moving", Animation::ParameterType::Boolean, false}, {"jump", Animation::ParameterType::Trigger, false}};
    asset.graph.transitions = {{idle, run, {{"moving"}}}, {run, jump, {{"jump"}}}};
    asset.nodePositions[run] = {200, 100};
    const auto graphPath = project.assetsPath() / "Motion.arcanimgraph";
    std::ofstream(graphPath) << Assets::serializeAnimationGraph(asset);
    REQUIRE(scanner.scan().succeeded());
    const auto* record = assets.find("Motion.arcanimgraph");
    REQUIRE(record);
    CHECK(record->type == Assets::AssetType::AnimationGraph);
    const auto graphId = record->id;
    std::string error;
    const auto first = Assets::loadAnimationGraph(project.assetsPath(), assets, graphId, error);
    REQUIRE(first);
    CHECK(first->nodePositions.at(run) == glm::vec2(200, 100));
    CHECK(Assets::animationGraphDependencies(*first) == std::vector{asset.source});
    auto broken = asset;
    broken.graph.transitions[0].fadeSeconds = 1;
    CHECK_THROWS(Assets::serializeAnimationGraph(broken));

    Editor::EditorServices editor;
    REQUIRE(editor.configureProjectScripting(project, assets));
    const auto sprite = editor.editScene().createEntity("Sprite");
    editor.editScene().addComponent<Scene::SpriteComponent>(sprite);
    Scene::AnimatorComponent binding{graphId};
    binding.initialGraphState = idle;
    binding.boolOverrides["moving"] = true;
    REQUIRE(editor.executeCommand(std::make_unique<Editor::SetAnimatorCommand>(sprite, binding)));
    REQUIRE(editor.undo());
    CHECK_FALSE(editor.editScene().hasComponent<Scene::AnimatorComponent>(sprite));
    REQUIRE(editor.redo());
    const auto hash = Assets::AssetCache::hashFile(graphPath);
    REQUIRE(hash);
    asset.nodePositions[run] = {300, 150};
    auto status = std::make_shared<std::string>();
    REQUIRE(editor.executeCommand(std::make_unique<Editor::EditAnimationGraphCommand>(project.sessionId(),
        editor.documentId(), editor.documentGeneration(), assets, graphId, *hash, asset, status)));
    CHECK(Assets::loadAnimationGraph(graphPath, error)->nodePositions.at(run) == glm::vec2(300, 150));
    REQUIRE(editor.undo());
    CHECK(Assets::AssetCache::hashFile(graphPath) == hash);
    REQUIRE(editor.redo());
    auto saved = Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(editor.editScene()));
    REQUIRE(saved);
    CHECK(saved.scene->getComponent<Scene::AnimatorComponent>(sprite) == binding);
    auto prefab = Scene::Prefab::capture(*saved.scene, sprite, error);
    REQUIRE(prefab);
    Scene::Scene copy;
    const auto other = prefab->instantiateSpatial(copy, {}, error);
    REQUIRE(other);
    CHECK(copy.getComponent<Scene::AnimatorComponent>(*other) == binding);
    Scripting::ProjectScriptRuntime runtime(*saved.scene, project, assets);
    REQUIRE(runtime.start());
    auto* graphs = runtime.animationGraphs();
    REQUIRE(graphs);
    REQUIRE(graphs->player(sprite));
    runtime.update(.125);
    CHECK(graphs->player(sprite)->playback().state == run);
    REQUIRE(graphs->trigger(sprite, "jump"));
    runtime.update(.125);
    CHECK(graphs->player(sprite)->playback().state == jump);
    CHECK(graphs->player(sprite)->playback().transitionIndex == 1);
    std::ofstream(graphPath) << "invalid external revision";
    REQUIRE(assets.setImportArtifact(graphId, "invalid", "test/graph.json", {asset.source}));
    runtime.update(0);
    CHECK(graphs->player(sprite)->playback().state == jump);
    std::ofstream(graphPath) << Assets::serializeAnimationGraph(asset);
    REQUIRE(assets.setImportArtifact(graphId, "valid", "test/graph.json", {asset.source}));
    runtime.update(0);
    CHECK(graphs->player(sprite)->playback().state == idle);
    auto& liveAnimator = saved.scene->getComponent<Scene::AnimatorComponent>(sprite);
    liveAnimator.animationAsset = asset.source;
    liveAnimator.initialState = 2;
    liveAnimator.speed = 2;
    liveAnimator.paused = false;
    liveAnimator.loopMode = 2;
    runtime.fixedUpdate(.1);
    CHECK_FALSE(graphs->player(sprite));
    CHECK(saved.scene->getComponent<Scene::SpriteComponent>(sprite).textureAsset == texture);
    runtime.close();
    CHECK_FALSE(saved.scene->getComponent<Scene::SpriteComponent>(sprite).textureAsset.isValid());
}

TEST_CASE("A4 bone attachments use animated parent pose and preserve serialized local offsets", "[animation-a4]")
{
    using namespace Arc;
    Tests::SkeletalFixture fixture(std::filesystem::temp_directory_path() / ("arc-a4-rig-" + Core::Uuid::generate().toString()));
    std::string error;
    auto imported = fixture.load(error);
    REQUIRE(imported);
    auto model = std::make_shared<Assets::ModelAsset>(std::move(*imported));
    const auto& skeleton = model->skeletons.front();
    auto prefab = Assets::modelPrefab(*model, error);
    REQUIRE(prefab);
    Scene::Scene scene;
    const auto owner = prefab->instantiateSpatial(scene, {2, 0, 0}, error);
    REQUIRE(owner);
    const auto weapon = scene.createEntity("Weapon");
    REQUIRE(scene.setParent(weapon, *owner));
    const auto tip = skeleton.joints.back();
    const Scene::BoneAttachmentComponent attachment{skeleton.id, Animation::boneJointPath(skeleton, tip)};
    scene.addComponent<Scene::BoneAttachmentComponent>(weapon, attachment);
    scene.getComponent<Scene::TransformComponent>(weapon).translation.z = 1;
    const auto saved = Scene::SceneSerializer::serialize(scene);
    Animation::AnimationGraph graph;
    graph.defaultState = {3, 1};
    graph.states = {{graph.defaultState, "Idle", Animation::SkeletalState{model->animations.front().id}}};
    Animation::AnimationGraphSystem runtime(scene);
    REQUIRE(runtime.bindSkeleton(*owner, graph, model, skeleton.id, {}, error));
    REQUIRE(runtime.seek(*owner, .5));
    CHECK(scene.worldTransform(weapon)[3].y == Catch::Approx(1.5));
    CHECK(scene.worldTransform(weapon)[3].z == Catch::Approx(1));
    {
        auto transforms = scene.synchronizeWorldTransforms(Scene::Scene::WorldTransformUpdate::ReuseUnchanged);
        CHECK(transforms.matrix(weapon) == scene.worldTransform(weapon));
    }
    CHECK(Scene::SceneSerializer::serialize(scene) == saved);
    auto weaponPrefab = Scene::Prefab::capture(scene, *owner, error);
    REQUIRE(weaponPrefab);
    Scene::Scene clone;
    const auto clonedOwner = weaponPrefab->instantiateSpatial(clone, {}, error);
    REQUIRE(clonedOwner);
    for (const auto entity : clone.borrowEntities())
        if (clone.hasComponent<Scene::BoneAttachmentComponent>(entity))
            CHECK(clone.getComponent<Scene::TransformComponent>(entity).parent == clonedOwner->id);
    scene.getComponent<Scene::BoneAttachmentComponent>(weapon).jointPath.back() = "missing";
    static_cast<void>(runtime.advance(0));
    CHECK(scene.worldTransform(weapon)[3].y == Catch::Approx(0));
    CHECK_FALSE(runtime.lastError().empty());
    runtime.clear();
}
