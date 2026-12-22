#pragma once

#include <Arc/Animation/Skeleton.h>
#include <Arc/Scene/TransformSpace.h>

#include <array>

namespace Arc::Animation
{
enum class JointTransformSpace { Local, Model, World };

struct JointTransformSpaceEdit
{
    std::uint32_t node;
    JointTransformSpace space;
    Scene::TransformFieldsEdit fields;
};

namespace Detail
{
struct JointSpaceFrame
{
    std::optional<glm::mat4> parent;
    Scene::TransformSpaceError error = Scene::TransformSpaceError::None;
};

inline JointSpaceFrame jointSpaceFrame(const Skeleton& skeleton, const SkeletonPose& pose,
    std::uint32_t node, JointTransformSpace space, const std::optional<glm::mat4>& instanceWorld)
{
    using Error = Scene::TransformSpaceError;
    if (node >= skeleton.nodes.size()) return {{}, Error::InvalidTarget};
    if (pose.skeleton != skeleton.id || pose.revision != skeletonRevision(skeleton)
        || pose.local.size() != skeleton.nodes.size()) return {{}, Error::StalePose};
    if (space == JointTransformSpace::World && !instanceWorld) return {{}, Error::MissingInstance};
    std::string error;
    const auto evaluated = EvaluatedSkinPose::build(skeleton, pose, error);
    if (!evaluated) return {{}, Error::InvalidInput};
    if (space == JointTransformSpace::Local) return {};
    const auto parent = skeleton.nodes[node].parent;
    if (parent < 0) return {space == JointTransformSpace::World ? instanceWorld : std::nullopt};
    const auto modelParent = evaluated->modelTransforms()[parent];
    return {space == JointTransformSpace::World ? *instanceWorld * modelParent : modelParent};
}

inline Scene::TransformComponent editableJoint(const JointTransform& joint)
{
    return {joint.translation, joint.rotation, joint.scale, {}};
}
}

// node uses Skeleton::nodes indices, including intermediary imported nodes.
[[nodiscard]] inline Scene::TransformSpaceRead inspectJointTransform(const Skeleton& skeleton,
    const SkeletonPose& pose, std::uint32_t node, JointTransformSpace space,
    const std::optional<glm::mat4>& instanceWorld = {})
{
    const auto frame = Detail::jointSpaceFrame(skeleton, pose, node, space, instanceWorld);
    if (frame.error != Scene::TransformSpaceError::None) return {{}, frame.error, frame.error};
    return Scene::inspectTransformFields(Detail::editableJoint(pose.local[node]), frame.parent);
}

// A controller owns a single transient preview pose. Keep one per document,
// character instance and skeleton. Reset/discard when that context changes.
class JointPoseHistory final
{
public:
    explicit JointPoseHistory(SkeletonPose pose) : pose_(std::move(pose)) {}
    [[nodiscard]] const SkeletonPose& pose() const noexcept { return pose_; }
    [[nodiscard]] bool canUndo() const noexcept { return !undo_.empty(); }
    [[nodiscard]] bool canRedo() const noexcept { return !redo_.empty(); }

    [[nodiscard]] bool edit(const Skeleton& skeleton, std::uint32_t node, JointTransformSpace space,
        const std::optional<glm::mat4>& instanceWorld, const Scene::TransformFieldsEdit& fields,
        Scene::TransformSpaceError& error)
    {
        const std::array changes{JointTransformSpaceEdit{node, space, fields}};
        return editBatch(skeleton, changes, instanceWorld, error);
    }

    [[nodiscard]] bool editBatch(const Skeleton& skeleton, std::span<const JointTransformSpaceEdit> requests,
        const std::optional<glm::mat4>& instanceWorld, Scene::TransformSpaceError& error)
    {
        using Error = Scene::TransformSpaceError;
        const auto fail = [&](Error value) { error = value; return false; };
        if (pose_.skeleton != skeleton.id || pose_.revision != skeletonRevision(skeleton)
            || pose_.local.size() != skeleton.nodes.size()) return fail(Error::StalePose);
        std::string validationError;
        if (!valid(skeleton, validationError)) return fail(Error::InvalidInput);
        std::vector<const JointTransformSpaceEdit*> byNode(skeleton.nodes.size(), nullptr);
        for (const auto& request : requests)
        {
            if (request.node >= byNode.size() || byNode[request.node]) return fail(Error::InvalidTarget);
            if (request.space == JointTransformSpace::World && !instanceWorld) return fail(Error::MissingInstance);
            byNode[request.node] = &request;
        }
        std::vector<glm::mat4> projected(skeleton.nodes.size());
        std::vector<Edit> edits;
        for (std::uint32_t node = 0; node < skeleton.nodes.size(); ++node)
        {
            const auto before = pose_.local[node];
            const auto parent = skeleton.nodes[node].parent;
            const auto modelParent = parent < 0 ? glm::mat4(1) : projected[parent];
            auto after = before;
            if (const auto* request = byNode[node])
            {
                std::optional<glm::mat4> frame;
                if (request->space == JointTransformSpace::World) frame = *instanceWorld * modelParent;
                else if (request->space == JointTransformSpace::Model && parent >= 0) frame = modelParent;
                const auto solved = Scene::solveTransformFields(Detail::editableJoint(before), frame, request->fields, error);
                if (!solved) return false;
                after = {solved->translation, solved->rotation, solved->scale};
                if (before.translation != after.translation || before.rotation != after.rotation || before.scale != after.scale)
                    edits.push_back({node, before, after});
            }
            if (!valid(after)) return fail(Error::Unrepresentable);
            projected[node] = modelParent * matrix(after);
            if (!invertibleAffine(projected[node])) return fail(Error::Unrepresentable);
        }
        if (edits.empty()) return fail(Error::NoChange);
        undo_.push_back(std::move(edits));
        if (undo_.size() > maximumEntries) undo_.erase(undo_.begin());
        redo_.clear();
        for (const auto& edit : undo_.back()) pose_.local[edit.node] = edit.after;
        error = Error::None;
        return true;
    }

    [[nodiscard]] bool undo(const Skeleton& skeleton) { return replay(skeleton, false); }
    [[nodiscard]] bool redo(const Skeleton& skeleton) { return replay(skeleton, true); }

private:
    struct Edit { std::uint32_t node; JointTransform before, after; };
    static constexpr std::size_t maximumEntries = 128;

    bool replay(const Skeleton& skeleton, bool forward)
    {
        auto& source = forward ? redo_ : undo_;
        auto& destination = forward ? undo_ : redo_;
        if (source.empty() || pose_.skeleton != skeleton.id || pose_.revision != skeletonRevision(skeleton)
            || pose_.local.size() != skeleton.nodes.size()) return false;
        destination.push_back(std::move(source.back()));
        for (const auto& edit : destination.back()) pose_.local[edit.node] = forward ? edit.after : edit.before;
        source.pop_back();
        return true;
    }

    SkeletonPose pose_;
    std::vector<std::vector<Edit>> undo_, redo_;
};
}
