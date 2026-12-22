#pragma once

#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Project/ProjectContext.h>

#include <fstream>

namespace Arc::Editor
{
class EditAnimationGraphCommand final : public IEditorCommand
{
public:
    EditAnimationGraphCommand(Core::Uuid projectSession, Core::Uuid document, std::size_t generation,
        Assets::AssetRegistry& assets, Core::Uuid graph, std::string expectedHash,
        Assets::AnimationGraphAsset value, std::shared_ptr<std::string> error)
        : session_(projectSession), document_(document), generation_(generation), assets_(assets), graph_(graph),
          expected_(std::move(expectedHash)), value_(std::move(value)), error_(std::move(error)) {}

    std::string_view label() const noexcept override { return "Edit Animation Graph"; }
    bool execute(EditorServices& services) override
    {
        const auto path = sourcePath(services);
        if (!path) return false;
        if (!prepared_) {
            const auto* source = assets_.find(value_.source);
            const auto type = value_.skeleton.isValid() ? Assets::AssetType::Model : Assets::AssetType::Flipbook;
            if (!source || source->type != type || source->status == Assets::AssetImportStatus::Missing)
                return fail("Graph source is unavailable");
            std::error_code ec;
            if (std::filesystem::file_size(*path, ec) > 4 * 1024 * 1024 || ec)
                return fail("Graph source is unavailable or exceeds 4 MiB");
            std::ifstream input(*path, std::ios::binary);
            if (!input) return fail("Cannot read animation graph");
            before_.assign(std::istreambuf_iterator<char>{input}, {});
            if (Assets::AssetCache::hashText(before_) != expected_) return fail("Graph source changed while reading");
            try { after_ = Assets::serializeAnimationGraph(value_); }
            catch (const std::exception& exception) { return fail(exception.what()); }
            prepared_ = true;
        }
        return replace(*path, after_);
    }

    bool undo(EditorServices& services) override
    {
        const auto path = sourcePath(services);
        return prepared_ && path && replace(*path, before_);
    }

private:
    bool fail(std::string_view text) const { if (error_) *error_ = text; return false; }

    std::optional<std::filesystem::path> sourcePath(const EditorServices& services) const
    {
        const auto* project = services.projectContext();
        if (!services.isEditing() || !project || project->sessionId() != session_
            || services.projectAssets() != &assets_ || services.documentId() != document_
            || services.documentGeneration() != generation_) {
            fail("Animation graph edit context is stale");
            return {};
        }
        const auto* graph = assets_.find(graph_);
        if (!graph || graph->type != Assets::AssetType::AnimationGraph) {
            fail("Animation graph asset is unavailable");
            return {};
        }
        std::error_code ec;
        const auto root = std::filesystem::weakly_canonical(project->assetsPath(), ec);
        if (ec) { fail("Cannot resolve project assets directory"); return {}; }
        const auto path = std::filesystem::weakly_canonical(root / graph->relativePath, ec);
        const auto relative = path.lexically_relative(root);
        if (ec || relative.empty() || relative.is_absolute() || *relative.begin() == "..") {
            fail("Graph path escapes this project");
            return {};
        }
        const auto meta = Assets::AssetMetadataSerializer::load(Assets::AssetMetadataSerializer::metaPathFor(path));
        if (!meta || meta.metadata->id != graph_ || meta.metadata->type != Assets::AssetType::AnimationGraph) {
            fail("Animation graph asset identity changed");
            return {};
        }
        return path;
    }

    bool replace(const std::filesystem::path& path, const std::string& content)
    {
        std::string error;
        const auto hash = Assets::AssetCache::hashFile(path, &error);
        if (!hash || *hash != expected_) return fail("Animation graph source changed outside this command");
        if (!Core::writeTextFileAtomic(path, content, &error)) return fail(error);
        expected_ = Assets::AssetCache::hashText(content);
        static_cast<void>(assets_.setImportStatus(graph_, Assets::AssetImportStatus::NotImported));
        if (error_) error_->clear();
        return true;
    }

    Core::Uuid session_, document_;
    std::size_t generation_;
    Assets::AssetRegistry& assets_;
    Core::Uuid graph_;
    std::string expected_, before_, after_;
    Assets::AnimationGraphAsset value_;
    std::shared_ptr<std::string> error_;
    bool prepared_ = false;
};

// Replaces the authored component as a unit. Pass an empty optional to remove
// it. The attachment's editable Transform remains the joint-local offset.
template<class Component>
class SetAnimationComponentCommand final : public IEditorCommand
{
    static_assert(std::is_same_v<Component, Scene::AnimatorComponent>
        || std::is_same_v<Component, Scene::BoneAttachmentComponent>);
public:
    SetAnimationComponentCommand(Scene::Entity entity, std::optional<Component> value)
        : entity_(entity), after_(std::move(value)) {}

