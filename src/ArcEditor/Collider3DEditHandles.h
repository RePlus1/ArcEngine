#pragma once

#include <Arc/Physics/PhysicsTypes.h>
#include <Arc/Renderer/Renderer.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scene/Components.h>
#include <Arc/Scene/TransformGizmo.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace Arc::Editor::Collider3DEditHandles
{
enum class HandleKind
{
    None = -1,
    BoxFace,       // axis 0..2, sign -1/+1
    CapsuleTip,    // axis 1, sign -1/+1
    CapsuleRadius, // axis 0 or 2, sign -1/+1
    SphereRadius,  // axis 0..2, sign -1/+1
    OffsetAxis,    // axis 0..2 (translate Collider3D.offset)
    RotationAxis,  // axis 0..2 (rotate Collider3D.rotation in degrees)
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
    float ringRadius = 0.0F;
    glm::vec4 color{0.25F, 0.92F, 0.65F, 1.0F};
};

[[nodiscard]] inline glm::vec4 axisColor(const int axis)
{
    if (axis == 0)
        return {0.90F, 0.22F, 0.21F, 1.0F}; // #E53935
    if (axis == 1)
        return {0.26F, 0.63F, 0.28F, 1.0F}; // #43A047
    return {0.12F, 0.53F, 0.90F, 1.0F};     // #1E88E5
}

[[nodiscard]] inline glm::vec4 resizeHandleColor()
{
    return {1.00F, 0.63F, 0.00F, 1.0F}; // #FFA000
}

[[nodiscard]] inline glm::mat4 colliderBaseMatrix(
    const glm::mat4& entityWorld,
    const Scene::Collider3DComponent& col)
{
    const glm::quat localRot = Scene::colliderLocalRotation(col);
    return entityWorld
        * glm::translate(glm::mat4(1.0F), col.offset)
        * glm::mat4_cast(localRot);
}

[[nodiscard]] inline std::vector<Handle> buildHandles(
    const glm::mat4& entityWorld,
    const Scene::Collider3DComponent& col,
    const glm::vec3 cameraEye,
    const std::optional<float> orthographicHeight,
    const bool rotateMode)
{
    std::vector<Handle> handles;
    const glm::mat4 base = colliderBaseMatrix(entityWorld, col);
    const glm::vec3 center = glm::vec3(entityWorld * glm::vec4(col.offset, 1.0F));
    float gizmoLen = Scene::gizmoLength(center, cameraEye, orthographicHeight);
    if (!std::isfinite(gizmoLen) || gizmoLen <= 1e-4F)
        gizmoLen = 0.5F;

    int nextId = 0;

    auto makeColliderAxisInfo = [&](const int axis, glm::vec3& outWorldDir, float& outScale) {
        glm::vec3 localU(0.0F);
        localU[axis] = 1.0F;
        const glm::vec3 wv = glm::vec3(base * glm::vec4(localU, 0.0F));
        const float len = glm::length(wv);
        outScale = std::max(1e-4F, len);
        outWorldDir = len > 1e-6F ? (wv / len) : localU;
    };

    auto makeEntityAxisInfo = [&](const int axis, glm::vec3& outWorldDir, float& outScale) {
        glm::vec3 localU(0.0F);
        localU[axis] = 1.0F;
        const glm::vec3 wv = glm::vec3(entityWorld * glm::vec4(localU, 0.0F));
        const float len = glm::length(wv);
        outScale = std::max(1e-4F, len);
        outWorldDir = len > 1e-6F ? (wv / len) : localU;
    };

    if (rotateMode)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            glm::vec3 dir(0.0F);
            float scale = 1.0F;
            makeColliderAxisInfo(axis, dir, scale);
            Handle h;
            h.id = nextId++;
            h.kind = HandleKind::RotationAxis;
            h.axis = axis;
            h.sign = 1.0F;
            h.worldOrigin = center;
            h.worldPos = center;
            h.worldAxis = dir;
            h.localAxisScale = scale;
            h.ringRadius = gizmoLen * 0.85F;
            h.color = axisColor(axis);
            handles.push_back(h);
        }
        return handles;
    }

    // Shape-specific resize handles
    if (col.shape == 0) // Box: 6 face centers
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            glm::vec3 dir(0.0F);
            float scale = 1.0F;
            makeColliderAxisInfo(axis, dir, scale);
            for (const float sign : {-1.0F, 1.0F})
            {
                glm::vec3 localPos(0.0F);
                localPos[axis] = sign * col.size[axis] * 0.5F;
                Handle h;
                h.id = nextId++;
                h.kind = HandleKind::BoxFace;
                h.axis = axis;
                h.sign = sign;
                h.worldOrigin = center;
                h.worldPos = glm::vec3(base * glm::vec4(localPos, 1.0F));
                h.worldAxis = dir;
                h.localAxisScale = scale;
                h.color = resizeHandleColor();
                handles.push_back(h);
            }
        }
    }
    else if (col.shape == 1) // Sphere: 6 cardinal radius handles
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            glm::vec3 dir(0.0F);
            float scale = 1.0F;
            makeColliderAxisInfo(axis, dir, scale);
            for (const float sign : {-1.0F, 1.0F})
            {
                glm::vec3 localPos(0.0F);
                localPos[axis] = sign * col.radius;
                Handle h;
                h.id = nextId++;
                h.kind = HandleKind::SphereRadius;
                h.axis = axis;
                h.sign = sign;
                h.worldOrigin = center;
                h.worldPos = glm::vec3(base * glm::vec4(localPos, 1.0F));
                h.worldAxis = dir;
                h.localAxisScale = scale;
                h.color = resizeHandleColor();
                handles.push_back(h);
            }
        }
    }
    else if (col.shape == 2) // Capsule: 2 Y tips + 4 X/Z waist radius handles
    {
        glm::vec3 yDir(0.0F, 1.0F, 0.0F);
        float yScale = 1.0F;
        makeColliderAxisInfo(1, yDir, yScale);
        for (const float sign : {-1.0F, 1.0F})
        {
            const glm::vec3 localPos(0.0F, sign * (col.halfHeight + col.radius), 0.0F);
            Handle h;
            h.id = nextId++;
            h.kind = HandleKind::CapsuleTip;
            h.axis = 1;
            h.sign = sign;
            h.worldOrigin = center;
            h.worldPos = glm::vec3(base * glm::vec4(localPos, 1.0F));
            h.worldAxis = yDir;
            h.localAxisScale = yScale;
            h.color = resizeHandleColor();
            handles.push_back(h);
        }
        for (const int axis : {0, 2})
        {
            glm::vec3 dir(0.0F);
            float scale = 1.0F;
            makeColliderAxisInfo(axis, dir, scale);
            for (const float sign : {-1.0F, 1.0F})
            {
                glm::vec3 localPos(0.0F);
                localPos[axis] = sign * col.radius;
                Handle h;
                h.id = nextId++;
                h.kind = HandleKind::CapsuleRadius;
                h.axis = axis;
                h.sign = sign;
                h.worldOrigin = center;
                h.worldPos = glm::vec3(base * glm::vec4(localPos, 1.0F));
                h.worldAxis = dir;
                h.localAxisScale = scale;
                h.color = resizeHandleColor();
                handles.push_back(h);
            }
        }
    }

    // Universal 3-axis offset handles (all 5 shapes, including Convex & StaticMesh)
    for (int axis = 0; axis < 3; ++axis)
    {
        glm::vec3 dir(0.0F);
        float scale = 1.0F;
        makeEntityAxisInfo(axis, dir, scale);
        Handle h;
        h.id = nextId++;
        h.kind = HandleKind::OffsetAxis;
        h.axis = axis;
        h.sign = 1.0F;
        h.worldOrigin = center;
        h.worldPos = center + dir * (gizmoLen * 0.92F);
        h.worldAxis = dir;
        h.localAxisScale = scale;
        h.color = axisColor(axis);
        handles.push_back(h);
    }

    return handles;
}

