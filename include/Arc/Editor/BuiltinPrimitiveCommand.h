#pragma once

#include <Arc/Assets/BuiltinPrimitives.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/SceneCommands.h>

namespace Arc::Editor {
// One history entry, with stable entity identity across Undo/Redo. No asset
// writes.
class CreateBuiltinPrimitiveCommand final : public IEditorCommand {
public:
  explicit CreateBuiltinPrimitiveCommand(
      Assets::BuiltinPrimitive kind,
      std::optional<Scene::Entity> parent = std::nullopt)
      : kind_(kind),
        create_(Assets::builtinPrimitiveId(kind).isValid()
                    ? std::string(
                          Assets::builtinPrimitiveNames[static_cast<unsigned>(
                              kind)])
                    : "Primitive",
                parent) {}

  [[nodiscard]] std::string_view label() const noexcept override {
    return "Create 3D Primitive";
  }
  [[nodiscard]] std::optional<Scene::Entity> createdEntity() const noexcept {
    return create_.createdEntity();
  }
  [[nodiscard]] bool execute(EditorServices &services) override {
    if (!services.isEditing() || !Assets::builtinPrimitiveId(kind_).isValid())
      return false;
    if (!create_.execute(services))
      return false;
    try {
      auto &renderer =
          services.editScene().addComponent<Scene::MeshRendererComponent>(
              *createdEntity());
      renderer.meshAsset = Assets::builtinPrimitiveId(kind_);
      renderer.materials = {Assets::builtinPrimitiveMaterialId()};
    } catch (...) {
      static_cast<void>(create_.undo(services));
      throw;
    }
    return true;
  }
  [[nodiscard]] bool undo(EditorServices &services) override {
    return services.isEditing() && create_.undo(services);
  }

private:
  Assets::BuiltinPrimitive kind_;
  CreateEntityCommand create_;
};
} // namespace Arc::Editor
