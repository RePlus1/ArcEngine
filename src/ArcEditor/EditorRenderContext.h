#pragma once

#include <Arc/Renderer/Renderer.h>
#include <Arc/Scene/ViewportFilter.h>
#include <functional>

#include <QImage>
#include <QElapsedTimer>
#include <QSize>

#include <glm/vec2.hpp>

#include <atomic>
#include <cstdint>
#include <map>
#include "PlatformColliderEditHandles.h"

#include <Arc/Animation/CharacterSkinning.h>
#include <Arc/Assets/Model.h>
#include <Arc/Physics/PhysicsWorld3D.h>
#include <filesystem>

namespace Arc::Editor
{
class EditorServices;
}

enum class EditorViewportRole
{
    Scene,
    Game
};

enum class SpatialViewPreset
{
    Perspective = 0,
    Front = 1,
    Right = 2,
    Top = 3,
    OrthoFree = 4,
};

class QTimer;
class QWindow;

class EditorRenderContext final
{
public:
    std::function<bool()> prepareLighting;
    bool setMaterials(const std::map<Arc::Core::Uuid, Arc::Core::SurfaceMaterial>& table)
    { return renderer_.setMaterials(table); }
    void clearMaterials() { renderer_.clearMaterials(); }
    explicit EditorRenderContext(Arc::Editor::EditorServices& services);
    ~EditorRenderContext();

    EditorRenderContext(const EditorRenderContext&) = delete;
    EditorRenderContext& operator=(const EditorRenderContext&) = delete;

