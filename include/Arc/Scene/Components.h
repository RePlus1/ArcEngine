#pragma once
#include <Arc/Core/SpriteUv.h>
#include <Arc/Scene/Lighting.h>
#include <Arc/Scene/MaterialBinding.h>

#include <algorithm>

#include <Arc/Core/Uuid.h>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>
#include <glm/vec3.hpp>
#include <glm/gtc/quaternion.hpp>

#include <optional>
#include <vector>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <variant>
#include <bit>

namespace Arc::Scene
{
struct TransformComponent
{
    glm::vec3 translation{0.0F};
    glm::quat rotation{1.0F, 0.0F, 0.0F, 0.0F};
    glm::vec3 scale{1.0F};
    std::optional<Core::Uuid> parent;

    [[nodiscard]] bool planar() const { return std::abs(rotation.x) <= 1e-6F && std::abs(rotation.y) <= 1e-6F; }
    [[nodiscard]] float rotation2D() const { return rotation.z==0 && rotation.w>0 ? 0.0F : 2.0F * std::atan2(rotation.z, rotation.w); }
    void setRotation2D(float radians) { rotation = radians==0 ? glm::quat(1,0,0,0) : glm::angleAxis(radians, glm::vec3(0, 0, 1)); }
};

[[nodiscard]] inline bool finiteSpatialFloat(float value)
{
    return (std::bit_cast<std::uint32_t>(value)&0x7f800000U)!=0x7f800000U;
}

[[nodiscard]] inline bool validTransform(const TransformComponent& t)
{
    for (int i = 0; i < 3; ++i)
        if (!finiteSpatialFloat(t.translation[i]) || !finiteSpatialFloat(t.scale[i])) return false;
    for (int i = 0; i < 4; ++i) if (!finiteSpatialFloat(t.rotation[i])) return false;
    const float squared = glm::dot(t.rotation,t.rotation);
    return finiteSpatialFloat(squared) && squared >= 1e-12F;
}

inline glm::quat canonicalRotation(glm::quat q)
{
    // Avoid roundoff drift when reading already-normalized serialized rotations.
    const float squared=glm::dot(q,q);
    const float length = squared==1.0F ? 1.0F : std::sqrt(squared);
    if (std::abs(length - 1.0F) > 1e-7F) q /= length;
    if (q.w < 0 || (q.w == 0 && (q.x < 0 || (q.x == 0 && (q.y < 0 || (q.y == 0 && q.z < 0)))))) q = -q;
    return q;
}

struct CameraComponent
{
    float orthographicHeight = 10.0F;
    bool primary = false;
    glm::vec4 clearColor{0.125F, 0.145F, 0.17F, 1.0F};
    int projectionMode = 0; // 0 orthographic, 1 perspective
    float verticalFovRadians = 1.04719755F;
    float nearPlane = -1.0F;
    float farPlane = 1.0F;
};

[[nodiscard]] inline bool validCamera(const CameraComponent& c)
{
    return (c.projectionMode == 0 || c.projectionMode == 1)
        && std::isfinite(c.orthographicHeight) && c.orthographicHeight > 0
        && std::isfinite(c.verticalFovRadians) && c.verticalFovRadians > 0 && c.verticalFovRadians < 3.14159265F
        && std::isfinite(c.nearPlane) && std::isfinite(c.farPlane) && c.nearPlane < c.farPlane
        && (c.projectionMode == 0 || c.nearPlane > 0)
        && std::isfinite(c.clearColor.x) && std::isfinite(c.clearColor.y)
        && std::isfinite(c.clearColor.z) && std::isfinite(c.clearColor.w);
}

struct AnimatorComponent
{
    Core::Uuid animationAsset;
    int initialState=0;
    float speed=1;
    bool paused=false;
    int loopMode=0; // 0 clip default, 1 loop, 2 once
    Core::Uuid initialGraphState;
    std::map<std::string, bool> boolOverrides;
    std::map<std::string, double> numberOverrides;
    bool legacyGraphView = false; // In-memory bridge for the previous Inspector.
    bool operator==(const AnimatorComponent&) const = default;
};
inline bool validAnimator(const AnimatorComponent& c) {
    if (c.initialState < 0 || c.initialState >= 64 || !std::isfinite(c.speed) || c.speed < 0
        || c.speed > 100 || c.loopMode < 0 || c.loopMode > 2
        || c.boolOverrides.size() + c.numberOverrides.size() > 128) return false;
    for (const auto& [name, ignored] : c.boolOverrides)
        if (name.empty() || name.size() > 64 || c.numberOverrides.contains(name)) return false;
    for (const auto& [name, value] : c.numberOverrides)
        if (name.empty() || name.size() > 64 || !std::isfinite(value)) return false;
    return true;
}

struct SpriteComponent
{
    Core::Uuid textureAsset;
    glm::vec4 tint{1.0F, 1.0F, 1.0F, 1.0F};
    glm::vec2 size{1.0F, 1.0F};
    int layer = 0;
    int depthMode = 0; // 0 legacy layer, 1 world depth
    int alphaMode = 2; // 0 opaque, 1 alpha cutout, 2 transparent
    float alphaCutoff = 0.5F;
    bool doubleSided = true;
    bool billboard = false;
    glm::vec4 uvRect{0.0F,0.0F,1.0F,1.0F}; // Top-left {u0,v0,u1,v1}.
    MaterialBinding material;
    bool castShadows=false, receiveShadows=true;
    int billboardLock=0; // 0 camera plane, 1 world Y, 2 custom world axis
    glm::vec3 billboardAxis{0,1,0};
};

[[nodiscard]] inline bool validSprite(const SpriteComponent& s)
{
    const auto axisLength=glm::length(s.billboardAxis);
    return s.billboardLock>=0 && s.billboardLock<=2 && std::isfinite(axisLength) && axisLength>=.0001F
        && s.material.parameters.valid() && Core::validSpriteUv(s.uvRect) && s.depthMode >= 0 && s.depthMode <= 1 && s.alphaMode >= 0 && s.alphaMode <= 2
        && std::isfinite(s.alphaCutoff) && s.alphaCutoff >= 0 && s.alphaCutoff <= 1
        && std::isfinite(s.size.x) && std::isfinite(s.size.y) && s.size.x > 0 && s.size.y > 0
        && std::isfinite(s.tint.x) && std::isfinite(s.tint.y) && std::isfinite(s.tint.z) && std::isfinite(s.tint.w);
}

struct MeshRendererComponent final
{
    Core::Uuid meshAsset;
    std::vector<Core::Uuid> materials; // Per-primitive overrides; empty slots inherit imported materials.
    bool enabled=true;
    Core::Uuid skeletonOwner; // Scene entity UUID. Empty for unbound/ordinary meshes.
    std::map<std::size_t, MaterialOverrides> overrides;
    // Scene 21 applied one binding to every primitive, even before model import.
    MaterialBinding legacyDefault;
    MaterialBinding binding(std::size_t slot) const
    {
        MaterialBinding result = legacyDefault;
        if (slot < materials.size()) result.materialAsset = materials[slot];
        if (const auto found = overrides.find(slot); found != overrides.end())
            result.parameters = found->second;
        return result;
    }
    bool setBinding(std::size_t slot, const MaterialBinding& value)
    {
        if (slot >= 1024 || !value.parameters.valid()) return false;
        if (slot >= materials.size()) materials.resize(slot + 1, legacyDefault.materialAsset);
        materials[slot] = value.materialAsset;
        if (value.parameters.mask || legacyDefault.parameters.mask) overrides[slot] = value.parameters;
        else overrides.erase(slot);
        while (!materials.empty() && materials.back() == legacyDefault.materialAsset) materials.pop_back();
        return true;
    }
};
[[nodiscard]] inline bool validMeshRenderer(const MeshRendererComponent& mesh)
{
    if (mesh.materials.size()>1024 || !mesh.legacyDefault.parameters.valid()) return false;
    for (const auto& [slot, parameters] : mesh.overrides)
        if (slot >= 1024 || !parameters.valid()) return false;
    return true;
}

struct SkeletonComponent final
{
    Core::Uuid modelAsset;
    std::vector<Core::Uuid> skeletonAssets;
    bool operator==(const SkeletonComponent&) const = default;
};

[[nodiscard]] inline bool validSkeletonComponent(const SkeletonComponent& component)
{
    if (!component.modelAsset.isValid() || component.skeletonAssets.empty()
        || component.skeletonAssets.size() > 1024) return false;
    for (auto entry = component.skeletonAssets.begin(); entry != component.skeletonAssets.end(); ++entry)
        if (!entry->isValid() || std::find(component.skeletonAssets.begin(), entry, *entry) != entry)
            return false;
    return true;
}

// Compatibility value for existing editor code and the v19 reader. Scene stores
// only AnimatorComponent. Callers edit this value through the bridge command.
struct AnimationGraphComponent final
{
    Core::Uuid graphAsset, initialState;
    std::map<std::string, bool> booleans;
    std::map<std::string, double> numbers;
};
inline void applyLegacyAnimationGraph(AnimatorComponent& target, AnimationGraphComponent value)
{
    target.animationAsset = value.graphAsset;
    target.initialGraphState = value.initialState;
    target.boolOverrides = std::move(value.booleans);
    target.numberOverrides = std::move(value.numbers);
}
struct BoneAttachmentComponent final
{
    // Direct parent is the character owner. The path contains names from
    // skeleton root to joint, including intermediary nodes.
    Core::Uuid skeletonAsset;
    std::vector<std::string> jointPath;
    bool operator==(const BoneAttachmentComponent&) const = default;
};


[[nodiscard]] inline bool validBoneAttachmentComponent(const BoneAttachmentComponent& value)
{
    if (value.jointPath.size() > 1024 || (value.skeletonAsset.isValid() != !value.jointPath.empty())) return false;
    return std::ranges::all_of(value.jointPath, [](const std::string& name) { return name.size() <= 256; });
}

struct RigidBody2DComponent
{
    // 0 = static, 1 = kinematic, 2 = dynamic. Units: metres, seconds, radians.
    int bodyType = 2;
    glm::vec2 linearVelocity{0.0F};
    float gravityScale = 0.0F;
    float linearDamping = 0.0F;
    bool fixedRotation = true;
    bool bullet = false;
    bool operator==(const RigidBody2DComponent&) const = default;
};

// Initial Jolt lifecycle contract. Additional shapes and planar constraints belong
// to subsequent steps; neither component contains a native physics handle.
// Metres/seconds, fixed world Y-up. Transform is the controller anchor; no native handles.
struct CharacterControllerComponent
{
    float radius = 0.3F, halfHeight = 0.6F;
    float speed = 4, acceleration = 30, airControl = 0.25F;
    float jumpSpeed = 5, gravityScale = 1;
    float maxSlopeDegrees = 45, stepHeight = 0.3F, stickDistance = 0.25F;
    float maxPushForce = 100;
    int category = 1, mask = 65535;
    int mode = 0; // Spatial walking, or fixed vertical plane.
    glm::vec3 planeOrigin{0}, planeNormal{0,0,1}, planeAxis{1,0,0};
    glm::vec3 offset{0}; // Relative to the upright controller anchor; visual rotation is ignored.
    int shape = 0; // Capsule (legacy), Box.
    glm::vec3 size{0.6F,1.8F,0.6F}; // Box full extents.
    bool operator==(const CharacterControllerComponent&) const = default;
};
inline bool validCharacterController(const CharacterControllerComponent& c)
{
    auto range=[](float v,float lo,float hi){return std::isfinite(v)&&v>=lo&&v<=hi;};
    return range(c.radius,0.05F,10)&&range(c.halfHeight,0.01F,10)
        &&c.shape>=0&&c.shape<=1
        &&range(c.offset.x,-10000,10000)&&range(c.offset.y,-10000,10000)&&range(c.offset.z,-10000,10000)
        &&range(c.size.x,.01F,10000)&&range(c.size.y,.01F,10000)&&range(c.size.z,.01F,10000)
        &&range(c.speed,0,100)&&range(c.acceleration,0,1000)&&range(c.airControl,0,1)
        &&range(c.jumpSpeed,0,100)&&range(c.gravityScale,0,100)
        &&range(c.maxSlopeDegrees,1,89)&&range(c.stepHeight,0,2)&&range(c.stickDistance,0,2)
        &&range(c.maxPushForce,0,10000)&&c.category>0&&c.category<=65535&&c.mask>=0&&c.mask<=65535
        &&c.mode>=0&&c.mode<=1
        &&std::isfinite(c.planeOrigin.x)&&std::isfinite(c.planeOrigin.y)&&std::isfinite(c.planeOrigin.z)
        &&glm::all(glm::lessThanEqual(glm::abs(c.planeOrigin),glm::vec3(1e6F)))
        &&(c.planeNormal==glm::vec3(0,0,1)||c.planeNormal==glm::vec3(0,0,-1)
            ||c.planeNormal==glm::vec3(1,0,0)||c.planeNormal==glm::vec3(-1,0,0))
        &&c.planeAxis==glm::cross(glm::vec3(0,1,0),c.planeNormal);
}
struct RigidBody3DComponent
{
    int bodyType = 2; // static, kinematic, dynamic
    glm::vec3 linearVelocity{0};
    float gravityScale = 1;
    glm::vec3 angularVelocity{0};
    float linearDamping = 0, angularDamping = 0;
    bool continuous = false;
    bool planar = false;
    float planeDepth = 0;
    bool fixedRotation = false;
    bool operator==(const RigidBody3DComponent&) const = default;
};
struct Collider3DComponent
{
    glm::vec3 size{1}; // Explicit box, full extents in metres.
    glm::vec3 offset{0}; // Collider centre in entity-local coordinates, before entity scale/rotation.
    glm::vec3 rotation{0}; // Local XYZ Euler degrees; applied X, then Y, then Z about the collider centre.
    int shape = 0; // Box, Sphere, Capsule (Y), Convex, static triangle mesh.
    float radius = 0.5F, halfHeight = 0.5F;
    std::vector<glm::vec3> points;
    Core::Uuid meshAsset;
    float friction = 0.3F, restitution = 0, density = 1;
    bool trigger = false;
    int category = 1, mask = 65535;
    bool operator==(const Collider3DComponent&) const = default;
};
inline bool validRigidBody3D(const RigidBody3DComponent& v)
{
    return v.bodyType >= 0 && v.bodyType <= 2
        && std::isfinite(v.linearVelocity.x) && std::abs(v.linearVelocity.x) <= 1000
        && std::isfinite(v.linearVelocity.y) && std::abs(v.linearVelocity.y) <= 1000
        && std::isfinite(v.linearVelocity.z) && std::abs(v.linearVelocity.z) <= 1000
        && std::isfinite(v.gravityScale) && std::abs(v.gravityScale) <= 100
        && std::isfinite(v.angularVelocity.x) && std::abs(v.angularVelocity.x) <= 100
        && std::isfinite(v.angularVelocity.y) && std::abs(v.angularVelocity.y) <= 100
        && std::isfinite(v.angularVelocity.z) && std::abs(v.angularVelocity.z) <= 100
        && std::isfinite(v.linearDamping) && v.linearDamping >= 0 && v.linearDamping <= 100
        && std::isfinite(v.angularDamping) && v.angularDamping >= 0 && v.angularDamping <= 100
        && std::isfinite(v.planeDepth) && std::abs(v.planeDepth) <= 1e6F
        && (!v.planar || (v.linearVelocity.z == 0 && v.angularVelocity.x == 0 && v.angularVelocity.y == 0))
        && (!v.fixedRotation || v.angularVelocity == glm::vec3(0));
}
inline bool validCollider3D(const Collider3DComponent& v)
{
    if (!(std::isfinite(v.offset.x) && std::abs(v.offset.x)<=10000
        && std::isfinite(v.offset.y) && std::abs(v.offset.y)<=10000
        && std::isfinite(v.offset.z) && std::abs(v.offset.z)<=10000
        && std::isfinite(v.rotation.x) && std::isfinite(v.rotation.y) && std::isfinite(v.rotation.z)
        && std::isfinite(v.size.x) && v.size.x >= 0.01F && v.size.x <= 10000
        && std::isfinite(v.size.y) && v.size.y >= 0.01F && v.size.y <= 10000
        && std::isfinite(v.size.z) && v.size.z >= 0.01F && v.size.z <= 10000
        && v.shape >= 0 && v.shape <= 4
        && std::isfinite(v.radius) && v.radius >= 0.005F && v.radius <= 5000
        && std::isfinite(v.halfHeight) && v.halfHeight >= 0 && v.halfHeight <= 5000
        && std::isfinite(v.friction) && v.friction >= 0 && v.friction <= 1
        && std::isfinite(v.restitution) && v.restitution >= 0 && v.restitution <= 1
        && std::isfinite(v.density) && v.density > 0 && v.density <= 10000
        && v.category > 0 && v.category <= 65535 && v.mask >= 0 && v.mask <= 65535
        && v.points.size() <= 256)) return false;
    for (auto p : v.points) if (!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)
        ||glm::any(glm::greaterThan(glm::abs(p),glm::vec3(10000)))) return false;
    return (v.shape != 3 || v.points.size() >= 4) && (v.shape != 4 || v.meshAsset.isValid());
}

