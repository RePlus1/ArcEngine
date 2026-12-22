#pragma once
#include <Arc/Assets/ModelContract.h>
#include <Arc/Core/Uuid.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <array>
#include <bit>
#include <cmath>
#include <memory>
#include <optional>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace Arc::Animation
{
inline constexpr std::size_t MaxSkinJoints=516, MaxSkeletonNodes=1024;
inline constexpr std::size_t MaxSkinnedVertices=1000000;
struct JointTransform {
    glm::vec3 translation{0};glm::quat rotation{1,0,0,0};glm::vec3 scale{1};
};
struct SkeletonNode {std::string name;int parent=-1;JointTransform rest;};
struct Skeleton {
    Core::Uuid id;std::vector<SkeletonNode> nodes;
    std::vector<std::uint32_t> joints;std::vector<glm::mat4> inverseBind;
};
struct SkinInfluence {std::array<std::uint16_t,4> joints{};glm::vec4 weights{1,0,0,0};};
struct SkinnedMesh {
    Core::Uuid id,mesh,skeleton;std::uint32_t meshNode=0;
    std::vector<SkinInfluence> influences;
    std::vector<Assets::ModelBounds> jointBounds;
    std::vector<bool> jointUsed;
};
enum class ChannelPath {Translation,Rotation,Scale};
enum class Interpolation {Step,Linear,CubicSpline};
struct AnimationChannel {
    std::uint32_t node=0;ChannelPath path=ChannelPath::Translation;
    Interpolation interpolation=Interpolation::Linear;
    std::vector<float> times;
    // CubicSpline: in tangent, value, out tangent per key. No A2 playback.
    std::vector<glm::vec4> values;
};
struct AnimationClip {
    Core::Uuid id;std::string name;float duration=0;
    std::vector<Core::Uuid> skeletons;std::vector<AnimationChannel> channels;
};
inline bool finite(const glm::mat4& m) {for(int c=0;c<4;++c)for(int r=0;r<4;++r)if(!std::isfinite(m[c][r]))return false;return true;}
inline bool affine(const glm::mat4& m) {return finite(m)&&std::abs(m[0][3])<1e-6F&&std::abs(m[1][3])<1e-6F&&std::abs(m[2][3])<1e-6F&&std::abs(m[3][3]-1)<1e-6F;}
inline bool invertibleAffine(const glm::mat4& m) {
    if(!affine(m))return false;
    glm::dmat3 basis;
    for(int c=0;c<3;++c){auto axis=glm::dvec3(m[c]);const auto length=glm::length(axis);if(!std::isfinite(length)||length<=0)return false;basis[c]=axis/length;}
    const auto determinant=glm::determinant(basis);
    return std::isfinite(determinant)&&std::abs(determinant)>1e-6;
}
inline glm::mat4 matrix(const JointTransform& t) {return glm::translate(glm::mat4(1),t.translation)*glm::mat4_cast(t.rotation)*glm::scale(glm::mat4(1),t.scale);}
inline bool valid(const JointTransform& t) {
    for(int i=0;i<3;++i)if(!std::isfinite(t.translation[i])||!std::isfinite(t.scale[i])||std::abs(t.scale[i])<1e-6F)return false;
    for(int i=0;i<4;++i)if(!std::isfinite(t.rotation[i]))return false;
    return std::abs(glm::dot(t.rotation,t.rotation)-1)<1e-4F;
}
inline bool valid(const Skeleton& s,std::string& error) {
    auto fail=[&](const char* m){error=m;return false;};
    if(!s.id.isValid()||s.nodes.empty()||s.nodes.size()>MaxSkeletonNodes||s.joints.empty()||s.joints.size()>MaxSkinJoints||s.inverseBind.size()!=s.joints.size())return fail("Skeleton exceeds node/joint limits or has incomplete inverse binds");
    for(std::size_t i=0;i<s.nodes.size();++i)if(s.nodes[i].parent< -1||(s.nodes[i].parent>=0&&std::size_t(s.nodes[i].parent)>=i)||!valid(s.nodes[i].rest))return fail("Invalid skeleton hierarchy or reference TRS");
    std::array<bool, MaxSkeletonNodes> seen{};
    for (std::size_t i = 0; i < s.joints.size(); ++i)
    {
        const auto node = s.joints[i];
        if (node >= s.nodes.size() || !invertibleAffine(s.inverseBind[i])) return fail("Invalid joint index or inverse bind matrix");
        if (seen[node]) return fail("Duplicate skeleton joint");
        seen[node] = true;
    }
    error.clear();return true;
}
// Fingerprint includes topology, reference TRS and inverse binds. Old instance
// data cannot silently bind to a changed skeleton after a reimport.
inline std::uint64_t skeletonRevision(const Skeleton& s) {
    if(s.inverseBind.size()!=s.joints.size())return 0;
    std::uint64_t hash=14695981039346656037ULL;
    auto word=[&](std::uint32_t n){for(int i=0;i<4;++i){hash^=(n>>(8*i))&255;hash*=1099511628211ULL;}};
    word(static_cast<std::uint32_t>(s.nodes.size()));
    for(const auto& n:s.nodes){word(static_cast<std::uint32_t>(n.parent));for(unsigned char ch:n.name){hash^=ch;hash*=1099511628211ULL;}word(0);auto m=matrix(n.rest);for(int c=0;c<4;++c)for(int r=0;r<4;++r)word(std::bit_cast<std::uint32_t>(m[c][r]));}
    for(std::size_t j=0;j<s.joints.size();++j){word(s.joints[j]);for(int c=0;c<4;++c)for(int r=0;r<4;++r)word(std::bit_cast<std::uint32_t>(s.inverseBind[j][c][r]));}return hash;
}
struct SkeletonPose {
    Core::Uuid skeleton;std::uint64_t revision=0;
    std::vector<JointTransform> local;
};
inline SkeletonPose referencePose(const Skeleton& s) {SkeletonPose p{s.id,skeletonRevision(s),{}};for(const auto& node:s.nodes)p.local.push_back(node.rest);return p;}
struct SkinningPalette {
    glm::mat4 meshDelta{1};std::vector<glm::mat4> positions,normals;
    Assets::ModelBounds bounds;
};
class EvaluatedSkinPose final
{
public:
    [[nodiscard]] static std::optional<EvaluatedSkinPose> build(
        const Skeleton& skeleton, const SkeletonPose& pose, std::string& error)
    {
        if (!valid(skeleton, error)) return {};
        if (pose.skeleton != skeleton.id || pose.revision != skeletonRevision(skeleton)
            || pose.local.size() != skeleton.nodes.size()) {
            error = "Skin pose is stale or belongs to another skeleton";
            return {};
        }
        EvaluatedSkinPose result;
        result.skeleton_ = skeleton.id;
        result.revision_ = pose.revision;
        result.world_.resize(skeleton.nodes.size());
        result.rest_.resize(skeleton.nodes.size());
        for (std::size_t node = 0; node < skeleton.nodes.size(); ++node) {
            if (!valid(pose.local[node])) {
                error = "Invalid pose TRS";
                return {};
            }
            const auto parent = skeleton.nodes[node].parent;
            result.world_[node] = (parent < 0 ? glm::mat4(1) : result.world_[parent]) * matrix(pose.local[node]);
            result.rest_[node] = (parent < 0 ? glm::mat4(1) : result.rest_[parent]) * matrix(skeleton.nodes[node].rest);
            if (!invertibleAffine(result.world_[node]) || !invertibleAffine(result.rest_[node])) {
                error = "Singular or overflowing skeleton world transform";
                return {};
            }
        }
        result.joints_ = skeleton.joints;
        result.inverseBind_ = skeleton.inverseBind;
        return result;
    }

    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }
    [[nodiscard]] const std::vector<glm::mat4>& modelTransforms() const noexcept { return world_; }

    bool palette(const SkinnedMesh& mesh, SkinningPalette& out, std::string& error) const
    {
        const auto fail = [&](const char* message) { error = message; return false; };
        if (mesh.skeleton != skeleton_ || mesh.meshNode >= world_.size())
            return fail("Skin binding is incompatible with evaluated pose");
        if (mesh.jointBounds.size() != joints_.size() || mesh.jointUsed.size() != joints_.size())
            return fail("Skin joint bounds are incomplete");

        SkinningPalette next;
        const auto invMesh = glm::inverse(world_[mesh.meshNode]);
        next.meshDelta = glm::inverse(rest_[mesh.meshNode]) * world_[mesh.meshNode];
        next.bounds.minimum = glm::vec3(std::numeric_limits<float>::max());
        next.bounds.maximum = -next.bounds.minimum;
        next.positions.reserve(joints_.size());
        next.normals.reserve(joints_.size());
        bool weighted = false;
        for (std::size_t i = 0; i < joints_.size(); ++i)
        {
            const auto transform = invMesh * world_[joints_[i]] * inverseBind_[i];
            if (!invertibleAffine(transform)) return fail("Invalid skin matrix");
            next.positions.push_back(transform);
            next.normals.push_back(glm::transpose(glm::inverse(transform)));
            if (!mesh.jointUsed[i]) continue;
            weighted = true;
            const auto& bounds = mesh.jointBounds[i];
            for (int corner = 0; corner < 8; ++corner)
            {
                const auto point = glm::vec3(transform * glm::vec4(
                    corner & 1 ? bounds.maximum.x : bounds.minimum.x,
                    corner & 2 ? bounds.maximum.y : bounds.minimum.y,
                    corner & 4 ? bounds.maximum.z : bounds.minimum.z, 1));
                if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z))
                    return fail("Skin bounds overflow");
                next.bounds.minimum = glm::min(next.bounds.minimum, point);
                next.bounds.maximum = glm::max(next.bounds.maximum, point);
            }
        }
        if (!weighted) return fail("Skin has no weighted vertices");
        out = std::move(next);
        error.clear();
        return true;
    }

