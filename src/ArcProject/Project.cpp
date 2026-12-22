#include <Arc/Project/Project.h>

#include <array>

namespace Arc::Project
{
bool isSafeProjectRelativePath(const std::filesystem::path& path) noexcept
{
    if (path.empty() || path.is_absolute() || path.has_root_name()
        || path.has_root_directory())
    {
        return false;
    }

    for (const auto& component : path)
    {
        if (component == "..")
            return false;
    }
    const std::filesystem::path normalized = path.lexically_normal();
    return !normalized.empty() && normalized != ".";
}

bool isValidProjectDefinition(const ProjectDefinition& definition) noexcept
{
    if (definition.formatVersion != currentProjectFormatVersion
        || !definition.projectId.isValid()
        || definition.name.empty()
        || (definition.startupScene.has_value()
            && !definition.startupScene->isValid()))
    {
        return false;
    }

    const std::array paths{
        definition.paths.assets,
        definition.paths.scenes,
        definition.paths.scripts,
        definition.paths.settings,
        definition.paths.cache,
        definition.paths.assetDatabase,
        definition.paths.autosave
    };
    for (const auto& path : paths)
    {
        if (!isSafeProjectRelativePath(path))
            return false;
    }
    for (std::size_t left = 0; left < paths.size(); ++left)
    {
        for (std::size_t right = left + 1; right < paths.size(); ++right)
        {
            if (paths[left].lexically_normal()
                == paths[right].lexically_normal())
            {
                return false;
            }
        }
    }
    return true;
}
}