    [[nodiscard]] Arc::Rendering::ViewportId attach(
        void* nativeWindow,
        QSize pixelSize,
        EditorViewportRole role);
    void detach(Arc::Rendering::ViewportId viewport);
    void setSettingsPlayback(bool active);
    void resize(Arc::Rendering::ViewportId viewport, QSize pixelSize);
    [[nodiscard]] bool isInitialized() const noexcept;
    [[nodiscard]] glm::vec2 sceneCameraCenter() const noexcept { return sceneCameraCenter_; }
    [[nodiscard]] float sceneCameraHeight() const noexcept { return sceneCameraHeight_; }
    void setSceneCamera(glm::vec2 center, float height);
    std::vector<Arc::Physics::DebugLine> levelPreview;
    Arc::Core::Uuid previewOwner{};
    Arc::Scene::ViewportHelper previewCategory=Arc::Scene::ViewportHelper::Guides;
    std::vector<Arc::Rendering::OverlayTriangle> overlayTriangles;
    std::optional<glm::vec4> selectionRectangle;
    float selectionBorderPixels=2;
    std::size_t selectionRectangleEpoch=0;
    void setSpatialEditing(bool enabled) { spatialEditing_=enabled; }
    void setSpatialGridVisible(bool enabled) { spatialGridVisible_=enabled; }
    [[nodiscard]] bool spatialGridVisible() const { return spatialGridVisible_; }
    std::function<std::shared_ptr<const Arc::Scene::ViewportFilter>()> filterProvider;
    std::shared_ptr<const Arc::Scene::ViewportFilter> sceneFilter() const
    {
        return filterProvider ? filterProvider() : nullptr;
    }
    bool helperHit(Arc::Core::Uuid id, Arc::Scene::ViewportHelper type) const
    {
        const auto f=sceneFilter();
        return !f || f->hit(id,type);
    }
    // Temporary capture-only override. Project controls use the per-category filter.
    void setEntityIconsVisible(bool visible) { entityIconsVisible_ = visible; }
    [[nodiscard]] bool entityIconsVisible() const { return entityIconsVisible_; }
    Arc::Core::Uuid pickPreview{}, pickPreviewDocument{};
    std::size_t pickPreviewGeneration{};
    std::optional<Arc::Rendering::MeshBoundsSnapshot> pickMesh(
        Arc::Rendering::ViewportId viewport, Arc::Core::Uuid id) const;
    static constexpr float entityIconSize = 32.0F;
    void setScenePixelRatio(float ratio) { scenePixelRatio_ = ratio; }
    [[nodiscard]] bool spatialEditing() const { return spatialEditing_; }
    [[nodiscard]] Arc::Scene::CameraComponent spatialCamera() const;
    [[nodiscard]] glm::mat4 spatialCameraWorld() const;
    void lookSpatial(glm::vec2 delta);
    void moveSpatial(glm::vec3 localDelta);
    void orbitSpatial(glm::vec2 pixelDelta);
    void panSpatial(glm::vec2 pixelDelta, int viewportHeight);
    void zoomSpatial(float wheelSteps);
    void setSpatialViewPreset(SpatialViewPreset preset);
    void toggleSpatialOrthographic();
    [[nodiscard]] bool isSpatialOrthographic() const noexcept { return spatialOrthographic_; }
    [[nodiscard]] SpatialViewPreset spatialViewPreset() const noexcept { return spatialViewPreset_; }
    void setSpatialViewPresetChangedHandler(std::function<void(SpatialViewPreset)> handler) { spatialViewPresetChanged_ = std::move(handler); }
    struct ViewportCameraSnapshot final
    {
        bool spatialEditing = false;
        glm::vec2 sceneCameraCenter{0.0F, 0.0F};
        float sceneCameraHeight = 10.0F;
        glm::vec3 spatialPivot{0.0F, 0.0F, 0.0F};
        float spatialDistance = 12.806248F;
        glm::vec2 spatialAngles{0.78539816F, -0.48761624F};
        bool spatialOrthographic = false;
        SpatialViewPreset spatialViewPreset = SpatialViewPreset::Perspective;
    };
    [[nodiscard]] ViewportCameraSnapshot viewportCameraSnapshot() const noexcept;
    void restoreViewportCameraSnapshot(const ViewportCameraSnapshot& snapshot);
    void setColliderEditTarget(Arc::Editor::ColliderEditTarget target);
    [[nodiscard]] Arc::Editor::ColliderEditTarget colliderEditTarget() const noexcept { return colliderEditTarget_; }
    void setColliderEditMode(bool enabled)
    {
        setColliderEditTarget(enabled ? Arc::Editor::ColliderEditTarget::Collider3D : Arc::Editor::ColliderEditTarget::None);
    }
    [[nodiscard]] bool colliderEditMode() const noexcept { return colliderEditTarget_ != Arc::Editor::ColliderEditTarget::None; }
    void setColliderEditHandleState(
        int hoveredId,
        int activeId,
        bool rotateMode,
        std::optional<glm::vec3> rotStartDir = std::nullopt,
        std::optional<float> rotAngleRad = std::nullopt)
    {
        colliderHoveredHandleId_ = hoveredId;
        colliderActiveHandleId_ = activeId;
        colliderRotateMode_ = rotateMode;
        colliderRotStartDir_ = rotStartDir;
        colliderRotAngleRad_ = rotAngleRad;
    }
    [[nodiscard]] glm::vec3 spatialPivot() const noexcept { return spatialPivot_; }
    [[nodiscard]] float spatialDistance() const noexcept { return spatialDistance_; }
    void setGizmoAxis(int axis,bool local,int tool=0) {gizmoAxis_=axis;gizmoLocal_=local;gizmoTool_=tool;}
    void setGizmoHoveredPart(int part) noexcept { gizmoHoveredPart_ = part; }
    [[nodiscard]] int hoveredTransformPart() const noexcept { return gizmoHoveredPart_; }
    [[nodiscard]] int hoveredColliderHandle() const noexcept { return colliderHoveredHandleId_; }
    void setGizmoActivePart(int part) noexcept { gizmoActivePart_ = part; }
    void setGizmoDragFeedback(std::optional<glm::vec3> startDir, std::optional<float> angleRad) noexcept
    {
        gizmoDragStartDir_ = startDir;
        gizmoDragAngleRad_ = angleRad;
    }
    void setGizmo2DState(
        int hoveredHandle,
        int activeHandle,
        std::optional<float> dragStartAngle = std::nullopt,
        std::optional<float> dragDeltaAngle = std::nullopt) noexcept
    {
        gizmo2DHoveredHandle_ = hoveredHandle;
        gizmo2DActiveHandle_ = activeHandle;
        gizmo2DDragStartAngle_ = dragStartAngle;
        gizmo2DDragDeltaAngle_ = dragDeltaAngle;
        gizmo2DActiveDrag_ = (activeHandle != 0);
    }
    void setGizmo2DActiveDrag(bool active) { gizmo2DActiveDrag_ = active; if (!active) { gizmo2DActiveHandle_ = 0; gizmo2DDragStartAngle_.reset(); gizmo2DDragDeltaAngle_.reset(); } }
    struct GameViewportRuntimeStats final
    {
        std::uint64_t processedFrames = 0;
        std::uint64_t lastRuntimeGeneration = 0;
        Arc::Rendering::GameViewRenderReceipt lastReceipt{};
    };