[[nodiscard]] inline glm::quat colliderLocalRotation(const Collider3DComponent& collider)
{
    if(collider.rotation==glm::vec3(0))return glm::quat(1,0,0,0);
    // Reduce degrees before trigonometry, retaining the original editor values.
    glm::vec3 wrapped;
    for(int axis=0;axis<3;++axis)wrapped[axis]=std::remainder(collider.rotation[axis],360.0F);
    return canonicalRotation(glm::quat(glm::radians(wrapped)));
}

struct BoxCollider2DComponent
{
    glm::vec2 size{1.0F};
    glm::vec2 offset{0.0F};
    float density = 1.0F;
    float friction = 0.3F;
    float restitution = 0.0F;
    bool trigger = false;
    int category = 1, mask = 65535;
    int shape = 0; // Box (legacy component ID), Circle, Capsule (local Y).
    float radius = 0.5F, halfHeight = 0.5F;
    bool operator==(const BoxCollider2DComponent&) const = default;
};

[[nodiscard]] inline bool validRigidBody2D(const RigidBody2DComponent& v)
{
    return v.bodyType >= 0 && v.bodyType <= 2
        && std::isfinite(v.linearVelocity.x) && std::isfinite(v.linearVelocity.y)
        && std::abs(v.linearVelocity.x) <= 1000 && std::abs(v.linearVelocity.y) <= 1000
        && std::isfinite(v.gravityScale) && std::abs(v.gravityScale) <= 100
        && std::isfinite(v.linearDamping) && v.linearDamping >= 0 && v.linearDamping <= 1000;
}
[[nodiscard]] inline bool validBoxCollider2D(const BoxCollider2DComponent& v)
{
    return std::isfinite(v.size.x) && std::isfinite(v.size.y)
        &&v.shape>=0&&v.shape<=2&&std::isfinite(v.radius)&&v.radius>=.005F&&v.radius<=5000
        &&std::isfinite(v.halfHeight)&&v.halfHeight>=0&&v.halfHeight<=5000
        && v.size.x >= 0.01F && v.size.y >= 0.01F && v.size.x <= 10000 && v.size.y <= 10000
        && std::isfinite(v.offset.x) && std::isfinite(v.offset.y)
        && std::abs(v.offset.x) <= 10000 && std::abs(v.offset.y) <= 10000
        && std::isfinite(v.density) && v.density > 0 && v.density <= 10000
        && std::isfinite(v.friction) && v.friction >= 0 && v.friction <= 1
        && std::isfinite(v.restitution) && v.restitution >= 0 && v.restitution <= 1
        && v.category > 0 && v.category <= 65535 && v.mask >= 0 && v.mask <= 65535;
}

