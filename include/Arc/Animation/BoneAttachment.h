#pragma once

#include <Arc/Animation/Skeleton.h>
#include <Arc/Scene/Components.h>
#include <algorithm>

namespace Arc::Animation
{
[[nodiscard]] inline std::vector<std::string> boneJointPath(const Skeleton& skeleton, std::uint32_t node)
{
    std::vector<std::string> path;
    for (int index = static_cast<int>(node); index >= 0;) {
        if (static_cast<std::size_t>(index) >= skeleton.nodes.size()) return {};
        const auto& entry = skeleton.nodes[index];
        if (entry.parent >= index || entry.parent < -1) return {};
        path.push_back(entry.name);
        index = entry.parent;
    }
    std::ranges::reverse(path);
    return path;
}

// Complete named paths survive node reordering. Duplicate paths are ambiguous.
[[nodiscard]] inline std::optional<std::uint32_t> resolveBoneAttachment(
    const Skeleton& skeleton, const Scene::BoneAttachmentComponent& attachment)
{
    if (attachment.skeletonAsset != skeleton.id || attachment.jointPath.empty()) return {};
    std::optional<std::uint32_t> result;
    for (const auto joint : skeleton.joints) {
        if (boneJointPath(skeleton, joint) != attachment.jointPath) continue;
        if (result) return {};
        result = joint;
    }
    return result;
}
}
