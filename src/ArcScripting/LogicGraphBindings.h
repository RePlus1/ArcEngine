#pragma once
#include <Arc/Scene/Scene.h>
#include <sol/sol.hpp>

namespace Arc::Scripting {
std::string graphSnapshot(sol::object value);
sol::object graphReadNativeField(sol::state_view lua, Scene::Scene& scene, Scene::Entity target,
    const std::string& component,const std::string& field);
bool graphWriteNativeField(Scene::Scene& scene, Scene::Entity target,
    const std::string& component,const std::string& field,sol::object value);
}
