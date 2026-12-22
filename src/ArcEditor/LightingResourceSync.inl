#include "MainWindow.h"
#include <Arc/Assets/Material.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Renderer/LightingFrame.h>
#include <Arc/Assets/EnvironmentImage.h>

bool EditorRenderContext::setEnvironmentTexture(Arc::Core::Uuid id, const std::filesystem::path& path,
                                                std::string& error)
{
    Arc::Assets::EnvironmentImage image;
    if (!Arc::Assets::loadEnvironmentImage(path, image, error))
        return false;
    if (!renderer_.isInitialized() || !renderer_.setLinearTexture(id, image.width, image.height, image.rgba))
    {
        error = "ENV_FLOAT_UPLOAD_FAILED: " + id.toString();
        return false;
    }
    if (qEnvironmentVariableIsSet("ARC_LIGHTING_SMOKE"))
    {
        float peak = 0;
        for (size_t i = 0; i < image.rgba.size(); ++i)
            if (i % 4 != 3)
                peak = std::max(peak, image.rgba[i]);
        spdlog::info("UI-053 setLinearTexture {} {} {}x{} peakRGB={}", id.toString(),
                     path.extension().string(), image.width, image.height, peak);
    }
    return true;
}

// Both views submit through one renderer. Stage their union before replacing the catalog.
bool MainWindow::prepareMaterials(const Arc::Scene::Scene *runtime, std::string &error)
{
    using namespace Arc;
    Assets::SceneMaterialResources merged;
    for (const Scene::Scene *scene : {static_cast<const Scene::Scene *>(&editorServices_->editScene()), runtime})
    {
        if (!scene)
            continue;
        if (!Rendering::captureLighting(*scene, error))
            return false;
        auto part = Assets::resolveSceneMaterials(*scene, projectContext_.assetsPath(), *assetRegistry_, error);
        if (!part)
            return false;
        merged.materials.merge(part->materials);
        merged.textures.merge(part->textures);
        merged.modelMaterials.merge(part->modelMaterials);
    }
    const auto ready = [&](Core::Uuid id) {
        const auto *record = assetRegistry_->find(id);
        if (record && record->status == Assets::AssetImportStatus::Ready)
        {
            auto hash = Assets::AssetCache::hashFile(projectContext_.assetsPath() / record->relativePath, &error);
            if (hash && *hash == record->contentHash)
                return true;
        }
        error = "MATERIAL_DEPENDENCY_NOT_READY: " + id.toString();
        return false;
    };
    for (auto id : merged.modelMaterials)
    {
        if (Assets::isBuiltinPrimitiveResource(id))
            continue;
        auto *owner = Assets::modelResourceOwner(*assetRegistry_, id);
        if (!owner || owner->status != Assets::AssetImportStatus::Ready ||
            (!renderContext_->hasAssetModel(owner->id) &&
             (owner->cachePath.empty() ||
              !renderContext_->setAssetModel(projectContext_.cachePath() / owner->cachePath))))
        {
            error = "MATERIAL_MODEL_NOT_READY: " + id.toString();
            return false;
        }
    }
    for (const auto &entry : merged.materials)
        if (!ready(entry.first))
            return false;
    for (auto id : merged.textures)
        if (!ready(id))
            return false;
    for (auto id : merged.textures)
        if (!uploadSceneTexture(id, error))
            return false;
    if (!renderContext_->setMaterials(merged.materials))
    {
        error = "MATERIAL_CATALOG_REJECTED";
        return false;
    }
    materialTextures_ = {merged.textures.begin(), merged.textures.end()};
    return true;
}

bool MainWindow::syncLighting()
{
    if (projectClosing_)
        return false;
    const auto epoch = editorServices_->editEpoch();
    const auto doc = editorServices_->documentGeneration();
    const auto runtime = editorServices_->runtimeSceneGeneration();
    if (!materialsDirty_ && epoch == materialEpoch_ && doc == materialGeneration_ && runtime == materialRuntime_)
        return materialsReady_;
    if (doc != materialGeneration_)
        pendingSceneTextures_.clear();
    materialEpoch_ = epoch;
    materialGeneration_ = doc;
    materialRuntime_ = runtime;
    materialsDirty_ = false;
    std::string error;
    materialsReady_ = prepareMaterials(editorServices_->runtimeScene(), error);
    if (!materialsReady_ && error != materialError_)
        spdlog::error("{}", error);
    materialError_ = error;
    refreshMaterialDocuments();
    return materialsReady_;
}

#include <Arc/Assets/Flipbook.h>
#include <bimg/bimg.h>
#include <bimg/decode.h>
#include <bx/allocator.h>
#include <bx/error.h>
#include <fstream>
static bool isWithin(const std::filesystem::path &root, const std::filesystem::path &candidate)
{
    const std::filesystem::path normalizedRoot = std::filesystem::absolute(root).lexically_normal();
    const std::filesystem::path normalizedCandidate = std::filesystem::absolute(candidate).lexically_normal();
    const std::filesystem::path relative = normalizedCandidate.lexically_relative(normalizedRoot);
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}

