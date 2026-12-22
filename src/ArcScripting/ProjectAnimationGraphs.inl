#include <Arc/Animation/AnimationGraphSystem.h>
#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Assets/Flipbook.h>

namespace Arc::Scripting
{
namespace
{
class ProjectAnimationGraphs
{
public:
    ProjectAnimationGraphs(const Project::ProjectContext& project, const Assets::AssetRegistry& assets)
        : assets_(assets), root_(project.assetsPath()), library_(project.cachePath()), project_(project.root()),
          flipbooks_(Assets::flipbookProvider(root_, assets))
    {
    }

    void reset() { bindings_.clear(); }

    bool validate(const Scene::Scene& scene, Scene::Entity entity, const Scene::AnimatorComponent& binding,
        std::string& error)
    {
        const auto& source = document(binding.animationAsset);
        if (!source.value) { error = source.error; return false; }
        const auto& definition = *source.value;
        if (!Assets::validateAnimatorTarget(scene, entity, Assets::AssetType::AnimationGraph, &definition, error))
            return false;
        const auto inputs = dependencies(definition, error);
        return error.empty() && Assets::validateAnimatorGraphBinding(definition, inputs, binding, error);
    }

    void synchronize(Scene::Scene& scene, Animation::AnimationGraphSystem& runtime,
        const std::function<void(std::string)>& report)
    {
        std::set<Core::Uuid> live;
        std::map<Core::Uuid, std::shared_ptr<const Assets::ModelAsset>> attachmentModels;
        for (const auto entity : scene.borrowEntities()) {
            if (scene.hasComponent<Scene::BoneAttachmentComponent>(entity)) {
                const auto& config = scene.getComponent<Scene::BoneAttachmentComponent>(entity);
                const auto& transform = scene.getComponent<Scene::TransformComponent>(entity);
                if (config.skeletonAsset.isValid() && transform.parent) {
                    const Scene::Entity owner{*transform.parent};
                    if (!attachmentModels.contains(owner.id) && scene.hasComponent<Scene::SkeletonComponent>(owner)) {
                        const auto id = scene.getComponent<Scene::SkeletonComponent>(owner).modelAsset;
                        attachmentModels.emplace(owner.id, model(id).value);
                    }
                }
            }
            if (!scene.hasComponent<Scene::AnimatorComponent>(entity)) continue;
            const auto& binding = scene.getComponent<Scene::AnimatorComponent>(entity);
            if (!assets_.isValidReference(binding.animationAsset, Assets::AssetType::AnimationGraph)) continue;
            live.insert(entity.id);
            const auto& source = document(binding.animationAsset);
            const bool skeletal = source.value && source.value->skeleton.isValid();
            const auto* modelBinding = scene.hasComponent<Scene::SkeletonComponent>(entity)
                ? &scene.getComponent<Scene::SkeletonComponent>(entity) : nullptr;
            const auto signature = source.signature + (source.value ? revision(source.value->source) : "")
                + (modelBinding ? modelBinding->modelAsset.toString() : "")
                + (scene.hasComponent<Scene::SpriteComponent>(entity) ? "sprite" : "");
            auto& previous = bindings_[entity.id];
            if (previous.binding.animationAsset == binding.animationAsset
                && previous.binding.initialGraphState == binding.initialGraphState
                && previous.binding.boolOverrides == binding.boolOverrides
                && previous.binding.numberOverrides == binding.numberOverrides
                && previous.signature == signature
                && (previous.rejected || runtime.player(entity))) continue;
            if (previous.binding.animationAsset != binding.animationAsset)
                runtime.unbind(entity);
            previous = {binding, signature, true};
            std::string error = source.error;
            if (source.value) {
                const auto& definition = *source.value;
                const auto inputs = dependencies(definition, error);
                if (error.empty() && Assets::validateAnimatorTarget(scene, entity, Assets::AssetType::AnimationGraph, &definition, error) && Assets::validateAnimatorGraphBinding(definition, inputs, binding, error)) {
                    auto graph = definition.graph;
                    if (binding.initialGraphState.isValid()) graph.defaultState = binding.initialGraphState;
                    const bool bound = skeletal
                        ? runtime.bindSkeleton(entity, std::move(graph), inputs.model, definition.skeleton, definition.motionNode, error)
                        : runtime.bindSprite(entity, std::move(graph), inputs.flipbook, error);
                    if (bound) {
                        for (const auto& [name, value] : binding.boolOverrides) runtime.setBoolean(entity, name, value);
                        for (const auto& [name, value] : binding.numberOverrides) runtime.setNumber(entity, name, value);
                        previous.rejected = false;
                    }
                }
            }
            if (previous.rejected) report(entity.id.toString() + ": " + error);
        }
        for (auto it = bindings_.begin(); it != bindings_.end();) {
            if (live.contains(it->first)) { ++it; continue; }
            runtime.unbind({it->first});
            it = bindings_.erase(it);
        }
        runtime.setAttachmentModels(std::move(attachmentModels));
    }

private:
    Assets::AnimationGraphInputs dependencies(const Assets::AnimationGraphAsset& definition, std::string& error)
    {
        Assets::AnimationGraphInputs result;
        if (definition.skeleton.isValid()) {
            const auto& loaded = model(definition.source);
            result.model = loaded.value;
            error = loaded.error;
        } else result.flipbook = flipbooks_(definition.source, error);
        return result;
    }

