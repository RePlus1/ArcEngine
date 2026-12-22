#include <Arc/Assets/AssetMetadataSerializer.h>

#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>
#include <limits>
#include <system_error>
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

AssetMetadataLoadResult failure(
    const AssetMetadataIoError error,
    std::string message)
{
    return {std::nullopt, error, std::move(message)};
}

bool validateMetadata(const AssetMetadata& metadata, std::string* errorMessage)
{
    const auto fail = [errorMessage](std::string message) {
        if (errorMessage != nullptr)
            *errorMessage = std::move(message);
        return false;
    };

    if (!isSupportedAssetMetaFormatVersion(metadata.formatVersion))
        return fail("Unsupported asset metadata format version");
    if (!metadata.id.isValid())
        return fail("Asset metadata UUID is invalid");
    if (metadata.type == AssetType::Unknown)
        return fail("Asset metadata type is unknown");
    if (metadata.importer.empty())
        return fail("Asset metadata importer name is empty");
    if (metadata.importerVersion == 0)
        return fail("Asset metadata importer version must be greater than zero");
    for (const auto& [name, value] : metadata.importSettings)
    {
        if (name.empty())
            return fail("Asset metadata setting names cannot be empty");
        if (const auto* number = std::get_if<double>(&value); number != nullptr
            && !std::isfinite(*number))
        {
            return fail("Asset metadata floating-point settings must be finite");
        }
    }
    return true;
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
            const std::uint64_t unsignedValue = value.get<std::uint64_t>();
            if (unsignedValue > static_cast<std::uint64_t>(
                    std::numeric_limits<std::int64_t>::max()))
            {
                return std::nullopt;
            }
            result.emplace(name, static_cast<std::int64_t>(unsignedValue));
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
}

std::filesystem::path AssetMetadataSerializer::metaPathFor(
    const std::filesystem::path& sourcePath)
{
    if (sourcePath.empty())
        return {};
    std::filesystem::path result = sourcePath;
    result += ".meta";
    return result;
}

bool AssetMetadataSerializer::serialize(
    const AssetMetadata& metadata,
    std::string& output,
    std::string* errorMessage)
{
    if (!validateMetadata(metadata, errorMessage))
        return false;

    const Json json{
        {"formatVersion", metadata.formatVersion},
        {"uuid", metadata.id.toString()},
        {"type", assetTypeName(metadata.type)},
        {"importer", {
            {"name", metadata.importer},
            {"version", metadata.importerVersion}
        }},
        {"settings", serializeSettings(metadata.importSettings)}
    };
    output = json.dump(2) + '\n';
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}

