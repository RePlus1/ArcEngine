#pragma once

#include <Arc/Editor/EditorCommand.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Physics/PhysicsTypes.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Scene/Scene.h>
#include <glm/mat4x4.hpp>
#include <memory>

namespace Arc::Editor
{
enum class ModelCollisionShape { BoundingBox, ConvexHull, StaticMesh, NativeBox, Sphere, Capsule };
enum class ModelCollisionError { None, InvalidContext, InvalidSource, InvalidGeometry,
    UnsupportedPhysics, Stale, IoError };
struct ModelCollisionRequest final
{
    Scene::Entity entity;
    Core::Uuid model, mesh; // Empty model/mesh selects the target MeshRenderer.
    int submesh = -1; // -1: all primitives of the selected mesh.
    ModelCollisionShape shape = ModelCollisionShape::BoundingBox;
    glm::mat4 sourceToCollider{1}; // Explicit affine mapping, baked into geometry.
    float minimumBoxThickness = 0.02F;
    Physics::ConvexHullOptions hullOptions;
};
// Capture on the owner thread. The value can then be moved to a preview worker.
struct ModelCollisionContext final
{
    Scene::Scene scene;
    Assets::AssetRegistry assets;
    std::filesystem::path assetsRoot, libraryRoot, projectRoot;
    Core::Uuid session, document;
    std::size_t documentGeneration = 0;
    bool editing = false;
};
struct ModelCollisionPlan;
struct ModelCollisionCommandStatus final
{
    ModelCollisionError error = ModelCollisionError::None;
    std::string message;
};
struct ModelCollisionPreview final
{
    ModelCollisionError error = ModelCollisionError::InvalidContext;
    std::string message;
    Scene::Collider3DComponent collider;
    // Entity-local wireframe/triangle preview, including Collider3D.offset and rotation.
    std::shared_ptr<const Physics::TriangleMesh> geometry;
    std::size_t inputVertices = 0, inputTriangles = 0, discardedTriangles = 0;
    Physics::ConvexHullReport hullReport; // Final count, budget status and approximation error.
    std::filesystem::path resourceRelativePath; // Empty for native shapes and embedded box/hull points.
    std::size_t resourceBytes = 0; // Geometry source bytes; excludes small .meta sidecar.
    double generationMilliseconds = 0, preflightMilliseconds = 0;
    std::shared_ptr<const ModelCollisionPlan> plan;
    explicit operator bool()const noexcept{return error==ModelCollisionError::None&&bool(plan);}
};
[[nodiscard]] ModelCollisionContext captureModelCollisionContext(
    EditorServices&,const Project::ProjectContext&,const Assets::AssetRegistry&);
[[nodiscard]] ModelCollisionPreview previewModelCollision(
    const ModelCollisionContext&,const ModelCollisionRequest&);

class GenerateModelCollisionCommand final : public IEditorCommand
{
public:
    GenerateModelCollisionCommand(const Project::ProjectContext&,Assets::AssetRegistry&,
        const ModelCollisionPreview&,std::shared_ptr<ModelCollisionCommandStatus> status = {});
    std::string_view label()const noexcept override{return "Generate Model Collision";}
    bool execute(EditorServices&) override;
    bool undo(EditorServices&) override;
    [[nodiscard]] ModelCollisionError error()const noexcept{return error_;}
    [[nodiscard]] const std::string& message()const noexcept{return message_;}
private:
    const Project::ProjectContext& project_;
    Assets::AssetRegistry& assets_;
    std::shared_ptr<const ModelCollisionPlan> plan_;
    bool executed_ = false;
    ModelCollisionError error_ = ModelCollisionError::None;
    std::string message_;
    std::shared_ptr<ModelCollisionCommandStatus> status_;
};
}
