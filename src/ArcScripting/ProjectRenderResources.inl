// Private ProjectScriptRuntime::Impl. Refresh on replay restart and scene replacement.
std::shared_ptr<ScriptRenderResources> renderResources()
{
    auto result = std::make_shared<ScriptRenderResources>();
    std::string error;
    auto resources = Assets::resolveSceneMaterials(*scene_, assetsRoot_, *assets_, error);
    if (resources) {
        result->materials = std::move(resources->materials);
        for (auto entity : scene_->query<Scene::SpriteComponent>()) {
            auto id = scene_->getComponent<Scene::SpriteComponent>(entity).textureAsset;
            if (id.isValid()) resources->textures.insert(id);
        }
        for (auto id : resources->textures) {
            const auto* record = assets_->find(id);
            std::error_code ec;
            if (record && record->type == Assets::AssetType::Texture
                && record->status != Assets::AssetImportStatus::Missing
                && record->status != Assets::AssetImportStatus::Failed
                && std::filesystem::is_regular_file(assetsRoot_ / record->relativePath, ec))
                result->textures.insert(id);
        }
        std::erase_if(result->materials, [&](const auto& item) {
            for (auto id : Core::surfaceTextures(item.second))
                if (id.isValid() && !result->textures.contains(id)) return true;
            return false;
        });
    }
    std::set<Core::Uuid> models;
    for (auto entity : scene_->query<Scene::MeshRendererComponent>()) {
        auto id = scene_->getComponent<Scene::MeshRendererComponent>(entity).meshAsset;
        if (!id.isValid() || result->defaults.contains(id)) continue;
        if (Assets::builtinPrimitiveMesh(id)) {
            result->defaults[id] = {Assets::builtinPrimitiveMaterialId()};
            result->materials.try_emplace(Assets::builtinPrimitiveMaterialId());
            continue;
        }
        const auto* owner = Assets::modelResourceOwner(*assets_, id);
        if (!owner) continue;
        models.insert(owner->id);
        const auto& settings = owner->importSettings;
        const auto count = settings.find("model.slots/" + id.toString());
        if (count == settings.end()) continue;
        const auto* n = std::get_if<std::int64_t>(&count->second);
        if (!n || *n < 1 || *n > 1024) continue;
        auto& slots = result->defaults[id];
        for (int i = 0; i < *n; ++i) {
            const auto it = settings.find("model.default/" + id.toString() + "/" + std::to_string(i));
            const auto* text = it == settings.end() ? nullptr : std::get_if<std::string>(&it->second);
            slots.push_back(text ? Core::Uuid::parse(*text).value_or(Core::Uuid{}) : Core::Uuid{});
        }
    }
    if (resources) for (auto id : resources->modelMaterials)
        if (auto* owner = Assets::modelResourceOwner(*assets_, id)) models.insert(owner->id);

    // Only decode on an inherited read or material switch. Keep surfaces, never geometry.
    result->loadSurface = [this, models = std::move(models)](ScriptRenderResources& out, Core::Uuid id) mutable {
        const auto* owner = Assets::modelResourceOwner(*assets_, id);
        if (!owner || !models.erase(owner->id)) return;
        std::string message;
        std::error_code ec;
        const bool bundled = std::filesystem::exists(projectRoot_ / "RuntimeModels/catalog.json", ec);
        std::optional<Assets::ModelAsset> model;
        if (bundled) {
            auto path = Assets::packagedModelPath(projectRoot_, owner->id, message);
            if (!path) return;
            model = Assets::loadModel(*path, message);
        } else model = Assets::loadCurrentModel(assetsRoot_, cacheRoot_, *owner, message);
        if (!model || model->id != owner->id) return;
        for (const auto& material : model->materials) {
            auto surface = Assets::modelSurface(material);
            out.materials.emplace(material.id, surface);
            for (auto texture : Core::surfaceTextures(surface))
                if (texture.isValid()) out.textures.insert(texture);
        }
    };
    return result;
}
