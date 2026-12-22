#include <Arc/Editor/TransformSpaceCommand.h>

#include <unordered_map>

namespace Arc::Editor
{
namespace
{
using SpaceError = Scene::TransformSpaceError;

bool sameLocalTransform(const Scene::TransformComponent& left, const Scene::TransformComponent& right)
{
    return left.parent == right.parent && left.translation == right.translation
        && left.rotation == right.rotation && left.scale == right.scale;
}
}

Scene::TransformSpaceRead inspectEntityTransform(
    const Scene::Scene& scene, const Scene::Entity entity, Scene::TransformSpace space)
{
    if (!scene.hasComponent<Scene::TransformComponent>(entity))
        return {{}, SpaceError::InvalidTarget, SpaceError::InvalidTarget};
    const auto& local = scene.getComponent<Scene::TransformComponent>(entity);
    try
    {
        if (space == Scene::TransformSpace::World && local.parent)
            return Scene::inspectTransformFields(local, scene.worldTransform({*local.parent}));
        return Scene::inspectTransformFields(local);
    }
    catch (const std::logic_error&)
    {
        return {{}, SpaceError::InvalidTarget, SpaceError::InvalidTarget};
    }
}

TransformSpaceCommand::TransformSpaceCommand(const EditorServices& services,
    std::vector<EntityTransformSpaceEdit> edits, std::shared_ptr<TransformSpaceFailure> failure)
    : document_(services.documentId()), generation_(services.documentGeneration()),
      edits_(std::move(edits)), failure_(std::move(failure))
{
}

bool TransformSpaceCommand::fail(SpaceError error, Scene::Entity entity)
{
    if (failure_) *failure_ = {error, entity};
    return false;
}

bool TransformSpaceCommand::prepare(const Scene::Scene& scene)
{
    std::unordered_map<Core::Uuid, const EntityTransformSpaceEdit*> byEntity;
    for (const auto& edit : edits_)
    {
        if (!scene.hasComponent<Scene::TransformComponent>(edit.entity)
            || !byEntity.emplace(edit.entity.id, &edit).second)
            return fail(SpaceError::InvalidTarget, edit.entity);
    }

    std::unordered_map<Core::Uuid, glm::mat4> projectedWorld;
    std::vector<Change> batch;
    std::vector<Scene::Entity> path;
    for (const auto& edit : edits_)
    {
        path.clear();
        auto entity = edit.entity;
        while (!projectedWorld.contains(entity.id))
        {
            if (path.size() >= scene.entityCount() || !scene.hasComponent<Scene::TransformComponent>(entity))
                return fail(SpaceError::InvalidTarget, edit.entity);
            path.push_back(entity);
            const auto parent = scene.getComponent<Scene::TransformComponent>(entity).parent;
            if (!parent) break;
            entity = {*parent};
        }
        // Intermediate nodes outside the selection inherit projected parents.
        for (auto node = path.rbegin(); node != path.rend(); ++node)
        {
            const auto& before = scene.getComponent<Scene::TransformComponent>(*node);
            if (!Scene::validTransform(before)) return fail(SpaceError::InvalidInput, *node);
            const std::optional<glm::mat4> parent = before.parent
                ? std::optional{projectedWorld.at(*before.parent)} : std::nullopt;
            auto after = before;
            if (const auto found = byEntity.find(node->id); found != byEntity.end())
            {
                const auto& request = *found->second;
                SpaceError error;
                const auto solved = Scene::solveTransformFields(before,
                    request.space == Scene::TransformSpace::World ? parent : std::nullopt, request.fields, error);
                if (!solved) return fail(error, *node);
                after = *solved;
                if (!sameLocalTransform(before, after)) batch.push_back({*node, before, after});
            }
            const auto matrix = Scene::localTransformMatrix(after);
            projectedWorld.emplace(node->id, parent ? *parent * matrix : matrix);
        }
    }
    if (batch.empty()) return fail(SpaceError::NoChange);
    changes_ = std::move(batch);
    prepared_ = true;
    return true;
}

bool TransformSpaceCommand::apply(EditorServices& services, bool forward)
{
    if (failure_) *failure_ = {};
    if (!services.isEditing() || services.documentId() != document_ || services.documentGeneration() != generation_)
        return fail(SpaceError::InvalidTarget);
    auto& scene = services.editScene();
    if (!prepared_ && (!forward || !prepare(scene))) return false;
    for (const auto& change : changes_)
    {
        const auto& expected = forward ? change.before : change.after;
        if (!scene.hasComponent<Scene::TransformComponent>(change.entity)
            || !sameLocalTransform(scene.getComponent<Scene::TransformComponent>(change.entity), expected))
            return fail(SpaceError::InvalidTarget, change.entity);
    }
    // The patches preserve the original hierarchy. All slots are checked
    // before publishing values, including when undoing or redoing.
    for (const auto& change : changes_)
        scene.getComponent<Scene::TransformComponent>(change.entity) = forward ? change.after : change.before;
    return true;
}

bool TransformSpaceCommand::execute(EditorServices& services)
{
    return apply(services, true);
}

bool TransformSpaceCommand::undo(EditorServices& services)
{
    return apply(services, false);
}
}
