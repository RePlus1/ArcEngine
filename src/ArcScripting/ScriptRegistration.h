#pragma once
#include <sol/sol.hpp>
#include <stdexcept>
#include <string>
#include <utility>

namespace Arc::Scripting
{
template<class F>
void registerMethod(sol::table& table, const std::string& name, F&& function)
{
    if (table.raw_get<sol::object>(name).valid())
        throw std::logic_error("Duplicate Lua method: " + name);
    table.set_function(name, std::forward<F>(function));
}
}