[[nodiscard]] inline std::optional<Handle> pickHandle(
    const std::vector<Handle>& handles,
    const Scene::CameraMatrices& camera,
    const Scene::ViewportMetrics& metrics,
    const glm::vec2 screenPos,
    const glm::vec3 cameraEye)
{
    std::optional<Handle> bestHandle;
    float bestDist = 10.0F;

    for (const Handle& h : handles)
    {
        if (h.kind == HandleKind::RotationAxis)
        {
            glm::vec3 side = glm::cross(h.worldAxis, cameraEye - h.worldOrigin);
            if (glm::length(side) < 1e-6F)
                side = glm::cross(h.worldAxis, glm::vec3(0.7F, 0.3F, 0.2F));
            side = glm::normalize(side);
            const glm::vec3 second = glm::normalize(glm::cross(h.worldAxis, side));
            constexpr int kSegments = 64;
            for (int j = 0; j < kSegments; ++j)
            {
                const float a = static_cast<float>(j) * 6.283185307F / static_cast<float>(kSegments);
                const float b = static_cast<float>(j + 1) * 6.283185307F / static_cast<float>(kSegments);
                const glm::vec3 pa = h.worldOrigin + (side * std::cos(a) + second * std::sin(a)) * h.ringRadius;
                const glm::vec3 pb = h.worldOrigin + (side * std::cos(b) + second * std::sin(b)) * h.ringRadius;
                const auto sa = Scene::worldToScreen(camera, metrics, pa);
                const auto sb = Scene::worldToScreen(camera, metrics, pb);
                if (!sa || !sb || sa->z < 0.0F || sa->z > 1.0F || sb->z < 0.0F || sb->z > 1.0F)
                    continue;
                const glm::vec2 seg(*sb - *sa);
                const float sq = glm::dot(seg, seg);
                const float t = sq > 1e-6F ? std::clamp(glm::dot(screenPos - glm::vec2(*sa), seg) / sq, 0.0F, 1.0F) : 0.0F;
                const float dist = glm::length(screenPos - (glm::vec2(*sa) + seg * t));
                if (dist < bestDist)
                {
                    bestDist = dist;
                    bestHandle = h;
                }
            }
            continue;
        }

        const auto sp = Scene::worldToScreen(camera, metrics, h.worldPos);
        if (sp && sp->z >= 0.0F && sp->z <= 1.0F)
        {
            const float dist = glm::length(screenPos - glm::vec2(*sp));
            if (dist < bestDist)
            {
                bestDist = dist;
                bestHandle = h;
            }
        }

        if (h.kind == HandleKind::OffsetAxis)
        {
            const auto so = Scene::worldToScreen(camera, metrics, h.worldOrigin);
            if (so && sp && so->z >= 0.0F && so->z <= 1.0F && sp->z >= 0.0F && sp->z <= 1.0F)
            {
                const glm::vec2 seg(*sp - *so);
                const float sq = glm::dot(seg, seg);
                if (sq > 4.0F)
                {
                    const float t = std::clamp(glm::dot(screenPos - glm::vec2(*so), seg) / sq, 0.12F, 1.0F);
                    const float dist = glm::length(screenPos - (glm::vec2(*so) + seg * t));
                    if (dist < std::min(bestDist, 8.0F))
                    {
                        bestDist = dist;
                        bestHandle = h;
                    }
                }
            }
        }
    }

    return bestHandle;
}

