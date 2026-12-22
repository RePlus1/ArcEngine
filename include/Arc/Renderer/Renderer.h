#pragma once
#include <Arc/Animation/Skeleton.h>
#include <Arc/Renderer/MeshBounds.h>
#include <Arc/Physics/PhysicsTypes.h>

#include <Arc/Core/Uuid.h>
#include <Arc/Core/FrameProfiler.h>
#include <Arc/Scene/Scene.h>

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace Arc::Assets { struct ModelAsset; struct PreparedModelImages; }
namespace Arc::Runtime { class GameUi; struct UiQuad; }

namespace Arc::Scene
{
class Scene;
struct EntityIcon;
struct EntityIconLine;
}

namespace Arc::Rendering
{
struct RenderSnapshot;
struct RendererConfig
{
    // bgfx owns its primary swap chain through this stable native window.
    void* nativeWindow = nullptr;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::string shaderDirectory;
    bool vsync = true;
    bool singleThreaded = false;
    bool embeddedMode = false;
    bool frameProfiling = false;
};

using ViewportId = std::uint16_t;
inline constexpr ViewportId invalidViewportId = UINT16_MAX;

enum class GameViewRenderStatus : std::uint8_t
{
    NotInitialized,
    InvalidViewport,
    ViewportUnavailable,
    MissingPrimaryCamera,
    SceneSynchronizationFailed,
    RenderFailed,
    Processed
};

// CPU-side scene processing/submission result, not a GPU completion fence.
// A camera-only scene may succeed. Resource residency and visible geometry
// must be validated separately by acceptance tests. Renderer calls are thread-confined.
struct GameViewRenderReceipt final
{
    GameViewRenderStatus status = GameViewRenderStatus::NotInitialized;
    ViewportId viewport = invalidViewportId;
    Core::Uuid cameraEntity;

    [[nodiscard]] bool processed() const noexcept { return status == GameViewRenderStatus::Processed; }
};

struct OverlayTriangle final { glm::vec3 a{0.0F}; glm::vec3 b{0.0F}; glm::vec3 c{0.0F}; glm::vec4 color{1.0F}; };

struct EditorSceneView final
{
    glm::vec2 center{0.0F, 0.0F};
    float orthographicHeight = 10.0F;
    glm::vec4 clearColor{0.08F, 0.09F, 0.11F, 1.0F};
    Core::Uuid selectedEntity;
    std::optional<Scene::CameraComponent> spatialCamera;
    glm::mat4 cameraWorld{1};
    bool showGrid = true;
    bool showTransformGizmo = true;
    int gizmoAxis = -1;
    bool gizmoLocal = false;
    int gizmoTool = 0;
    std::vector<Physics::DebugLine> physicsLines;
    std::vector<Animation::SkinPoseOverride> skinPoses;
    // Normalized viewport coordinates (x, y, width, height), drawn above scene depth.
    std::optional<glm::vec4> selectionRectangle;
    float selectionBorderPixels = 2;
    int gizmoHoveredPart = -1;
    int gizmoActivePart = -1; // -1 falls back to legacy gizmoAxis.
    std::optional<glm::vec3> gizmoDragStartDir;
    std::optional<float> gizmoDragAngleRad;
    std::vector<OverlayTriangle> overlayTriangles;
    bool showEntityIcons = false; // Scene-only, opt in when the frontend also binds shared picking.
    float entityIconSize = 32.0F; // Logical pixels, independent of zoom/projection/DPI.
    float entityIconPixelRatio = 1.0F; // Frontend devicePixelRatio; dimensions remain physical pixels.
    std::shared_ptr<const Scene::ViewportFilter> filter;
    std::vector<Core::Uuid> selectedEntities;
    Core::Uuid previewEntity;
    glm::vec4 originColor{.25F,.64F,1.F,1.F};
};

class Renderer final
{
public:
    Renderer();
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    Renderer(Renderer&&) = delete;
    Renderer& operator=(Renderer&&) = delete;