    std::string_view label() const noexcept override
    {
        if constexpr (std::is_same_v<Component, Scene::AnimatorComponent>) return "Set Animator";
        else return "Set Bone Attachment";
    }

    bool execute(EditorServices& services) override
    {
        auto& scene = services.editScene();
        if (!services.isEditing() || !scene.isAlive(entity_) || !acceptable(scene, services)) return false;
        const auto current = read(scene);
        if (!prepared_) { before_ = current; prepared_ = true; }
        if (current != before_ || current == after_) return false;
        replace(scene, after_);
        return true;
    }

    bool undo(EditorServices& services) override
    {
        auto& scene = services.editScene();
        if (!prepared_ || !services.isEditing() || !scene.isAlive(entity_) || read(scene) != after_) return false;
        replace(scene, before_);
        return true;
    }

private:
    bool acceptable(const Scene::Scene& scene, const EditorServices& services) const
    {
        if (!after_) return true;
        if constexpr (std::is_same_v<Component, Scene::AnimatorComponent>) {
            if (!Scene::validAnimator(*after_)) return false;
            if (!after_->animationAsset.isValid()) return true;
            const auto* assets = services.projectAssets();
            const auto* project = services.projectContext();
            const auto* record = assets ? assets->find(after_->animationAsset) : nullptr;
            if (!record || record->status == Assets::AssetImportStatus::Missing) return false;
            std::string error;
            if (record->type == Assets::AssetType::Flipbook)
                return Assets::validateAnimatorTarget(scene, entity_, record->type, nullptr, error);
            if (!project || record->type != Assets::AssetType::AnimationGraph) return false;
            const auto graph = Assets::loadAnimationGraph(project->assetsPath(), *assets, after_->animationAsset, error);
            return graph && Assets::validateAnimatorTarget(scene, entity_, record->type, &*graph, error)
                && Assets::validateAnimatorOverrides(*graph, *after_, error);
        } else {
            if (!Scene::validBoneAttachmentComponent(*after_)) return false;
            if (!after_->skeletonAsset.isValid()) return true;
            const Scene::Entity owner{scene.getComponent<Scene::TransformComponent>(entity_).parent.value_or(Core::Uuid{})};
            if (!scene.hasComponent<Scene::SkeletonComponent>(owner)) return false;
            const auto& skeletons = scene.getComponent<Scene::SkeletonComponent>(owner).skeletonAssets;
            return std::ranges::find(skeletons, after_->skeletonAsset) != skeletons.end();
        }
    }

    std::optional<Component> read(const Scene::Scene& scene) const
    {
        if (!scene.hasComponent<Component>(entity_)) return {};
        return scene.getComponent<Component>(entity_);
    }

    void replace(Scene::Scene& scene, const std::optional<Component>& value)
    {
        if (!value) { static_cast<void>(scene.removeComponent<Component>(entity_)); return; }
        if (scene.hasComponent<Component>(entity_)) scene.getComponent<Component>(entity_) = *value;
        else scene.addComponent<Component>(entity_, *value);
    }

    Scene::Entity entity_;
    std::optional<Component> before_, after_;
    bool prepared_ = false;
};

using SetAnimatorCommand = SetAnimationComponentCommand<Scene::AnimatorComponent>;
using SetBoneAttachmentCommand = SetAnimationComponentCommand<Scene::BoneAttachmentComponent>;

class SetAnimationGraphCommand final : public IEditorCommand
{
public:
    SetAnimationGraphCommand(Scene::Entity entity, std::optional<Scene::AnimationGraphComponent> value)
        : entity_(entity), value_(std::move(value)) {}
    std::string_view label() const noexcept override { return "Set Animator"; }
    bool execute(EditorServices& services) override
    {
        if (!command_) {
            std::optional<Scene::AnimatorComponent> next;
            if (value_) {
                const auto& scene = services.editScene();
                next = scene.hasComponent<Scene::AnimatorComponent>(entity_)
                    ? scene.getComponent<Scene::AnimatorComponent>(entity_) : Scene::AnimatorComponent{};
                Scene::applyLegacyAnimationGraph(*next, *value_);
                next->legacyGraphView = true;
            }
            command_.emplace(entity_, std::move(next));
        }
        return command_->execute(services);
    }
    bool undo(EditorServices& services) override { return command_ && command_->undo(services); }
private:
    Scene::Entity entity_;
    std::optional<Scene::AnimationGraphComponent> value_;
    std::optional<SetAnimatorCommand> command_;
};
}
