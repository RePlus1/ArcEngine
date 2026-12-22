#include <Arc/Project/ProjectSerializer.h>

#include <nlohmann/json.hpp>

#include <fstream>
#include <iterator>
#include <limits>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#include <Windows.h>
#endif

namespace Arc::Project
{
namespace
{
using Json = nlohmann::json;

ProjectLoadResult failure(ProjectIoError error, std::string message)
{
    return {std::nullopt, error, std::move(message)};
}

bool readVersion(const Json& value, std::uint32_t& output)
{
    if (!value.is_number_unsigned())
        return false;
    const auto wide = value.get<std::uint64_t>();
    if (wide > std::numeric_limits<std::uint32_t>::max())
        return false;
    output = static_cast<std::uint32_t>(wide);
    return true;
}

std::optional<std::filesystem::path> readPath(
    const Json& paths,
    const char* name)
{
    if (!paths.contains(name) || !paths[name].is_string())
        return std::nullopt;
    std::filesystem::path path(paths[name].get<std::string>());
    if (!isSafeProjectRelativePath(path))
        return std::nullopt;
    return path.lexically_normal();
}
}

bool ProjectSerializer::serialize(
    const ProjectDefinition& project,
    std::string& output,
    std::string* errorMessage)
{
    if (!isValidProjectDefinition(project))
    {
        if (errorMessage != nullptr)
            *errorMessage = "Project definition is invalid";
        return false;
    }

    const Json json{
        {"formatVersion", project.formatVersion},
        {"projectUuid", project.projectId.toString()},
        {"name", project.name},
        {"startupScene", project.startupScene
            ? Json(project.startupScene->toString()) : Json(nullptr)},
        {"paths", {
            {"assets", project.paths.assets.generic_string()},
            {"scenes", project.paths.scenes.generic_string()},
            {"scripts", project.paths.scripts.generic_string()},
            {"settings", project.paths.settings.generic_string()},
            {"cache", project.paths.cache.generic_string()},
            {"assetDatabase", project.paths.assetDatabase.generic_string()},
            {"autosave", project.paths.autosave.generic_string()}
        }}
    };
    output = json.dump(2) + '\n';
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}

ProjectLoadResult ProjectSerializer::deserialize(const std::string_view text)
{
    const Json json = Json::parse(text, nullptr, false);
    if (json.is_discarded() || !json.is_object())
        return failure(ProjectIoError::InvalidJson, "Project file is not valid JSON");

    std::uint32_t version = 0;
    if (!json.contains("formatVersion")
        || !readVersion(json["formatVersion"], version))
    {
        return failure(ProjectIoError::InvalidData, "Project formatVersion is missing or invalid");
    }
    if (version != currentProjectFormatVersion)
        return failure(ProjectIoError::UnsupportedVersion, "Project format version is unsupported");
    if (!json.contains("projectUuid") || !json["projectUuid"].is_string()
        || !json.contains("name") || !json["name"].is_string()
        || !json.contains("startupScene")
        || !json.contains("paths") || !json["paths"].is_object())
    {
        return failure(ProjectIoError::InvalidData, "Project file is missing required fields");
    }

    const auto projectId = Core::Uuid::parse(json["projectUuid"].get<std::string>());
    std::optional<Core::Uuid> startupScene;
    if (json["startupScene"].is_string())
        startupScene = Core::Uuid::parse(json["startupScene"].get<std::string>());
    else if (!json["startupScene"].is_null())
        return failure(ProjectIoError::InvalidData, "Project startupScene is invalid");

    const Json& paths = json["paths"];
    const auto assets = readPath(paths, "assets");
    const auto scenes = readPath(paths, "scenes");
    const auto scripts = readPath(paths, "scripts");
    const auto settings = readPath(paths, "settings");
    const auto cache = readPath(paths, "cache");
    const auto assetDatabase = readPath(paths, "assetDatabase");
    const auto autosave = readPath(paths, "autosave");
    if (!projectId.has_value()
        || (json["startupScene"].is_string() && !startupScene.has_value())
        || !assets || !scenes || !scripts || !settings || !cache
        || !assetDatabase || !autosave)
    {
        return failure(ProjectIoError::InvalidData, "Project file contains invalid identifiers or paths");
    }

    ProjectDefinition project;
    project.formatVersion = version;
    project.projectId = *projectId;
    project.name = json["name"].get<std::string>();
    project.startupScene = startupScene;
    project.paths = {
        *assets,
        *scenes,
        *scripts,
        *settings,
        *cache,
        *assetDatabase,
        *autosave
    };
    if (!isValidProjectDefinition(project))
        return failure(ProjectIoError::InvalidData, "Project definition is invalid");
    return {std::move(project), ProjectIoError::None, {}};
}

ProjectLoadResult ProjectSerializer::load(const std::filesystem::path& path)
{
    std::error_code error;
    if (!std::filesystem::exists(path, error))
    {
        const bool missing = !error
            || error == std::errc::no_such_file_or_directory;
        return failure(
            missing ? ProjectIoError::FileNotFound : ProjectIoError::IoError,
            missing ? "Project file does not exist" : "Unable to inspect the project file");
    }
    error.clear();
    if (!std::filesystem::is_regular_file(path, error))
        return failure(ProjectIoError::IoError, "Project path is not a regular file");

    std::ifstream input(path, std::ios::binary);
    if (!input)
        return failure(ProjectIoError::IoError, "Unable to open the project file");
    const std::string text(
        std::istreambuf_iterator<char>{input},
        std::istreambuf_iterator<char>{});
    if (!input.good() && !input.eof())
        return failure(ProjectIoError::IoError, "Unable to read the project file");
    return deserialize(text);
}

bool ProjectSerializer::saveAtomic(
    const ProjectDefinition& project,
    const std::filesystem::path& path,
    std::string* errorMessage)
{
    const auto fail = [errorMessage](std::string message) {
        if (errorMessage != nullptr)
            *errorMessage = std::move(message);
        return false;
    };
    if (path.empty() || path.filename().empty())
        return fail("Project file path is invalid");

    std::string data;
    if (!serialize(project, data, errorMessage))
        return false;

    std::error_code error;
    if(std::filesystem::exists(path,error)) {
        const auto existing=load(path);
        if(!existing)return fail("Existing project is invalid or unsupported; refusing overwrite: "+existing.message);
    }
    if(error)return fail("Unable to inspect existing project file");
    const auto parent = path.parent_path();
    if (!parent.empty())
    {
        std::filesystem::create_directories(parent, error);
        if (error)
            return fail("Unable to create the project directory");
    }

    std::filesystem::path temporary = path;
    temporary += "." + Core::Uuid::generate().toString() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output)
            return fail("Unable to open the temporary project file");
        output.write(data.data(), static_cast<std::streamsize>(data.size()));
        output.flush();
        if (!output)
        {
            output.close();
            std::filesystem::remove(temporary, error);
            return fail("Unable to write the temporary project file");
        }
    }

    bool replaced = false;
#if defined(_WIN32)
    replaced = MoveFileExW(
        temporary.c_str(),
        path.c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::filesystem::rename(temporary, path, error);
    replaced = !error;
#endif
    if (!replaced)
    {
        std::filesystem::remove(temporary, error);
        return fail("Unable to atomically replace the project file");
    }
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}
}