private:
    EvaluatedSkinPose() = default;
    Core::Uuid skeleton_;
    std::uint64_t revision_ = 0;
    std::vector<glm::mat4> world_, rest_, inverseBind_;
    std::vector<std::uint32_t> joints_;
};

inline bool skinningPalette(const Skeleton& skeleton, const SkinnedMesh& binding,
    const SkeletonPose& pose, SkinningPalette& out, std::string& error)
{
    const auto evaluated = EvaluatedSkinPose::build(skeleton, pose, error);
    return evaluated && evaluated->palette(binding, out, error);
}
// CPU reference for the GPU vertex shader; joints index the palette, not nodes.
inline std::optional<Assets::ModelVertex> skinVertex(const Assets::ModelVertex& v,const SkinInfluence& weights,const SkinningPalette& palette,const glm::mat4& world=glm::mat4(1)) {
    glm::vec4 p(0),n(0);float total=0;
    for(int i=0;i<4;++i){const auto j=weights.joints[i];const auto w=weights.weights[i];if(!std::isfinite(w)||w<0||j>=palette.positions.size()||j>=palette.normals.size())return {};total+=w;p+=(palette.positions[j]*glm::vec4(v.position,1))*w;n+=(palette.normals[j]*glm::vec4(v.normal,0))*w;}
    if(std::abs(total-1)>1e-4F||!invertibleAffine(world))return {};
    Assets::ModelVertex out=v;out.position=glm::vec3(world*p);for(int axis=0;axis<3;++axis)if(!std::isfinite(out.position[axis]))return {};auto normal=glm::mat3(glm::transpose(glm::inverse(world)))*glm::vec3(n);const auto length=glm::length(normal);if(!std::isfinite(length)||length<1e-8F)return {};out.normal=normal/length;return out;
}
// Prepared preview data owns its palette and the binding metadata that affects
// it. A renderer can reject stale data after upload without re-evaluating bones.
class PreparedSkinPalette final
{
public:
    static std::shared_ptr<const PreparedSkinPalette> build(const EvaluatedSkinPose& pose,
        const SkinnedMesh& binding, std::string& error)
    {
        auto result = std::shared_ptr<PreparedSkinPalette>(new PreparedSkinPalette);
        if (!pose.palette(binding, result->palette_, error)) return {};
        result->binding_ = binding.id;
        result->skeleton_ = binding.skeleton;
        result->revision_ = pose.revision();
        result->meshNode_ = binding.meshNode;
        result->used_ = binding.jointUsed;
        result->bounds_ = binding.jointBounds;
        return result;
    }