    template<class T> struct Cached
    {
        std::string signature, error;
        std::shared_ptr<const T> value;
    };

    struct Binding
    {
        Scene::AnimatorComponent binding;
        std::string signature;
        bool rejected = false;
    };

    std::string revision(Core::Uuid id) const
    {
        const auto* record = assets_.find(id);
        return record ? record->relativePath.generic_string() + "|" + record->cachePath.generic_string() + "|"
            + record->contentHash + "|" + std::to_string(static_cast<int>(record->status)) : "missing";
    }

    const Cached<Assets::AnimationGraphAsset>& document(Core::Uuid id)
    {
        auto& item = documents_[id];
        const auto signature = revision(id);
        if (signature == item.signature) return item;
        item = {signature};
        if (auto value = Assets::loadAnimationGraph(root_, assets_, id, item.error))
            item.value = std::make_shared<const Assets::AnimationGraphAsset>(std::move(*value));
        return item;
    }

    const Cached<Assets::ModelAsset>& model(Core::Uuid id)
    {
        auto& item = models_[id];
        const auto signature = revision(id);
        if (signature == item.signature) return item;
        item.signature = signature;
        item.error.clear();
        const auto* record = assets_.find(id);
        std::optional<Assets::ModelAsset> loaded;
        if (!record || record->type != Assets::AssetType::Model || record->status == Assets::AssetImportStatus::Missing)
            item.error = "Model is unavailable in this project";
        else if (std::filesystem::is_regular_file(project_ / "RuntimeModels/catalog.json")) {
            const auto path = Assets::packagedModelPath(project_, id, item.error);
            if (path) loaded = Assets::loadModel(*path, item.error);
        } else {
            loaded = Assets::loadCurrentModel(root_, library_, *record, item.error);
            if (!loaded) {
                const Assets::AssetMetadata meta{1, id, record->type, record->importer,
                    record->importerVersion, record->importSettings};
                loaded = Assets::importModel(root_ / record->relativePath, root_, meta, item.error);
            }
        }
        if (loaded && loaded->id == id) {
            auto snapshot = std::make_shared<Assets::ModelAsset>();
            snapshot->id = id;
            snapshot->skeletons = std::move(loaded->skeletons);
            snapshot->animations = std::move(loaded->animations);
            snapshot->skinnedMeshes = std::move(loaded->skinnedMeshes);
            item.value = std::move(snapshot);
            item.error.clear();
        } else if (item.error.empty()) item.error = "Cannot load the animation model";
        return item;
    }

    const Assets::AssetRegistry& assets_;
    std::filesystem::path root_, library_, project_;
    Animation::FlipbookProvider flipbooks_;
    std::map<Core::Uuid, Cached<Assets::AnimationGraphAsset>> documents_;
    std::map<Core::Uuid, Cached<Assets::ModelAsset>> models_;
    std::map<Core::Uuid, Binding> bindings_;
};
}
}