struct EntityReference final
{
    Core::Uuid id;
    bool operator==(const EntityReference&) const = default;
};

using ScriptParameterValue = std::variant<
    bool,
    std::int64_t,
    double,
    std::string,
    glm::vec2,
    glm::vec3,
    Core::Uuid,
    EntityReference>;

// Deterministic migration identity in a separate namespace from entity UUIDs.
[[nodiscard]] inline Core::Uuid legacyScriptInstanceId(Core::Uuid entity)
{
    const Core::Uuid id(entity.high() ^ 0x7363726970742d31ULL, entity.low() ^ 0x696e7374616e6365ULL);
    return id.isValid() ? id : Core::Uuid(0x7363726970742d31ULL, 1);
}

// Serialized values (including unknown fields/types) survive missing definitions.
// Definitions and their executable adapters are owned by a project session.
struct DataComponentInstance
{
    Core::Uuid definition;
    std::string type;
    unsigned version = 1;
    std::string values = "{}";
    std::map<std::string, Core::Uuid, std::less<>> assetReferences;
    bool operator==(const DataComponentInstance&) const = default;
};

struct ScriptInstance
{
    Core::Uuid scriptAsset;
    bool enabled = true;
    std::map<std::string, ScriptParameterValue, std::less<>> parameters;
    Core::Uuid instanceId = Core::Uuid::generate();
    std::optional<DataComponentInstance> fields;
};

