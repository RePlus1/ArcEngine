#pragma once
#include <Arc/Core/SurfaceMaterial.h>
#include <functional>
#include <map>
#include <set>
#include <vector>

namespace Arc::Scripting
{
// A scene generation owns its allow-list. Scripts never receive registry or filesystem handles.
struct ScriptRenderResources
{
    std::map<Core::Uuid, std::vector<Core::Uuid>> defaults;
    std::map<Core::Uuid, Core::SurfaceMaterial> materials;
    std::set<Core::Uuid> textures;
    std::function<void(ScriptRenderResources&, Core::Uuid)> loadSurface;
};
}