    bool matches(const SkinnedMesh& binding, std::uint64_t revision) const
    {
        if (binding_ != binding.id || skeleton_ != binding.skeleton || revision_ != revision
            || meshNode_ != binding.meshNode || used_ != binding.jointUsed || bounds_.size() != binding.jointBounds.size())
            return false;
        for (std::size_t i = 0; i < bounds_.size(); ++i)
            if (bounds_[i].minimum != binding.jointBounds[i].minimum || bounds_[i].maximum != binding.jointBounds[i].maximum)
                return false;
        return true;
    }

    const SkinningPalette& palette() const noexcept { return palette_; }

private:
    PreparedSkinPalette() = default;
    Core::Uuid binding_, skeleton_;
    std::uint64_t revision_ = 0;
    std::uint32_t meshNode_ = 0;
    std::vector<bool> used_;
    std::vector<Assets::ModelBounds> bounds_;
    SkinningPalette palette_;
};

// Passed per render call. Prepared data takes precedence over a raw pose.
// No global entity-keyed cache is shared by edit and play scenes.
struct SkinPoseOverride
{
    Core::Uuid entity;
    std::shared_ptr<const SkeletonPose> pose;
    std::shared_ptr<const PreparedSkinPalette> prepared;
    Core::Uuid owner;
};
}