// The inherited slot is the legacy first instance. Additional instances run in
// vector order; duplicate assets are allowed and never share Lua state.
struct ScriptComponent : ScriptInstance
{
    std::vector<ScriptInstance> additional;

    friend void moveAssignForErase(ScriptComponent& target, ScriptComponent& source)
    {
        // MSVC can allocate a map sentinel when constructing an engaged optional.
        // Prepare that slot before moving any of the source data.
        if (!target.fields && source.fields) target.fields.emplace();
        static_assert(std::is_nothrow_move_assignable_v<DataComponentInstance>);
        if (source.fields) *target.fields = std::move(*source.fields);
        else target.fields.reset();
        target.scriptAsset = source.scriptAsset;
        target.enabled = source.enabled;
        target.parameters.swap(source.parameters);
        target.instanceId = source.instanceId;
        target.additional.swap(source.additional);
    }

    [[nodiscard]] ScriptInstance* find(Core::Uuid id)
    {
        if (instanceId == id) return this;
        for (auto& item : additional) if (item.instanceId == id) return &item;
        return nullptr;
    }
    [[nodiscard]] const ScriptInstance* find(Core::Uuid id) const
    { return const_cast<ScriptComponent*>(this)->find(id); }
    auto instances() { std::vector<ScriptInstance*> out{this}; for(auto& s:additional)out.push_back(&s); return out; }
    auto instances() const { std::vector<const ScriptInstance*> out{this}; for(auto& s:additional)out.push_back(&s); return out; }
};


struct DataComponents
{
    std::map<std::string, DataComponentInstance, std::less<>> instances;
};
}