AssetMetadataLoadResult AssetMetadataSerializer::deserialize(
    const std::string_view text)
{
    const Json json = Json::parse(text, nullptr, false);
    if (json.is_discarded() || !json.is_object())
        return failure(AssetMetadataIoError::InvalidJson, "Asset metadata is not valid JSON");

    std::uint32_t formatVersion = 0;
    if (!json.contains("formatVersion")
        || !readUint32(json["formatVersion"], formatVersion))
    {
        return failure(AssetMetadataIoError::InvalidData, "Asset metadata formatVersion is missing or invalid");
    }
    if (!isSupportedAssetMetaFormatVersion(formatVersion))
        return failure(AssetMetadataIoError::UnsupportedVersion, "Asset metadata format version is unsupported");

    if (!json.contains("uuid") || !json["uuid"].is_string())
        return failure(AssetMetadataIoError::InvalidData, "Asset metadata UUID is missing or invalid");
    const auto id = Core::Uuid::parse(json["uuid"].get<std::string>());
    if (!id.has_value() || !id->isValid())
        return failure(AssetMetadataIoError::InvalidData, "Asset metadata UUID is invalid");

    if (!json.contains("type") || !json["type"].is_string())
        return failure(AssetMetadataIoError::InvalidData, "Asset metadata type is missing or invalid");
    const auto type = parseAssetType(json["type"].get<std::string>());
    if (!type.has_value())
        return failure(AssetMetadataIoError::InvalidData, "Asset metadata type is unknown");

    if (!json.contains("importer") || !json["importer"].is_object())
        return failure(AssetMetadataIoError::InvalidData, "Asset metadata importer is missing or invalid");
    const Json& importer = json["importer"];
    if (!importer.contains("name") || !importer["name"].is_string()
        || importer["name"].get_ref<const std::string&>().empty())
    {
        return failure(AssetMetadataIoError::InvalidData, "Asset metadata importer name is missing or invalid");
    }
    std::uint32_t importerVersion = 0;
    if (!importer.contains("version")
        || !readUint32(importer["version"], importerVersion))
    {
        return failure(AssetMetadataIoError::InvalidData, "Asset metadata importer version is missing or invalid");
    }
    if (importerVersion == 0)
        return failure(AssetMetadataIoError::InvalidData, "Asset metadata importer version must be greater than zero");

    if (!json.contains("settings"))
        return failure(AssetMetadataIoError::InvalidData, "Asset metadata settings are missing");
    const auto settings = deserializeSettings(json["settings"]);
    if (!settings.has_value())
        return failure(AssetMetadataIoError::InvalidData, "Asset metadata settings contain an unsupported value");

    AssetMetadata metadata;
    metadata.formatVersion = formatVersion;
    metadata.id = *id;
    metadata.type = *type;
    metadata.importer = importer["name"].get<std::string>();
    metadata.importerVersion = importerVersion;
    metadata.importSettings = std::move(*settings);
    return {std::move(metadata), AssetMetadataIoError::None, {}};
}

AssetMetadataLoadResult AssetMetadataSerializer::load(
    const std::filesystem::path& path)
{
    std::error_code error;
    if (!std::filesystem::exists(path, error))
    {
        const bool missing = !error
            || error == std::errc::no_such_file_or_directory;
        return failure(
            missing ? AssetMetadataIoError::FileNotFound : AssetMetadataIoError::IoError,
            missing ? "Asset metadata file does not exist" : "Unable to inspect the asset metadata file");
    }
    error.clear();
    if (!std::filesystem::is_regular_file(path, error))
        return failure(AssetMetadataIoError::IoError, "Asset metadata path is not a regular file");

    std::ifstream input(path, std::ios::binary);
    if (!input)
        return failure(AssetMetadataIoError::IoError, "Unable to open the asset metadata file");
    const std::string text(
        std::istreambuf_iterator<char>{input},
        std::istreambuf_iterator<char>{});
    if (!input.good() && !input.eof())
        return failure(AssetMetadataIoError::IoError, "Unable to read the asset metadata file");
    return deserialize(text);
}

bool AssetMetadataSerializer::saveAtomic(
    const AssetMetadata& metadata,
    const std::filesystem::path& path,
    std::string* errorMessage)
{
    const auto fail = [errorMessage](std::string message) {
        if (errorMessage != nullptr)
            *errorMessage = std::move(message);
        return false;
    };
    if (path.empty() || path.filename().empty())
        return fail("Asset metadata path is empty");

    std::string data;
    if (!serialize(metadata, data, errorMessage))
        return false;

    const std::filesystem::path parent = path.parent_path();
    std::error_code error;
    if(std::filesystem::exists(path,error)) {
        const auto existing=load(path);
        if(!existing)return fail("Existing asset metadata is invalid or unsupported; refusing overwrite: "+existing.message);
    }
    if(error)return fail("Unable to inspect existing asset metadata");
    if (!parent.empty() && !std::filesystem::is_directory(parent, error))
        return fail("Asset metadata directory does not exist");

    std::filesystem::path temporary = path;
    temporary += "." + Core::Uuid::generate().toString() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output)
            return fail("Unable to open the temporary asset metadata file");
        output.write(data.data(), static_cast<std::streamsize>(data.size()));
        output.flush();
        if (!output)
        {
            output.close();
            std::filesystem::remove(temporary, error);
            return fail("Unable to write the temporary asset metadata file");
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
        return fail("Unable to atomically replace the asset metadata file");
    }
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}
}
