#include <Arc/Project/ProjectSaveStore.h>
#include <Arc/Core/AtomicFile.h>
#include <nlohmann/json.hpp>
#include <cmath>
#include <fstream>
#include <limits>
#include <set>
#include <vector>
#include <stdexcept>

namespace Arc::Project
{
namespace
{
bool nameValid(std::string_view name, std::size_t maximum)
{
    if (name.empty() || name.size() > maximum) return false;
    for (char c : name)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
            || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    return true;
}
bool physicsCompatible(std::string_view saved,std::string_view current)
{
    if(saved==current)return true;
    try {
        const auto a=nlohmann::json::parse(saved),b=nlohmann::json::parse(current);
        if(a.at("version")!=1||b.at("version")!=1||a.at("worlds")!=b.at("worlds")
            ||a.at("gravity")!=b.at("gravity")||!a.at("entities").is_object()||!b.at("entities").is_object())return false;
        for(const auto& [id,mode]:a.at("entities").items())
            if(b.at("entities").contains(id)&&b.at("entities").at(id)!=mode)return false;
        const auto aa=a.value("attachments",nlohmann::json::object());
        const auto bb=b.value("attachments",nlohmann::json::object());
        if(!aa.is_object()||!bb.is_object())return false;
        for(const auto& [id,mode]:a.at("entities").items())if(b.at("entities").contains(id)) {
            // Existing entities may not silently change their physical owner.
            if(aa.value(id,id)!=bb.value(id,id))return false;
        }
        return true;
    }catch(...){return false;}
}
bool valuesValid(const SaveValues& values, std::string& error)
{
    if (values.size() > 64) { error = "Save slots support at most 64 values"; return false; }
    for (const auto& [key, value] : values)
    {
        if (!nameValid(key, 64)) { error = "Invalid save key"; return false; }
        if (const auto* text = std::get_if<std::string>(&value); text && text->size() > 4096)
        { error = "Save strings cannot exceed 4096 bytes"; return false; }
        if (const auto* number = std::get_if<double>(&value); number && !std::isfinite(*number))
        { error = "Save numbers must be finite"; return false; }
    }
    return true;
}
}
ProjectSaveStore::ProjectSaveStore(const ProjectContext& project)
    : project_(project.definition().projectId), root_(project.root()), directory_(project.root() / ".arc/Saves") {}

bool ProjectSaveStore::slotPath(std::string_view slot, std::filesystem::path& path, std::string& error) const
{
    if (!nameValid(slot, 32)) { error = "Invalid save slot (use letters, digits, underscore or hyphen)"; return false; }
    std::string upper(slot);
    for (auto& c : upper) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL"
        || (upper.size() == 4 && (upper.starts_with("COM") || upper.starts_with("LPT"))
            && upper.back() >= '1' && upper.back() <= '9'))
    { error = "Reserved save slot name"; return false; }
    std::error_code ec;
    const auto root = std::filesystem::weakly_canonical(root_, ec);
    if (ec) { error = "Project root unavailable"; return false; }
    path = std::filesystem::weakly_canonical(directory_ / (std::string(slot) + ".json"), ec);
    const auto relative = path.lexically_relative(root);
    if (ec || relative.empty() || relative.is_absolute() || *relative.begin() == "..")
    { error = "Save path escapes the current project"; return false; }
    auto directory = path.parent_path().lexically_relative(root).generic_string();
    for (auto& c : directory) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (directory != ".arc/saves")
    { error = "Save directory cannot redirect to another project directory"; return false; }
    // Do not follow even an in-project file symlink into another slot or asset.
    const auto logical = directory_ / (std::string(slot) + ".json");
    if (std::filesystem::is_symlink(std::filesystem::symlink_status(logical, ec)))
    { error = "Save slots cannot be symbolic links"; return false; }
    return true;
}
bool ProjectSaveStore::save(std::string_view slot, const SaveValues& values, std::string& error, std::string_view physicsContract) const
{
    try
    {
        if (!valuesValid(values, error)) return false;
        std::filesystem::path path;
        if (!slotPath(slot, path, error)) return false;
        nlohmann::json data = nlohmann::json::object();
        for (const auto& [key, value] : values)
            std::visit([&](const auto& v) { data[key] = v; }, value);
        nlohmann::json document{{"formatVersion", physicsContract.empty()?1:2}, {"projectUuid", project_.toString()}, {"values", data}};
        if(!physicsContract.empty())document["physicsContract"]=physicsContract;
        const auto text=document.dump(2)+"\n";
        if (text.size() > 64 * 1024) { error = "Save slot exceeds 64 KiB"; return false; }
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) { error = "Unable to create project save directory"; return false; }
        // Recheck after directory creation before the adjacent temporary file is opened.
        if (!slotPath(slot, path, error)) return false;
        return Core::writeTextFileAtomic(path, text, &error);
    }
    catch (const std::exception& exception) { error = exception.what(); return false; }
}
bool ProjectSaveStore::load(std::string_view slot, SaveValues& values, std::string& error,
    std::string_view physicsContract, bool allowLegacyBox2D) const
{
    try
    {
        std::filesystem::path path;
        if (!slotPath(slot, path, error)) return false;
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        if (ec) { error = "Save slot is missing or unavailable"; return false; }
        if (size > 64 * 1024) { error = "Save slot exceeds 64 KiB"; return false; }
        std::ifstream input(path, std::ios::binary);
        if (!input) { error = "Unable to open save slot"; return false; }
        std::vector<std::set<std::string>> keys;
        auto callback = [&keys](int depth, nlohmann::json::parse_event_t event, nlohmann::json& value) {
            if (depth > 4) throw std::runtime_error("Save nesting limit exceeded");
            if (event == nlohmann::json::parse_event_t::object_start) keys.emplace_back();
            if (event == nlohmann::json::parse_event_t::key)
                if (!keys.back().emplace(value.get<std::string>()).second) throw std::runtime_error("Duplicate save key");
            if (event == nlohmann::json::parse_event_t::object_end) keys.pop_back();
            return true;
        };
        const auto json = nlohmann::json::parse(input, callback);
        if (!json.is_object() || !json.contains("formatVersion")
            || !json.at("formatVersion").is_number_integer()
            || (json.at("formatVersion") != 1 && json.at("formatVersion") != 2)
            || json.value("projectUuid", "") != project_.toString()
            || !json.contains("values") || !json.at("values").is_object())
        { error = "Invalid, foreign or unsupported save format"; return false; }
        const bool legacy=json.at("formatVersion")==1;
        if ((legacy && (json.size()!=3 || (!physicsContract.empty()&&!allowLegacyBox2D)))
            || (!legacy && (json.size()!=4 || !json.contains("physicsContract")
                || !json.at("physicsContract").is_string() || physicsContract.empty()
                || !physicsCompatible(json.at("physicsContract").get<std::string>(),physicsContract))))
        { error="Save physics backend/world configuration is incompatible; explicit migration is required";return false; }
        SaveValues candidate;
        for (const auto& [key, value] : json.at("values").items())
        {
            if (value.is_boolean()) candidate[key] = value.get<bool>();
            else if (value.is_string()) candidate[key] = value.get<std::string>();
            else if (value.is_number_unsigned())
            {
                const auto integer = value.get<std::uint64_t>();
                if (integer > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
                { error = "Save integer is out of range"; return false; }
                candidate[key] = static_cast<std::int64_t>(integer);
            }
            else if (value.is_number_integer()) candidate[key] = value.get<std::int64_t>();
            else if (value.is_number_float()) candidate[key] = value.get<double>();
            else { error = "Save values must be scalar booleans, numbers or strings"; return false; }
        }
        if (!valuesValid(candidate, error)) return false;
        values = std::move(candidate);
        error.clear();
        return true;
    }
    catch (const std::exception& exception) { error = exception.what(); return false; }
}
bool ProjectSaveStore::exists(std::string_view slot) const
{
    std::filesystem::path path;
    std::string error;
    std::error_code ec;
    return slotPath(slot, path, error) && std::filesystem::is_regular_file(path, ec) && !ec;
}
}
