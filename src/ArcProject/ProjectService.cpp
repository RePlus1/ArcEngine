#include <Arc/Project/ProjectService.h>
#include <Arc/Core/Diagnostics.h>

#include <exception>

namespace Arc::Project
{
bool ProjectService::create(
    const std::filesystem::path& projectFile,
    std::string name,
    std::string* errorMessage)
{
    const auto fail = [this, errorMessage](
        const ProjectIoError error,
        std::string message) {
        lastError_ = error;
        Core::reportDiagnosticFailure(Core::DiagnosticSystem::Project,Core::DiagnosticCode::OperationFailed,{{},diagnosticSession_,{},0},message);
        if (errorMessage != nullptr)
            *errorMessage = std::move(message);
        return false;
    };
    if (context_.has_value())
        return fail(ProjectIoError::ProjectAlreadyOpen,
            "A project is already open in this process");
    if (projectFile.empty() || projectFile.filename().empty() || name.empty())
        return fail(ProjectIoError::InvalidData,
            "Project file path and name are required");

    std::error_code fileError;
    if (std::filesystem::exists(projectFile, fileError))
        return fail(ProjectIoError::FileAlreadyExists,
            "Project file already exists");
    if (fileError)
        return fail(ProjectIoError::IoError,
            "Unable to inspect the project file path");

    ProjectDefinition definition;
    definition.projectId = Core::Uuid::generate();
    definition.name = std::move(name);
    ProjectContext context(definition, projectFile);
    const std::filesystem::path directories[] = {
        context.assetsPath(),
        context.scenesPath(),
        context.scriptsPath(),
        context.settingsPath(),
        context.cachePath(),
        context.assetDatabasePath().parent_path(),
        context.autosavePath().parent_path()
    };
    for (const auto& directory : directories)
    {
        std::filesystem::create_directories(directory, fileError);
        if (fileError)
            return fail(ProjectIoError::IoError,
                "Unable to create the project directory structure");
    }

    std::string saveError;
    if (!ProjectSerializer::saveAtomic(definition, projectFile, &saveError))
        return fail(ProjectIoError::IoError, std::move(saveError));
    context_ = std::move(context);
    lastError_ = ProjectIoError::None;
    try{Core::diagnostics().resolve({{},diagnosticSession_,{},0},Core::DiagnosticSystem::Project);}catch(...){}
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}

bool ProjectService::open(
    const std::filesystem::path& projectFile,
    std::string* errorMessage)
{
    if (context_.has_value())
    {
        lastError_ = ProjectIoError::ProjectAlreadyOpen;
        if (errorMessage != nullptr)
            *errorMessage = "A project is already open in this process";
        return false;
    }

    ProjectLoadResult loaded = ProjectSerializer::load(projectFile);
    if (!loaded)
    {
        Core::reportDiagnosticFailure(Core::DiagnosticSystem::Project,
            loaded.error==ProjectIoError::UnsupportedVersion?Core::DiagnosticCode::UnsupportedVersion:Core::DiagnosticCode::InvalidData,{{},diagnosticSession_,{},0},loaded.message);
        lastError_ = loaded.error;
        if (errorMessage != nullptr)
            *errorMessage = std::move(loaded.message);
        return false;
    }

    try
    {
        ProjectContext context(std::move(*loaded.project), projectFile);
        context_ = std::move(context);
    }
    catch (const std::exception& error)
    {
        lastError_ = ProjectIoError::InvalidData;
        if (errorMessage != nullptr)
            *errorMessage = error.what();
        return false;
    }

    lastError_ = ProjectIoError::None;
    try{Core::diagnostics().resolve({{},diagnosticSession_,{},0},Core::DiagnosticSystem::Project);}catch(...){}
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}

void ProjectService::close() noexcept
{
    if(context_)try{Core::diagnostics().closeSession(context_->definition().projectId,context_->sessionId());}catch(...){}
    context_.reset();
    try{Core::diagnostics().resolve({{},diagnosticSession_,{},0},Core::DiagnosticSystem::Project);}catch(...){}
    lastError_ = ProjectIoError::None;
}
}