[[nodiscard]] inline Scene::Collider3DComponent applyHandleDrag(
    const Scene::Collider3DComponent& before,
    const Handle& handle,
    const float worldAxisDelta,
    const float angleDeltaRadians)
{
    Scene::Collider3DComponent after = before;
    const float d = worldAxisDelta / std::max(1e-4F, handle.localAxisScale);

    switch (handle.kind)
    {
    case HandleKind::BoxFace:
    {
        const float beforeSize = before.size[handle.axis];
        const float newSize = std::clamp(beforeSize + handle.sign * d, 0.01F, 20000.0F);
        const float actualDelta = newSize - beforeSize;
        glm::vec3 axisVec(0.0F);
        axisVec[handle.axis] = 1.0F;
        after.size[handle.axis] = newSize;
        after.offset = glm::clamp(
            before.offset + Scene::colliderLocalRotation(before) * (axisVec * (handle.sign * actualDelta * 0.5F)),
            glm::vec3(-10000.0F),
            glm::vec3(10000.0F));
        break;
    }
    case HandleKind::CapsuleTip:
    {
        const float beforeHalf = before.halfHeight;
        const float newHalf = std::clamp(beforeHalf + handle.sign * d * 0.5F, 0.01F, 10000.0F);
        const float actualHalfDelta = newHalf - beforeHalf;
        after.halfHeight = newHalf;
        after.offset = glm::clamp(
            before.offset + Scene::colliderLocalRotation(before) * glm::vec3(0.0F, handle.sign * actualHalfDelta, 0.0F),
            glm::vec3(-10000.0F),
            glm::vec3(10000.0F));
        break;
    }
    case HandleKind::CapsuleRadius:
    case HandleKind::SphereRadius:
    {
        after.radius = std::clamp(before.radius + handle.sign * d, 0.01F, 10000.0F);
        break;
    }
    case HandleKind::OffsetAxis:
    {
        glm::vec3 axisVec(0.0F);
        axisVec[handle.axis] = 1.0F;
        after.offset = glm::clamp(
            before.offset + axisVec * d,
            glm::vec3(-10000.0F),
            glm::vec3(10000.0F));
        break;
    }
    case HandleKind::RotationAxis:
    {
        after.rotation[handle.axis] = before.rotation[handle.axis] + glm::degrees(angleDeltaRadians);
        break;
    }
    case HandleKind::None:
        break;
    }
    return after;
}

