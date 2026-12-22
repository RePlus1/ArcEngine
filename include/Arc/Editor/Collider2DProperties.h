#pragma once
#include <Arc/Scene/Components.h>
#include <string_view>
namespace Arc::Editor {
// Presentation only; dormant values stay persisted and undoable.
[[nodiscard]] inline bool collider2DPropertyApplies(const Scene::BoxCollider2DComponent& c,std::string_view property) noexcept {
    if(property=="size")return c.shape==0;
    if(property=="radius")return c.shape==1||c.shape==2;
    if(property=="halfHeight")return c.shape==2;
    return true;
}
[[nodiscard]] inline bool characterControllerPropertyApplies(const Scene::CharacterControllerComponent& c,std::string_view property) noexcept {
    if(property=="size")return c.shape==1;
    if(property=="radius"||property=="halfHeight")return c.shape==0;
    return true;
}
}
