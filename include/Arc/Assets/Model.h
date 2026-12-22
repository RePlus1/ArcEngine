#pragma once
#include <Arc/Assets/ModelContract.h>
#include <Arc/Assets/AssetImporter.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scene/Prefab.h>
#include <Arc/Physics/PhysicsTypes.h>
#include <Arc/Animation/Skeleton.h>

namespace Arc::Assets
{
class AssetRegistry;
struct ModelAsset;
struct ModelImage final { Core::Uuid id; std::vector<std::uint8_t> encoded; };
struct DecodedModelImage final
{
    Core::Uuid id;
    std::uint32_t width=0,height=0;
    std::vector<std::uint8_t> rgba;
};
// Immutable worker output. No graphics handles or thread-affine allocator.
struct PreparedModelImages final
{
    Core::Uuid model;
    const ModelAsset* sourceIdentity=nullptr; // Identity check only; never dereferenced.
    std::vector<DecodedModelImage> images;
    std::string error;
};
struct ModelMaterial final
{
    Core::Uuid id, image;
    glm::vec4 baseColor{1};
    int alphaMode=0; float alphaCutoff=0.5F; bool doubleSided=false;
    int wrapU=10497, wrapV=10497, filter=9729;
    Core::SurfaceMaterial surface; // Versioned optional cache extension; legacy fields remain authoritative.
};
inline Core::SurfaceMaterial modelSurface(const ModelMaterial& m)
{
    auto s=m.surface;s.baseColor=m.baseColor;s.baseTexture=m.image;
    s.alphaMode=m.alphaMode;s.alphaCutoff=m.alphaCutoff;s.doubleSided=m.doubleSided;return s;
}
inline ModelMaterial surfaceModelMaterial(Core::Uuid id,const Core::SurfaceMaterial& s)
{
    ModelMaterial result;result.id=id;result.surface=s;result.baseColor=s.baseColor;result.image=s.baseTexture;
    result.alphaMode=s.alphaMode;result.alphaCutoff=s.alphaCutoff;result.doubleSided=s.doubleSided;return result;
}
inline bool materialUsesImage(const ModelMaterial& m,Core::Uuid id)
{
    const auto textures=Core::surfaceTextures(modelSurface(m));
    return std::find(textures.begin(),textures.end(),id)!=textures.end();
}
struct ModelMesh final
{
    Core::Uuid id;
    std::vector<ModelVertex> vertices;
    std::vector<ModelIndex> indices;
    std::vector<ModelSubmesh> submeshes;
    ModelBounds bounds;
};
struct ModelNode final
{
    std::string name;
    int parent=-1, mesh=-1, skin=-1; // skin indexes ModelAsset::skinnedMeshes.
    Scene::TransformComponent transform;
};
struct ModelAsset final
{
    Core::Uuid id;
    std::vector<ModelMesh> meshes;
    std::vector<ModelMaterial> materials;
    std::vector<ModelImage> images;
    std::vector<ModelNode> nodes;
    std::vector<Animation::Skeleton> skeletons;
    std::vector<Animation::SkinnedMesh> skinnedMeshes;
    std::vector<Animation::AnimationClip> animations;
    // Explicit opt-in collision resources; refer to validated geometry in meshes.
    std::map<Core::Uuid, Core::Uuid> collisionMeshes;
    // Assets-root-relative names and SHA256. Rechecked before publication.
    std::map<std::string,std::string,std::less<>> inputs;
    AssetImportSettings settings;
    std::vector<std::string> warnings;
};
[[nodiscard]] std::optional<ModelAsset> importModel(const std::filesystem::path& source,
    const std::filesystem::path& assetRoot, const AssetMetadata& metadata, std::string& error);
// Read-only container inspection. With no packageRoot, use the model directory.
// Explicit package roots permit ../ references within that root. All returned
// paths, including the model itself, are relative to the package root.
[[nodiscard]] std::optional<std::vector<std::filesystem::path>> modelSourceFiles(
    const std::filesystem::path& source, std::string& error,
    const std::filesystem::path& packageRoot = {});
[[nodiscard]] std::string serializeModel(const ModelAsset& model);
[[nodiscard]] std::optional<ModelAsset> loadModel(const std::filesystem::path& cache, std::string& error);
// Validates cached geometry and input hashes on the worker before source conversion.
[[nodiscard]] std::optional<ModelAsset> loadCurrentModel(const std::filesystem::path& assets,
    const std::filesystem::path& library, const AssetRecord& record, std::string& error);
[[nodiscard]] bool modelInputsCurrent(const ModelAsset& model,const std::filesystem::path& root);
[[nodiscard]] ModelBounds modelWorldBounds(const ModelBounds& local,const glm::mat4& world);
[[nodiscard]] std::optional<glm::vec3> modelWorldNormal(glm::vec3 local,const glm::mat4& world);
// Catalog is durable in the owning Model .meta importSettings; removed keys are tombstones.
[[nodiscard]] const AssetRecord* modelResourceOwner(const AssetRegistry& registry, Core::Uuid id);
[[nodiscard]] Physics::MeshProvider collisionMeshProvider(const std::filesystem::path& assets,
    const std::filesystem::path& library, const std::filesystem::path& project, const AssetRegistry& registry);
[[nodiscard]] std::shared_ptr<const Physics::TriangleMesh> collisionGeometry(const ModelAsset& model,Core::Uuid id,std::string& error);
// Standalone baked CollisionMesh resource, independent of render-model reimports.
[[nodiscard]] std::string serializeCollisionMesh(const Physics::TriangleMesh& mesh);
[[nodiscard]] std::shared_ptr<const Physics::TriangleMesh> loadCollisionMesh(
    const std::filesystem::path& path,std::string& error);
[[nodiscard]] std::optional<Scene::Prefab> modelPrefab(const ModelAsset& model,std::string& error);
[[nodiscard]] std::optional<float> intersectModelBounds(const ModelBounds& bounds,const glm::mat4& world,const Scene::WorldRay& ray);
[[nodiscard]] std::optional<std::filesystem::path> packagedModelPath(const std::filesystem::path& projectRoot,Core::Uuid id,std::string& error);
[[nodiscard]] std::optional<std::string> relocatedModelSource(const std::filesystem::path& source,
    const std::filesystem::path& destination,const std::filesystem::path& assets,std::string& error,
    const std::filesystem::path& movedFrom={},const std::filesystem::path& movedTo={});
}
