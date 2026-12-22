#pragma once

#include <Arc/Physics/PhysicsWorld3D.h>
#include <Arc/Renderer/Renderer.h>

#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace Arc::Editor::TransformGizmo2D
{
enum class Handle
{
    None = 0,
    MoveX,
    MoveY,
    MoveBoth,
    MovePlaneXY,
    RotateZ,
    ScaleX,
    ScaleY,
    ScaleUniform,
    ScalePlaneXY,
};

struct Geometry
{
    glm::vec2 origin{0.0F, 0.0F};
    float z = 0.0F;
    float rotationZ = 0.0F;
    glm::vec2 axisX{1.0F, 0.0F};
    glm::vec2 axisY{0.0F, 1.0F};
    float cameraHeight = 10.0F;

    [[nodiscard]] float moveLength() const noexcept { return cameraHeight * 0.12F; }
    [[nodiscard]] float moveThreshold() const noexcept { return cameraHeight * 0.018F; }
    [[nodiscard]] float rotateRadius() const noexcept { return cameraHeight * 0.14F; }
    [[nodiscard]] float rotateBand() const noexcept { return cameraHeight * 0.032F; }
    [[nodiscard]] float scaleLength() const noexcept { return cameraHeight * 0.12F; }
    [[nodiscard]] float scaleBoxHalf() const noexcept { return cameraHeight * 0.014F; }
    [[nodiscard]] float scaleThreshold() const noexcept { return cameraHeight * 0.024F; }
};

inline Geometry makeGeometry(const glm::mat4& worldTransform, const float cameraHeight) noexcept
{
    Geometry g;
    g.origin = {worldTransform[3].x, worldTransform[3].y};
    g.z = worldTransform[3].z;
    g.cameraHeight = std::max(0.25F, cameraHeight);

    const glm::vec2 colX(worldTransform[0].x, worldTransform[0].y);
    if (glm::length(colX) > 1e-5F)
    {
        g.rotationZ = std::atan2(colX.y, colX.x);
        g.axisX = glm::normalize(colX);
        g.axisY = {-g.axisX.y, g.axisX.x};
    }
    return g;
}

inline float distanceToSegment2D(const glm::vec2 p, const glm::vec2 a, const glm::vec2 b) noexcept
{
    const glm::vec2 ab = b - a;
    const float lenSq = glm::dot(ab, ab);
    if (lenSq <= 1e-8F)
        return glm::length(p - a);
    const float t = std::clamp(glm::dot(p - a, ab) / lenSq, 0.0F, 1.0F);
    return glm::length(p - (a + ab * t));
}

inline Handle hitTest(const Geometry& g, const int tool, const glm::vec2 world) noexcept
{
    const glm::vec2 delta = world - g.origin;
    if (tool == 0)
    {
        const float len = g.moveLength();
        const float thr = g.moveThreshold();
        const float centerHit = std::max(thr, len * 0.085F);
        if (std::abs(delta.x) <= centerHit && std::abs(delta.y) <= centerHit)
            return Handle::MoveBoth;
        if (delta.x >= len * 0.22F && delta.x <= len * 0.45F
            && delta.y >= len * 0.22F && delta.y <= len * 0.45F)
            return Handle::MovePlaneXY;
        if (delta.x >= 0.0F && delta.x <= len && std::abs(delta.y) <= thr)
            return Handle::MoveX;
        if (delta.y >= 0.0F && delta.y <= len && std::abs(delta.x) <= thr)
            return Handle::MoveY;
        return Handle::None;
    }

    if (tool == 1)
    {
        const float radius = g.rotateRadius();
        const float band = g.rotateBand();
        const float dist = glm::length(delta);
        if (std::abs(dist - radius) <= band)
            return Handle::RotateZ;
        const glm::vec2 tip = g.origin + g.axisX * radius;
        if (distanceToSegment2D(world, g.origin, tip) <= band)
            return Handle::RotateZ;
        return Handle::None;
    }

    if (tool == 2)
    {
        const float boxHit = g.scaleBoxHalf() * 1.65F;
        if (std::abs(delta.x) <= boxHit && std::abs(delta.y) <= boxHit)
            return Handle::ScaleUniform;
        const float len = g.scaleLength();
        const float thr = g.scaleThreshold();
        const glm::vec2 diagA = g.origin + g.axisX * (len * 0.55F);
        const glm::vec2 diagB = g.origin + g.axisY * (len * 0.55F);
        if (distanceToSegment2D(world, diagA, diagB) <= thr * 0.85F)
            return Handle::ScalePlaneXY;
        const float px = glm::dot(delta, g.axisX);
        const float py = glm::dot(delta, g.axisY);
        if (px >= 0.0F && px <= len + boxHit && std::abs(py) <= thr)
            return Handle::ScaleX;
        if (py >= 0.0F && py <= len + boxHit && std::abs(px) <= thr)
            return Handle::ScaleY;
        return Handle::None;
    }

    return Handle::None;
}

[[nodiscard]] inline int toGizmoPart2DMove(const Handle handle) noexcept
{
    switch (handle)
    {
    case Handle::MoveX: return 0;       // GizmoPart::AxisX
    case Handle::MoveY: return 1;       // GizmoPart::AxisY
    case Handle::MovePlaneXY: return 3; // GizmoPart::PlaneXY
    case Handle::MoveBoth: return 6;    // GizmoPart::Center
    default: return -1;
    }
}

inline void appendQuad2D(
    const glm::vec2 a,
    const glm::vec2 b,
    const glm::vec2 c,
    const glm::vec2 d,
    const float z,
    const glm::vec4 color,
    std::vector<Arc::Rendering::OverlayTriangle>& out)
{
    const glm::vec3 pa(a, z), pb(b, z), pc(c, z), pd(d, z);
    out.push_back({pa, pb, pc, color});
    out.push_back({pa, pc, pd, color});
}

inline void appendBand2D(
    const glm::vec2 a,
    const glm::vec2 b,
    const float halfWidth,
    const float z,
    const glm::vec4 color,
    std::vector<Arc::Rendering::OverlayTriangle>& out)
{
    const glm::vec2 d = b - a;
    const float len = glm::length(d);
    if (len <= 1e-6F)
        return;
    const glm::vec2 n(-d.y / len, d.x / len);
    const glm::vec2 side = n * halfWidth;
    appendQuad2D(a - side, b - side, b + side, a + side, z, color, out);
}

inline void appendSolidBox2D(
    const glm::vec2 center,
    const glm::vec2 axisX,
    const glm::vec2 axisY,
    const float halfSize,
    const float z,
    const glm::vec4 color,
    std::vector<Arc::Rendering::OverlayTriangle>& out)
{
    const glm::vec2 dx = axisX * halfSize;
    const glm::vec2 dy = axisY * halfSize;
    appendQuad2D(center - dx - dy, center + dx - dy, center + dx + dy, center - dx + dy, z, color, out);
}

inline void appendBox2D(
    const glm::vec2 center,
    const glm::vec2 axisX,
    const glm::vec2 axisY,
    const float halfSize,
    const float z,
    const glm::vec4 color,
    std::vector<Arc::Physics::DebugLine>& out)
{
    const glm::vec2 dx = axisX * halfSize;
    const glm::vec2 dy = axisY * halfSize;
    const glm::vec3 c0(center - dx - dy, z);
    const glm::vec3 c1(center + dx - dy, z);
    const glm::vec3 c2(center + dx + dy, z);
    const glm::vec3 c3(center - dx + dy, z);
    out.push_back({c0, c1, color});
    out.push_back({c1, c2, color});
    out.push_back({c2, c3, color});
    out.push_back({c3, c0, color});
}

inline void appendOverlay(
    const Geometry& g,
    const int tool,
    const Handle hovered,
    const Handle active,
    const std::optional<float> dragStartAngle,
    const std::optional<float> dragDeltaAngle,
    std::vector<Arc::Rendering::OverlayTriangle>& triangles,
    std::vector<Arc::Physics::DebugLine>& lines)
{
    constexpr float kPi = 3.14159265359F;
    constexpr float kTwoPi = 6.28318530718F;
    constexpr glm::vec4 kColorX{0.90F, 0.22F, 0.21F, 1.0F};
    constexpr glm::vec4 kColorY{0.26F, 0.63F, 0.28F, 1.0F};
    constexpr glm::vec4 kColorZ{0.12F, 0.53F, 0.90F, 1.0F};
    constexpr glm::vec4 kColorYellow{1.00F, 0.84F, 0.31F, 1.0F};
    constexpr glm::vec4 kColorWhite{0.93F, 0.94F, 0.95F, 1.0F};

    const float z = g.z + 0.01F;
    const Handle selected = (active != Handle::None) ? active : hovered;

    if (tool == 1)
    {
        const bool hot = (selected == Handle::RotateZ);
        const glm::vec4 ringColor = hot ? kColorYellow : kColorZ;
        const glm::vec4 tickColor = hot
            ? glm::vec4(kColorYellow.r, kColorYellow.g, kColorYellow.b, 0.92F)
            : glm::vec4(kColorZ.r, kColorZ.g, kColorZ.b, 0.82F);
        const float radius = g.rotateRadius();
        const float innerRadius = radius * 0.915F;

        // Thick solid outer ring via overlayTriangles
        constexpr int segments = 64;
        for (int i = 0; i < segments; ++i)
        {
            const float a0 = (static_cast<float>(i) / segments) * kTwoPi;
            const float a1 = (static_cast<float>(i + 1) / segments) * kTwoPi;
            const glm::vec2 d0(std::cos(a0), std::sin(a0));
            const glm::vec2 d1(std::cos(a1), std::sin(a1));
            appendQuad2D(
                g.origin + d0 * innerRadius,
                g.origin + d1 * innerRadius,
                g.origin + d1 * radius,
                g.origin + d0 * radius,
                z,
                ringColor,
                triangles);
        }

        // 15° (24 ticks) and 45° (major every 3rd) tick marks
        for (int tick = 0; tick < 24; ++tick)
        {
            const float a = static_cast<float>(tick) * (kPi / 12.0F);
            const glm::vec2 dir(std::cos(a), std::sin(a));
            const bool major = (tick % 3 == 0);
            const float tickInner = radius * (major ? 0.77F : 0.84F);
            const float tickHalfW = radius * (major ? 0.014F : 0.008F);
            appendBand2D(
                g.origin + dir * tickInner,
                g.origin + dir * innerRadius,
                tickHalfW,
                z,
                tickColor,
                triangles);
        }

        // Active drag bright-yellow translucent sector + start/current pointers
        if (active == Handle::RotateZ && dragStartAngle.has_value() && dragDeltaAngle.has_value()
            && std::isfinite(*dragStartAngle) && std::isfinite(*dragDeltaAngle))
        {
            const float startA = *dragStartAngle;
            const float sweep = std::clamp(*dragDeltaAngle, -kTwoPi, kTwoPi);
            const int count = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) * 64.0F / kTwoPi)));
            const glm::vec4 sectorColor{kColorYellow.r, kColorYellow.g, kColorYellow.b, 0.32F};
            const float fanR = innerRadius * 0.99F;
            for (int j = 0; j < count; ++j)
            {
                const float a0 = startA + sweep * (static_cast<float>(j) / count);
                const float a1 = startA + sweep * (static_cast<float>(j + 1) / count);
                triangles.push_back({
                    glm::vec3(g.origin, z),
                    glm::vec3(g.origin + glm::vec2(std::cos(a0), std::sin(a0)) * fanR, z),
                    glm::vec3(g.origin + glm::vec2(std::cos(a1), std::sin(a1)) * fanR, z),
                    sectorColor});
            }
            const glm::vec2 startDir(std::cos(startA), std::sin(startA));
            const glm::vec2 currDir(std::cos(startA + sweep), std::sin(startA + sweep));
            appendBand2D(g.origin, g.origin + startDir * radius, radius * 0.012F, z, glm::vec4(kColorYellow.r, kColorYellow.g, kColorYellow.b, 0.80F), triangles);
            appendBand2D(g.origin, g.origin + currDir * radius, radius * 0.017F, z, kColorYellow, triangles);
        }
        else
        {
            // Resting current-orientation pointer
            appendBand2D(g.origin, g.origin + g.axisX * innerRadius, radius * 0.014F, z, kColorYellow, triangles);
        }

        // Center solid white square
        appendSolidBox2D(g.origin, {1.0F, 0.0F}, {0.0F, 1.0F}, radius * 0.065F, z, hot ? kColorYellow : kColorWhite, triangles);
        static_cast<void>(lines);
        return;
    }

    if (tool == 2)
    {
        const float len = g.scaleLength();
        const float box = g.scaleBoxHalf();
        const float shaftHalf = len * 0.024F;
        const bool hasActive = (active != Handle::None);

        auto colorFor = [&](const Handle part, const glm::vec4 base, const bool linked) -> glm::vec4 {
            const bool hi = (selected == part) || linked;
            glm::vec4 c = hi ? kColorYellow : base;
            if (hasActive && !hi)
                c.a *= 0.35F;
            return c;
        };

        const bool planeSelected = (selected == Handle::ScalePlaneXY || selected == Handle::ScaleUniform);
        const glm::vec4 colX = colorFor(Handle::ScaleX, kColorX, planeSelected);
        const glm::vec4 colY = colorFor(Handle::ScaleY, kColorY, planeSelected);
        const glm::vec4 colDiag = colorFor(Handle::ScalePlaneXY, kColorZ, selected == Handle::ScaleUniform);
        const glm::vec4 colCenter = colorFor(Handle::ScaleUniform, kColorWhite, false);

        const glm::vec2 tipX = g.origin + g.axisX * len;
        const glm::vec2 tipY = g.origin + g.axisY * len;

        // XY 45° diagonal uniform-scale bar
        appendBand2D(
            g.origin + g.axisX * (len * 0.55F),
            g.origin + g.axisY * (len * 0.55F),
            len * 0.018F,
            z,
            colDiag,
            triangles);

        // X shaft + solid end square
        appendBand2D(g.origin + g.axisX * (len * 0.10F), g.origin + g.axisX * (len * 0.90F), shaftHalf, z, colX, triangles);
        appendSolidBox2D(tipX, g.axisX, g.axisY, box, z, colX, triangles);

        // Y shaft + solid end square
        appendBand2D(g.origin + g.axisY * (len * 0.10F), g.origin + g.axisY * (len * 0.90F), shaftHalf, z, colY, triangles);
        appendSolidBox2D(tipY, g.axisX, g.axisY, box, z, colY, triangles);

        // Center solid white square drawn last on top
        appendSolidBox2D(g.origin, {1.0F, 0.0F}, {0.0F, 1.0F}, box * 1.15F, z, colCenter, triangles);
        static_cast<void>(lines);
    }
}

inline void appendOverlayLines(
    const Geometry& g,
    const int tool,
    const bool activeDrag,
    std::vector<Arc::Physics::DebugLine>& out)
{
    std::vector<Arc::Rendering::OverlayTriangle> ignoredTriangles;
    const Handle active = activeDrag
        ? (tool == 1 ? Handle::RotateZ : (tool == 2 ? Handle::ScaleUniform : Handle::None))
        : Handle::None;
    appendOverlay(g, tool, Handle::None, active, std::nullopt, std::nullopt, ignoredTriangles, out);
}
} // namespace Arc::Editor::TransformGizmo2D
