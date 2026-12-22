#pragma once

#include <Arc/Animation/CharacterSkinning.h>
#include <Arc/Editor/EditorCommand.h>
#include <Arc/Editor/EditorServices.h>

namespace Arc::Editor
{
// An empty owner clears the binding. Choosing an owner uses the current
// inspected model asset. The caller checks resource and document freshness
// before enqueueing a command from an async inspection.
class SetSkeletonOwnerCommand final : public IEditorCommand
{
public:
    SetSkeletonOwnerCommand(Scene::Entity mesh, Scene::Entity owner, Core::Uuid meshAsset,
        const Assets::ModelAsset* model = nullptr)
        : mesh_(mesh), owner_(owner), asset_(meshAsset)
    {
        if (model)
        {
            const auto binding = std::ranges::find(model->skinnedMeshes, meshAsset, &Animation::SkinnedMesh::id);
            if (binding != model->skinnedMeshes.end()
                && std::ranges::find(model->skeletons, binding->skeleton, &Animation::Skeleton::id) != model->skeletons.end())
            {
                model_ = model->id;
                skeleton_ = binding->skeleton;
            }
        }
    }

    std::string_view label() const noexcept override { return "Set mesh skeleton owner"; }

    bool execute(EditorServices& services) override
    {
        auto& scene = services.editScene();
        if (!scene.hasComponent<Scene::MeshRendererComponent>(mesh_)) return false;
        auto& renderer = scene.getComponent<Scene::MeshRendererComponent>(mesh_);
        if (renderer.meshAsset != asset_ || (before_ && renderer.skeletonOwner != *before_)) return false;
        if (renderer.skeletonOwner == owner_.id) return false;
        if (owner_.id.isValid())
        {
            if (!model_.isValid() || !skeleton_.isValid() || !scene.hasComponent<Scene::SkeletonComponent>(owner_))
                return false;
            const auto& component = scene.getComponent<Scene::SkeletonComponent>(owner_);
            if (component.modelAsset != model_ || std::ranges::find(component.skeletonAssets, skeleton_) == component.skeletonAssets.end())
                return false;
        }
        before_ = renderer.skeletonOwner;
        renderer.skeletonOwner = owner_.id;
        return true;
    }

    bool undo(EditorServices& services) override
    {
        auto& scene = services.editScene();
        if (!before_ || !scene.hasComponent<Scene::MeshRendererComponent>(mesh_)) return false;
        auto& renderer = scene.getComponent<Scene::MeshRendererComponent>(mesh_);
        if (renderer.meshAsset != asset_ || renderer.skeletonOwner != owner_.id) return false;
        renderer.skeletonOwner = *before_;
        return true;
    }

private:
    Scene::Entity mesh_, owner_;
    std::optional<Core::Uuid> before_;
    Core::Uuid asset_, model_, skeleton_;
};
}
