#include <Arc/Assets/AssetDatabaseSerializer.h>

#include <Arc/Assets/AssetRegistry.h>

#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>
#include <limits>
#include <system_error>
#include <unordered_set>
#include <utility>

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#include <Windows.h>
#endif

namespace Arc::Assets
{
namespace
{
using Json = nlohmann::json;

AssetDatabaseLoadResult failure(
    const AssetDatabaseIoError error,
    std::string message)
{
    return {std::nullopt, error, std::move(message)};
}

bool readUint32(const Json& value, std::uint32_t& output)
{
    if (!value.is_number_unsigned())
        return false;
    const std::uint64_t wideValue = value.get<std::uint64_t>();
    if (wideValue > std::numeric_limits<std::uint32_t>::max())
        return false;
    output = static_cast<std::uint32_t>(wideValue);
    return true;
}

std::optional<AssetType> parseAssetType(const std::string_view name)
{
    if (name == "Model") return AssetType::Model;
    if (name == "Skeleton") return AssetType::Skeleton;
    if (name == "SkinnedMesh") return AssetType::SkinnedMesh;
    if (name == "AnimationClip") return AssetType::AnimationClip;
    if (name == "Mesh") return AssetType::Mesh;
    if (name == "Material") return AssetType::Material;
    if (name == "Flipbook") return AssetType::Flipbook;
    if (name == "AnimationGraph") return AssetType::AnimationGraph;
    if (name == "CollisionMesh") return AssetType::CollisionMesh;
    if (name == "Texture")
        return AssetType::Texture;
    if (name == "Audio")
        return AssetType::Audio;
    if (name == "Font")
        return AssetType::Font;
    if (name == "Script")
        return AssetType::Script;
    if (name == "Prefab")
        return AssetType::Prefab;
    if (name == "Scene")
        return AssetType::Scene;
    return std::nullopt;
}

std::string_view databaseStatusName(const AssetImportStatus status)
{
    switch (status)
    {
    case AssetImportStatus::NotImported:
        return "NotImported";
    case AssetImportStatus::Importing:
        return "Importing";
    case AssetImportStatus::Ready:
        return "Ready";
    case AssetImportStatus::Failed:
        return "Failed";
    case AssetImportStatus::Missing:
        return "Missing";
    }
    return "NotImported";
}

std::optional<AssetImportStatus> parseStatus(const std::string_view name)
{
    if (name == "NotImported")
        return AssetImportStatus::NotImported;
    if (name == "Importing")
        return AssetImportStatus::Importing;
    if (name == "Ready")
        return AssetImportStatus::Ready;
    if (name == "Failed")
        return AssetImportStatus::Failed;
    if (name == "Missing")
        return AssetImportStatus::Missing;
    return std::nullopt;
}

Json serializeSettings(const AssetImportSettings& settings)
{
    Json result = Json::object();
    for (const auto& [name, value] : settings)
    {
        std::visit([&result, &name](const auto& typedValue) {
            result[name] = typedValue;
        }, value);
    }
    return result;
}

std::optional<AssetImportSettings> deserializeSettings(const Json& json)
{
    if (!json.is_object())
        return std::nullopt;

    AssetImportSettings result;
    for (const auto& [name, value] : json.items())
    {
        if (name.empty())
            return std::nullopt;
        if (value.is_boolean())
            result.emplace(name, value.get<bool>());
        else if (value.is_number_integer())
            result.emplace(name, value.get<std::int64_t>());
        else if (value.is_number_unsigned())
        {
            const std::uint64_t wideValue = value.get<std::uint64_t>();
            if (wideValue > static_cast<std::uint64_t>(
                    std::numeric_limits<std::int64_t>::max()))
            {
                return std::nullopt;
            }
            result.emplace(name, static_cast<std::int64_t>(wideValue));
        }
        else if (value.is_number_float())
        {
            const double number = value.get<double>();
            if (!std::isfinite(number))
                return std::nullopt;
            result.emplace(name, number);
        }
        else if (value.is_string())
            result.emplace(name, value.get<std::string>());
        else
            return std::nullopt;
    }
    return result;
}

std::optional<AssetRecord> deserializeRecord(const Json& json)
{
    if (!json.is_object()
        || !json.contains("uuid") || !json["uuid"].is_string()
        || !json.contains("type") || !json["type"].is_string()
        || !json.contains("path") || !json["path"].is_string()
        || !json.contains("status") || !json["status"].is_string()
        || !json.contains("importer") || !json["importer"].is_object()
        || !json.contains("settings")
        || !json.contains("contentHash") || !json["contentHash"].is_string()
        || !json.contains("cachePath") || !json["cachePath"].is_string()
        || !json.contains("dependencies") || !json["dependencies"].is_array()
        || !json.contains("error") || !json["error"].is_string())
    {
        return std::nullopt;
    }

    const auto id = Core::Uuid::parse(json["uuid"].get<std::string>());
    const auto type = parseAssetType(json["type"].get<std::string>());
    const auto status = parseStatus(json["status"].get<std::string>());
    const auto settings = deserializeSettings(json["settings"]);
    const Json& importer = json["importer"];
    std::uint32_t importerVersion = 0;
    if (!id.has_value() || !type.has_value() || !status.has_value()
        || !settings.has_value()
        || !importer.contains("name") || !importer["name"].is_string()
        || !importer.contains("version")
        || !readUint32(importer["version"], importerVersion))
    {
        return std::nullopt;
    }

    std::vector<Core::Uuid> dependencies;
    std::unordered_set<Core::Uuid> uniqueDependencies;
    for (const Json& value : json["dependencies"])
    {
        if (!value.is_string())
            return std::nullopt;
        const auto dependency = Core::Uuid::parse(value.get<std::string>());
        if (!dependency.has_value() || !uniqueDependencies.emplace(*dependency).second)
            return std::nullopt;
        dependencies.push_back(*dependency);
    }

    AssetRecord record;
    record.id = *id;
    record.type = *type;
    record.relativePath = std::filesystem::path(
        json["path"].get<std::string>());
    record.status = *status;
    record.importer = importer["name"].get<std::string>();
    record.importerVersion = importerVersion;
    record.importSettings = std::move(*settings);
    record.contentHash = json["contentHash"].get<std::string>();
    record.cachePath = std::filesystem::path(
        json["cachePath"].get<std::string>());
    record.dependencies = std::move(dependencies);
    record.errorMessage = json["error"].get<std::string>();
    return record;
}
}

bool AssetDatabaseSerializer::serialize(
    const AssetRegistry& registry,
    std::string& output,
    std::string* errorMessage)
{
    Json assets = Json::array();
    for (const AssetRecord& record : registry.records())
    {
        AssetRegistry validator;
        if (!validator.registerAsset(record))
        {
            if (errorMessage != nullptr)
                *errorMessage = "Asset database contains an invalid record";
            return false;
        }

        Json dependencies = Json::array();
        for (const Core::Uuid dependency : record.dependencies)
            dependencies.push_back(dependency.toString());
        assets.push_back({
            {"uuid", record.id.toString()},
            {"type", assetTypeName(record.type)},
            {"path", record.relativePath.generic_string()},
            {"status", databaseStatusName(record.status)},
            {"importer", {
                {"name", record.importer},
                {"version", record.importerVersion}
            }},
            {"settings", serializeSettings(record.importSettings)},
            {"contentHash", record.contentHash},
            {"cachePath", record.cachePath.generic_string()},
            {"dependencies", std::move(dependencies)},
            {"error", record.errorMessage}
        });
    }

    const Json database{
        {"formatVersion", currentAssetDatabaseFormatVersion},
        {"assets", std::move(assets)}
    };
    output = database.dump(2) + '\n';
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}

AssetDatabaseLoadResult AssetDatabaseSerializer::deserialize(
    const std::string_view text)
{
    const Json json = Json::parse(text, nullptr, false);
    if (json.is_discarded() || !json.is_object())
        return failure(AssetDatabaseIoError::InvalidJson, "Asset database is not valid JSON");

    std::uint32_t version = 0;
    if (!json.contains("formatVersion")
        || !readUint32(json["formatVersion"], version))
    {
        return failure(AssetDatabaseIoError::InvalidData, "Asset database formatVersion is missing or invalid");
    }
    if (!isSupportedAssetDatabaseFormatVersion(version))
        return failure(AssetDatabaseIoError::UnsupportedVersion, "Asset database format version is unsupported");
    if (!json.contains("assets") || !json["assets"].is_array())
        return failure(AssetDatabaseIoError::InvalidData, "Asset database assets collection is missing or invalid");

    std::vector<AssetRecord> records;
    records.reserve(json["assets"].size());
    for (const Json& value : json["assets"])
    {
        auto record = deserializeRecord(value);
        if (!record.has_value())
            return failure(AssetDatabaseIoError::InvalidData, "Asset database contains an invalid record");
        records.push_back(std::move(*record));
    }

    AssetRegistry validator;
    if (!validator.replaceRecords(records))
        return failure(AssetDatabaseIoError::InvalidData, "Asset database contains duplicate or unsafe records");
    return {std::move(records), AssetDatabaseIoError::None, {}};
}

AssetDatabaseLoadResult AssetDatabaseSerializer::load(
    const std::filesystem::path& path)
{
    std::error_code error;
    if (!std::filesystem::exists(path, error))
    {
        const bool missing = !error
            || error == std::errc::no_such_file_or_directory;
        return failure(
            missing ? AssetDatabaseIoError::FileNotFound : AssetDatabaseIoError::IoError,
            missing ? "Asset database file does not exist" : "Unable to inspect the asset database file");
    }
    error.clear();
    if (!std::filesystem::is_regular_file(path, error))
        return failure(AssetDatabaseIoError::IoError, "Asset database path is not a regular file");

    std::ifstream input(path, std::ios::binary);
    if (!input)
        return failure(AssetDatabaseIoError::IoError, "Unable to open the asset database file");
    const std::string text(
        std::istreambuf_iterator<char>{input},
        std::istreambuf_iterator<char>{});
    if (!input.good() && !input.eof())
        return failure(AssetDatabaseIoError::IoError, "Unable to read the asset database file");
    return deserialize(text);
}

bool AssetDatabaseSerializer::saveAtomic(
    const AssetRegistry& registry,
    const std::filesystem::path& path,
    std::string* errorMessage)
{
    const auto fail = [errorMessage](std::string message) {
        if (errorMessage != nullptr)
            *errorMessage = std::move(message);
        return false;
    };
    if (path.empty() || path.filename().empty())
        return fail("Asset database path is empty");

    std::string data;
    if (!serialize(registry, data, errorMessage))
        return false;

    const std::filesystem::path parent = path.parent_path();
    std::error_code error;
    if (!parent.empty())
    {
        std::filesystem::create_directories(parent, error);
        if (error)
            return fail("Unable to create the asset database directory");
    }

    std::filesystem::path temporary = path;
    temporary += "." + Core::Uuid::generate().toString() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output)
            return fail("Unable to open the temporary asset database file");
        output.write(data.data(), static_cast<std::streamsize>(data.size()));
        output.flush();
        if (!output)
        {
            output.close();
            std::filesystem::remove(temporary, error);
            return fail("Unable to write the temporary asset database file");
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
        return fail("Unable to atomically replace the asset database file");
    }
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}
}
