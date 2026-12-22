#pragma once

#include <glm/vec3.hpp>
#include <cmath>

namespace Arc::Scene
{
enum class PhysicsBackend { Box2D, Jolt };

// Scene-owned values only. A runtime freezes this configuration until Stop.
struct PhysicsSettings final
{
    glm::vec3 box2DGravity{0, -9.81F, 0};
    glm::vec3 joltGravity{0, -9.81F, 0};
    bool operator==(const PhysicsSettings&) const = default;
};

inline bool validPhysicsSettings(const PhysicsSettings& value)
{
    const auto gravity = [](glm::vec3 v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)
            && std::abs(v.x) <= 1000 && std::abs(v.y) <= 1000 && std::abs(v.z) <= 1000;
    };
    return gravity(value.box2DGravity) && value.box2DGravity.z == 0 && gravity(value.joltGravity);
}
}
