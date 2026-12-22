#pragma once
#include <Arc/Animation/Skeleton.h>
#include <memory>

namespace Arc::Rendering
{
struct EditorMeshGeometry;
// localBounds is before meshDelta. meshToWorld already contains the entity
// world transform AND meshDelta; never multiply the entity transform again.
struct MeshBoundsSnapshot final
{
    Core::Uuid model, mesh;
    Assets::ModelBounds localBounds;
    glm::mat4 meshToWorld{1};
    Assets::ModelBounds worldBounds;
    std::weak_ptr<const EditorMeshGeometry> geometry;
    bool skinned=false;
    std::vector<std::size_t> skippedPrimitives;
};

// Conservative AABB transform, also used by the renderer's query snapshots.
// Reject invalid/empty input and singular, perspective or overflowing mapping.
inline std::optional<Assets::ModelBounds> transformedMeshBounds(
    const Assets::ModelBounds& bounds, const glm::mat4& meshToWorld)
{
    if (!Animation::invertibleAffine(meshToWorld)) return {};
    for (int axis=0; axis<3; ++axis)
        if (!std::isfinite(bounds.minimum[axis]) || !std::isfinite(bounds.maximum[axis])
            || bounds.minimum[axis]>bounds.maximum[axis]) return {};
    Assets::ModelBounds result;
    result.minimum=glm::vec3(std::numeric_limits<float>::max());
    result.maximum=-result.minimum;
    for (int corner=0; corner<8; ++corner)
    {
        const auto point=glm::vec3(meshToWorld*glm::vec4(
            corner&1?bounds.maximum.x:bounds.minimum.x,
            corner&2?bounds.maximum.y:bounds.minimum.y,
            corner&4?bounds.maximum.z:bounds.minimum.z,1));
        for (int axis=0; axis<3; ++axis) if (!std::isfinite(point[axis])) return {};
        result.minimum=glm::min(result.minimum,point);
        result.maximum=glm::max(result.maximum,point);
    }
    return result;
}
}
