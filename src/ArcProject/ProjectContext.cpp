#include <Arc/Project/ProjectContext.h>
#include <Arc/Project/ProjectSerializer.h>

#include <stdexcept>
#include <utility>

namespace Arc::Project
{
ProjectContext::ProjectContext(
    ProjectDefinition definition,
    std::filesystem::path projectFile)
    : definition_(std::move(definition))
    , sessionId_(Core::Uuid::generate())
{
    if (!isValidProjectDefinition(definition_))
        throw std::invalid_argument("Project definition is invalid");
    if (projectFile.empty() || projectFile.filename().empty())
        throw std::invalid_argument("Project file path is invalid");

    projectFile_ = std::filesystem::absolute(projectFile).lexically_normal();
    root_ = projectFile_.parent_path();
    assetsPath_ = (root_ / definition_.paths.assets).lexically_normal();
    scenesPath_ = (root_ / definition_.paths.scenes).lexically_normal();
    scriptsPath_ = (root_ / definition_.paths.scripts).lexically_normal();
    settingsPath_ = (root_ / definition_.paths.settings).lexically_normal();
    cachePath_ = (root_ / definition_.paths.cache).lexically_normal();
    assetDatabasePath_ =
        (root_ / definition_.paths.assetDatabase).lexically_normal();
    autosavePath_ = (root_ / definition_.paths.autosave).lexically_normal();
}

bool ProjectContext::setStartupScene(
    std::optional<Core::Uuid> scene,
    std::string* errorMessage)
{
    if (scene.has_value() && !scene->isValid())
    {
        if (errorMessage != nullptr)
            *errorMessage = "Startup scene UUID is invalid";
        return false;
    }
    if (definition_.startupScene == scene)
    {
        if (errorMessage != nullptr)
            errorMessage->clear();
        return true;
    }

    ProjectDefinition updated = definition_;
    updated.startupScene = scene;
    std::string saveError;
    if (!ProjectSerializer::saveAtomic(updated, projectFile_, &saveError))
    {
        if (errorMessage != nullptr)
            *errorMessage = std::move(saveError);
        return false;
    }
    definition_ = std::move(updated);
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}
}
