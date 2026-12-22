#pragma once

#include <Arc/Animation/AnimationGraph.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Scene/Components.h>
#include <Arc/Scene/Scene.h>

namespace Arc::Assets
{
struct AnimationGraphAsset
{
    Animation::AnimationGraph graph;
    Core::Uuid source;   // Flipbook or model UUID.
    Core::Uuid skeleton; // Present for skeletal graphs.
    std::optional<std::uint32_t> motionNode;
    std::map<Core::Uuid, glm::vec2> nodePositions;
};

struct AnimationGraphInputs
{
    std::shared_ptr<const Animation::Flipbook> flipbook;
    std::shared_ptr<const ModelAsset> model;
};

[[nodiscard]] std::string serializeAnimationGraph(const AnimationGraphAsset&);
[[nodiscard]] std::optional<AnimationGraphAsset> parseAnimationGraph(std::string_view, std::string& error);
[[nodiscard]] std::optional<AnimationGraphAsset> loadAnimationGraph(const std::filesystem::path&, std::string& error);
[[nodiscard]] std::optional<AnimationGraphAsset> loadAnimationGraph(const std::filesystem::path& assetsRoot,
    const AssetRegistry&, Core::Uuid, std::string& error);
[[nodiscard]] std::vector<Core::Uuid> animationGraphDependencies(const AnimationGraphAsset&);
[[nodiscard]] bool validateAnimationGraphBinding(const AnimationGraphAsset&, const AnimationGraphInputs&,
    const Scene::AnimationGraphComponent&, std::string& error);
[[nodiscard]] bool validateAnimatorGraphBinding(const AnimationGraphAsset&, const AnimationGraphInputs&,
    const Scene::AnimatorComponent&, std::string& error);
[[nodiscard]] bool validateAnimatorOverrides(const AnimationGraphAsset&, const Scene::AnimatorComponent&, std::string& error);
[[nodiscard]] bool animatorFieldApplies(AssetType, std::string_view field);
[[nodiscard]] bool validateAnimatorTarget(const Scene::Scene&, Scene::Entity, AssetType,
    const AnimationGraphAsset* graph, std::string& error);
}
