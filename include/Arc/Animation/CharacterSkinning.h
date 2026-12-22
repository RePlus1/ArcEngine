#pragma once

#include <Arc/Assets/Model.h>
#include <Arc/Scene/Scene.h>

namespace Arc::Animation
{
enum class SkinBindingStatus { MissingMesh, OrdinaryMesh, Unbound, InvalidOwner, Incompatible, Bound };

struct SkinBindingInfo
{
    SkinBindingStatus status = SkinBindingStatus::MissingMesh;
    Scene::Entity owner;
    Core::Uuid skeleton;
};

inline bool acceptsSkin(const Scene::Scene& scene, Scene::Entity owner,
    const Assets::ModelAsset& model, const SkinnedMesh& skin)
{
    if (!scene.hasComponent<Scene::SkeletonComponent>(owner)) return false;
    const auto& component = scene.getComponent<Scene::SkeletonComponent>(owner);
    return component.modelAsset == model.id
        && std::ranges::find(component.skeletonAssets, skin.skeleton) != component.skeletonAssets.end()
        && std::ranges::find(model.skeletons, skin.skeleton, &Skeleton::id) != model.skeletons.end();
}

[[nodiscard]] inline SkinBindingInfo inspectSkinBinding(
    const Scene::Scene& scene, Scene::Entity entity, const Assets::ModelAsset& model)
{
    if (!scene.hasComponent<Scene::MeshRendererComponent>(entity)) return {};
    const auto& renderer = scene.getComponent<Scene::MeshRendererComponent>(entity);
    const auto binding = std::ranges::find(model.skinnedMeshes, renderer.meshAsset, &SkinnedMesh::id);
    if (binding == model.skinnedMeshes.end())
        return {std::ranges::find(model.meshes, renderer.meshAsset, &Assets::ModelMesh::id) != model.meshes.end()
            ? SkinBindingStatus::OrdinaryMesh : SkinBindingStatus::MissingMesh};
    const Scene::Entity owner{renderer.skeletonOwner};
    if (!owner.id.isValid()) return {SkinBindingStatus::Unbound, {}, binding->skeleton};
    if (!scene.hasComponent<Scene::SkeletonComponent>(owner))
        return {SkinBindingStatus::InvalidOwner, owner, binding->skeleton};
    return {acceptsSkin(scene, owner, model, *binding) ? SkinBindingStatus::Bound : SkinBindingStatus::Incompatible,
        owner, binding->skeleton};
}

struct CharacterMeshInfluence
{
    Scene::Entity entity;
    Core::Uuid mesh;
    std::vector<std::uint32_t> weightedNodes; // Node indices, not palette joint indices.
};

// Enumerate explicitly bound meshes in this instance. A node affects a mesh
// indirectly when it is an ancestor of an entry in weightedNodes.
[[nodiscard]] inline std::vector<CharacterMeshInfluence> characterSkinInfluences(
    const Scene::Scene& scene, Scene::Entity owner, const Assets::ModelAsset& model, const Skeleton& skeleton)
{
    std::vector<CharacterMeshInfluence> result;
    for (const auto entity : scene.borrowEntities())
    {
        if (!scene.hasComponent<Scene::MeshRendererComponent>(entity)) continue;
        const auto& renderer = scene.getComponent<Scene::MeshRendererComponent>(entity);
        if (renderer.skeletonOwner != owner.id) continue;
        const auto binding = std::ranges::find(model.skinnedMeshes, renderer.meshAsset, &SkinnedMesh::id);
        if (binding == model.skinnedMeshes.end() || binding->skeleton != skeleton.id
            || !acceptsSkin(scene, owner, model, *binding)
            || binding->jointUsed.size() != skeleton.joints.size()) continue;
        CharacterMeshInfluence influence{entity, binding->id, {}};
        for (std::size_t joint = 0; joint < skeleton.joints.size(); ++joint)
            if (binding->jointUsed[joint]) influence.weightedNodes.push_back(skeleton.joints[joint]);
        result.push_back(std::move(influence));
    }
    return result;
}

enum class JointMeshInfluence { None, Indirect, Direct };

[[nodiscard]] inline JointMeshInfluence jointMeshInfluence(
    const Skeleton& skeleton, std::uint32_t node, const CharacterMeshInfluence& mesh)
{
    if (node >= skeleton.nodes.size()) return JointMeshInfluence::None;
    if (std::ranges::find(mesh.weightedNodes, node) != mesh.weightedNodes.end()) return JointMeshInfluence::Direct;
    for (auto weighted : mesh.weightedNodes)
        while (weighted < skeleton.nodes.size())
        {
            const auto parent = skeleton.nodes[weighted].parent;
            if (parent < 0 || static_cast<std::uint32_t>(parent) >= weighted) break;
            weighted = static_cast<std::uint32_t>(parent);
            if (weighted == node) return JointMeshInfluence::Indirect;
        }
    return JointMeshInfluence::None;
}

struct CharacterPreviewJoint
{
    std::uint32_t node;
    std::optional<std::uint32_t> parentJointNode;
    glm::mat4 world;
};

struct CharacterPosePreview
{
    std::vector<SkinPoseOverride> skinPoses;
    std::vector<CharacterPreviewJoint> joints;
};

// Call for each skeleton being previewed in the character. Results are scoped
// to this scene and owner and should be replaced after edits or reloads.
[[nodiscard]] inline std::optional<CharacterPosePreview> prepareCharacterPosePreview(
    const Scene::Scene& scene, Scene::Entity owner, const Assets::ModelAsset& model,
    std::shared_ptr<const SkeletonPose> pose, std::string& error)
{
    const auto fail = [&](const char* message) -> std::optional<CharacterPosePreview> {
        error = message;
        return {};
    };
    if (!pose || !scene.hasComponent<Scene::SkeletonComponent>(owner))
        return fail("Preview requires a skeleton pose and a live character");
    const auto& component = scene.getComponent<Scene::SkeletonComponent>(owner);
    if (component.modelAsset != model.id ||
        std::ranges::find(component.skeletonAssets, pose->skeleton) == component.skeletonAssets.end())
        return fail("Pose skeleton is not bound to this character");
    const auto skeleton = std::ranges::find(model.skeletons, pose->skeleton, &Skeleton::id);
    if (skeleton == model.skeletons.end()) return fail("Character skeleton is missing from the model");
    const auto evaluated = EvaluatedSkinPose::build(*skeleton, *pose, error);
    if (!evaluated) return {};

    std::vector<std::optional<std::uint32_t>> nearestJoint(skeleton->nodes.size());
    std::vector<bool> isJoint(skeleton->nodes.size());
    for (const auto joint : skeleton->joints) isJoint[joint] = true;
    CharacterPosePreview preview;
    const auto rootWorld = scene.worldTransform(owner);
    for (std::uint32_t node = 0; node < skeleton->nodes.size(); ++node)
    {
        const auto parent = skeleton->nodes[node].parent;
        const auto previous = parent < 0 ? std::nullopt : nearestJoint[parent];
        nearestJoint[node] = isJoint[node] ? std::optional{node} : previous;
        if (isJoint[node]) {
            const auto world = rootWorld * evaluated->modelTransforms()[node];
            if (!invertibleAffine(world)) return fail("Invalid bone world transform");
            preview.joints.push_back({node, previous, world});
        }
    }
    std::map<Core::Uuid, std::shared_ptr<const PreparedSkinPalette>> palettes;
    for (const auto& influence : characterSkinInfluences(scene, owner, model, *skeleton))
    {
        if (!scene.getComponent<Scene::MeshRendererComponent>(influence.entity).enabled) continue;
        auto& palette = palettes[influence.mesh];
        if (!palette) {
            const auto binding = std::ranges::find(model.skinnedMeshes, influence.mesh, &SkinnedMesh::id);
            palette = PreparedSkinPalette::build(*evaluated, *binding, error);
            if (!palette) return {};
        }
        preview.skinPoses.push_back({influence.entity.id, {}, palette, owner.id});
    }
    error.clear();
    return preview;
}
}
