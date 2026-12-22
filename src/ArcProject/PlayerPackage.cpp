#include <Arc/Project/PlayerPackage.h>
#include <Arc/Project/Project.h>
#include <Arc/Core/Path.h>
#include <nlohmann/json.hpp>
#include <fstream>

std::optional<std::filesystem::path> Arc::Project::resolvePlayerProject(
    const std::filesystem::path& directory, std::string& error)
{
    try
    {
        const auto config = directory / "game.runtime.json";
        std::filesystem::path relative = "project/SampleGame.arcproj";
        if (std::filesystem::exists(config))
        {
            if (std::filesystem::file_size(config) > 4096)
            { error = "Runtime boot configuration exceeds 4 KiB"; return {}; }
            std::ifstream input(config, std::ios::binary);
            const auto json = nlohmann::json::parse(input);
            if (!json.is_object() || json.size() != 2 || !json.contains("formatVersion")
                || !json.at("formatVersion").is_number_integer() || json.at("formatVersion") != 1
                || !json.contains("project") || !json.at("project").is_string())
            { error = "Invalid runtime boot configuration"; return {}; }
            const auto text = json.at("project").get<std::string>();
            if (text.find(':') != std::string::npos || text.find('\\') != std::string::npos)
            { error = "Runtime project path must be a portable relative path"; return {}; }
            relative = Core::pathFromUtf8(text);
            if (!isSafeProjectRelativePath(relative) || relative.extension() != ".arcproj")
            { error = "Runtime project path is invalid"; return {}; }
        }
        const auto root = std::filesystem::weakly_canonical(directory);
        const auto project = std::filesystem::weakly_canonical(directory / relative);
        const auto path = project.lexically_relative(root);
        if (path.empty() || path.is_absolute() || *path.begin() == "..")
        { error = "Runtime project path escapes the game directory"; return {}; }
        error.clear();
        return project;
    }
    catch (const std::exception& exception) { error = exception.what(); return {}; }
}