    [[nodiscard]] bool initialize(const RendererConfig& config);
    [[nodiscard]] ViewportId createViewWindow(
        void* nativeWindow,
        std::uint32_t width,
        std::uint32_t height);
    void destroyViewWindow(ViewportId viewport);
    void resizeViewWindow(ViewportId viewport, std::uint32_t width, std::uint32_t height);
    void resize(std::uint32_t width, std::uint32_t height);
    void renderFrame();
    // Capture after logical commits on the Scene owner thread. Present consumes
    // values from the mailbox on the existing renderer submission thread.
    bool publishScene(const Scene::Scene& scene, const Runtime::GameUi* ui = nullptr,
        std::span<const Animation::SkinPoseOverride> skinPoses = {});
    void presentScene();
    void discardSceneSnapshots();
    void renderScene(const Scene::Scene& scene, const Runtime::GameUi* ui = nullptr, std::span<const Animation::SkinPoseOverride> skinPoses = {});
    void renderGameUi(ViewportId viewport, const Runtime::GameUi& ui);
    void renderGameView(ViewportId viewport, const Scene::Scene& scene, std::span<const Physics::DebugLine> physicsLines = {}, std::span<const Animation::SkinPoseOverride> skinPoses = {});
    // Check processed(), then call present() before advancing runtime frame counters.
    [[nodiscard]] GameViewRenderReceipt renderGameViewWithReceipt(
        ViewportId viewport, const Scene::Scene& scene,
        std::span<const Physics::DebugLine> physicsLines = {}, std::span<const Animation::SkinPoseOverride> skinPoses = {});
    void renderEditorView(
        ViewportId viewport,
        const Scene::Scene& scene,
        const EditorSceneView& view);
    void present();
    [[nodiscard]] bool setLinearTexture(Core::Uuid id, std::uint32_t width, std::uint32_t height,
                                        std::span<const float> rgba);
    [[nodiscard]] bool setTexture(
        Core::Uuid id,
        std::uint32_t width,
        std::uint32_t height,
        std::span<const std::uint8_t> rgba8Pixels);
    [[nodiscard]] bool setModel(const Assets::ModelAsset& model);
    // Owner thread; publish a complete project-scoped material catalog atomically.
    bool setMaterials(const std::map<Core::Uuid,Core::SurfaceMaterial>& materials);
    void clearMaterials();
    // CPU-only, safe on an import worker; no bgfx calls or renderer instance.
    [[nodiscard]] static std::shared_ptr<const Assets::PreparedModelImages> prepareModelImages(const Assets::ModelAsset& model);
    [[nodiscard]] bool setPreparedModel(const Assets::ModelAsset& model,
        std::shared_ptr<const Assets::PreparedModelImages> images);
    void removeModel(Core::Uuid id);
    void clearModels();
    [[nodiscard]] bool hasModel(Core::Uuid id) const noexcept;
    // Submission-thread queries returning owned values. Reference query works
    // for ordinary meshes and skinned binding UUIDs, without a rendered frame.
    // It reuses the immutable upload-time palette; no skeleton recomputation.
    [[nodiscard]] std::optional<MeshBoundsSnapshot> referenceMeshBounds(
        Core::Uuid mesh, const glm::mat4& entityWorld = glm::mat4(1)) const;
    // Last successfully submitted scene draw for THIS viewport, not a GPU
    // completion fence. Uses the exact palette/world used by that draw, with
    // no pose evaluation on query. Missing/disabled/invalid draws return none.
    // Cleared on next scene-render attempt, model replacement/removal/clear,
    // viewport destruction and shutdown. Consumers must respect document scope.
    [[nodiscard]] std::optional<MeshBoundsSnapshot> submittedMeshBounds(
        ViewportId viewport, Core::Uuid entity) const;
    void setSkinningNormalDebug(bool enabled);
    void removeTexture(Core::Uuid id);
    [[nodiscard]] bool hasTexture(Core::Uuid id) const noexcept;
    void shutdown();

    [[nodiscard]] bool isInitialized() const noexcept;
    // Submission thread only. Configure before initialize via RendererConfig
    // to request backend GPU profiling too; unsupported metrics stay absent.
    bool configureFrameProfiling(bool enabled, double hitchThresholdMs = 33.333333);
    [[nodiscard]] Core::FrameProfileSnapshot frameProfile() const;
    void clearFrameProfile();

private:
    void renderUiQuads(ViewportId viewport, std::span<const Runtime::UiQuad> quads,
        std::span<const Scene::EntityIcon> icons = {}, float pixelRatio = 1.0F);
    [[nodiscard]] GameViewRenderReceipt submitGameSnapshot(ViewportId viewport, const RenderSnapshot* snapshot);
    bool renderViewport(
        ViewportId viewport,
        const RenderSnapshot& snapshot,
        const glm::mat4& viewMatrix,
        const Scene::CameraComponent& camera,
        const glm::vec4& clearColor,
        Core::Uuid selectedEntity,
        bool spatialMode,
        bool showGrid,
        bool showTransformGizmo,
        int gizmoAxis = -1,
        bool gizmoLocal = false,
        int gizmoTool = 0, const EditorSceneView* editorView = nullptr, bool selectedIconVisible = false,
        std::span<const Scene::EntityIconLine> cameraFrustum = {});

    struct Implementation;
    void beginFrameMetrics();
    void recordFrameMetrics();
    std::unique_ptr<Implementation> implementation_;
};
}
