#pragma once

#include <filesystem>
#include <functional>

namespace Arc::Assets { class AssetRegistry; }
namespace Arc::Project { class ProjectContext; }
namespace Arc::Editor
{
class EditorServices;
bool runAtlasMergeSmoke(EditorServices&, const Project::ProjectContext&,
                        Assets::AssetRegistry&, const std::filesystem::path&, const std::function<void(bool)>&);
}