    [[nodiscard]] std::uint64_t presentedFrameCount() const noexcept { return presentedFrames_.load(std::memory_order_relaxed); }
    [[nodiscard]] std::uint64_t gameRuntimeRenderedFrameCount() const noexcept { return gameRuntimeRenderedFrames_.load(std::memory_order_acquire); }
    [[nodiscard]] std::uint64_t lastRenderedRuntimeGeneration() const noexcept { return lastRenderedRuntimeGeneration_.load(std::memory_order_acquire); }
    [[nodiscard]] GameViewportRuntimeStats gameViewportRuntimeStats(Arc::Rendering::ViewportId viewport) const;
    [[nodiscard]] bool setAssetTexture(Arc::Core::Uuid id, const QImage& image);
    [[nodiscard]] bool setEnvironmentTexture(Arc::Core::Uuid id, const std::filesystem::path& path,
                                             std::string& error);
    void removeAssetTexture(Arc::Core::Uuid id);
    [[nodiscard]] bool hasAssetTexture(Arc::Core::Uuid id) const {return renderer_.hasTexture(id);}
    [[nodiscard]] bool setAssetModel(const std::filesystem::path& cache);
    [[nodiscard]] bool setAssetModel(const Arc::Assets::ModelAsset& model);
    // Worker-validated placement from a successfully committed import result.
    [[nodiscard]] bool setPreparedAssetModel(const Arc::Assets::ModelAsset& model,
        std::shared_ptr<const Arc::Scene::Prefab> placement,
        std::shared_ptr<const Arc::Assets::PreparedModelImages> images = {});
    [[nodiscard]] std::optional<Arc::Assets::ModelBounds> meshBounds(Arc::Core::Uuid mesh) const;
    [[nodiscard]] std::optional<Arc::Rendering::MeshBoundsSnapshot> referenceMeshBounds(
        Arc::Core::Uuid mesh,
        const glm::mat4& entityWorld = glm::mat4(1.0F)) const;
    [[nodiscard]] std::optional<Arc::Rendering::MeshBoundsSnapshot> submittedMeshBounds(
        Arc::Rendering::ViewportId viewport,
        Arc::Core::Uuid entity) const;
    [[nodiscard]] bool meshSnapshotMatches(
        const Arc::Rendering::MeshBoundsSnapshot& snapshot,
        Arc::Core::Uuid meshAsset) const;
    void focusBounds(const Arc::Assets::ModelBounds& bounds);
    void removeAssetModel(Arc::Core::Uuid id);
    [[nodiscard]] bool hasAssetModel(Arc::Core::Uuid id) const {return renderer_.hasModel(id);}
    [[nodiscard]] std::vector<Arc::Core::Uuid> assetModelIds() const {
        std::vector<Arc::Core::Uuid> ids;for(const auto& [id,meshes]:modelMeshes_)ids.push_back(id);return ids;
    }
    [[nodiscard]] std::optional<Arc::Scene::Prefab> modelPlacement(Arc::Core::Uuid id) const;
    void clearModels() {renderer_.clearModels();bounds_.clear();modelMeshes_.clear();skinnedBaseMeshes_.clear();modelSkinnedMeshes_.clear();modelPlacements_.clear();collisionMeshes_.clear();collisionOwners_.clear();standaloneCollisionMeshes_.clear();failedStandaloneCollisionMeshes_.clear();collisionPreview_.reset();submittedViewportDocs_.clear();clearAllCharacterPosePreviews();invalidatePhysicsDebugCache();}
    void setCollisionMeshProvider(Arc::Physics::MeshProvider provider) {collisionMeshProvider_=std::move(provider);invalidateCollisionMeshCache();}
    void invalidateCollisionMeshCache() {standaloneCollisionMeshes_.clear();failedStandaloneCollisionMeshes_.clear();collisionPreview_.reset();invalidatePhysicsDebugCache();}
    void invalidatePhysicsDebugCache() {cachedJoltValid_=false;cachedJoltDebugLines_.clear();++collisionCacheRevision_;}
    void detachServicesListener();
    [[nodiscard]] std::size_t lastScenePhysicsDebugLineCount() const noexcept {return lastScenePhysicsDebugLineCount_.load(std::memory_order_acquire);}
    [[nodiscard]] bool hasScenePhysicsDebugLinesNear(glm::vec3 worldCenter, float radius) const;
    void setPhysicsDebug(bool enabled) {physicsDebug_=enabled;if(!enabled){lastSceneJoltDebugLines_.clear();lastScenePhysicsDebugLineCount_.store(0,std::memory_order_release);}}
    void setPhysicsDebugWorlds(bool box2D, bool jolt) {debugBox2D_=box2D;debugJolt_=jolt;if(!jolt)lastSceneJoltDebugLines_.clear();}
    void setSkinPoseOverride(Arc::Core::Uuid entity, std::shared_ptr<const Arc::Animation::SkeletonPose> pose);
    void clearSkinPoseOverride(Arc::Core::Uuid entity);
    void clearAllSkinPoseOverrides();
    [[nodiscard]] bool hasSkinPoseOverride(Arc::Core::Uuid entity) const noexcept { return skinPoseOverrides_.contains(entity); }
    [[nodiscard]] std::size_t skinPoseOverrideCount() const noexcept { return skinPoseOverrides_.size(); }
    struct PreviewJointRef final
    {
        Arc::Core::Uuid owner;
        Arc::Core::Uuid skeleton;
        std::uint32_t node = 0;
        bool operator==(const PreviewJointRef&) const = default;
    };
    void setCharacterPosePreview(
        Arc::Core::Uuid owner,
        Arc::Core::Uuid skeleton,
        std::vector<Arc::Animation::SkinPoseOverride> skinPoses,
        std::vector<Arc::Animation::CharacterPreviewJoint> joints,
        bool showInViewport,
        std::function<void()> refreshCallback = {});
    void setCharacterSkeletonVisible(Arc::Core::Uuid owner, Arc::Core::Uuid skeleton, bool showInViewport);
    [[nodiscard]] bool isCharacterSkeletonVisible(
        Arc::Core::Uuid owner,
        std::optional<Arc::Core::Uuid> skeleton = std::nullopt) const noexcept;
    void clearCharacterPosePreview(
        Arc::Core::Uuid owner,
        std::optional<Arc::Core::Uuid> skeleton = std::nullopt);
    void clearAllCharacterPosePreviews();
    [[nodiscard]] std::size_t characterPoseBatchCount() const noexcept { return characterPoseBatches_.size(); }
    [[nodiscard]] std::size_t characterSkinPoseCount() const noexcept;
    void setSelectedPreviewJoint(Arc::Core::Uuid owner, Arc::Core::Uuid skeleton, std::optional<std::uint32_t> node);
    void setHoveredPreviewJoint(Arc::Core::Uuid owner, Arc::Core::Uuid skeleton, std::optional<std::uint32_t> node);
    [[nodiscard]] std::optional<PreviewJointRef> selectedPreviewJoint() const noexcept { return selectedPreviewJoint_; }
    [[nodiscard]] std::optional<PreviewJointRef> hoveredPreviewJoint() const noexcept { return hoveredPreviewJoint_; }
    [[nodiscard]] std::optional<Arc::Animation::CharacterPreviewJoint> findPreviewJoint(const PreviewJointRef& ref) const;
    [[nodiscard]] std::vector<std::pair<PreviewJointRef, glm::vec3>> visiblePreviewJoints() const;
    void setSkinningNormalDebug(bool enabled);
    [[nodiscard]] bool skinningNormalDebug() const noexcept { return skinningNormalDebug_; }
    bool configureFrameProfiling(bool enabled, double hitchThresholdMs = 33.333333)
    {
        return renderer_.configureFrameProfiling(enabled, hitchThresholdMs);
    }
    [[nodiscard]] Arc::Core::FrameProfileSnapshot frameProfile() const
    {
        return renderer_.frameProfile();
    }
    void clearFrameProfile()
    {
        renderer_.clearFrameProfile();
    }

private:
    std::string lastLightingError_;
    void syncSpatialPositionFromOrbit();
    bool physicsDebug_=false;
    bool debugBox2D_=true,debugJolt_=true;
    std::unique_ptr<Arc::Physics::PhysicsWorld3D> collisionPreview_;
    Arc::Physics::MeshProvider collisionMeshProvider_;
    std::map<Arc::Core::Uuid,std::shared_ptr<const Arc::Physics::TriangleMesh>> collisionMeshes_;
    std::map<Arc::Core::Uuid,std::shared_ptr<const Arc::Physics::TriangleMesh>> standaloneCollisionMeshes_;
    std::map<Arc::Core::Uuid,std::string> failedStandaloneCollisionMeshes_;
    std::vector<Arc::Physics::DebugLine> cachedJoltDebugLines_;
    std::vector<Arc::Physics::DebugLine> lastSceneJoltDebugLines_;
    bool cachedJoltValid_ = false;
    const Arc::Scene::Scene* cachedJoltScenePtr_ = nullptr;
    std::size_t cachedJoltEditEpoch_ = 0;
    std::size_t cachedJoltDocGen_ = 0;
    std::size_t cachedJoltEntityCount_ = 0;
    std::uint64_t cachedJoltCollisionRevision_ = 0;
    std::uint64_t collisionCacheRevision_ = 0;
    std::uint64_t sceneListener_ = 0;
    std::atomic<std::size_t> lastScenePhysicsDebugLineCount_{0};
    std::map<Arc::Core::Uuid,std::vector<Arc::Core::Uuid>> collisionOwners_;
    std::map<Arc::Core::Uuid,std::shared_ptr<const Arc::Scene::Prefab>> modelPlacements_;
    std::map<Arc::Core::Uuid,Arc::Assets::ModelBounds> bounds_;
    std::map<Arc::Core::Uuid,std::vector<Arc::Core::Uuid>> modelMeshes_;
    std::map<Arc::Core::Uuid,Arc::Core::Uuid> skinnedBaseMeshes_;
    std::map<Arc::Core::Uuid,std::vector<Arc::Core::Uuid>> modelSkinnedMeshes_;
    Arc::Rendering::Renderer renderer_;
    Arc::Editor::EditorServices& services_;
    QWindow* rendererHost_ = nullptr;
    QTimer* frameTimer_ = nullptr;
    QElapsedTimer frameClock_;
    int attachedViewCount_ = 0;
    bool settingsPlayback_ = false;
    std::map<Arc::Rendering::ViewportId, EditorViewportRole> viewportRoles_;
    glm::vec2 sceneCameraCenter_{0.0F, 0.0F};
    float sceneCameraHeight_ = 10.0F;
    bool spatialEditing_=false;
    bool spatialGridVisible_=true;
    bool entityIconsVisible_ = true;
    float scenePixelRatio_ = 1.0F;
    glm::vec3 spatialPosition_{8,6,8};
    glm::vec2 spatialAngles_{0.78539816F,-0.48761624F};
    glm::vec3 spatialPivot_{0.0F, 0.0F, 0.0F};
    float spatialDistance_ = 12.806248F;
    bool spatialOrthographic_ = false;
    SpatialViewPreset spatialViewPreset_ = SpatialViewPreset::Perspective;
    std::function<void(SpatialViewPreset)> spatialViewPresetChanged_;
    Arc::Editor::ColliderEditTarget colliderEditTarget_ = Arc::Editor::ColliderEditTarget::None;
    int colliderHoveredHandleId_ = -1;
    int colliderActiveHandleId_ = -1;
    bool colliderRotateMode_ = false;
    std::optional<glm::vec3> colliderRotStartDir_;
    std::optional<float> colliderRotAngleRad_;
    int gizmoAxis_=0;
    bool gizmoLocal_=false;
    int gizmoTool_=0;
    int gizmoHoveredPart_ = -1;
    int gizmoActivePart_ = -1;
    std::optional<glm::vec3> gizmoDragStartDir_;
    std::optional<float> gizmoDragAngleRad_;
    int gizmo2DHoveredHandle_ = 0;
    int gizmo2DActiveHandle_ = 0;
    std::optional<float> gizmo2DDragStartAngle_;
    std::optional<float> gizmo2DDragDeltaAngle_;
    bool gizmo2DActiveDrag_=false;
    std::atomic<std::uint64_t> presentedFrames_{0};
    std::atomic<std::uint64_t> gameRuntimeRenderedFrames_{0};
    std::atomic<std::uint64_t> lastRenderedRuntimeGeneration_{0};
    struct CharacterPoseBatch final
    {
        std::vector<Arc::Animation::SkinPoseOverride> skinPoses;
        std::vector<Arc::Animation::CharacterPreviewJoint> joints;
        bool showInViewport = false;
        std::function<void()> refreshCallback;
        glm::mat4 lastOwnerWorld{1.0F};
    };
    std::map<Arc::Rendering::ViewportId, GameViewportRuntimeStats> gameViewportStats_;
    std::map<Arc::Rendering::ViewportId, std::pair<Arc::Core::Uuid, std::size_t>> submittedViewportDocs_;
    std::map<Arc::Core::Uuid, std::shared_ptr<const Arc::Animation::SkeletonPose>> skinPoseOverrides_;
    std::map<std::pair<Arc::Core::Uuid, Arc::Core::Uuid>, CharacterPoseBatch> characterPoseBatches_;
    std::optional<PreviewJointRef> selectedPreviewJoint_;
    std::optional<PreviewJointRef> hoveredPreviewJoint_;
    bool skinningNormalDebug_ = false;
    std::size_t skinPoseDocGen_ = 0;
};
