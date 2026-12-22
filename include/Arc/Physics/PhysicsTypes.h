#pragma once
#include <Arc/Core/Uuid.h>
#include <Arc/Scene/PhysicsSettings.h>
#include <Arc/Scene/Components.h>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Arc::Physics
{
enum class CharacterGroundState { Grounded, Steep, Unsupported, InAir };
struct CharacterState final
{
    glm::vec3 velocity{0}, groundNormal{0,1,0}, groundVelocity{0};
    Core::Uuid groundEntity;
    CharacterGroundState ground = CharacterGroundState::InAir;
    bool jumped = false, landed = false;
    int mode = 0;
};
struct TriangleMesh final
{
    unsigned version = 1;
    Core::Uuid id;
    std::vector<glm::vec3> vertices;
    std::vector<std::uint32_t> indices;
};
using MeshProvider = std::function<std::shared_ptr<const TriangleMesh>(Core::Uuid, std::string&)>;
struct ConvexHullOptions final
{
    unsigned maxVertices=256; // Native Collider3D / Jolt budget: 4..256.
    float tolerance=1e-4F; // Local metres; approximation may exceed this at the budget.
};
struct ConvexHullReport final
{
    std::size_t inputVertices=0,outputVertices=0; // Unique input and final hull vertex counts.
    float tolerance=0,maxError=0; // Maximum input-point distance outside the generated hull.
    bool vertexLimitReached=false;
};
// Up to 65536 input points. Uses Jolt's native budget approximation; the result
// can lie inside the exact hull. Coplanar/degenerate input is rejected.
[[nodiscard]] std::optional<TriangleMesh> convexHullGeometry(
    const std::vector<glm::vec3>& points,std::string& error,
    const ConvexHullOptions& options={},ConvexHullReport* report=nullptr);
struct QueryFilter final
{
    int mask = 65535;
    bool includeSensors = true;
    Core::Uuid ignore;
};
struct QueryHit final
{
    Core::Uuid entity;
    glm::vec3 position{0}, normal{0};
    float fraction = 0;
    Scene::PhysicsBackend backend = Scene::PhysicsBackend::Box2D;
    Core::Uuid session;
    Core::Uuid collider; // Hit leaf entity; entity remains the owning rigid body.
};
struct DebugLine final {
    glm::vec3 from, to;
    glm::vec4 color;
    Scene::PhysicsBackend backend=Scene::PhysicsBackend::Box2D;
    Core::Uuid colliderOwner{}; // Empty for unrelated editor guides.
};
inline constexpr glm::vec4 colliderDebugColor{.2F,1,.4F,1};
inline constexpr glm::vec4 triggerDebugColor{1,.7F,0,1};
inline constexpr float characterPadding=.02F; // Same native skin in preview and CharacterVirtual.
inline void appendCharacterDebugLines(std::vector<DebugLine>& lines,glm::vec3 p,
    const Scene::CharacterControllerComponent& c,const CharacterState& state={},Core::Uuid owner={})
{
    if(!Scene::validCharacterController(c))return;
    const auto anchor=p;p+=c.offset+glm::vec3(0,characterPadding,0);
    const auto color=colliderDebugColor;
    auto line=[&](glm::vec3 a,glm::vec3 b,glm::vec4 tint){lines.push_back({a,b,tint,Scene::PhysicsBackend::Jolt,owner});};
    constexpr float pi=3.14159265359F;
    if(c.shape==1) {
        glm::vec3 corners[8];for(int i=0;i<8;++i)corners[i]=p+c.size*.5F*glm::vec3(i&1?1:-1,i&2?1:-1,i&4?1:-1);
        for(int i=0;i<8;++i)for(int axis=0;axis<3;++axis)if(!(i&(1<<axis)))line(corners[i],corners[i|(1<<axis)],color);
    }else {
    for(int i=0;i<16;++i) {
        const float a=2*pi*i/16,b=2*pi*(i+1)/16;
        for(float y:{-c.halfHeight,c.halfHeight})
            line(p+glm::vec3(c.radius*std::cos(a),y,c.radius*std::sin(a)),p+glm::vec3(c.radius*std::cos(b),y,c.radius*std::sin(b)),color);
        const float t=pi*i/16,u=pi*(i+1)/16;
        for(float sign:{-1.0F,1.0F})for(int axis:{0,2}) {
            glm::vec3 from(0,sign*(c.halfHeight+c.radius*std::sin(t)),0),to(0,sign*(c.halfHeight+c.radius*std::sin(u)),0);
            from[axis]=c.radius*std::cos(t);to[axis]=c.radius*std::cos(u);line(p+from,p+to,color);
        }
    }
    for(glm::vec3 radial:{glm::vec3(c.radius,0,0),glm::vec3(-c.radius,0,0),glm::vec3(0,0,c.radius),glm::vec3(0,0,-c.radius)})
        line(p+radial+glm::vec3(0,c.halfHeight,0),p+radial-glm::vec3(0,c.halfHeight,0),color);
    }
    const auto foot=p-glm::vec3(0,c.shape==1?c.size.y*.5F:c.halfHeight+c.radius,0);
    line(foot,foot-glm::vec3(0,c.stickDistance,0),{0.8F,0.8F,0.8F,1});
    if(state.ground==CharacterGroundState::Grounded||state.ground==CharacterGroundState::Steep)
        line(foot,foot+state.groundNormal*0.7F,{1,1,1,1});
    line(p,p+state.velocity*0.2F,{0.8F,0.4F,1,1});
    if(c.mode==1) {
        const auto centre=anchor-c.planeNormal*glm::dot(anchor-c.planeOrigin,c.planeNormal);
        line(centre-c.planeAxis*2.0F,centre+c.planeAxis*2.0F,{0.2F,0.8F,1,1});
        line(centre-glm::vec3(0,2,0),centre+glm::vec3(0,2,0),{0.2F,0.8F,1,1});
    }
}
struct Capabilities final
{
    bool planar = false, spatial = false, staticMesh = false, raycast = true, pointQuery = true;
    bool joints = false, characterController = false;
};
inline bool finiteVector(glm::vec3 v)
{ return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
}