void MainWindow::setupLighting()
{
    static_cast<void>(
        editorServices_->onEditSceneChanged([this](const Arc::Scene::Scene &) { materialsDirty_ = true; }));
    static_cast<void>(editorServices_->onModeChanged([this](Arc::Editor::EditorMode) { materialsDirty_ = true; }));
    renderContext_->prepareLighting = [this] { return syncLighting(); };
    editorServices_->setRuntimeSceneHooks(
        [this](const Arc::Scene::Scene &scene, std::string &error) {
            // The edit and game viewports share this project texture cache.
            std::error_code rootEc;
            const auto root = std::filesystem::weakly_canonical(projectContext_.assetsPath(), rootEc);
            auto ensureTextureUploaded = [&](Arc::Core::Uuid id) { return uploadSceneTexture(id, error); };
            std::unordered_set<Arc::Core::Uuid> checkedFlipbooks;
            for (auto entity : scene.entities())
            {
                if (scene.hasComponent<Arc::Scene::SpriteComponent>(entity))
                {
                    const auto id = scene.getComponent<Arc::Scene::SpriteComponent>(entity).textureAsset;
                    if (!ensureTextureUploaded(id))
                        return false;
                }
                if (scene.hasComponent<Arc::Scene::AnimatorComponent>(entity))
                {
                    const auto animId = scene.getComponent<Arc::Scene::AnimatorComponent>(entity).animationAsset;
                    if (!animId.isValid() || !checkedFlipbooks.insert(animId).second)
                        continue;
                    const auto *flipAsset = assetRegistry_->find(animId);
                    if (!flipAsset || flipAsset->type != Arc::Assets::AssetType::Flipbook || rootEc)
                        continue;
                    std::error_code ec;
                    const auto flipPath = std::filesystem::weakly_canonical(
                        projectContext_.assetsPath() / flipAsset->relativePath, ec);
                    if (ec || !isWithin(root, flipPath))
                        continue;
                    std::string flipError;
                    if (const auto flipbook = Arc::Assets::loadFlipbook(flipPath, flipError))
                    {
                        for (const auto &clip : flipbook->clips)
                        {
                            for (const auto &frame : clip.frames)
                            {
                                if (!ensureTextureUploaded(frame.texture))
                                    return false;
                            }
                        }
                    }
                }
            }
            return prepareMaterials(&scene, error);
        },
        [this](bool replaced) {
            materialsDirty_ = true;
            if (replaced) {
                publishedScriptDiagnostics_ = 0;
                syncSceneSettings();
            }
        });
}
bool MainWindow::uploadSceneTexture(Arc::Core::Uuid id, std::string &error)
{
    std::error_code rootEc;
    const auto root = std::filesystem::weakly_canonical(projectContext_.assetsPath(), rootEc);
    auto decodeTextureFile = [](const std::filesystem::path &path) -> QImage {
        std::error_code szEc;
        const auto fileSize = std::filesystem::file_size(path, szEc);
        if (szEc || fileSize == 0 || fileSize > 256ULL * 1024ULL * 1024ULL)
            return {};
        std::ifstream input(path, std::ios::binary);
        const std::vector<unsigned char> bytes(std::istreambuf_iterator<char>{input},
                                               std::istreambuf_iterator<char>{});
        if (input.bad() || bytes.empty() ||
            bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        {
            return {};
        }
        QImage image;
        if (image.loadFromData(bytes.data(), static_cast<int>(bytes.size())) && !image.isNull())
            return image;
        bx::DefaultAllocator allocator;
        bx::Error decodeError;
        bimg::ImageContainer *decoded =
            bimg::imageParse(&allocator, bytes.data(), static_cast<std::uint32_t>(bytes.size()),
                             bimg::TextureFormat::RGBA8, &decodeError);
        if (!decodeError.isOk() || decoded == nullptr || decoded->m_width == 0 || decoded->m_height == 0)
        {
            if (decoded != nullptr)
                bimg::imageFree(decoded);
            return {};
        }
        QImage fallback(static_cast<const unsigned char *>(decoded->m_data), static_cast<int>(decoded->m_width),
                        static_cast<int>(decoded->m_height), static_cast<int>(decoded->m_width * 4U),
                        QImage::Format_RGBA8888);
        fallback = fallback.copy();
        bimg::imageFree(decoded);
        return fallback;
    };
    {
        if (!id.isValid())
            return true;
        const auto *asset = assetRegistry_->find(id);
        if (!asset || asset->type != Arc::Assets::AssetType::Texture)
        {
            error = "Scene texture is not registered in this project";
            return false;
        }
        if (renderContext_->hasAssetTexture(id) && residentSceneTextures_.contains(id) &&
            residentSceneTextures_.at(id) == asset->contentHash)
        {
            return true;
        }
        if (rootEc)
        {
            error = "Assets root unavailable";
            return false;
        }
        std::error_code ec;
        const auto path =
            std::filesystem::weakly_canonical(projectContext_.assetsPath() / asset->relativePath, ec);
        if (ec || !isWithin(root, path))
        {
            error = "Scene texture is outside this project";
            return false;
        }
        if (Arc::Assets::isEnvironmentImage(path))
        {
            if (asset->status != Arc::Assets::AssetImportStatus::Ready ||
                Arc::Assets::AssetCache::hashFile(path, &error) != asset->contentHash)
            {
                error = "IBL_TEXTURE_INVALID: " + id.toString() + " " + asset->errorMessage;
                return false;
            }
            if (!renderContext_->setEnvironmentTexture(id, path, error))
                return false;
            residentSceneTextures_[id] = asset->contentHash;
            return true;
        }
        const QImage image = decodeTextureFile(path);
        if (image.isNull() || !renderContext_->setAssetTexture(id, image))
        {
            error = "Scene texture decode/upload failed: " + path.generic_string();
            return false;
        }
        residentSceneTextures_[id] = asset->contentHash;
        return true;
    };
}
