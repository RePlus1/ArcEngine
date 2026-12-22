#pragma once

#include <Arc/Core/Uuid.h>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <span>
#include <stdexcept>
#include <vector>

namespace Arc::Scene
{
// A homogeneous, runtime-only group. Dense indices change on erase.
class InstancePool final
{
public:
    static constexpr std::size_t maximumInstances = 1'000'000;
    explicit InstancePool(Core::Uuid resource) : resource_(resource) {}
    [[nodiscard]] Core::Uuid resource() const noexcept { return resource_; }
    [[nodiscard]] std::size_t size() const noexcept { return positions_.size(); }
    [[nodiscard]] std::span<glm::vec3> positions() noexcept { return positions_; }
    [[nodiscard]] std::span<const glm::vec3> positions() const noexcept { return positions_; }
    [[nodiscard]] std::span<glm::quat> rotations() noexcept { return rotations_; }
    [[nodiscard]] std::span<const glm::quat> rotations() const noexcept { return rotations_; }
    [[nodiscard]] std::span<glm::vec3> scales() noexcept { return scales_; }
    [[nodiscard]] std::span<const glm::vec3> scales() const noexcept { return scales_; }

    void reserve(std::size_t count)
    {
        if (count > maximumInstances) throw std::length_error("Instance pool exceeds its capacity");
        positions_.reserve(count);
        rotations_.reserve(count);
        scales_.reserve(count);
    }

    std::size_t append(glm::vec3 position, glm::quat rotation = {1, 0, 0, 0}, glm::vec3 scale = glm::vec3(1))
    {
        const auto index = size();
        if (index == maximumInstances) throw std::length_error("Instance pool exceeds its capacity");
        if (index == std::min({positions_.capacity(), rotations_.capacity(), scales_.capacity()}))
            reserve(std::min(maximumInstances, std::max(std::size_t(16), index * 2)));
        positions_.push_back(position);
        rotations_.push_back(rotation);
        scales_.push_back(scale);
        return index;
    }

    bool erase(std::size_t index) noexcept
    {
        if (index >= size()) return false;
        auto eraseColumn = [index](auto& column) {
            column[index] = column.back();
            column.pop_back();
        };
        eraseColumn(positions_);
        eraseColumn(rotations_);
        eraseColumn(scales_);
        return true;
    }

private:
    Core::Uuid resource_;
    std::vector<glm::vec3> positions_;
    std::vector<glm::quat> rotations_;
    std::vector<glm::vec3> scales_;
};
}
