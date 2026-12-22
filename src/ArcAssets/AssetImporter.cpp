#include <Arc/Assets/ScriptComponentAssets.h>
#include "EnvironmentImage.inl"
#include <Arc/Assets/AssetRegistry.h>
#include <nlohmann/json.hpp>
#include <set>
#include <tuple>
#include <Arc/Assets/AssetImporter.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Assets/Model.h>
#include <Arc/Assets/Material.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Core/Path.h>

#include <Arc/Scene/Components.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scene/Prefab.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <optional>
#include <unordered_set>
#include <utility>

namespace Arc::Assets
{
namespace
{
using Bytes = std::vector<unsigned char>;

AssetImporterResult failed(std::string message)
{
    AssetImporterResult result;
    result.diagnostics.push_back({
        AssetImportDiagnosticSeverity::Error, std::move(message)});
    return result;
}

std::optional<Bytes> readPrefix(
    const std::filesystem::path& path,
    const std::size_t maximumBytes = 1024U * 1024U)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return std::nullopt;
    Bytes bytes(maximumBytes);
    input.read(reinterpret_cast<char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    bytes.resize(static_cast<std::size_t>(input.gcount()));
    return bytes;
}

std::optional<std::string> readText(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return std::nullopt;
    std::string text(
        std::istreambuf_iterator<char>{input},
        std::istreambuf_iterator<char>{});
    if (!input.good() && !input.eof())
        return std::nullopt;
    return text;
}

std::string lowercase(std::string value)
{
    std::ranges::transform(value, value.begin(), [](const unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

std::uint32_t bigEndian32(const Bytes& bytes, const std::size_t offset)
{
    return (static_cast<std::uint32_t>(bytes[offset]) << 24U)
        | (static_cast<std::uint32_t>(bytes[offset + 1]) << 16U)
        | (static_cast<std::uint32_t>(bytes[offset + 2]) << 8U)
        | static_cast<std::uint32_t>(bytes[offset + 3]);
}

std::uint32_t littleEndian32(const Bytes& bytes, const std::size_t offset)
{
    return static_cast<std::uint32_t>(bytes[offset])
        | (static_cast<std::uint32_t>(bytes[offset + 1]) << 8U)
        | (static_cast<std::uint32_t>(bytes[offset + 2]) << 16U)
        | (static_cast<std::uint32_t>(bytes[offset + 3]) << 24U);
}

std::uint16_t littleEndian16(const Bytes& bytes, const std::size_t offset)
{
    return static_cast<std::uint16_t>(bytes[offset])
        | static_cast<std::uint16_t>(bytes[offset + 1] << 8U);
}

std::optional<std::pair<std::uint32_t, std::uint32_t>> jpegDimensions(
    const Bytes& bytes)
{
    if (bytes.size() < 4 || bytes[0] != 0xffU || bytes[1] != 0xd8U)
        return std::nullopt;
    std::size_t offset = 2;
    while (offset + 4 <= bytes.size())
    {
        while (offset < bytes.size() && bytes[offset] == 0xffU)
            ++offset;
        if (offset >= bytes.size())
            break;
        const unsigned char marker = bytes[offset++];
        if (marker == 0xd9U || marker == 0xdaU)
            break;
        if (offset + 2 > bytes.size())
            break;
        const std::uint16_t length = static_cast<std::uint16_t>(
            (bytes[offset] << 8U) | bytes[offset + 1]);
        if (length < 2 || offset + length > bytes.size())
            break;
        const bool startOfFrame = (marker >= 0xc0U && marker <= 0xc3U)
            || (marker >= 0xc5U && marker <= 0xc7U)
            || (marker >= 0xc9U && marker <= 0xcbU)
            || (marker >= 0xcdU && marker <= 0xcfU);
        if (startOfFrame && length >= 7)
        {
            const std::uint32_t height = static_cast<std::uint32_t>(
                (bytes[offset + 3] << 8U) | bytes[offset + 4]);
            const std::uint32_t width = static_cast<std::uint32_t>(
                (bytes[offset + 5] << 8U) | bytes[offset + 6]);
            if (width != 0 && height != 0)
                return std::pair{width, height};
        }
        offset += length;
    }
    return std::nullopt;
}

class TextureImporter final : public AssetImporter
{
public:
    std::string_view name() const noexcept override { return "TextureImporter"; }
    std::uint32_t version() const noexcept override { return 1; }
    AssetType assetType() const noexcept override { return AssetType::Texture; }

    AssetImporterResult import(const AssetImportContext& context) const override
    {
        const auto bytes = readPrefix(context.sourcePath);
        if (!bytes.has_value())
            return failed("Unable to read texture source");
        const std::string extension = lowercase(context.sourcePath.extension().string());
        std::optional<std::pair<std::uint32_t, std::uint32_t>> dimensions;
        constexpr std::array<unsigned char, 8> pngSignature{
            0x89U, 0x50U, 0x4eU, 0x47U, 0x0dU, 0x0aU, 0x1aU, 0x0aU};
        if (isEnvironmentImage(context.sourcePath)) {
            EnvironmentImage image;
            std::string error;
            if (!loadEnvironmentImage(context.sourcePath,image,error)) return failed(error);
            dimensions=std::pair{image.width,image.height};
        }
        else if (extension == ".png" && bytes->size() >= 24
            && std::equal(pngSignature.begin(), pngSignature.end(), bytes->begin()))
        {
            dimensions = std::pair{bigEndian32(*bytes, 16), bigEndian32(*bytes, 20)};
        }
        else if ((extension == ".jpg" || extension == ".jpeg"))
            dimensions = jpegDimensions(*bytes);
        else if (extension == ".bmp" && bytes->size() >= 26
            && (*bytes)[0] == 'B' && (*bytes)[1] == 'M')
        {
            dimensions = std::pair{littleEndian32(*bytes, 18), littleEndian32(*bytes, 22)};
        }
        else if (extension == ".tga" && bytes->size() >= 18)
        {
            dimensions = std::pair{
                static_cast<std::uint32_t>(littleEndian16(*bytes, 12)),
                static_cast<std::uint32_t>(littleEndian16(*bytes, 14))};
        }
        else if (extension == ".dds" && bytes->size() >= 128
            && (*bytes)[0] == 'D' && (*bytes)[1] == 'D'
            && (*bytes)[2] == 'S' && (*bytes)[3] == ' ')
        {
            dimensions = std::pair{littleEndian32(*bytes, 16), littleEndian32(*bytes, 12)};
        }
        if (!dimensions.has_value() || dimensions->first == 0 || dimensions->second == 0)
            return failed("Texture header is invalid or unsupported");

        AssetImporterResult result;
        result.succeeded = true;
        result.properties.emplace("width", std::to_string(dimensions->first));
        result.properties.emplace("height", std::to_string(dimensions->second));
        return result;
    }
};

bool validUtf8(const std::string& text)
{
    for (std::size_t index = 0; index < text.size();)
    {
        const auto lead = static_cast<unsigned char>(text[index]);
        if (lead == 0)
            return false;
        std::size_t count = 0;
        std::uint32_t codePoint = 0;
        if (lead < 0x80U)
        {
            ++index;
            continue;
        }
        if ((lead & 0xe0U) == 0xc0U) { count = 1; codePoint = lead & 0x1fU; }
        else if ((lead & 0xf0U) == 0xe0U) { count = 2; codePoint = lead & 0x0fU; }
        else if ((lead & 0xf8U) == 0xf0U) { count = 3; codePoint = lead & 0x07U; }
        else return false;
        if (index + count >= text.size())
            return false;
        for (std::size_t continuation = 1; continuation <= count; ++continuation)
        {
            const auto byte = static_cast<unsigned char>(text[index + continuation]);
            if ((byte & 0xc0U) != 0x80U)
                return false;
            codePoint = (codePoint << 6U) | (byte & 0x3fU);
        }
        if ((count == 1 && codePoint < 0x80U)
            || (count == 2 && codePoint < 0x800U)
            || (count == 3 && codePoint < 0x10000U)
            || codePoint > 0x10ffffU
            || (codePoint >= 0xd800U && codePoint <= 0xdfffU))
        {
            return false;
        }
        index += count + 1;
    }
    return true;
}

class ScriptImporter final : public AssetImporter
{
public:
    std::string_view name() const noexcept override { return "ScriptImporter"; }
    std::uint32_t version() const noexcept override { return 1; }
    AssetType assetType() const noexcept override { return AssetType::Script; }
    AssetImporterResult import(const AssetImportContext& context) const override
    {
        const auto text = readText(context.sourcePath);
        if (!text.has_value())
            return failed("Unable to read script source");
        if (!validUtf8(*text))
            return failed("Script source is not valid UTF-8 text");
        AssetImporterResult result;
        result.succeeded = true;
        result.properties.emplace("bytes", std::to_string(text->size()));
        return result;
    }
};

class AudioImporter final : public AssetImporter
{
public:
    std::string_view name() const noexcept override { return "AudioImporter"; }
    std::uint32_t version() const noexcept override { return 1; }
    AssetType assetType() const noexcept override { return AssetType::Audio; }
    AssetImporterResult import(const AssetImportContext& context) const override
    {
        const auto bytes = readPrefix(context.sourcePath, 64);
        if (!bytes.has_value())
            return failed("Unable to read audio source");
        const std::string extension = lowercase(context.sourcePath.extension().string());
        const bool valid = (extension == ".wav" && bytes->size() >= 12
                && std::equal(bytes->begin(), bytes->begin() + 4, "RIFF")
                && std::equal(bytes->begin() + 8, bytes->begin() + 12, "WAVE"))
            || (extension == ".ogg" && bytes->size() >= 4
                && std::equal(bytes->begin(), bytes->begin() + 4, "OggS"))
            || (extension == ".flac" && bytes->size() >= 4
                && std::equal(bytes->begin(), bytes->begin() + 4, "fLaC"))
            || (extension == ".mp3" && bytes->size() >= 3
                && (std::equal(bytes->begin(), bytes->begin() + 3, "ID3")
                    || ((*bytes)[0] == 0xffU && ((*bytes)[1] & 0xe0U) == 0xe0U)));
        if (!valid)
            return failed("Audio header does not match its file type");
        AssetImporterResult result;
        result.succeeded = true;
        return result;
    }
};

class FontImporter final : public AssetImporter
{
public:
    std::string_view name() const noexcept override { return "FontImporter"; }
    std::uint32_t version() const noexcept override { return 1; }
    AssetType assetType() const noexcept override { return AssetType::Font; }
    AssetImporterResult import(const AssetImportContext& context) const override
    {
        const auto bytes = readPrefix(context.sourcePath, 16);
        if (!bytes.has_value())
            return failed("Unable to read font source");
        const bool valid = bytes->size() >= 4
            && (((*bytes)[0] == 0 && (*bytes)[1] == 1 && (*bytes)[2] == 0 && (*bytes)[3] == 0)
                || std::equal(bytes->begin(), bytes->begin() + 4, "OTTO")
                || std::equal(bytes->begin(), bytes->begin() + 4, "true")
                || std::equal(bytes->begin(), bytes->begin() + 4, "typ1"));
        if (!valid)
            return failed("Font header is invalid or unsupported");
        AssetImporterResult result;
        result.succeeded = true;
        return result;
    }
};

class PrefabImporter final : public AssetImporter
{
public:
    std::string_view name() const noexcept override { return "PrefabImporter"; }
    std::uint32_t version() const noexcept override { return 1; }
    AssetType assetType() const noexcept override { return AssetType::Prefab; }
    AssetImporterResult import(const AssetImportContext& context) const override
    {
        std::string error;
        const auto prefab = Scene::PrefabSerializer::load(context.sourcePath, error);
        if (!prefab) return failed("Prefab is invalid: " + error);
        AssetImporterResult result;
        result.succeeded = true;
        std::unordered_set<Core::Uuid> ids;
        for (auto entity : prefab->scene.entities())
        {
            if(prefab->scene.hasComponent<Scene::Collider3DComponent>(entity)) {
                const auto id=prefab->scene.getComponent<Scene::Collider3DComponent>(entity).meshAsset;if(id.isValid())ids.emplace(id);
            }
            if (prefab->scene.hasComponent<Scene::MeshRendererComponent>(entity)) {
                const auto& mesh=prefab->scene.getComponent<Scene::MeshRendererComponent>(entity);
                if(mesh.meshAsset.isValid())ids.emplace(mesh.meshAsset);
                for(auto id:mesh.materials)if(id.isValid())ids.emplace(id);
            }
            if(prefab->scene.hasComponent<Scene::AnimatorComponent>(entity)){const auto id=prefab->scene.getComponent<Scene::AnimatorComponent>(entity).animationAsset;if(id.isValid())ids.emplace(id);}
            if (prefab->scene.hasComponent<Scene::SkeletonComponent>(entity)) {
                const auto& skeleton = prefab->scene.getComponent<Scene::SkeletonComponent>(entity);
                ids.emplace(skeleton.modelAsset);
                ids.insert(skeleton.skeletonAssets.begin(), skeleton.skeletonAssets.end());
            }
            for(auto id:materialDependencies(prefab->scene,entity))ids.emplace(id);
            if (prefab->scene.hasComponent<Scene::SpriteComponent>(entity))
            {
                const auto id = prefab->scene.getComponent<Scene::SpriteComponent>(entity).textureAsset;
                if (id.isValid()) ids.emplace(id);
            }
            if (prefab->scene.hasComponent<Scene::ScriptComponent>(entity))
            {
                for(const auto* item : prefab->scene.getComponent<Scene::ScriptComponent>(entity).instances()) {
                const auto& script = *item;
                if (script.scriptAsset.isValid()) ids.emplace(script.scriptAsset);
                for (const auto& [name, value] : script.parameters)
                    if (const auto* id = std::get_if<Core::Uuid>(&value); id && id->isValid()) ids.emplace(*id);
                }
            }
        }
        for(auto entity:prefab->scene.entities())if(prefab->scene.hasComponent<Scene::ScriptComponent>(entity))
            for(auto id:scriptComponentDependencies(prefab->scene.getComponent<Scene::ScriptComponent>(entity)))ids.insert(id);
        result.dependencies.assign(ids.begin(), ids.end());
        result.properties.emplace("entities", std::to_string(prefab->scene.entityCount()));
        return result;
    }
};

class ModelImporter final : public AssetImporter {
public:
    std::string_view name() const noexcept override {return "ModelImporter";}
    std::uint32_t version() const noexcept override {return ModelContractVersion;}
    AssetType assetType() const noexcept override {return AssetType::Model;}
    AssetImporterResult import(const AssetImportContext& context) const override {
        std::string error;auto model=importModel(context.sourcePath,context.assetRoot,context.metadata,error);
        if(!model)return failed(error);AssetImporterResult out;out.succeeded=true;
        std::erase_if(model->settings,[](const auto& entry){return entry.first.starts_with("model.input/");});
        model->settings["model.cacheVersion"]=std::int64_t(ModelCacheVersion);
        for(const auto& [path,hash]:model->inputs)model->settings["model.input/"+path]=hash;
        out.updatedSettings=model->settings;out.sourceFiles=model->inputs;try{out.artifact=serializeModel(*model);}catch(const std::exception& e){return failed(e.what());}
        for(const auto& [path,hash]:model->inputs) {
            auto meta=AssetMetadataSerializer::load(AssetMetadataSerializer::metaPathFor(context.assetRoot/Core::pathFromUtf8(path)));
            if(meta&&meta.metadata->id!=context.metadata.id)out.dependencies.push_back(meta.metadata->id);
        }
        for(const auto& warning:model->warnings)out.diagnostics.push_back({AssetImportDiagnosticSeverity::Warning,warning});out.modelAsset=std::make_shared<ModelAsset>(std::move(*model));return out;
    }
};
class SceneImporter final : public AssetImporter
{
public:
    std::string_view name() const noexcept override { return "SceneImporter"; }
    std::uint32_t version() const noexcept override { return 1; }
    AssetType assetType() const noexcept override { return AssetType::Scene; }
    AssetImporterResult import(const AssetImportContext& context) const override
    {
        auto loaded = Scene::SceneSerializer::load(context.sourcePath);
        if (!loaded)
            return failed("Scene is invalid: " + loaded.message);
        AssetImporterResult result;
        result.succeeded = true;
        std::unordered_set<Core::Uuid> unique;
        if (const auto id=loaded.scene->environmentSettings().ibl.texture; id.isValid() && unique.emplace(id).second)
            result.dependencies.push_back(id);
        if (const auto sky = loaded.scene->environmentSettings().sky.texture; sky.isValid() && unique.emplace(sky).second) {
            result.dependencies.push_back(sky);
        }
        for (const Scene::Entity entity : loaded.scene->entities())
        {
            if(loaded.scene->hasComponent<Scene::AnimatorComponent>(entity)){const auto id=loaded.scene->getComponent<Scene::AnimatorComponent>(entity).animationAsset;if(id.isValid()&&unique.emplace(id).second)result.dependencies.push_back(id);}
            if (loaded.scene->hasComponent<Scene::SkeletonComponent>(entity)) {
                const auto& skeleton = loaded.scene->getComponent<Scene::SkeletonComponent>(entity);
                if (unique.emplace(skeleton.modelAsset).second) result.dependencies.push_back(skeleton.modelAsset);
                for (const auto id : skeleton.skeletonAssets)
                    if (unique.emplace(id).second) result.dependencies.push_back(id);
            }
            if(loaded.scene->hasComponent<Scene::Collider3DComponent>(entity)) {
                const auto id=loaded.scene->getComponent<Scene::Collider3DComponent>(entity).meshAsset;
                if(id.isValid()&&unique.emplace(id).second)result.dependencies.push_back(id);
            }
            if(loaded.scene->hasComponent<Scene::MeshRendererComponent>(entity)) {
                const auto& mesh=loaded.scene->getComponent<Scene::MeshRendererComponent>(entity);
                if(mesh.meshAsset.isValid()&&unique.emplace(mesh.meshAsset).second)result.dependencies.push_back(mesh.meshAsset);
                for(auto id:mesh.materials)if(id.isValid()&&unique.emplace(id).second)result.dependencies.push_back(id);
            }
            if(loaded.scene->hasComponent<Scene::ScriptComponent>(entity))
                for(auto id:scriptComponentDependencies(loaded.scene->getComponent<Scene::ScriptComponent>(entity)))if(unique.insert(id).second)result.dependencies.push_back(id);
            if(loaded.scene->hasComponent<Scene::ScriptComponent>(entity))for(auto* script:loaded.scene->getComponent<Scene::ScriptComponent>(entity).instances()) {
                if(script->scriptAsset.isValid()&&unique.insert(script->scriptAsset).second)result.dependencies.push_back(script->scriptAsset);
                for(const auto& [name,value]:script->parameters)if(auto* id=std::get_if<Core::Uuid>(&value);id&&id->isValid()&&unique.insert(*id).second)result.dependencies.push_back(*id);
            }
            for(auto id:materialDependencies(*loaded.scene,entity))
                    if(unique.insert(id).second)result.dependencies.push_back(id);
            if (!loaded.scene->hasComponent<Scene::SpriteComponent>(entity))
                continue;
            const Core::Uuid texture =
                loaded.scene->getComponent<Scene::SpriteComponent>(entity).textureAsset;
            if (texture.isValid() && unique.emplace(texture).second)
                result.dependencies.push_back(texture);
        }
        result.properties.emplace("entities",
            std::to_string(loaded.scene->entities().size()));
        return result;
    }
};
}

bool AssetImporterRegistry::registerImporter(
    std::unique_ptr<AssetImporter> importer)
{
    if (importer == nullptr || importer->name().empty()
        || importer->version() == 0 || importer->assetType() == AssetType::Unknown
        || find(importer->name(), importer->version(), importer->assetType()) != nullptr)
    {
        return false;
    }
    importers_.push_back(std::move(importer));
    return true;
}

const AssetImporter* AssetImporterRegistry::find(
    const std::string_view name,
    const std::uint32_t version,
    const AssetType type) const noexcept
{
    const auto found = std::ranges::find_if(importers_,
        [name, version, type](const auto& importer) {
            return importer->name() == name
                && importer->version() == version
                && importer->assetType() == type;
        });
    return found == importers_.end() ? nullptr : found->get();
}

namespace {
class MaterialImporter final : public AssetImporter
{
public:
    std::string_view name()const noexcept override{return "MaterialImporter";}
    std::uint32_t version()const noexcept override{return 1;}
    AssetType assetType()const noexcept override{return AssetType::Material;}
    AssetImporterResult import(const AssetImportContext& context)const override {
        std::string error;const auto material=loadMaterial(context.sourcePath,error);if(!material)return failed(error);
        AssetImporterResult result;result.succeeded=true;result.artifact=Core::serializeSurfaceMaterial(*material);
        std::set<Core::Uuid> dependencies;for(auto id:Core::surfaceTextures(*material))if(id.isValid())dependencies.insert(id);
        result.dependencies.assign(dependencies.begin(),dependencies.end());return result;
    }
};
class AnimationGraphImporter final : public AssetImporter
{
public:
    std::string_view name() const noexcept override { return "AnimationGraphImporter"; }
    std::uint32_t version() const noexcept override { return 1; }
    AssetType assetType() const noexcept override { return AssetType::AnimationGraph; }
    AssetImporterResult import(const AssetImportContext& context) const override
    {
        std::string error;
        const auto data = loadAnimationGraph(context.sourcePath, error);
        if (!data) return failed(error);
        AssetImporterResult result;
        result.succeeded = true;
        result.dependencies = animationGraphDependencies(*data);
        result.artifact = serializeAnimationGraph(*data);
        return result;
    }
};

class FlipbookImporter final : public AssetImporter {
public:
    std::string_view name()const noexcept override{return "FlipbookImporter";}
    std::uint32_t version()const noexcept override{return 1;}
    AssetType assetType()const noexcept override{return AssetType::Flipbook;}
    AssetImporterResult import(const AssetImportContext& context)const override {
        std::string error;auto data=loadFlipbook(context.sourcePath,error);if(!data)return failed(error);
        std::set<Core::Uuid> textures;
        for(const auto& clip:data->clips)for(const auto& frame:clip.frames)textures.insert(frame.texture);
        AssetImporterResult result;result.succeeded=true;result.dependencies.assign(textures.begin(),textures.end());
        result.artifact=serializeFlipbook(*data);result.properties["clips"]=std::to_string(data->clips.size());return result;
    }
};
class CollisionMeshImporter final : public AssetImporter
{
public:
    std::string_view name()const noexcept override{return "CollisionMeshImporter";}
    std::uint32_t version()const noexcept override{return 1;}
    AssetType assetType()const noexcept override{return AssetType::CollisionMesh;}
    AssetImporterResult import(const AssetImportContext& context)const override {
        std::string error;const auto mesh=loadCollisionMesh(context.sourcePath,error);
        if(!mesh)return failed(error);
        if(mesh->id!=context.metadata.id)return failed("Collision mesh UUID does not match its metadata");
        AssetImporterResult result;result.succeeded=true;return result;
    }
};
}
AssetImporterRegistry AssetImporterRegistry::createDefaults()
{
    AssetImporterRegistry result;
    static_cast<void>(result.registerImporter(std::make_unique<ModelImporter>()));
    static_cast<void>(result.registerImporter(std::make_unique<MaterialImporter>()));
    static_cast<void>(result.registerImporter(std::make_unique<FlipbookImporter>()));
    static_cast<void>(result.registerImporter(std::make_unique<AnimationGraphImporter>()));
    static_cast<void>(result.registerImporter(std::make_unique<CollisionMeshImporter>()));
    static_cast<void>(result.registerImporter(std::make_unique<TextureImporter>()));
    static_cast<void>(result.registerImporter(std::make_unique<ScriptImporter>()));
    static_cast<void>(result.registerImporter(std::make_unique<AudioImporter>()));
    static_cast<void>(result.registerImporter(std::make_unique<FontImporter>()));
    static_cast<void>(result.registerImporter(std::make_unique<SceneImporter>()));
    static_cast<void>(result.registerImporter(std::make_unique<PrefabImporter>()));
    return result;
}
}

namespace Arc::Assets {
std::vector<Core::Uuid> scriptComponentDependencies(const Scene::ScriptComponent& components)
{
    std::set<Core::Uuid> ids;
    for(const auto* script:components.instances()) {
        if(script->scriptAsset.isValid())ids.insert(script->scriptAsset);
        for(const auto& [name,value]:script->parameters)if(const auto* id=std::get_if<Core::Uuid>(&value);id&&id->isValid())ids.insert(*id);
        if(script->fields)for(const auto& [field,id]:script->fields->assetReferences)if(id.isValid())ids.insert(id);
    }
    return {ids.begin(),ids.end()};
}
}