inline void appendHandleOverlay(
    std::vector<Physics::DebugLine>& lines,
    std::vector<Rendering::OverlayTriangle>& triangles,
    const glm::mat4& entityWorld,
    const Scene::Collider3DComponent& col,
    const glm::vec3 cameraEye,
    const glm::mat3& cameraBasis,
    const std::optional<float> orthographicHeight,
    const bool rotateMode,
    const int hoveredId,
    const int activeId,
    const std::optional<glm::vec3> rotStartDir = std::nullopt,
    const std::optional<float> rotAngleRad = std::nullopt)
{
    constexpr float kTwoPi = 6.28318530718F;
    constexpr glm::vec4 kHighlight{1.00F, 0.84F, 0.31F, 1.0F}; // #FFD54F
    constexpr glm::vec4 kWhiteCore{0.93F, 0.94F, 0.95F, 1.0F}; // #ECEFF1
    constexpr glm::vec4 kAmberFrame{1.00F, 0.63F, 0.00F, 1.0F}; // #FFA000
    constexpr glm::vec4 kDarkBack{0.094F, 0.094F, 0.094F, 1.0F}; // #181818
    const glm::vec3 kLightDir = glm::normalize(glm::vec3(0.35F, 0.80F, 0.50F));

    const auto handles = buildHandles(entityWorld, col, cameraEye, orthographicHeight, rotateMode);
    const glm::vec3 center = glm::vec3(entityWorld * glm::vec4(col.offset, 1.0F));
    float gizmoLen = Scene::gizmoLength(center, cameraEye, orthographicHeight);
    if (!std::isfinite(gizmoLen) || gizmoLen <= 1e-4F)
        gizmoLen = 0.5F;

    const glm::vec3 camRight = cameraBasis[0];
    const glm::vec3 camUp = cameraBasis[1];
    const glm::vec3 camForward = cameraBasis[2];
    const bool hasActive = (activeId >= 0);
    static_cast<void>(lines);

    auto addTriangle = [&](const glm::vec3 a, const glm::vec3 b, const glm::vec3 c, const glm::vec4 color) {
        const glm::vec3 area = glm::cross(b - a, c - a);
        if (glm::dot(area, area) > 0.0F)
            triangles.push_back({a, b, c, color});
    };

    auto addShadedTriangle = [&](const glm::vec3 a, const glm::vec3 b, const glm::vec3 c, const glm::vec4 baseColor) {
        const glm::vec3 n = glm::cross(b - a, c - a);
        const float nLen = glm::length(n);
        if (nLen <= 0.0F)
            return;
        const float shade = 0.72F + 0.28F * std::clamp(glm::dot(n / nLen, kLightDir), 0.0F, 1.0F);
        triangles.push_back({a, b, c, glm::vec4(glm::vec3(baseColor) * shade, baseColor.a)});
    };

    auto addQuad = [&](const glm::vec3 a, const glm::vec3 b, const glm::vec3 c, const glm::vec3 d, const glm::vec4 color) {
        addTriangle(a, b, c, color);
        addTriangle(a, c, d, color);
    };

    auto addShadedQuad = [&](const glm::vec3 a, const glm::vec3 b, const glm::vec3 c, const glm::vec3 d, const glm::vec4 color) {
        addShadedTriangle(a, b, c, color);
        addShadedTriangle(a, c, d, color);
    };

    auto addBand = [&](const glm::vec3 a, const glm::vec3 b, const glm::vec3 normal, const float halfWidth, const glm::vec4 color) {
        const glm::vec3 side = glm::cross(normal, b - a);
        const float len = glm::length(side);
        if (len <= 1e-6F)
            return;
        const glm::vec3 offset = side * (halfWidth / len);
        addQuad(a - offset, b - offset, b + offset, a + offset, color);
    };

    auto addCylinder = [&](const glm::vec3 a, const glm::vec3 b, const float ra, const float rb, const glm::vec4 color, const int sides) {
        const glm::vec3 diff = b - a;
        const float len = glm::length(diff);
        if (len <= 1e-6F)
            return;
        const glm::vec3 axis = diff / len;
        const glm::vec3 ref = std::abs(axis.y) < 0.9F ? glm::vec3(0.0F, 1.0F, 0.0F) : glm::vec3(1.0F, 0.0F, 0.0F);
        const glm::vec3 u = glm::normalize(glm::cross(axis, ref));
        const glm::vec3 v = glm::cross(axis, u);
        for (int j = 0; j < sides; ++j)
        {
            const float p = kTwoPi * static_cast<float>(j) / static_cast<float>(sides);
            const float q = kTwoPi * static_cast<float>(j + 1) / static_cast<float>(sides);
            const glm::vec3 d0 = u * std::cos(p) + v * std::sin(p);
            const glm::vec3 d1 = u * std::cos(q) + v * std::sin(q);
            addShadedQuad(a + d0 * ra, a + d1 * ra, b + d1 * rb, b + d0 * rb, color);
            if (ra > 0.0F)
                addShadedTriangle(a, a + d1 * ra, a + d0 * ra, color);
            if (rb > 0.0F)
                addShadedTriangle(b, b + d0 * rb, b + d1 * rb, color);
        }
    };

    auto addScreenSquare = [&](const glm::vec3 pos, const float halfSize, const glm::vec4 color) {
        const glm::vec3 rx = camRight * halfSize;
        const glm::vec3 ry = camUp * halfSize;
        addQuad(pos - rx - ry, pos + rx - ry, pos + rx + ry, pos - rx + ry, color);
    };

    auto addScreenDiamond = [&](const glm::vec3 pos, const float halfSize, const glm::vec4 color) {
        const glm::vec3 top = pos + camUp * halfSize;
        const glm::vec3 bot = pos - camUp * halfSize;
        const glm::vec3 lft = pos - camRight * halfSize;
        const glm::vec3 rgt = pos + camRight * halfSize;
        addQuad(top, rgt, bot, lft, color);
    };

    auto addDashedBand = [&](const glm::vec3 a, const glm::vec3 b, const float halfWidth, const glm::vec4 color, const int segments) {
        const int count = std::max(2, segments);
        for (int i = 0; i < count; i += 2)
        {
            const float t0 = static_cast<float>(i) / static_cast<float>(count);
            const float t1 = static_cast<float>(std::min(i + 1, count)) / static_cast<float>(count);
            addBand(glm::mix(a, b, t0), glm::mix(a, b, t1), camForward, halfWidth, color);
        }
    };

    // 1. Lightweight XY / YZ / XZ corner planes + edge bands (all OverlayTriangles) for Offset mode
    if (!rotateMode)
    {
        glm::vec3 entityAxes[3];
        for (int axis = 0; axis < 3; ++axis)
        {
            glm::vec3 localU(0.0F);
            localU[axis] = 1.0F;
            const glm::vec3 wv = glm::vec3(entityWorld * glm::vec4(localU, 0.0F));
            const float len = glm::length(wv);
            entityAxes[axis] = len > 1e-6F ? (wv / len) : localU;
        }
        const float c0 = gizmoLen * 0.20F;
        const float c1 = gizmoLen * 0.34F;
        const float dim = hasActive ? 0.35F : 1.0F;
        constexpr int pairs[3][2] = {{0, 1}, {1, 2}, {0, 2}};
        for (const auto& pair : pairs)
        {
            const glm::vec3 u = entityAxes[pair[0]];
            const glm::vec3 v = entityAxes[pair[1]];
            const glm::vec3 normal = glm::cross(u, v);
            if (glm::length(normal) <= 1e-6F)
                continue;
            const glm::vec3 n = glm::normalize(normal);
            const glm::vec3 pA = center + u * c0 + v * c0;
            const glm::vec3 pB = center + u * c1 + v * c0;
            const glm::vec3 pC = center + u * c1 + v * c1;
            const glm::vec3 pD = center + u * c0 + v * c1;

            glm::vec4 fillCol = axisColor(3 - pair[0] - pair[1]);
            fillCol.a = 0.16F * dim;
            addQuad(pA, pB, pC, pD, fillCol);

            glm::vec4 colU = axisColor(pair[0]);
            glm::vec4 colV = axisColor(pair[1]);
            colU.a *= 0.85F * dim;
            colV.a *= 0.85F * dim;
            addBand(pB, pC, n, gizmoLen * 0.008F, colU);
            addBand(pD, pC, n, gizmoLen * 0.008F, colV);
        }
    }

    // 2. Solid Offset Axes & Solid Rotation Rings (all OverlayTriangles)
    for (const Handle& h : handles)
    {
        if (h.kind != HandleKind::RotationAxis && h.kind != HandleKind::OffsetAxis)
            continue;

        const bool isActive = (h.id == activeId);
        const bool isHot = isActive || (!hasActive && h.id == hoveredId);
        glm::vec4 color = isHot ? kHighlight : h.color;
        if (hasActive && !isActive)
            color.a *= 0.35F;

        if (h.kind == HandleKind::RotationAxis)
        {
            glm::vec3 side = glm::cross(h.worldAxis, cameraEye - h.worldOrigin);
            if (glm::length(side) < 1e-6F)
                side = glm::cross(h.worldAxis, glm::vec3(0.7F, 0.3F, 0.2F));
            side = glm::normalize(side);
            const glm::vec3 second = glm::normalize(glm::cross(h.worldAxis, side));

            // Solid ring band via OverlayTriangles (width = ringRadius * 0.036F)
            const float halfBand = h.ringRadius * (isHot ? 0.022F : 0.018F);
            const float outerR = h.ringRadius + halfBand;
            const float innerR = std::max(0.001F, h.ringRadius - halfBand);
            constexpr int kSegments = 64;
            for (int j = 0; j < kSegments; ++j)
            {
                const float a = static_cast<float>(j) * kTwoPi / static_cast<float>(kSegments);
                const float b = static_cast<float>(j + 1) * kTwoPi / static_cast<float>(kSegments);
                const glm::vec3 dA = side * std::cos(a) + second * std::sin(a);
                const glm::vec3 dB = side * std::cos(b) + second * std::sin(b);
                addQuad(
                    h.worldOrigin + dA * innerR,
                    h.worldOrigin + dB * innerR,
                    h.worldOrigin + dB * outerR,
                    h.worldOrigin + dA * outerR,
                    color);
            }

            // Active drag translucent bright-yellow rotation sector + solid start/current pointer bands
            if (isActive && rotStartDir.has_value() && rotAngleRad.has_value()
                && std::isfinite(*rotAngleRad))
            {
                glm::vec3 start = *rotStartDir - h.worldAxis * glm::dot(h.worldAxis, *rotStartDir);
                const float startLen = glm::length(start);
                if (startLen > 1e-5F)
                {
                    start /= startLen;
                    const glm::vec3 tangent = glm::cross(h.worldAxis, start);
                    const float sweep = std::clamp(*rotAngleRad, -kTwoPi, kTwoPi);
                    const int count = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) * 64.0F / kTwoPi)));
                    const glm::vec4 sectorColor{kHighlight.r, kHighlight.g, kHighlight.b, 0.32F};
                    const float fanR = innerR * 0.99F;
                    for (int j = 0; j < count; ++j)
                    {
                        const float a0 = sweep * static_cast<float>(j) / static_cast<float>(count);
                        const float a1 = sweep * static_cast<float>(j + 1) / static_cast<float>(count);
                        const glm::vec3 p0 = h.worldOrigin + (start * std::cos(a0) + tangent * std::sin(a0)) * fanR;
                        const glm::vec3 p1 = h.worldOrigin + (start * std::cos(a1) + tangent * std::sin(a1)) * fanR;
                        addTriangle(h.worldOrigin, p0, p1, sectorColor);
                    }
                    const glm::vec3 currDir = start * std::cos(sweep) + tangent * std::sin(sweep);
                    addBand(
                        h.worldOrigin,
                        h.worldOrigin + start * outerR,
                        h.worldAxis,
                        h.ringRadius * 0.011F,
                        glm::vec4(kHighlight.r, kHighlight.g, kHighlight.b, 0.85F));
                    addBand(
                        h.worldOrigin,
                        h.worldOrigin + currDir * outerR,
                        h.worldAxis,
                        h.ringRadius * 0.016F,
                        kHighlight);
                }
            }
            continue;
        }

        // OffsetAxis: 0.92x length solid 8-sided cylinder shaft + amber collar + shaded 8-sided cone
        const glm::vec3 shaftStart = h.worldOrigin + h.worldAxis * (gizmoLen * 0.10F);
        const glm::vec3 coneBase = h.worldOrigin + h.worldAxis * (gizmoLen * 0.68F);
        const glm::vec3 collarStart = h.worldOrigin + h.worldAxis * (gizmoLen * 0.65F);
        const float shaftRadius = gizmoLen * 0.020F;
        const float coneRadius = gizmoLen * 0.068F;

        addCylinder(shaftStart, coneBase, shaftRadius, shaftRadius, color, 8);

        // Narrow amber collar ring at cone base (#FFA000, turns #FFD54F when hot/active) to distinguish from entity cones
        glm::vec4 collarColor = isHot ? kHighlight : kAmberFrame;
        if (hasActive && !isActive)
            collarColor.a *= 0.35F;
        addCylinder(collarStart, coneBase, coneRadius * 1.06F, coneRadius * 1.06F, collarColor, 8);

        // Solid shaded cone tip
        addCylinder(coneBase, h.worldPos, coneRadius, 0.0F, color, 8);
    }

    // 3. Center diamond anchor (all OverlayTriangles: #181818 dark backing + #FFA000 amber frame + #ECEFF1 bright white core)
    {
        const float anchorAlpha = hasActive ? 0.65F : 1.0F;
        glm::vec4 darkCol = kDarkBack;
        glm::vec4 amberCol = kAmberFrame;
        glm::vec4 whiteCol = kWhiteCore;
        darkCol.a *= anchorAlpha;
        amberCol.a *= anchorAlpha;
        whiteCol.a *= anchorAlpha;
        addScreenDiamond(center, gizmoLen * 0.076F, darkCol);
        addScreenDiamond(center, gizmoLen * 0.064F, amberCol);
        addScreenDiamond(center, gizmoLen * 0.040F, whiteCol);
    }

    // 4. Resize handles (Box 6 faces, Capsule tips & waist, Sphere 6 cardinal):
    // Dark #181818 thin backing + amber #FFA000 outer frame + solid bright-white #ECEFF1 core square
    for (const Handle& h : handles)
    {
        if (h.kind == HandleKind::RotationAxis || h.kind == HandleKind::OffsetAxis)
            continue;

        const bool isActive = (h.id == activeId);
        const bool isHot = isActive || (!hasActive && h.id == hoveredId);
        const float outerHalf = gizmoLen * (isHot ? 0.066F : 0.048F);
        const float darkHalf = outerHalf * 1.18F;
        const float innerHalf = outerHalf * 0.58F;

        glm::vec4 darkColor = kDarkBack;
        glm::vec4 frameColor = isHot ? kHighlight : kAmberFrame;
        glm::vec4 coreColor = kWhiteCore;
        if (hasActive && !isActive)
        {
            darkColor.a *= 0.35F;
            frameColor.a *= 0.35F;
            coreColor.a *= 0.35F;
        }

        // Dashed ruler from collider center to active resize handle during drag (OverlayTriangles so always on top)
        if (isActive)
        {
            addDashedBand(h.worldOrigin, h.worldPos, gizmoLen * 0.008F, kHighlight, 14);
            const float tick = gizmoLen * 0.032F;
            addBand(h.worldOrigin - camRight * tick, h.worldOrigin + camRight * tick, camForward, gizmoLen * 0.007F, kHighlight);
            addBand(h.worldOrigin - camUp * tick, h.worldOrigin + camUp * tick, camForward, gizmoLen * 0.007F, kHighlight);
        }

        addScreenSquare(h.worldPos, darkHalf, darkColor);
        addScreenSquare(h.worldPos, outerHalf, frameColor);
        addScreenSquare(h.worldPos, innerHalf, coreColor);
    }
}

inline void appendHandleLines(
    std::vector<Physics::DebugLine>& lines,
    const glm::mat4& entityWorld,
    const Scene::Collider3DComponent& col,
    const glm::vec3 cameraEye,
    const glm::mat3& cameraBasis,
    const std::optional<float> orthographicHeight,
    const bool rotateMode,
    const int hoveredId,
    const int activeId)
{
    std::vector<Rendering::OverlayTriangle> ignoredTriangles;
    appendHandleOverlay(
        lines,
        ignoredTriangles,
        entityWorld,
        col,
        cameraEye,
        cameraBasis,
        orthographicHeight,
        rotateMode,
        hoveredId,
        activeId);
}
} // namespace Arc::Editor::Collider3DEditHandles
