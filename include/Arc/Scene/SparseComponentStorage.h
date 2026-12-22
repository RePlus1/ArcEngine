#pragma once

#include <Arc/Core/Uuid.h>

#include <span>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Arc::Scene::Detail
{
// Component addresses are valid until the next insertion/removal in this pool.
template<class Component>
class SparseComponentStorage
{
    static_assert(std::is_copy_constructible_v<Component> || std::is_nothrow_move_constructible_v<Component>);
public:
    [[nodiscard]] bool contains(Core::Uuid id) const { return sparse_.contains(id); }
    [[nodiscard]] Component* find(Core::Uuid id)
    {
        const auto slot = sparse_.find(id);
        return slot == sparse_.end() ? nullptr : &values_[slot->second];
    }
    [[nodiscard]] const Component* find(Core::Uuid id) const
    {
        const auto slot = sparse_.find(id);
        return slot == sparse_.end() ? nullptr : &values_[slot->second];
    }

    [[nodiscard]] std::size_t index(Core::Uuid id) const { return sparse_.at(id); }
    [[nodiscard]] std::span<const Component> values() const { return values_; }

    template<class... Args>
    Component& emplace(Core::Uuid id, Args&&... args)
    {
        const auto [slot, inserted] = sparse_.try_emplace(id, values_.size());
        if (!inserted) throw std::logic_error("Entity already owns this component");
        try {
            ids_.push_back(id);
            try { values_.emplace_back(std::forward<Args>(args)...); }
            catch (...) { ids_.pop_back(); throw; }
        } catch (...) { sparse_.erase(slot); throw; }
        return values_.back();
    }

    bool erase(Core::Uuid id)
    {
        const auto slot = sparse_.find(id);
        if (slot == sparse_.end()) return false;
        const auto index = slot->second;
        if (index != values_.size() - 1) {
            if constexpr (std::is_nothrow_move_assignable_v<Component>)
                values_[index] = std::move(values_.back());
            else
                moveAssignForErase(values_[index], values_.back());
            ids_[index] = ids_.back();
            sparse_.at(ids_[index]) = index;
        }
        values_.pop_back();
        ids_.pop_back();
        sparse_.erase(slot);
        return true;
    }

    [[nodiscard]] std::span<const Core::Uuid> ids() const { return ids_; }

    friend void swap(SparseComponentStorage& first, SparseComponentStorage& second) noexcept
    {
        first.values_.swap(second.values_);
        first.ids_.swap(second.ids_);
        first.sparse_.swap(second.sparse_);
    }
private:
    std::vector<Component> values_;
    std::vector<Core::Uuid> ids_;
    std::unordered_map<Core::Uuid, std::size_t> sparse_;
};
}
