#pragma once
#include <Arc/Scene/EditorEntityIcons.h>

namespace Arc::Rendering::EntityIconAtlas
{
// Columns match scripts/embed_entity_icons.py. Rows are normal and selected.
inline unsigned sourceSize(float physicalSize)
{
    return physicalSize <= 32 ? 32 : physicalSize <= 64 ? 64 : physicalSize <= 128 ? 128 : 256;
}

inline glm::vec4 uv(const Scene::EntityIcon& icon, unsigned size)
{
    unsigned column = 0;
    switch (icon.kind) {
    case Scene::EntityIconKind::Camera: column = icon.primary ? 1 : 0; break;
    case Scene::EntityIconKind::DirectionalLight: column = 2; break;
    case Scene::EntityIconKind::PointLight: column = 3; break;
    case Scene::EntityIconKind::SpotLight: column = 4; break;
    case Scene::EntityIconKind::Origin: return {0,0,1,1}; // solid marker, no atlas
    }
    const float stride = float(size + 2);
    const float x = column * stride + 1, y = (icon.selected ? stride : 0) + 1;
    return glm::vec4(x, y, x + size, y + size) / (stride * glm::vec4(5, 2, 5, 2));
}
}
