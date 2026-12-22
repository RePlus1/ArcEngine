#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdlib>

namespace Arc::Scripting
{
struct LuaMemoryBudget
{
    std::size_t used = 0;
    std::size_t limit = 0;
    bool enforcing = false;
};

inline void* budgetAllocate(void* data, void* pointer, std::size_t oldSize, std::size_t newSize)
{
    auto& budget = *static_cast<LuaMemoryBudget*>(data);
    if (pointer == nullptr) oldSize = 0;
    if (newSize == 0)
    {
        std::free(pointer);
        budget.used -= oldSize;
        return nullptr;
    }
    if (budget.enforcing && newSize > oldSize
        && newSize - oldSize > budget.limit - std::min(budget.used, budget.limit))
        return nullptr;
    void* result = std::realloc(pointer, newSize);
    if (result != nullptr) budget.used = budget.used - oldSize + newSize;
    return result;
}
}
