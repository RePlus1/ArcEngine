#pragma once
#include <Arc/Scene/Components.h>
namespace Arc::Assets
{
std::vector<Core::Uuid> scriptComponentDependencies(const Scene::ScriptComponent& components);
}
