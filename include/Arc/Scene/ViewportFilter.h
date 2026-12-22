#pragma once

#include <Arc/Core/Uuid.h>
#include <array>
#include <map>

namespace Arc::Editor { class ViewportPreferences; }

namespace Arc::Scene
{
enum class ViewportHelper {
    CameraIcon, CameraFrustum, LightIcon, LightRange, MeshBounds, SpriteBorder,
    Collider, Skeleton, Guides, TransformGizmo, Origin, Count
};

struct ViewportFlags {
    bool visible = true;
    bool pickable = true;
    bool helpers = true;
    bool operator==(const ViewportFlags&) const = default;
};

struct ViewportState {
    ViewportFlags self, subtree, inherited, effective;
};

// Immutable, view-local snapshot. Never retained by a runtime Scene.
class ViewportFilter {
public:
    [[nodiscard]] ViewportState state(Core::Uuid id) const {
        const auto it = states_.find(id);
        return it == states_.end() ? ViewportState{} : it->second;
    }
    [[nodiscard]] bool visible(Core::Uuid id) const { return state(id).effective.visible; }
    [[nodiscard]] bool pickable(Core::Uuid id) const { return state(id).effective.pickable; }
    [[nodiscard]] bool enabled(ViewportHelper type) const {
        return enabled_.at(static_cast<std::size_t>(type));
    }
    [[nodiscard]] bool show(Core::Uuid id, ViewportHelper type) const {
        return enabled(type) && state(id).effective.helpers;
    }
    [[nodiscard]] bool hit(Core::Uuid id, ViewportHelper type) const {
        return show(id,type) && pickable(id);
    }
private:
    friend class Arc::Editor::ViewportPreferences;
    std::map<Core::Uuid, ViewportState> states_;
    std::array<bool, static_cast<std::size_t>(ViewportHelper::Count)> enabled_ = [] {
        std::array<bool, static_cast<std::size_t>(ViewportHelper::Count)> flags{};
        flags.fill(true);
        return flags;
    }();
};
}
