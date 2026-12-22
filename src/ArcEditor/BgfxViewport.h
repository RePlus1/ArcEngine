#pragma once

#include "Collider3DEditHandles.h"
#include "EditorRenderContext.h"
#include "PlatformColliderEditHandles.h"
#include "TransformGizmo2D.h"
#include <Arc/Editor/LevelEditing.h>

#include <Arc/Renderer/Renderer.h>
#include <Arc/Scene/Scene.h>

#include <QSize>
#include <QWidget>

#include <memory>
#include <optional>

#include <glm/vec2.hpp>

namespace Arc::Editor
{
class EditorServices;
}

class QEvent;
class QFocusEvent;
class QKeyEvent;
class QHideEvent;
class QMouseEvent;
class QPaintEngine;
class QResizeEvent;
class QWheelEvent;
class QShowEvent;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;

class BgfxViewport final : public QWidget
{
    Q_OBJECT

public:
    explicit BgfxViewport(
        std::shared_ptr<EditorRenderContext> renderContext,
        Arc::Editor::EditorServices* editorServices,
        EditorViewportRole role,
        QWidget* parent = nullptr);
    ~BgfxViewport() override;
    void invalidateSceneInteraction();

    [[nodiscard]] QSize pixelSize() const;
    [[nodiscard]] qreal scaleFactor() const;
    [[nodiscard]] bool isRendererReady() const noexcept;
    [[nodiscard]] Arc::Rendering::ViewportId viewportId() const noexcept { return viewportId_; }
    void shutdownRenderer();
    void setSpatialEditing(bool enabled);
    void setSpatialTool(int tool, int axis);
    void setColliderEditTarget(Arc::Editor::ColliderEditTarget target);
    void setColliderEditMode(bool enabled)
    {
        setColliderEditTarget(enabled ? Arc::Editor::ColliderEditTarget::Collider3D : Arc::Editor::ColliderEditTarget::None);
    }
    [[nodiscard]] Arc::Editor::ColliderEditTarget colliderEditTarget() const
    {
        return renderContext_ ? renderContext_->colliderEditTarget() : Arc::Editor::ColliderEditTarget::None;
    }
    [[nodiscard]] Arc::Scene::CameraMatrices ortho2DMatrices() const;
    [[nodiscard]] bool colliderEditMode() const { return renderContext_ && renderContext_->colliderEditMode(); }
    [[nodiscard]] bool navigationActive() const { return panning_ || spatialNavMode_ != SpatialNavMode::None; }
    [[nodiscard]] int spatialTool() const {return spatialTool_;}
    void setModelDropHandler(std::function<bool(Arc::Core::Uuid,glm::vec3)> handler) {modelDropHandler_=std::move(handler);}
    void setPreviewJointSelectedHandler(std::function<void(Arc::Core::Uuid, Arc::Core::Uuid, std::uint32_t)> handler) { previewJointSelectedHandler_ = std::move(handler); }
    void setPreviewJointDragHandler(std::function<void(Arc::Core::Uuid, Arc::Core::Uuid, std::uint32_t, int, int, float, bool)> handler) { previewJointDragHandler_ = std::move(handler); }
    void setPreviewJointDragEndHandler(std::function<void(Arc::Core::Uuid, Arc::Core::Uuid, std::uint32_t, bool)> handler) { previewJointDragEndHandler_ = std::move(handler); }
    [[nodiscard]] bool focusSelection();
    // phase: press, move, release, cancel. Editor tools cannot intercept Game input.
    void setLevelPointerHandler(std::function<bool(int,QPointF)> handler) { levelPointer_=std::move(handler); }
    void setLevelMoveHandler(std::function<void(glm::vec3)> handler) { levelMove_=std::move(handler); }
    void setLevelTransformOptions(Arc::Editor::LevelTransform options) {
        const bool localChanged = (levelOptions_.local != options.local);
        finishSpatialDrag(false);
        levelOptions_ = options;
        renderContext_->setGizmoAxis(spatialAxis_, options.local, spatialTool_);
        if (localChanged)
            emit gizmoSpaceChanged(levelOptions_.local);
    }
    [[nodiscard]] bool isGizmoLocal() const noexcept { return levelOptions_.local; }
    void setGizmoLocal(bool local);
    [[nodiscard]] std::optional<glm::vec3> levelPlanePoint(QPointF point,int plane,float offset) const;
    void setLevelPreview(const std::vector<glm::vec3>& points,bool erase=false);

signals:
    void transformToolChanged(int tool);
    void gizmoSpaceChanged(bool local);
    void liveTransformChanged();
    void metricsChanged(QSize logicalSize, QSize pixelSize, qreal scaleFactor);
    void focusStateChanged(bool focused);
    void rendererStateChanged(bool ready);

protected:
    [[nodiscard]] QPaintEngine* paintEngine() const override;
    bool event(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void updateMarquee(QPointF end);
    void cancelMarquee();
    void attachRendererView();
    void reattachRendererView();
    void updateBackbuffer();
    void publishMetrics();
    [[nodiscard]] glm::vec2 screenToWorld(QPointF position) const;
    struct PickCycle
    {
        QPointF point;
        QSize size;
        glm::mat4 camera{1};
        Arc::Core::Uuid document{};
        std::size_t generation{};
        std::vector<Arc::Scene::Entity> hits;
        std::size_t index{};
    } cycle_;
    std::optional<QPointF> candidatePress_;
    bool handleMoved_ = false;
    std::vector<Arc::Scene::Entity> candidates(QPointF point, bool parents) const;
    void showCandidates(QPointF point);
    bool selectAt(QMouseEvent* event);
    [[nodiscard]] bool useSingleEntityTransformCommand() const noexcept;
    void cancel2DDrag();
    void cancelColliderHandleDrag();
    void finishColliderHandleDrag(bool commit);
    [[nodiscard]] std::optional<float> spatialOrthoHeight() const;
    [[nodiscard]] std::optional<glm::vec3> colliderRotationVector(QPointF point, glm::vec3 origin, glm::vec3 axis) const;
    void finishSpatialDrag(bool commit);
    void startSpatialDrag(Arc::Scene::Entity entity, QPointF point, Arc::Scene::GizmoPart part);
    [[nodiscard]] Arc::Scene::GizmoPart pickSpatialGizmoPart(
        const glm::mat4& world,
        QPointF point,
        std::optional<bool> localOverride = std::nullopt) const;
    [[nodiscard]] std::optional<glm::vec3> spatialPlaneIntersection(QPointF point, glm::vec3 planeOrigin, glm::vec3 planeNormal) const;
    [[nodiscard]] std::optional<glm::vec3> rotationVector(QPointF point) const;
    void clearHoverStates();
    bool canUseTransform() const;
    bool canUseCollider() const;
    bool canUseJointGizmo(Arc::Core::Uuid owner) const;
    bool cancelFilteredDrag();
    [[nodiscard]] Arc::Scene::CameraMatrices spatialMatrices() const;
    [[nodiscard]] Arc::Scene::ViewportMetrics spatialMetrics() const;

    enum class GizmoAxis
    {
        None,
        X,
        Y,
        Both
    };

    enum class SpatialNavMode
    {
        None,
        Orbit,
        Pan
    };

    std::shared_ptr<EditorRenderContext> renderContext_;
    Arc::Editor::EditorServices* editorServices_ = nullptr;
    EditorViewportRole role_ = EditorViewportRole::Game;
    Arc::Rendering::ViewportId viewportId_ = Arc::Rendering::invalidViewportId;
    QSize lastLogicalSize_;
    QSize lastPixelSize_;
    qreal lastScaleFactor_ = 0.0;
    WId attachedWindowId_ = 0;
    bool reattachPending_ = false;
    Arc::Editor::TransformGizmo2D::Handle drag2DHandle_ = Arc::Editor::TransformGizmo2D::Handle::None;
    Arc::Editor::TransformGizmo2D::Handle hover2DHandle_ = Arc::Editor::TransformGizmo2D::Handle::None;
    std::optional<Arc::Scene::Entity> draggedEntity_;
    glm::vec2 dragStartWorld_{0.0F, 0.0F};
    glm::vec2 drag2DOrigin_{0.0F, 0.0F};
    glm::vec2 drag2DAxisX_{1.0F, 0.0F};
    glm::vec2 drag2DAxisY_{0.0F, 1.0F};
    float drag2DStartAngle_ = 0.0F;
    float drag2DPrevAngle_ = 0.0F;
    float drag2DAccumAngle_ = 0.0F;
    QPointF drag2DStartScreen_;
    Arc::Scene::TransformComponent drag2DBefore_;
    bool panning_ = false;
    SpatialNavMode spatialNavMode_ = SpatialNavMode::None;
    Qt::MouseButton spatialNavButton_ = Qt::NoButton;
    QPointF panStartScreen_;
    glm::vec2 panStartCenter_{0.0F, 0.0F};
    [[nodiscard]] std::optional<EditorRenderContext::PreviewJointRef> pickVisiblePreviewJoint(QPointF point) const;
    void cancelJointGizmoDrag();
    std::optional<QPointF> lastGameMouse_;
    std::function<bool(Arc::Core::Uuid,glm::vec3)> modelDropHandler_;
    std::function<void(Arc::Core::Uuid, Arc::Core::Uuid, std::uint32_t)> previewJointSelectedHandler_;
    std::function<void(Arc::Core::Uuid, Arc::Core::Uuid, std::uint32_t, int, int, float, bool)> previewJointDragHandler_;
    std::function<void(Arc::Core::Uuid, Arc::Core::Uuid, std::uint32_t, bool)> previewJointDragEndHandler_;
    bool jointGizmoDrag_ = false;
    EditorRenderContext::PreviewJointRef jointDragRef_{};
    glm::mat4 jointDragWorldBefore_{1.0F};
    QPointF jointDragStartScreen_;
    int jointDragAxis_ = 0;
    std::optional<glm::vec3> jointDragRotStartVec_;
    float jointDragRotPrev_ = 0.0F;
    float jointDragRotAccum_ = 0.0F;
    int spatialTool_=0,spatialAxis_=0;
    bool spatialAxisLocked_ = false;
    Arc::Scene::GizmoPart spatialHoveredPart_ = Arc::Scene::GizmoPart::None;
    Arc::Scene::GizmoPart spatialActivePart_ = Arc::Scene::GizmoPart::None;
    bool spatialDrag_=false;
    bool spatialCenterDrag_=false;
    QPointF spatialMouseStart_,spatialLookStart_;
    Arc::Scene::TransformComponent spatialBefore_;
    glm::mat4 spatialWorldBefore_{1};
    glm::vec3 spatialPlaneStartHit_{0.0F};
    bool spatialPlaneStartValid_ = false;
    std::optional<glm::vec3> spatialRotationVector_;
    float spatialRotationPrevAngle_ = 0.0F;
    float spatialRotationAccumRad_ = 0.0F;
    std::function<bool(int,QPointF)> levelPointer_;
    std::function<void(glm::vec3)> levelMove_;
    Arc::Editor::LevelTransform levelOptions_;
    std::optional<Arc::Scene::Scene> levelDragBefore_;
    std::optional<Arc::Editor::LevelTransform> spatialOperation_;
    Arc::Core::Uuid dragDocument_;
    std::size_t dragEpoch_=0;
    std::optional<QPointF> marqueeStart_;
    bool colliderHandleDrag_ = false;
    Arc::Editor::ColliderEditTarget colliderDragTarget_ = Arc::Editor::ColliderEditTarget::None;
    Arc::Editor::Collider3DEditHandles::Handle colliderHandleActive_{};
    Arc::Editor::PlatformColliderEditHandles::Handle platformColliderHandleActive_{};
    int colliderHoveredHandleId_ = -1;
    std::optional<Arc::Scene::Entity> colliderDragEntity_;
    Arc::Scene::Collider3DComponent colliderBefore_{};
    Arc::Scene::BoxCollider2DComponent collider2DBefore_{};
    Arc::Scene::CharacterControllerComponent characterBefore_{};
    glm::mat4 collider2DWorldBefore_{1.0F};
    glm::vec2 collider2DDragStartWorld_{0.0F};
    QPointF colliderDragStartScreen_;
    std::optional<glm::vec3> colliderRotStartVec_;
    float colliderRotPrevAngle_ = 0.0F;
    float colliderRotAccumRad_ = 0.0F;
    Arc::Core::Uuid colliderDragDoc_;
    std::size_t colliderDragEpoch_ = 0;
};
