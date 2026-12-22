#pragma once

#include <Arc/Physics/Collider2DGeometry.h>
#include <Arc/Physics/PhysicsTypes.h>
#include <Arc/Renderer/Renderer.h>
#include <Arc/Scene/Components.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scene/TransformGizmo.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace Arc::Editor
{

enum class ColliderEditTarget
{
    None = 0,
    Collider3D,
    BoxCollider2D,
    CharacterController,
};

namespace PlatformColliderEditHandles
{

enum class HandleKind
{
    None = -1,
    BoxEdge,       // axis 0..2, sign -1/+1 (2D BoxCollider2D or 2D/3D CharacterController Box)
    CircleRadius,  // axis 0..1, sign -1/+1 (2D BoxCollider2D Circle)
    CapsuleTip,    // axis 1, sign -1/+1 (2D BoxCollider2D Capsule or CharacterController Capsule)
    CapsuleRadius, // axis 0 or 2, sign -1/+1 (2D BoxCollider2D Capsule or CharacterController Capsule)
    OffsetAxis,    // axis 0..2 (translate offset along axis)
    OffsetCenter,  // 2D free XY offset drag at center diamond
};

struct Handle final
{
    int id = -1;
    HandleKind kind = HandleKind::None;
    int axis = 0;      // 0=X, 1=Y, 2=Z
    float sign = 1.0F; // -1 or +1
    glm::vec3 worldPos{0.0F};
    glm::vec3 worldOrigin{0.0F};
    glm::vec3 worldAxis{1.0F, 0.0F, 0.0F};
    float localAxisScale = 1.0F;
    glm::vec4 color{1.00F, 0.63F, 0.00F, 1.0F};
};

[[nodiscard]] inline glm::vec4 axisColor(const int axis) noexcept
{
    if (axis == 0)
        return {0.90F, 0.22F, 0.21F, 1.0F}; // #E53935
    if (axis == 1)
        return {0.26F, 0.63F, 0.28F, 1.0F}; // #43A047
    return {0.12F, 0.53F, 0.90F, 1.0F};     // #1E88E5
}

[[nodiscard]] inline glm::vec4 resizeHandleColor() noexcept
{
    return {1.00F, 0.63F, 0.00F, 1.0F}; // #FFA000
}

[[nodiscard]] inline glm::vec3 characterColliderCenter(
    const glm::vec3& anchor,
    const Scene::CharacterControllerComponent& col) noexcept
{
    return anchor + col.offset + glm::vec3(0.0F, Physics::characterPadding, 0.0F);
}

[[nodiscard]] inline std::vector<Handle> buildBoxCollider2DHandles(
    const glm::mat4& entityWorld,
    const Scene::BoxCollider2DComponent& col,
    const float viewHeight,
    std::string& outError)
{
    outError.clear();
    std::vector<Handle> handles;
    const float gizmoLen = std::clamp(viewHeight * 0.14F, 0.08F, 200.0F);
    const float visualZ = entityWorld[3].z;

    const glm::vec2 wx(entityWorld[0].x, entityWorld[0].y);
    const glm::vec2 wy(entityWorld[1].x, entityWorld[1].y);
    const float sx = glm::length(wx);
    const float sy = glm::length(wy);
    if (!std::isfinite(sx) || !std::isfinite(sy) || sx <= 1e-6F || sy <= 1e-6F)
    {
        outError = "Non-finite or degenerate BoxCollider2D transform";
        return handles;
    }
    const glm::vec2 dirX = wx / sx;
    const glm::vec2 dirY = wy / sy;

    int nextId = 0;
    glm::vec3 center(0.0F);

    if (col.shape == 0)
    {
        const glm::vec4 c4 = entityWorld * glm::vec4(col.offset, 0.0F, 1.0F);
        center = glm::vec3(c4.x, c4.y, visualZ);
        const glm::vec2 half = col.size * 0.5F;
        for (int axis = 0; axis < 2; ++axis)
        {
            const glm::vec2 dir = (axis == 0) ? dirX : dirY;
            const float scale = (axis == 0) ? sx : sy;
            for (const float sign : {-1.0F, 1.0F})
            {
                glm::vec2 localPt = col.offset;
                localPt[axis] += sign * half[axis];
                const glm::vec4 wp4 = entityWorld * glm::vec4(localPt, 0.0F, 1.0F);
                Handle h;
                h.id = nextId++;
                h.kind = HandleKind::BoxEdge;
                h.axis = axis;
                h.sign = sign;
                h.worldOrigin = center;
                h.worldPos = glm::vec3(wp4.x, wp4.y, visualZ);
                h.worldAxis = glm::vec3(dir, 0.0F);
                h.localAxisScale = scale;
                h.color = resizeHandleColor();
                handles.push_back(h);
            }
        }
    }
    else if (col.shape == 1 || col.shape == 2)
    {
        const auto geom = Physics::roundCollider2DGeometry(col, entityWorld, outError);
        if (!geom.has_value())
            return handles;
        center = glm::vec3(geom->centre, visualZ);

        if (col.shape == 1)
        {
            for (int axis = 0; axis < 2; ++axis)
            {
                const glm::vec2 dir = (axis == 0) ? dirX : dirY;
                for (const float sign : {-1.0F, 1.0F})
                {
                    Handle h;
                    h.id = nextId++;
                    h.kind = HandleKind::CircleRadius;
                    h.axis = axis;
                    h.sign = sign;
                    h.worldOrigin = center;
                    h.worldPos = glm::vec3(geom->centre + dir * (sign * geom->radius), visualZ);
                    h.worldAxis = glm::vec3(dir, 0.0F);
                    h.localAxisScale = sx;
                    h.color = resizeHandleColor();
                    handles.push_back(h);
                }
            }
        }
        else
        {
            // Capsule: top/bottom tips along local Y, waist radius along local X.
            for (const float sign : {-1.0F, 1.0F})
            {
                const glm::vec2 endpoint = (sign > 0.0F) ? geom->point2 : geom->point1;
                Handle h;
                h.id = nextId++;
                h.kind = HandleKind::CapsuleTip;
                h.axis = 1;
                h.sign = sign;
                h.worldOrigin = center;
                h.worldPos = glm::vec3(endpoint + dirY * (sign * geom->radius), visualZ);
                h.worldAxis = glm::vec3(dirY, 0.0F);
                h.localAxisScale = sy;
                h.color = resizeHandleColor();
                handles.push_back(h);
            }
            for (const float sign : {-1.0F, 1.0F})
            {
                Handle h;
                h.id = nextId++;
                h.kind = HandleKind::CapsuleRadius;
                h.axis = 0;
                h.sign = sign;
                h.worldOrigin = center;
                h.worldPos = glm::vec3(geom->centre + dirX * (sign * geom->radius), visualZ);
                h.worldAxis = glm::vec3(dirX, 0.0F);
                h.localAxisScale = sx;
                h.color = resizeHandleColor();
                handles.push_back(h);
            }
        }
    }

    // Offset X / Y axes along entity local XY
    for (int axis = 0; axis < 2; ++axis)
    {
        const glm::vec2 dir = (axis == 0) ? dirX : dirY;
        const float scale = (axis == 0) ? sx : sy;
        Handle h;
        h.id = nextId++;
        h.kind = HandleKind::OffsetAxis;
        h.axis = axis;
        h.sign = 1.0F;
        h.worldOrigin = center;
        h.worldPos = center + glm::vec3(dir * (gizmoLen * 0.92F), 0.0F);
        h.worldAxis = glm::vec3(dir, 0.0F);
        h.localAxisScale = scale;
        h.color = axisColor(axis);
        handles.push_back(h);
    }

    // Center diamond for free 2D XY offset dragging
    {
        Handle h;
        h.id = nextId++;
        h.kind = HandleKind::OffsetCenter;
        h.axis = 0;
        h.sign = 1.0F;
        h.worldOrigin = center;
        h.worldPos = center;
        h.worldAxis = glm::vec3(dirX, 0.0F);
        h.localAxisScale = sx;
        h.color = resizeHandleColor();
        handles.push_back(h);
    }

    return handles;
}

[[nodiscard]] inline std::vector<Handle> buildCharacterControllerHandles(
    const glm::vec3& anchor,
    const Scene::CharacterControllerComponent& col,
    const glm::vec3 cameraEye,
    const std::optional<float> orthographicHeight,
    const bool is2DViewport)
{
    std::vector<Handle> handles;
    const glm::vec3 center = characterColliderCenter(anchor, col);
    float gizmoLen = is2DViewport && orthographicHeight.has_value()
        ? std::clamp(*orthographicHeight * 0.14F, 0.08F, 200.0F)
        : Scene::gizmoLength(center, cameraEye, orthographicHeight);
    if (!std::isfinite(gizmoLen) || gizmoLen <= 1e-4F)
        gizmoLen = 0.5F;

    int nextId = 0;
    const auto axisDir = [](const int axis) -> glm::vec3 {
        glm::vec3 d(0.0F);
        d[axis] = 1.0F;
        return d;
    };

    if (col.shape == 0)
    {
        // Upright world Y-up Capsule: top/bottom tips + waist radius
        for (const float sign : {-1.0F, 1.0F})
        {
            Handle h;
            h.id = nextId++;
            h.kind = HandleKind::CapsuleTip;
            h.axis = 1;
            h.sign = sign;
            h.worldOrigin = center;
            h.worldPos = center + glm::vec3(0.0F, sign * (col.halfHeight + col.radius), 0.0F);
            h.worldAxis = glm::vec3(0.0F, 1.0F, 0.0F);
            h.localAxisScale = 1.0F;
            h.color = resizeHandleColor();
            handles.push_back(h);
        }
        const int waistAxesCount = is2DViewport ? 1 : 2;
        const int waistAxes[2] = {0, 2};
        for (int i = 0; i < waistAxesCount; ++i)
        {
            const int axis = waistAxes[i];
            const glm::vec3 dir = axisDir(axis);
            for (const float sign : {-1.0F, 1.0F})
            {
                Handle h;
                h.id = nextId++;
                h.kind = HandleKind::CapsuleRadius;
                h.axis = axis;
                h.sign = sign;
                h.worldOrigin = center;
                h.worldPos = center + dir * (sign * col.radius);
                h.worldAxis = dir;
                h.localAxisScale = 1.0F;
                h.color = resizeHandleColor();
                handles.push_back(h);
            }
        }
    }
    else if (col.shape == 1)
    {
        // Upright world Y-up Box: 6 faces in 3D, 4 edges (X/Y) in 2D
        const int axisCount = is2DViewport ? 2 : 3;
        const glm::vec3 half = col.size * 0.5F;
        for (int axis = 0; axis < axisCount; ++axis)
        {
            const glm::vec3 dir = axisDir(axis);
            for (const float sign : {-1.0F, 1.0F})
            {
                Handle h;
                h.id = nextId++;
                h.kind = HandleKind::BoxEdge;
                h.axis = axis;
                h.sign = sign;
                h.worldOrigin = center;
                h.worldPos = center + dir * (sign * half[axis]);
                h.worldAxis = dir;
                h.localAxisScale = 1.0F;
                h.color = resizeHandleColor();
                handles.push_back(h);
            }
        }
    }

    // Offset axes (X/Y in 2D, X/Y/Z in 3D)
    const int offsetAxes = is2DViewport ? 2 : 3;
    for (int axis = 0; axis < offsetAxes; ++axis)
    {
        const glm::vec3 dir = axisDir(axis);
        Handle h;
        h.id = nextId++;
        h.kind = HandleKind::OffsetAxis;
        h.axis = axis;
        h.sign = 1.0F;
        h.worldOrigin = center;
        h.worldPos = center + dir * (gizmoLen * 0.92F);
        h.worldAxis = dir;
        h.localAxisScale = 1.0F;
        h.color = axisColor(axis);
        handles.push_back(h);
    }

    if (is2DViewport)
    {
        Handle h;
        h.id = nextId++;
        h.kind = HandleKind::OffsetCenter;
        h.axis = 0;
        h.sign = 1.0F;
        h.worldOrigin = center;
        h.worldPos = center;
        h.worldAxis = glm::vec3(1.0F, 0.0F, 0.0F);
        h.localAxisScale = 1.0F;
        h.color = resizeHandleColor();
        handles.push_back(h);
    }

    return handles;
}

[[nodiscard]] inline std::optional<glm::vec2> projectPoint(
    const glm::vec3& world,
    const glm::mat4& viewProj,
    const float viewportWidth,
    const float viewportHeight)
{
    const glm::vec4 clip = viewProj * glm::vec4(world, 1.0F);
    if (!std::isfinite(clip.w) || std::abs(clip.w) <= 1e-6F)
        return std::nullopt;
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    if (!std::isfinite(ndc.x) || !std::isfinite(ndc.y))
        return std::nullopt;
    return glm::vec2(
        (ndc.x * 0.5F + 0.5F) * viewportWidth,
        (0.5F - ndc.y * 0.5F) * viewportHeight);
}

[[nodiscard]] inline float distancePointToSegment2D(
    const glm::vec2 p,
    const glm::vec2 a,
    const glm::vec2 b)
{
    const glm::vec2 ab = b - a;
    const float denom = glm::dot(ab, ab);
    const float t = denom > 1e-6F ? std::clamp(glm::dot(p - a, ab) / denom, 0.0F, 1.0F) : 0.0F;
    return glm::distance(p, a + ab * t);
}

[[nodiscard]] inline std::optional<Handle> pickHandle(
    const std::vector<Handle>& handles,
    const glm::vec2 pointerPx,
    const glm::mat4& viewProj,
    const float viewportWidth,
    const float viewportHeight)
{
    const Handle* best = nullptr;
    float bestScore = 16.0F;
    for (const auto& h : handles)
    {
        if (h.kind == HandleKind::OffsetAxis)
        {
            const auto a = projectPoint(h.worldOrigin, viewProj, viewportWidth, viewportHeight);
            const auto b = projectPoint(h.worldPos, viewProj, viewportWidth, viewportHeight);
            if (!a || !b)
                continue;
            const float d = distancePointToSegment2D(pointerPx, *a, *b);
            if (d <= 12.0F && d < bestScore)
            {
                bestScore = d;
                best = &h;
            }
            continue;
        }
        const auto pt = projectPoint(h.worldPos, viewProj, viewportWidth, viewportHeight);
        if (!pt)
            continue;
        const float d = glm::distance(pointerPx, *pt);
        const float threshold = (h.kind == HandleKind::OffsetCenter) ? 13.0F : 14.0F;
        // Slightly prefer resize handles over offset axes when overlapping
        const float score = (h.kind == HandleKind::OffsetCenter) ? (d + 1.0F) : (d - 1.5F);
        if (d <= threshold && score < bestScore)
        {
            bestScore = score;
            best = &h;
        }
    }
    return best != nullptr ? std::optional<Handle>(*best) : std::nullopt;
}

[[nodiscard]] inline Scene::BoxCollider2DComponent applyBoxCollider2DDrag(
    const Scene::BoxCollider2DComponent& before,
    const Handle& handle,
    const glm::mat4& entityWorld,
    const glm::vec2& worldDelta2D)
{
    Scene::BoxCollider2DComponent next = before;
    const float worldProj = glm::dot(worldDelta2D, glm::vec2(handle.worldAxis.x, handle.worldAxis.y));
    const float localDelta = worldProj / std::max(1e-4F, handle.localAxisScale);

    switch (handle.kind)
    {
    case HandleKind::BoxEdge:
    {
        const int axis = std::clamp(handle.axis, 0, 1);
        const float newSize = std::clamp(before.size[axis] + handle.sign * localDelta, 0.01F, 10000.0F);
        const float applied = newSize - before.size[axis];
        next.size[axis] = newSize;
        next.offset[axis] = std::clamp(before.offset[axis] + handle.sign * applied * 0.5F, -10000.0F, 10000.0F);
        break;
    }
    case HandleKind::CircleRadius:
    case HandleKind::CapsuleRadius:
    {
        next.radius = std::clamp(before.radius + handle.sign * localDelta, 0.005F, 5000.0F);
        break;
    }
    case HandleKind::CapsuleTip:
    {
        float newHalf = std::clamp(before.halfHeight + handle.sign * localDelta * 0.5F, 0.0F, 5000.0F);
        const float sy = std::max(1e-4F, handle.localAxisScale);
        if (newHalf > 0.0F && 2.0F * newHalf * sy < 0.01F)
            newHalf = (handle.sign * localDelta < 0.0F) ? 0.0F : (0.005F / sy);
        const float applied = newHalf - before.halfHeight;
        next.halfHeight = newHalf;
        next.offset.y = std::clamp(before.offset.y + handle.sign * applied, -10000.0F, 10000.0F);
        break;
    }
    case HandleKind::OffsetAxis:
    {
        const int axis = std::clamp(handle.axis, 0, 1);
        next.offset[axis] = std::clamp(before.offset[axis] + localDelta, -10000.0F, 10000.0F);
        break;
    }
    case HandleKind::OffsetCenter:
    {
        const glm::mat2 basis(
            glm::vec2(entityWorld[0].x, entityWorld[0].y),
            glm::vec2(entityWorld[1].x, entityWorld[1].y));
        const float det = basis[0][0] * basis[1][1] - basis[1][0] * basis[0][1];
        if (std::isfinite(det) && std::abs(det) > 1e-8F)
        {
            const glm::vec2 localOffsetDelta = glm::inverse(basis) * worldDelta2D;
            if (std::isfinite(localOffsetDelta.x) && std::isfinite(localOffsetDelta.y))
            {
                next.offset.x = std::clamp(before.offset.x + localOffsetDelta.x, -10000.0F, 10000.0F);
                next.offset.y = std::clamp(before.offset.y + localOffsetDelta.y, -10000.0F, 10000.0F);
            }
        }
        break;
    }
    case HandleKind::None:
        break;
    }

    if (!Scene::validBoxCollider2D(next))
        return before;
    if (next.shape == 1 || next.shape == 2)
    {
        std::string err;
        if (!Physics::roundCollider2DGeometry(next, entityWorld, err).has_value())
            return before;
    }
    return next;
}

[[nodiscard]] inline Scene::CharacterControllerComponent applyCharacterControllerDrag(
    const Scene::CharacterControllerComponent& before,
    const Handle& handle,
    const glm::vec3& worldDelta)
{
    Scene::CharacterControllerComponent next = before;
    const float delta = glm::dot(worldDelta, handle.worldAxis);

    switch (handle.kind)
    {
    case HandleKind::BoxEdge:
    {
        const int axis = std::clamp(handle.axis, 0, 2);
        const float newSize = std::clamp(before.size[axis] + handle.sign * delta, 0.01F, 10000.0F);
        const float applied = newSize - before.size[axis];
        next.size[axis] = newSize;
        next.offset[axis] = std::clamp(before.offset[axis] + handle.sign * applied * 0.5F, -10000.0F, 10000.0F);
        break;
    }
    case HandleKind::CapsuleTip:
    {
        const float newHalf = std::clamp(before.halfHeight + handle.sign * delta * 0.5F, 0.01F, 10.0F);
        const float applied = newHalf - before.halfHeight;
        next.halfHeight = newHalf;
        next.offset.y = std::clamp(before.offset.y + handle.sign * applied, -10000.0F, 10000.0F);
        break;
    }
    case HandleKind::CapsuleRadius:
    {
        next.radius = std::clamp(before.radius + handle.sign * delta, 0.05F, 10.0F);
        break;
    }
    case HandleKind::OffsetAxis:
    {
        const int axis = std::clamp(handle.axis, 0, 2);
        next.offset[axis] = std::clamp(before.offset[axis] + delta, -10000.0F, 10000.0F);
        break;
    }
    case HandleKind::OffsetCenter:
    {
        next.offset.x = std::clamp(before.offset.x + worldDelta.x, -10000.0F, 10000.0F);
        next.offset.y = std::clamp(before.offset.y + worldDelta.y, -10000.0F, 10000.0F);
        break;
    }
    case HandleKind::CircleRadius:
    case HandleKind::None:
        break;
    }

    return Scene::validCharacterController(next) ? next : before;
}

inline void appendHandleOverlay(
    std::vector<Rendering::OverlayTriangle>& triangles,
    const std::vector<Handle>& handles,
    const glm::vec3 cameraEye,
    const glm::vec3 cameraRight,
    const glm::vec3 cameraUp,
    const std::optional<float> orthographicHeight,
    const bool is2DViewport,
    const int hoveredId,
    const int activeId)
{
    if (handles.empty())
        return;

    const glm::vec3 center = handles.front().worldOrigin;
    float gizmoLen = is2DViewport && orthographicHeight.has_value()
        ? std::clamp(*orthographicHeight * 0.14F, 0.08F, 200.0F)
        : Scene::gizmoLength(center, cameraEye, orthographicHeight);
    if (!std::isfinite(gizmoLen) || gizmoLen <= 1e-4F)
        gizmoLen = 0.5F;

    const glm::vec4 kHotColor{1.00F, 0.835F, 0.310F, 1.0F};  // #FFD54F
    const glm::vec4 kAmber{1.00F, 0.627F, 0.000F, 1.0F};     // #FFA000
    const glm::vec4 kCoreWhite{0.925F, 0.937F, 0.945F, 1.0F}; // #ECEFF1
    const glm::vec4 kDarkBack{0.094F, 0.094F, 0.094F, 0.95F}; // #181818
    const glm::vec3 kLightDir = glm::normalize(glm::vec3(0.45F, 0.78F, 0.44F));

    auto pushTri = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec4& col) {
        triangles.push_back(Rendering::OverlayTriangle{a, b, c, col});
    };

    auto pushQuad = [&](const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, const glm::vec4& col) {
        pushTri(p0, p1, p2, col);
        pushTri(p0, p2, p3, col);
    };

    auto pushScreenStrip = [&](const glm::vec3& a, const glm::vec3& b, const float halfThick, const glm::vec4& col) {
        const glm::vec3 seg = b - a;
        const float len = glm::length(seg);
        if (len <= 1e-6F)
            return;
        const glm::vec3 viewFwd = glm::normalize(glm::cross(cameraRight, cameraUp));
        glm::vec3 side = glm::cross(seg / len, viewFwd);
        if (glm::length(side) <= 1e-5F)
            side = cameraRight;
        else
            side = glm::normalize(side);
        const glm::vec3 off = side * halfThick;
        pushQuad(a - off, b - off, b + off, a + off, col);
    };

    auto shadeColor = [&](const glm::vec4& base, const glm::vec3& normal) -> glm::vec4 {
        const float lit = 0.72F + 0.28F * std::clamp(glm::dot(glm::normalize(normal), kLightDir), 0.0F, 1.0F);
        return glm::vec4(base.r * lit, base.g * lit, base.b * lit, base.a);
    };

    auto buildBasis = [](const glm::vec3& dir, glm::vec3& u, glm::vec3& v) {
        const glm::vec3 up = std::abs(dir.y) < 0.9F ? glm::vec3(0.0F, 1.0F, 0.0F) : glm::vec3(1.0F, 0.0F, 0.0F);
        u = glm::normalize(glm::cross(dir, up));
        v = glm::normalize(glm::cross(dir, u));
    };

    auto pushSolidArrow3D = [&](const glm::vec3& origin, const glm::vec3& dir, const float length, const glm::vec4& baseCol, const bool hot) {
        glm::vec3 u(0.0F), v(0.0F);
        buildBasis(dir, u, v);
        constexpr int kSegs = 8;
        constexpr float kTwoPi = 6.2831853F;
        const float shaftR = length * (hot ? 0.025F : 0.020F);
        const float coneR = length * (hot ? 0.080F : 0.068F);
        const float collarR = coneR * 1.12F;
        const glm::vec3 pStart = origin + dir * (length * 0.10F);
        const glm::vec3 pBase = origin + dir * (length * 0.68F);
        const glm::vec3 pCollarEnd = origin + dir * (length * 0.725F);
        const glm::vec3 pTip = origin + dir * (length * 0.92F);
        const glm::vec4 collarCol = hot ? kHotColor : kAmber;

        for (int i = 0; i < kSegs; ++i)
        {
            const float a0 = kTwoPi * static_cast<float>(i) / static_cast<float>(kSegs);
            const float a1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(kSegs);
            const glm::vec3 n0 = u * std::cos(a0) + v * std::sin(a0);
            const glm::vec3 n1 = u * std::cos(a1) + v * std::sin(a1);
            const glm::vec3 nMid = glm::normalize(n0 + n1);

            const glm::vec4 shaftCol = shadeColor(baseCol, nMid);
            pushQuad(pStart + n0 * shaftR, pStart + n1 * shaftR, pBase + n1 * shaftR, pBase + n0 * shaftR, shaftCol);

            const glm::vec4 cCol = shadeColor(collarCol, nMid);
            pushQuad(pBase + n0 * collarR, pBase + n1 * collarR, pCollarEnd + n1 * collarR, pCollarEnd + n0 * collarR, cCol);

            const glm::vec3 coneN = glm::normalize(nMid + dir * 0.35F);
            const glm::vec4 coneCol = shadeColor(baseCol, coneN);
            pushTri(pCollarEnd + n0 * coneR, pCollarEnd + n1 * coneR, pTip, coneCol);
        }
    };

    auto pushSolidArrow2D = [&](const glm::vec3& origin, const glm::vec3& dir, const float length, const glm::vec4& baseCol, const bool hot) {
        const glm::vec3 d = glm::normalize(glm::vec3(dir.x, dir.y, 0.0F));
        const glm::vec3 perp(-d.y, d.x, 0.0F);
        const float shaftHalf = length * (hot ? 0.030F : 0.022F);
        const float headHalf = length * (hot ? 0.095F : 0.078F);
        const float collarHalf = headHalf * 1.12F;
        const glm::vec3 pStart = origin + d * (length * 0.12F);
        const glm::vec3 pBase = origin + d * (length * 0.68F);
        const glm::vec3 pCollarEnd = origin + d * (length * 0.73F);
        const glm::vec3 pTip = origin + d * (length * 0.92F);
        const glm::vec4 collarCol = hot ? kHotColor : kAmber;

        pushQuad(pStart - perp * shaftHalf, pBase - perp * shaftHalf, pBase + perp * shaftHalf, pStart + perp * shaftHalf, baseCol);
        pushQuad(pBase - perp * collarHalf, pCollarEnd - perp * collarHalf, pCollarEnd + perp * collarHalf, pBase + perp * collarHalf, collarCol);
        pushTri(pCollarEnd - perp * headHalf, pTip, pCollarEnd + perp * headHalf, baseCol);
    };

    // Draw center-to-active ruler first so handles draw cleanly on top
    for (const auto& h : handles)
    {
        if (h.id == activeId && h.kind != HandleKind::OffsetCenter && h.kind != HandleKind::OffsetAxis)
        {
            pushScreenStrip(h.worldOrigin, h.worldPos, gizmoLen * 0.012F, kHotColor);
        }
    }

    bool centerHot = false;
    for (const auto& h : handles)
    {
        const bool isActive = (h.id == activeId);
        const bool isHover = (h.id == hoveredId);
        const bool hot = isActive || isHover;
        const bool dim = (activeId >= 0 && !isActive);

        if (h.kind == HandleKind::OffsetCenter)
        {
            centerHot = hot;
            continue;
        }

        if (h.kind == HandleKind::OffsetAxis)
        {
            glm::vec4 col = hot ? kHotColor : h.color;
            if (dim)
                col.a *= 0.35F;
            if (is2DViewport)
                pushSolidArrow2D(h.worldOrigin, h.worldAxis, gizmoLen, col, hot);
            else
                pushSolidArrow3D(h.worldOrigin, h.worldAxis, gizmoLen, col, hot);
            continue;
        }

        // Size / radius / tip control square: dark backing + amber frame + bright white core
        const float baseHalf = gizmoLen * (hot ? 0.068F : 0.052F);
        const float backHalf = baseHalf * 1.18F;
        const float coreHalf = baseHalf * 0.56F;
        glm::vec4 outerCol = hot ? kHotColor : kAmber;
        glm::vec4 coreCol = kCoreWhite;
        glm::vec4 backCol = kDarkBack;
        if (dim)
        {
            outerCol.a *= 0.45F;
            coreCol.a *= 0.45F;
            backCol.a *= 0.45F;
        }
        const auto drawSquare = [&](const float halfSz, const glm::vec4& col) {
            const glm::vec3 r = cameraRight * halfSz;
            const glm::vec3 u = cameraUp * halfSz;
            pushQuad(h.worldPos - r - u, h.worldPos + r - u, h.worldPos + r + u, h.worldPos - r + u, col);
        };
        drawSquare(backHalf, backCol);
        drawSquare(baseHalf, outerCol);
        drawSquare(coreHalf, coreCol);
    }

    // Center solid diamond anchor (dark backing + amber ring + bright white core)
    const float dOuter = gizmoLen * (centerHot ? 0.095F : 0.074F);
    const float dBack = dOuter * 1.18F;
    const float dCore = dOuter * 0.54F;
    const auto drawDiamond = [&](const float rSz, const glm::vec4& col) {
        const glm::vec3 r = cameraRight * rSz;
        const glm::vec3 u = cameraUp * rSz;
        pushQuad(center + u, center + r, center - u, center - r, col);
    };
    drawDiamond(dBack, kDarkBack);
    drawDiamond(dOuter, centerHot ? kHotColor : kAmber);
    drawDiamond(dCore, kCoreWhite);
}

} // namespace PlatformColliderEditHandles
} // namespace Arc::Editor
