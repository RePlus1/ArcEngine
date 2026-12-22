#pragma once
#include <Arc/Animation/Skeleton.h>

namespace Arc::Animation {
// Model-root space, before the scene instance world transform. A4 attachments
// can multiply modelRootWorld * result * attachmentLocal, without bone entities.
inline std::optional<glm::mat4> jointModelTransform(const Skeleton& skeleton,
    const SkeletonPose& pose,std::uint32_t joint,std::string& error) {
    if(!valid(skeleton,error))return {};
    if(pose.skeleton!=skeleton.id||pose.revision!=skeletonRevision(skeleton)||pose.local.size()!=skeleton.nodes.size()||joint>=skeleton.joints.size()){
        error="Joint query uses a stale pose, missing joint or different skeleton";return {};
    }
    std::vector<glm::mat4> world(skeleton.nodes.size());
    for(std::size_t i=0;i<world.size();++i){if(!valid(pose.local[i])){error="Invalid joint pose TRS";return {};}const auto parent=skeleton.nodes[i].parent;world[i]=(parent<0?glm::mat4(1):world[parent])*matrix(pose.local[i]);if(!finite(world[i])){error="Joint world transform overflow";return {};}}
    error.clear();return world[skeleton.joints[joint]];
}
}
