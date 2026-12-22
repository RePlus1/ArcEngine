#pragma once
#include <Arc/Physics/ScenePhysics.h>
#include <sol/sol.hpp>

namespace Arc::Scripting
{
void installPhysicsBindings(sol::state_view lua,sol::table environment,sol::table physicsApi,
    Scene::Scene& scene,Scene::Entity entity,Physics::ScenePhysics* physics);
}
