#pragma once

#include <Arc/Editor/EditorCommand.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scene/TransformSpace.h>

namespace Arc::Editor
{
struct EntityTransformSpaceEdit
{
    Scene::Entity entity;
    Scene::TransformSpace space = Scene::TransformSpace::Local;
    Scene::TransformFieldsEdit fields;
};

struct TransformSpaceFailure
{
    Scene::TransformSpaceError error = Scene::TransformSpaceError::None;
    Scene::Entity entity;
};

[[nodiscard]] Scene::TransformSpaceRead inspectEntityTransform(
    const Scene::Scene& scene, Scene::Entity entity, Scene::TransformSpace space);

// Construct from the current edit document. Each selected entity gets its own
// absolute field targets. Commands solve the entire batch before writing.
class TransformSpaceCommand final : public IEditorCommand
{
public:
    TransformSpaceCommand(const EditorServices& services, std::vector<EntityTransformSpaceEdit> edits,
        std::shared_ptr<TransformSpaceFailure> failure = {});

    [[nodiscard]] std::string_view label() const noexcept override { return "Edit Transform"; }
    [[nodiscard]] bool execute(EditorServices& services) override;
    [[nodiscard]] bool undo(EditorServices& services) override;

private:
    struct Change
    {
        Scene::Entity entity;
        Scene::TransformComponent before, after;
    };

    bool prepare(const Scene::Scene& scene);
    bool apply(EditorServices& services, bool forward);
    bool fail(Scene::TransformSpaceError error, Scene::Entity entity = {});

    Core::Uuid document_;
    std::size_t generation_;
    std::vector<EntityTransformSpaceEdit> edits_;
    std::vector<Change> changes_;
    std::shared_ptr<TransformSpaceFailure> failure_;
    bool prepared_ = false;
};
}
