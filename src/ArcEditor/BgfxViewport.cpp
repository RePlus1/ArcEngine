#include "EditorLanguage.h"
#include "BgfxViewport.h"
#include <Arc/Renderer/EditorPicking.h>
#include <QApplication>
#include "ScenePickList.h"
#include <QTreeWidget>
#include <QScreen>
#include <QScrollBar>

#include "EditorRenderContext.h"

#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Scene/TransformGizmo.h>
#include <Arc/Scene/EditorEntityIcons.h>

#include <QEvent>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QDebug>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEngine>
#include <QResizeEvent>
#include <QShowEvent>
#include <QSizePolicy>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <set>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_inverse.hpp>

namespace
{
Arc::Runtime::KeyCode gameKey(int key)
{
    using Arc::Runtime::KeyCode;
    if (key >= Qt::Key_A && key <= Qt::Key_Z)
        return static_cast<KeyCode>(static_cast<int>(KeyCode::A) + key - Qt::Key_A);
    if (key >= Qt::Key_0 && key <= Qt::Key_9)
        return static_cast<KeyCode>(static_cast<int>(KeyCode::Digit0) + key - Qt::Key_0);
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
        return static_cast<KeyCode>(static_cast<int>(KeyCode::F1) + key - Qt::Key_F1);
    switch (key)
    {
    case Qt::Key_Escape: return KeyCode::Escape;
    case Qt::Key_Space: return KeyCode::Space;
    case Qt::Key_Return: case Qt::Key_Enter: return KeyCode::Enter;
    case Qt::Key_Tab: return KeyCode::Tab;
    case Qt::Key_Backspace: return KeyCode::Backspace;
    case Qt::Key_Left: return KeyCode::Left;
    case Qt::Key_Right: return KeyCode::Right;
    case Qt::Key_Up: return KeyCode::Up;
    case Qt::Key_Down: return KeyCode::Down;
    case Qt::Key_Shift: return KeyCode::LeftShift;
    case Qt::Key_Control: return KeyCode::LeftControl;
    case Qt::Key_Alt: return KeyCode::LeftAlt;
    default: return KeyCode::Unknown;
    }
}

Arc::Runtime::MouseButton gameButton(Qt::MouseButton button)
{
    using Arc::Runtime::MouseButton;
    switch (button)
    {
    case Qt::LeftButton: return MouseButton::Left;
    case Qt::MiddleButton: return MouseButton::Middle;
    case Qt::RightButton: return MouseButton::Right;
    case Qt::BackButton: return MouseButton::Extra1;
    case Qt::ForwardButton: return MouseButton::Extra2;
    default: return MouseButton::Unknown;
    }
}
}

BgfxViewport::BgfxViewport(
    std::shared_ptr<EditorRenderContext> renderContext,
    Arc::Editor::EditorServices* editorServices,
    const EditorViewportRole role,
    QWidget* parent)
    : QWidget(parent)
    , renderContext_(std::move(renderContext))
    , editorServices_(editorServices)
    , role_(role)
{
    setObjectName("BgfxViewport");
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAcceptDrops(role_==EditorViewportRole::Scene);
    setMinimumSize(160, 90);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

BgfxViewport::~BgfxViewport()
{
    shutdownRenderer();
}

QSize BgfxViewport::pixelSize() const
{
    const qreal scale = scaleFactor();
    return {
        std::max(1, qRound(static_cast<qreal>(width()) * scale)),
        std::max(1, qRound(static_cast<qreal>(height()) * scale)),
    };
}

qreal BgfxViewport::scaleFactor() const
{
    return devicePixelRatioF();
}

bool BgfxViewport::isRendererReady() const noexcept
{
    return viewportId_ != Arc::Rendering::invalidViewportId;
}

Arc::Scene::ViewportMetrics BgfxViewport::spatialMetrics() const
{
    const auto size=pixelSize();return {static_cast<float>(size.width()),static_cast<float>(size.height()),static_cast<float>(scaleFactor())};
}
Arc::Scene::CameraMatrices BgfxViewport::spatialMatrices() const
{
    return Arc::Scene::cameraMatrices(renderContext_->spatialCamera(),renderContext_->spatialCameraWorld(),spatialMetrics(),false);
}
void BgfxViewport::setSpatialEditing(bool enabled)
{
    cancelMarquee();
    cancelColliderHandleDrag();
    finishSpatialDrag(false);
    cancel2DDrag();
    clearHoverStates();
    panning_ = false;
    spatialNavMode_ = SpatialNavMode::None;
    spatialNavButton_ = Qt::NoButton;
    unsetCursor();
    renderContext_->setSpatialEditing(enabled);
    if (!enabled && renderContext_->colliderEditTarget() == Arc::Editor::ColliderEditTarget::Collider3D)
        setColliderEditTarget(Arc::Editor::ColliderEditTarget::None);
    else if (enabled && renderContext_->colliderEditTarget() == Arc::Editor::ColliderEditTarget::BoxCollider2D)
        setColliderEditTarget(Arc::Editor::ColliderEditTarget::None);
    setToolTip(enabled
        ? Arc::Editor::I18n::translate("3D: RMB / Alt+LMB orbit; MMB pan; wheel zoom; F focus; W/E/R tools, X/Y/Z axis; Esc cancels")
        : Arc::Editor::I18n::translate("2D: W Move, E Rotate (Z), R Scale (XY), RMB/MMB pan, wheel zoom, Esc cancels"));
}
void BgfxViewport::setColliderEditTarget(const Arc::Editor::ColliderEditTarget target)
{
    cancelColliderHandleDrag();
    if (renderContext_)
    {
        renderContext_->setColliderEditTarget(target);
        renderContext_->setColliderEditHandleState(-1, -1, spatialTool_ == 1);
    }
    colliderHoveredHandleId_ = -1;
    clearHoverStates();
    setMouseTracking(true);
}
void BgfxViewport::invalidateSceneInteraction()
{
    if (role_!=EditorViewportRole::Scene || !renderContext_) return;
    cancelMarquee();
    if (levelPointer_) levelPointer_(3,{});
    cancelJointGizmoDrag();
    cancelColliderHandleDrag();
    finishSpatialDrag(false);
    cancel2DDrag();
    clearHoverStates();
    unsetCursor();
}

bool BgfxViewport::canUseTransform() const
{
    if (!editorServices_ || !editorServices_->isEditing()) return false;
    if (renderContext_->colliderEditMode() && canUseCollider()) return false;
    const auto filter=renderContext_->sceneFilter();
    const auto& selection=editorServices_->selectedEntities();
    return !selection.empty() && std::all_of(selection.begin(),selection.end(),[&](auto e) {
        return editorServices_->editScene().isAlive(e) &&
               (!filter || filter->hit(e.id,Arc::Scene::ViewportHelper::TransformGizmo));
    });
}

bool BgfxViewport::canUseCollider() const
{
    const auto e=editorServices_->selectedEntity();
    return e && editorServices_->editScene().isAlive(*e) &&
           renderContext_->helperHit(e->id,Arc::Scene::ViewportHelper::Collider);
}

bool BgfxViewport::canUseJointGizmo(Arc::Core::Uuid owner) const
{
    return editorServices_ && editorServices_->isEditing() && editorServices_->editScene().isAlive({owner}) &&
           renderContext_->helperHit(owner,Arc::Scene::ViewportHelper::Skeleton) &&
           renderContext_->helperHit(owner,Arc::Scene::ViewportHelper::TransformGizmo);
}

bool BgfxViewport::cancelFilteredDrag()
{
    if (role_!=EditorViewportRole::Scene || !editorServices_) return false;
    if ((jointGizmoDrag_ && !canUseJointGizmo(jointDragRef_.owner)) ||
        (colliderHandleDrag_ && (!canUseCollider() || colliderDragEntity_!=editorServices_->selectedEntity())) ||
        ((spatialDrag_ || draggedEntity_) && (!canUseTransform() || draggedEntity_!=editorServices_->selectedEntity())))
    {
        invalidateSceneInteraction();
        return true;
    }
    return false;
}

void BgfxViewport::clearHoverStates()
{
    spatialHoveredPart_ = Arc::Scene::GizmoPart::None;
    hover2DHandle_ = Arc::Editor::TransformGizmo2D::Handle::None;
    colliderHoveredHandleId_ = -1;
    if (renderContext_)
    {
        renderContext_->setGizmoHoveredPart(-1);
        renderContext_->setHoveredPreviewJoint({}, {}, std::nullopt);
        renderContext_->setGizmo2DState(0, static_cast<int>(drag2DHandle_));
        if (!colliderHandleDrag_)
            renderContext_->setColliderEditHandleState(-1, -1, spatialTool_ == 1);
    }
}
std::optional<EditorRenderContext::PreviewJointRef> BgfxViewport::pickVisiblePreviewJoint(const QPointF point) const
{
    if (!renderContext_ || !renderContext_->spatialEditing())
        return std::nullopt;
    const auto joints = renderContext_->visiblePreviewJoints();
    if (joints.empty())
        return std::nullopt;
    const auto matrices = spatialMatrices();
    const auto metrics = spatialMetrics();
    const glm::vec2 pt(static_cast<float>(point.x()), static_cast<float>(point.y()));
    std::optional<EditorRenderContext::PreviewJointRef> best;
    float bestDist = 11.0F;
    float bestDepth = std::numeric_limits<float>::max();
    const auto filter=renderContext_->sceneFilter();
    for (const auto& [ref, worldPos] : joints)
    {
        if (!editorServices_ || !editorServices_->editScene().isAlive({ref.owner}) ||
            !editorServices_->editScene().hasComponent<Arc::Scene::SkeletonComponent>({ref.owner}) ||
            (filter && !filter->hit(ref.owner,Arc::Scene::ViewportHelper::Skeleton))) continue;
        const auto sp = Arc::Scene::worldToScreen(matrices, metrics, worldPos);
        if (!sp || sp->z < 0.0F || sp->z > 1.0F)
            continue;
        const float dist = glm::length(pt - glm::vec2(*sp));
        if (dist < bestDist || (std::abs(dist - bestDist) < 1.0F && sp->z < bestDepth))
        {
            bestDist = dist;
            bestDepth = sp->z;
            best = ref;
        }
    }
    return best;
}
void BgfxViewport::cancelJointGizmoDrag()
{
    if (!jointGizmoDrag_)
        return;
    const auto ref = jointDragRef_;
    jointGizmoDrag_ = false;
    jointDragRotStartVec_.reset();
    jointDragRotPrev_ = 0.0F;
    jointDragRotAccum_ = 0.0F;
    if (renderContext_)
    {
        renderContext_->setGizmoActivePart(-1);
        renderContext_->setGizmoDragFeedback(std::nullopt, std::nullopt);
    }
    if (previewJointDragEndHandler_)
        previewJointDragEndHandler_(ref.owner, ref.skeleton, ref.node, false);
}
std::optional<float> BgfxViewport::spatialOrthoHeight() const
{
    if (renderContext_ && renderContext_->isSpatialOrthographic())
        return renderContext_->spatialCamera().orthographicHeight;
    return std::nullopt;
}
std::optional<glm::vec3> BgfxViewport::colliderRotationVector(
    const QPointF point,
    const glm::vec3 origin,
    const glm::vec3 axis) const
{
    const auto ray = Arc::Scene::screenToWorldRay(
        spatialMatrices(),
        spatialMetrics(),
        {static_cast<float>(point.x()), static_cast<float>(point.y())});
    if (!ray)
        return std::nullopt;
    const float denom = glm::dot(ray->direction, axis);
    if (std::abs(denom) < 1e-5F)
        return std::nullopt;
    const float t = glm::dot(origin - ray->origin, axis) / denom;
    if (t < 0.0F && !renderContext_->isSpatialOrthographic())
        return std::nullopt;
    const glm::vec3 hit = ray->origin + ray->direction * t;
    const glm::vec3 v = hit - origin;
    if (glm::length(v) < 1e-5F)
        return std::nullopt;
    return glm::normalize(v);
}
void BgfxViewport::cancelColliderHandleDrag()
{
    finishColliderHandleDrag(false);
}
void BgfxViewport::finishColliderHandleDrag(const bool commit)
{
    if (!colliderHandleDrag_)
        return;
    const Arc::Editor::ColliderEditTarget dragTarget = colliderDragTarget_;
    const bool baseValid = editorServices_ != nullptr
        && colliderDragEntity_.has_value()
        && editorServices_->editScene().isAlive(*colliderDragEntity_)
        && colliderDragDoc_ == editorServices_->documentId()
        && colliderDragEpoch_ == editorServices_->editEpoch();

    const Arc::Scene::Entity target = baseValid ? *colliderDragEntity_ : Arc::Scene::Entity{};

    colliderHandleDrag_ = false;
    colliderDragTarget_ = Arc::Editor::ColliderEditTarget::None;
    colliderHandleActive_ = {};
    platformColliderHandleActive_ = {};
    colliderDragEntity_.reset();
    colliderRotStartVec_.reset();
    colliderRotPrevAngle_ = 0.0F;
    colliderRotAccumRad_ = 0.0F;
    if (renderContext_)
        renderContext_->setColliderEditHandleState(colliderHoveredHandleId_, -1, spatialTool_ == 1);

    if (!baseValid)
        return;

    auto vec3Changed = [](const glm::vec3 a, const glm::vec3 b) {
        return glm::length(a - b) > 1e-5F;
    };
    auto vec2Changed = [](const glm::vec2 a, const glm::vec2 b) {
        return glm::length(a - b) > 1e-5F;
    };

    if (dragTarget == Arc::Editor::ColliderEditTarget::Collider3D)
    {
        if (!editorServices_->editScene().hasComponent<Arc::Scene::Collider3DComponent>(target))
            return;
        const Arc::Scene::Collider3DComponent after = editorServices_->editScene().getComponent<Arc::Scene::Collider3DComponent>(target);
        const Arc::Scene::Collider3DComponent before = colliderBefore_;
        editorServices_->editScene().getComponent<Arc::Scene::Collider3DComponent>(target) = before;
        if (commit && editorServices_->isEditing())
        {
            const bool sizeChanged = vec3Changed(before.size, after.size);
            const bool offsetChanged = vec3Changed(before.offset, after.offset);
            const bool rotChanged = vec3Changed(before.rotation, after.rotation);
            const bool radiusChanged = std::abs(before.radius - after.radius) > 1e-5F;
            const bool halfHeightChanged = std::abs(before.halfHeight - after.halfHeight) > 1e-5F;
            if (sizeChanged || offsetChanged || rotChanged || radiusChanged || halfHeightChanged)
            {
                if (editorServices_->beginTransaction("Edit Collider3D"))
                {
                    bool ok = true;
                    if (ok && sizeChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "Collider3D", "size", after.size));
                    if (ok && offsetChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "Collider3D", "offset", after.offset));
                    if (ok && rotChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "Collider3D", "rotation", after.rotation));
                    if (ok && radiusChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "Collider3D", "radius", after.radius));
                    if (ok && halfHeightChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "Collider3D", "halfHeight", after.halfHeight));
                    if (ok)
                        static_cast<void>(editorServices_->commitTransaction());
                    else
                        static_cast<void>(editorServices_->cancelTransaction());
                }
            }
        }
    }
    else if (dragTarget == Arc::Editor::ColliderEditTarget::BoxCollider2D)
    {
        if (!editorServices_->editScene().hasComponent<Arc::Scene::BoxCollider2DComponent>(target))
            return;
        const Arc::Scene::BoxCollider2DComponent after = editorServices_->editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(target);
        const Arc::Scene::BoxCollider2DComponent before = collider2DBefore_;
        editorServices_->editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(target) = before;
        if (commit && editorServices_->isEditing())
        {
            const bool sizeChanged = vec2Changed(before.size, after.size);
            const bool offsetChanged = vec2Changed(before.offset, after.offset);
            const bool radiusChanged = std::abs(before.radius - after.radius) > 1e-5F;
            const bool halfHeightChanged = std::abs(before.halfHeight - after.halfHeight) > 1e-5F;
            if (sizeChanged || offsetChanged || radiusChanged || halfHeightChanged)
            {
                if (editorServices_->beginTransaction("Edit BoxCollider2D"))
                {
                    bool ok = true;
                    if (ok && sizeChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "BoxCollider2D", "size", after.size));
                    if (ok && offsetChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "BoxCollider2D", "offset", after.offset));
                    if (ok && radiusChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "BoxCollider2D", "radius", after.radius));
                    if (ok && halfHeightChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "BoxCollider2D", "halfHeight", after.halfHeight));
                    if (ok)
                        static_cast<void>(editorServices_->commitTransaction());
                    else
                        static_cast<void>(editorServices_->cancelTransaction());
                }
            }
        }
    }
    else if (dragTarget == Arc::Editor::ColliderEditTarget::CharacterController)
    {
        if (!editorServices_->editScene().hasComponent<Arc::Scene::CharacterControllerComponent>(target))
            return;
        const Arc::Scene::CharacterControllerComponent after = editorServices_->editScene().getComponent<Arc::Scene::CharacterControllerComponent>(target);
        const Arc::Scene::CharacterControllerComponent before = characterBefore_;
        editorServices_->editScene().getComponent<Arc::Scene::CharacterControllerComponent>(target) = before;
        if (commit && editorServices_->isEditing())
        {
            const bool sizeChanged = vec3Changed(before.size, after.size);
            const bool offsetChanged = vec3Changed(before.offset, after.offset);
            const bool radiusChanged = std::abs(before.radius - after.radius) > 1e-5F;
            const bool halfHeightChanged = std::abs(before.halfHeight - after.halfHeight) > 1e-5F;
            if (sizeChanged || offsetChanged || radiusChanged || halfHeightChanged)
            {
                if (editorServices_->beginTransaction("Edit CharacterController"))
                {
                    bool ok = true;
                    if (ok && sizeChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "CharacterController", "size", after.size));
                    if (ok && offsetChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "CharacterController", "offset", after.offset));
                    if (ok && radiusChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "CharacterController", "radius", after.radius));
                    if (ok && halfHeightChanged)
                        ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(target, "CharacterController", "halfHeight", after.halfHeight));
                    if (ok)
                        static_cast<void>(editorServices_->commitTransaction());
                    else
                        static_cast<void>(editorServices_->cancelTransaction());
                }
            }
        }
    }
    if (renderContext_)
        renderContext_->invalidatePhysicsDebugCache();
    emit liveTransformChanged();
}
void BgfxViewport::setGizmoLocal(const bool local)
{
    if (levelOptions_.local == local)
        return;
    finishSpatialDrag(false);
    levelOptions_.local = local;
    if (renderContext_)
        renderContext_->setGizmoAxis(spatialAxis_, levelOptions_.local, spatialTool_);
    update();
    emit gizmoSpaceChanged(levelOptions_.local);
}
void BgfxViewport::setSpatialTool(int tool,int axis)
{
    finishSpatialDrag(false);cancel2DDrag();clearHoverStates();
    if(tool>=0){spatialTool_=tool;spatialAxisLocked_=false;}
    if(axis>=0){spatialAxis_=axis;spatialAxisLocked_=true;}
    renderContext_->setGizmoAxis(spatialAxis_,levelOptions_.local,spatialTool_);
    if (renderContext_->colliderEditMode())
    {
        cancelColliderHandleDrag();
        renderContext_->setColliderEditHandleState(-1, -1, spatialTool_ == 1);
    }
    emit transformToolChanged(spatialTool_);
    if(renderContext_->spatialEditing())
        setToolTip(QString(Arc::Editor::I18n::translate("3D tool: %1 %2. RMB look; RMB+WASDQE move; W/E/R tools, X/Y/Z axis; Esc cancels"))
            .arg(QStringList{"Translate","Rotate","Scale"}[spatialTool_],QStringList{"X","Y","Z"}[spatialAxis_]));
    else
        setToolTip(Arc::Editor::I18n::translate("2D: W Move, E Rotate (Z), R Scale (XY), RMB pan, wheel zoom, Esc cancels"));
}
bool BgfxViewport::useSingleEntityTransformCommand() const noexcept
{
    return editorServices_ != nullptr
        && editorServices_->selectedEntities().size() == 1
        && levelOptions_.grid <= 0.0F
        && levelOptions_.angle <= 0.0F
        && levelOptions_.axes.x
        && levelOptions_.axes.y
        && levelOptions_.axes.z;
}
void BgfxViewport::cancel2DDrag()
{
    using Handle = Arc::Editor::TransformGizmo2D::Handle;
    if (drag2DHandle_ != Handle::None)
    {
        if (editorServices_ != nullptr
            && dragDocument_ == editorServices_->documentId()
            && dragEpoch_ == editorServices_->editEpoch()
            && draggedEntity_.has_value()
            && editorServices_->editScene().isAlive(*draggedEntity_))
        {
            static_cast<void>(editorServices_->editScene().setTransform(*draggedEntity_, drag2DBefore_));
            emit liveTransformChanged();
        }
        drag2DHandle_ = Handle::None;
        draggedEntity_.reset();
        drag2DPrevAngle_ = 0.0F;
        drag2DAccumAngle_ = 0.0F;
        renderContext_->setGizmo2DState(static_cast<int>(hover2DHandle_), 0);
        renderContext_->setGizmoActivePart(-1);
    }
}
std::optional<glm::vec3> BgfxViewport::spatialPlaneIntersection(
    const QPointF point,
    const glm::vec3 planeOrigin,
    const glm::vec3 planeNormal) const
{
    const auto ray = Arc::Scene::screenToWorldRay(
        spatialMatrices(),
        spatialMetrics(),
        {static_cast<float>(point.x()), static_cast<float>(point.y())});
    if (!ray)
        return std::nullopt;
    const float denom = glm::dot(ray->direction, planeNormal);
    if (std::abs(denom) < 1e-5F)
        return std::nullopt;
    const float t = glm::dot(planeOrigin - ray->origin, planeNormal) / denom;
    if (t < 0.0F && !renderContext_->isSpatialOrthographic())
        return std::nullopt;
    return ray->origin + ray->direction * t;
}
Arc::Scene::GizmoPart BgfxViewport::pickSpatialGizmoPart(
    const glm::mat4& world,
    const QPointF point,
    const std::optional<bool> localOverride) const
{
    using Arc::Scene::GizmoPart;
    const bool useLocal = localOverride.value_or(levelOptions_.local);
    const glm::mat4 camWorld = renderContext_->spatialCameraWorld();
    const glm::vec3 eye = glm::vec3(camWorld[3]);
    Arc::Scene::GizmoGeometryOptions options;
    options.local = useLocal;
    options.activePart = GizmoPart::None;
    if (renderContext_->isSpatialOrthographic())
    {
        options.orthographicHeight = renderContext_->spatialCamera().orthographicHeight;
        options.towardCamera = glm::vec3(camWorld[2]);
    }
    const auto geometry = Arc::Scene::buildTransformGizmoGeometry(world, eye, spatialTool_, options);
    const auto matrices = spatialMatrices();
    const auto metrics = spatialMetrics();
    const auto tryRayPick = [&](const QPointF p) -> GizmoPart {
        const auto ray = Arc::Scene::screenToWorldRay(
            matrices,
            metrics,
            {static_cast<float>(p.x()), static_cast<float>(p.y())});
        if (!ray)
            return GizmoPart::None;
        return Arc::Scene::pickGizmoGeometry(geometry, ray->origin, ray->direction).part;
    };

    if (const GizmoPart hit = tryRayPick(point); hit != GizmoPart::None)
        return hit;

    // Small pixel-jitter tolerance around thin shafts/arcs so picking feels forgiving while staying exact to visible geometry.
    constexpr std::array<QPointF, 4> kOffsets{QPointF{3.0, 0.0}, QPointF{-3.0, 0.0}, QPointF{0.0, 3.0}, QPointF{0.0, -3.0}};
    for (const QPointF offset : kOffsets)
    {
        if (const GizmoPart hit = tryRayPick(point + offset); hit != GizmoPart::None)
            return hit;
    }

    // Legacy segment proximity fallback for Move/Scale axes (never for Rotate, which renders camera-facing 90° arcs).
    if (spatialTool_ != 1)
    {
        const glm::vec2 pt(static_cast<float>(point.x()), static_cast<float>(point.y()));
        float best = 7.0F;
        int picked = -1;
        for (const auto& segment : Arc::Scene::transformGizmoSegments(world, eye, spatialTool_, useLocal, spatialOrthoHeight()))
        {
            const auto a = Arc::Scene::worldToScreen(matrices, metrics, segment.from);
            const auto b = Arc::Scene::worldToScreen(matrices, metrics, segment.to);
            if (!a || !b || a->z < 0.0F || a->z > 1.0F || b->z < 0.0F || b->z > 1.0F)
                continue;
            const auto line = glm::vec2(*b - *a);
            const float square = glm::dot(line, line);
            if (square < 4.0F)
                continue;
            const float t = std::clamp(glm::dot(pt - glm::vec2(*a), line) / square, 0.0F, 1.0F);
            const float distance = glm::length(pt - glm::vec2(*a) - line * t);
            if (distance < best)
            {
                best = distance;
                picked = segment.axis;
            }
        }
        if (picked >= 0 && picked <= 2)
            return static_cast<GizmoPart>(picked);
    }
    return GizmoPart::None;
}
std::optional<glm::vec3> BgfxViewport::rotationVector(QPointF point) const
{
    const auto ray=Arc::Scene::screenToWorldRay(spatialMatrices(),spatialMetrics(),{point.x(),point.y()});
    if(!ray)return {};
    const auto axis=Arc::Scene::gizmoDirection(spatialWorldBefore_,spatialAxis_,spatialTool_,levelOptions_.local);
    const float denominator=glm::dot(ray->direction,axis);if(std::abs(denominator)<1e-5F)return {};
    const auto origin=glm::vec3(spatialWorldBefore_[3]);const float distance=glm::dot(origin-ray->origin,axis)/denominator;
    if(distance<0.0F && !renderContext_->isSpatialOrthographic())return {};
    const auto v=ray->origin+ray->direction*distance-origin;
    if(glm::length(v)<1e-5F)return {};
    return glm::normalize(v);
}
std::optional<glm::vec3> BgfxViewport::levelPlanePoint(QPointF point,int plane,float offset) const
{
    const int normal=plane==0?2:plane==1?1:0;
    if(!renderContext_->spatialEditing()) {
        if(plane!=0)return {};
        return glm::vec3(screenToWorld(point),offset);
    }
    const auto ray=Arc::Scene::screenToWorldRay(spatialMatrices(),spatialMetrics(),{float(point.x()),float(point.y())});
    if(!ray||std::abs(ray->direction[normal])<1e-6F)return {};
    const float distance=(offset-ray->origin[normal])/ray->direction[normal];
    if(distance<0)return {};
    return ray->origin+ray->direction*distance;
}
void BgfxViewport::setLevelPreview(const std::vector<glm::vec3>& points,bool erase)
{
    renderContext_->levelPreview.clear();
    renderContext_->previewOwner={};
    renderContext_->previewCategory=Arc::Scene::ViewportHelper::Guides;
    const auto color=erase?glm::vec4(1,.2F,.15F,1):glm::vec4(.2F,1,.6F,1);
    for(auto p:points)for(int axis=0;axis<3;++axis){glm::vec3 d(0);d[axis]=.25F;renderContext_->levelPreview.push_back({p-d,p+d,color});}
}
void BgfxViewport::startSpatialDrag(Arc::Scene::Entity entity, QPointF point, Arc::Scene::GizmoPart part)
{
    using Arc::Scene::GizmoPart;
    if (!useSingleEntityTransformCommand())
        levelDragBefore_ = editorServices_->editScene();
    else
        levelDragBefore_.reset();
    dragDocument_=editorServices_->documentId();dragEpoch_=editorServices_->editEpoch();
    spatialOperation_.reset();
    spatialDrag_=true;
    spatialActivePart_ = part;
    spatialCenterDrag_ = (part == GizmoPart::Center);
    if (part == GizmoPart::AxisX || part == GizmoPart::AxisY || part == GizmoPart::AxisZ)
        spatialAxis_ = static_cast<int>(part);
    draggedEntity_=entity;spatialMouseStart_=point;
    spatialBefore_=editorServices_->editScene().getComponent<Arc::Scene::TransformComponent>(entity);
    spatialWorldBefore_=editorServices_->editScene().worldTransform(entity);
    spatialRotationVector_=rotationVector(point);
    spatialRotationPrevAngle_ = 0.0F;
    spatialRotationAccumRad_ = 0.0F;
    spatialPlaneStartValid_ = false;
    if (spatialTool_ == 0)
    {
        const glm::vec3 origin = glm::vec3(spatialWorldBefore_[3]);
        if (part == GizmoPart::PlaneXY || part == GizmoPart::PlaneYZ || part == GizmoPart::PlaneXZ)
        {
            const auto pair = Arc::Scene::gizmoPartAxes(part);
            const glm::vec3 u = Arc::Scene::gizmoDirection(spatialWorldBefore_, pair[0], 0, levelOptions_.local);
            const glm::vec3 v = Arc::Scene::gizmoDirection(spatialWorldBefore_, pair[1], 0, levelOptions_.local);
            const glm::vec3 normal = glm::cross(u, v);
            if (glm::length(normal) > 1e-5F)
            {
                if (const auto hit = spatialPlaneIntersection(point, origin, glm::normalize(normal)))
                {
                    spatialPlaneStartHit_ = *hit;
                    spatialPlaneStartValid_ = true;
                }
            }
        }
        else if (part == GizmoPart::Center)
        {
            const glm::vec3 camNormal = glm::normalize(glm::vec3(renderContext_->spatialCameraWorld()[2]));
            if (const auto hit = spatialPlaneIntersection(point, origin, camNormal))
            {
                spatialPlaneStartHit_ = *hit;
                spatialPlaneStartValid_ = true;
            }
        }
    }
    if (renderContext_)
    {
        renderContext_->setGizmoAxis(spatialAxis_, levelOptions_.local, spatialTool_);
        renderContext_->setGizmoActivePart(static_cast<int>(part));
        if (spatialTool_ == 1 && spatialRotationVector_.has_value())
            renderContext_->setGizmoDragFeedback(spatialRotationVector_, 0.0F);
        else
            renderContext_->setGizmoDragFeedback(std::nullopt, std::nullopt);
    }
}
void BgfxViewport::finishSpatialDrag(bool commit)
{
    if(!spatialDrag_)return;
    spatialDrag_=false;spatialCenterDrag_=false;
    spatialActivePart_ = Arc::Scene::GizmoPart::None;
    spatialPlaneStartValid_ = false;
    spatialRotationPrevAngle_ = 0.0F;
    spatialRotationAccumRad_ = 0.0F;
    if (renderContext_)
    {
        renderContext_->setGizmoActivePart(-1);
        renderContext_->setGizmoDragFeedback(std::nullopt, std::nullopt);
    }
    if(editorServices_&&(dragDocument_!=editorServices_->documentId()||dragEpoch_!=editorServices_->editEpoch())){
        levelDragBefore_.reset();spatialOperation_.reset();draggedEntity_.reset();return;
    }
    if(levelDragBefore_ && editorServices_ && draggedEntity_ && editorServices_->editScene().isAlive(*draggedEntity_)) {
        auto& scene=editorServices_->editScene();
        scene=*levelDragBefore_; levelDragBefore_.reset();
        if(commit && spatialOperation_) {
            const auto options=*spatialOperation_;
            const auto worldBefore=scene.worldTransform(*draggedEntity_);
            const auto selected=editorServices_->selectedEntities();std::string error;
            const bool ok=Arc::Editor::executeLevelEdit(*editorServices_,"Transform Selection",[&](auto& candidate,auto&,auto& reason){return Arc::Editor::transformSelection(candidate,selected,options,reason);},error);
            if(ok&&spatialTool_==0&&levelMove_)levelMove_(glm::vec3(editorServices_->editScene().worldTransform(*draggedEntity_)[3]-worldBefore[3]));
            if(!ok)setToolTip(QString::fromStdString(error));
        }
        else
        {
            emit liveTransformChanged();
        }
        draggedEntity_.reset(); return;
    }
    if(editorServices_&&draggedEntity_&&editorServices_->editScene().isAlive(*draggedEntity_)) {
        auto& scene=editorServices_->editScene();const auto after=scene.getComponent<Arc::Scene::TransformComponent>(*draggedEntity_);
        const auto worldAfter = scene.worldTransform(*draggedEntity_);
        const bool changed = after.translation != spatialBefore_.translation
            || after.rotation != spatialBefore_.rotation
            || after.scale != spatialBefore_.scale;
        if(scene.setTransform(*draggedEntity_,spatialBefore_) && commit && changed)
        {
            const bool ok = editorServices_->executeCommand(std::make_unique<Arc::Editor::SetTransformCommand>(*draggedEntity_,spatialBefore_,after));
            if(ok&&spatialTool_==0&&levelMove_)levelMove_(glm::vec3(worldAfter[3]-spatialWorldBefore_[3]));
        }
        else if (changed)
        {
            emit liveTransformChanged();
        }
    }
    draggedEntity_.reset();
}

void BgfxViewport::shutdownRenderer()
{
    cancelMarquee();
    renderContext_->detach(viewportId_);
    viewportId_ = Arc::Rendering::invalidViewportId;
    attachedWindowId_ = 0;
    emit rendererStateChanged(false);
}

QPaintEngine* BgfxViewport::paintEngine() const
{
    return nullptr;
}

bool BgfxViewport::event(QEvent* event)
{
    const QEvent::Type type = event->type();
    const bool handled = QWidget::event(event);

    if (type == QEvent::WinIdChange
        && isRendererReady()
        && winId() != attachedWindowId_)
    {
        reattachRendererView();
    }
    else if (type == QEvent::DevicePixelRatioChange
        || type == QEvent::ScreenChangeInternal
        || type == QEvent::ParentChange)
    {
        updateBackbuffer();
    }

    return handled;
}

void BgfxViewport::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    attachRendererView();
    publishMetrics();
}

void BgfxViewport::hideEvent(QHideEvent* event)
{
    cancelMarquee();
    if(levelPointer_)levelPointer_(3,{});
    cancelJointGizmoDrag();
    cancelColliderHandleDrag();
    finishSpatialDrag(false);
    cancel2DDrag();
    if (role_ == EditorViewportRole::Game && editorServices_ != nullptr)
    {
        editorServices_->handleGameInput(Arc::Runtime::WindowFocusLostEvent{});
        lastGameMouse_.reset();
    }
    renderContext_->detach(viewportId_);
    viewportId_ = Arc::Rendering::invalidViewportId;
    attachedWindowId_ = 0;
    emit rendererStateChanged(false);
    QWidget::hideEvent(event);
}

void BgfxViewport::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateBackbuffer();
}

void BgfxViewport::focusInEvent(QFocusEvent* event)
{
    QWidget::focusInEvent(event);
    emit focusStateChanged(true);
}

void BgfxViewport::focusOutEvent(QFocusEvent* event)
{
    cancelMarquee();
    if(levelPointer_)levelPointer_(3,{});
    cancelJointGizmoDrag();
    cancelColliderHandleDrag();
    finishSpatialDrag(false);
    cancel2DDrag();
    if (role_ == EditorViewportRole::Game && editorServices_ != nullptr)
    {
        editorServices_->handleGameInput(Arc::Runtime::WindowFocusLostEvent{});
        lastGameMouse_.reset();
    }
    panning_ = false;
    spatialNavMode_ = SpatialNavMode::None;
    spatialNavButton_ = Qt::NoButton;
    unsetCursor();
    QWidget::focusOutEvent(event);
    emit focusStateChanged(false);
}

void BgfxViewport::cancelMarquee()
{
    marqueeStart_.reset();
    if(role_==EditorViewportRole::Scene)renderContext_->selectionRectangle.reset();
}

void BgfxViewport::updateMarquee(QPointF end)
{
    if(!marqueeStart_||!editorServices_->isEditing()||renderContext_->selectionRectangleEpoch!=editorServices_->editEpoch()){
        cancelMarquee();return;
    }
    const auto rectangle=QRectF(*marqueeStart_,end).normalized().intersected(QRectF(rect()));
    renderContext_->selectionRectangle=glm::vec4(rectangle.x()/std::max(1,width()),rectangle.y()/std::max(1,height()),
        rectangle.width()/std::max(1,width()),rectangle.height()/std::max(1,height()));
    renderContext_->selectionBorderPixels=2*scaleFactor();
}

static Arc::Scene::CameraMatrices pickCamera(const EditorRenderContext& context, Arc::Scene::ViewportMetrics metrics)
{
    Arc::Scene::CameraComponent camera;
    glm::mat4 world(1.0F);
    if (context.spatialEditing())
    {
        camera = context.spatialCamera();
        world = context.spatialCameraWorld();
    }
    else
    {
        camera.orthographicHeight = context.sceneCameraHeight();
        world[3] = glm::vec4(context.sceneCameraCenter(), 0, 1);
    }
    return Arc::Scene::cameraMatrices(camera, world, metrics, false);
}

static auto sceneIconLayout(const EditorRenderContext& context, const Arc::Editor::EditorServices& services,
                            Arc::Scene::ViewportMetrics metrics)
{
    const auto matrices = pickCamera(context, metrics);
    const auto selected = services.selectedEntity();
    return Arc::Scene::editorEntityIcons(services.editScene(), matrices, metrics,
        selected ? selected->id : Arc::Core::Uuid{}, context.entityIconSize, context.entityIconsVisible(),
        context.sceneFilter().get());
}

std::vector<Arc::Scene::Entity> BgfxViewport::candidates(QPointF point, bool parents) const
{
    if (!editorServices_ || role_ != EditorViewportRole::Scene || !editorServices_->isEditing()) return {};
    const auto camera = pickCamera(*renderContext_, spatialMetrics());
    const auto metrics = spatialMetrics();
    const auto icons = sceneIconLayout(*renderContext_, *editorServices_, metrics);
    return Arc::Rendering::editorPickCandidates(editorServices_->editScene(), camera, metrics,
        {float(point.x()), float(point.y())}, renderContext_->sceneFilter().get(), icons,
        [this](Arc::Core::Uuid id) { return renderContext_->pickMesh(viewportId_, id); }, parents);
}

bool BgfxViewport::selectAt(QMouseEvent* event)
{
    const auto point = event->position();
    auto hits = candidates(point, false);
    if (!editorServices_->isEditing()) return false;
    std::optional<Arc::Scene::Entity> hit;
    if (!hits.empty()) hit = hits.front();
    if (event->modifiers().testFlag(Qt::ControlModifier))
    {
        auto selected = editorServices_->selectedEntities();
        if (hit && !std::erase(selected, *hit)) selected.push_back(*hit);
        static_cast<void>(editorServices_->selectEntities(std::move(selected)));
    }
    else
    {
        const auto camera = pickCamera(*renderContext_, spatialMetrics());
        const auto matrix = camera.projection * camera.view;
        const auto doc = editorServices_->documentId();
        const auto generation = editorServices_->documentGeneration();
        std::size_t index = 0;
        const auto delta = cycle_.point - point;
        const bool advance = hit && event->modifiers() == Qt::NoModifier
            && QPointF::dotProduct(delta, delta) < 16 && cycle_.size == size()
            && cycle_.camera == matrix && cycle_.document == doc && cycle_.generation == generation
            && hits == cycle_.hits && editorServices_->selectedEntity() == hits[cycle_.index]
            && editorServices_->editScene().hasComponent<Arc::Scene::MeshRendererComponent>(*hit);
        if (advance) index = (cycle_.index + 1) % hits.size();
        if (hit) hit = hits[index];
        cycle_ = {advance ? cycle_.point : point, size(), matrix, doc, generation, std::move(hits), index};
        static_cast<void>(editorServices_->selectEntity(hit));
    }
    event->accept();
    return true;
}

void BgfxViewport::showCandidates(QPointF point)
{
    const auto hits = candidates(point, true);
    if (hits.empty()) return;
    const auto doc = editorServices_->documentId();
    const auto generation = editorServices_->documentGeneration();
    auto* list = new Arc::Editor::PickList(this);
    const auto& scene = editorServices_->editScene();
    for (auto entity : hits)
    {
        QStringList path;
        std::set<std::string> seen;
        while (scene.isAlive(entity) && seen.insert(entity.id.toString()).second)
        {
            const auto name = scene.entityName(entity);
            path.prepend(QString::fromUtf8(name.data(), name.size()));
            const auto parent = scene.getComponent<Arc::Scene::TransformComponent>(entity).parent;
            if (!parent) break;
            entity = Arc::Scene::Entity{*parent};
        }
        auto* item = new QListWidgetItem(path.join(" / "), list);
        item->setToolTip(item->text().toHtmlEscaped());
        item->setSizeHint(QSize(list->fontMetrics().horizontalAdvance(item->text()) + 20, 26));
    }
    QHash<QString,int> counts;
    for (int i = 0; i < list->count(); ++i) ++counts[list->item(i)->text()];
    for (int i = 0; i < list->count(); ++i)
    {
        auto* item = list->item(i);
        if (counts.value(item->text()) > 1)
        {
            item->setText(item->text() + QStringLiteral("  #%1").arg(i + 1));
            item->setToolTip(item->text().toHtmlEscaped());
        }
    }
    const auto valid = [this, doc, generation, point, hits] {
        return isVisible() && editorServices_->documentId() == doc
            && editorServices_->documentGeneration() == generation && candidates(point, true) == hits;
    };
    const auto preview = [this, doc, generation](Arc::Core::Uuid id) {
        renderContext_->pickPreview = id;
        renderContext_->pickPreviewDocument = doc;
        renderContext_->pickPreviewGeneration = generation;
        if (auto* tree = window()->findChild<QTreeWidget*>("HierarchyTree"))
        {
            tree->setProperty("scenePickPreview", id.isValid() ? QString::fromStdString(id.toString()) : QString());
            tree->viewport()->update();
        }
    };
    list->clearPreview = [preview]{ preview({}); };
    connect(list, &QListWidget::currentRowChanged, list, [list, valid, preview, hits](int row) {
        if (row < 0 || !valid()) { list->close(); return; }
        preview(hits.at(row).id);
    });
    connect(list, &QListWidget::itemClicked, list, [this, list, valid, hits](QListWidgetItem* item) {
        const int row = list->row(item);
        const bool commit = list->isVisible() && row >= 0 && valid();
        list->close();
        if (commit)
        {
            cycle_ = {};
            static_cast<void>(editorServices_->selectEntity(hits.at(row)));
        }
    });
    auto* guard = new QTimer(list);
    connect(guard, &QTimer::timeout, list, [list, valid]{ if (!valid()) list->close(); });
    guard->start(100);
    auto global = mapToGlobal(point.toPoint());
    const auto area = screen()->availableGeometry();
    list->resize(std::clamp(list->sizeHintForColumn(0) + 28, 220, 480), std::min(list->count(), 10)*26 + 4);
    list->move(std::clamp(global.x(), area.left(), std::max(area.left(), area.right()-list->width())),
               std::clamp(global.y(), area.top(), std::max(area.top(), area.bottom()-list->height())));
    list->show();
    list->setCurrentRow(0);
    if (list->isVisible()) preview(hits.front().id);
    list->setFocus();
}

void BgfxViewport::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (role_ == EditorViewportRole::Scene && event->button() == Qt::LeftButton
        && event->modifiers() == Qt::NoModifier && editorServices_ && editorServices_->isEditing())
    {
        if (!candidates(event->position(), false).empty()) static_cast<void>(focusSelection());
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void BgfxViewport::mousePressEvent(QMouseEvent* event) try
{
    candidatePress_.reset();
    handleMoved_ = false;
    if (role_ == EditorViewportRole::Scene && event->button() == Qt::RightButton
        && event->modifiers() == Qt::ControlModifier && editorServices_ && editorServices_->isEditing())
        candidatePress_ = event->position();
    setFocus(Qt::MouseFocusReason);
    if (role_ == EditorViewportRole::Scene && renderContext_->spatialEditing())
    {
        if (event->button() == Qt::MiddleButton)
        {
            finishSpatialDrag(false);
            spatialNavMode_ = SpatialNavMode::Pan;
            spatialNavButton_ = Qt::MiddleButton;
            spatialLookStart_ = event->position();
            setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
        if (event->button() == Qt::RightButton
            || (event->button() == Qt::LeftButton && event->modifiers().testFlag(Qt::AltModifier)))
        {
            finishSpatialDrag(false);
            spatialNavMode_ = SpatialNavMode::Orbit;
            spatialNavButton_ = event->button();
            spatialLookStart_ = event->position();
            setCursor(Qt::SizeAllCursor);
            event->accept();
            return;
        }
        if (event->button() == Qt::LeftButton
            && renderContext_->colliderEditMode()
            && editorServices_ != nullptr
            && editorServices_->isEditing()
            && editorServices_->selectedEntities().size() == 1
            && canUseCollider())
        {
            const auto selected = *editorServices_->selectedEntity();
            auto& scene = editorServices_->editScene();
            const auto editTarget = renderContext_->colliderEditTarget();
            if (editTarget == Arc::Editor::ColliderEditTarget::Collider3D
                && scene.isAlive(selected)
                && scene.hasComponent<Arc::Scene::Collider3DComponent>(selected))
            {
                const auto world = scene.worldTransform(selected);
                const auto& col = scene.getComponent<Arc::Scene::Collider3DComponent>(selected);
                const auto eye = glm::vec3(renderContext_->spatialCameraWorld()[3]);
                const bool rotMode = (spatialTool_ == 1);
                const auto handles = Arc::Editor::Collider3DEditHandles::buildHandles(
                    world, col, eye, spatialOrthoHeight(), rotMode);
                const auto hit = Arc::Editor::Collider3DEditHandles::pickHandle(
                    handles,
                    spatialMatrices(),
                    spatialMetrics(),
                    {static_cast<float>(event->position().x()), static_cast<float>(event->position().y())},
                    eye);
                if (hit.has_value())
                {
                    colliderHandleDrag_ = true;
                    colliderDragTarget_ = Arc::Editor::ColliderEditTarget::Collider3D;
                    colliderHandleActive_ = *hit;
                    colliderDragEntity_ = selected;
                    colliderBefore_ = col;
                    colliderDragStartScreen_ = event->position();
                    colliderDragDoc_ = editorServices_->documentId();
                    colliderDragEpoch_ = editorServices_->editEpoch();
                    if (hit->kind == Arc::Editor::Collider3DEditHandles::HandleKind::RotationAxis)
                    {
                        colliderRotStartVec_ = colliderRotationVector(event->position(), hit->worldOrigin, hit->worldAxis);
                        colliderRotPrevAngle_ = 0.0F;
                        colliderRotAccumRad_ = 0.0F;
                        renderContext_->setColliderEditHandleState(-1, hit->id, rotMode, colliderRotStartVec_, 0.0F);
                    }
                    else
                    {
                        colliderRotStartVec_.reset();
                        colliderRotPrevAngle_ = 0.0F;
                        colliderRotAccumRad_ = 0.0F;
                        renderContext_->setColliderEditHandleState(-1, hit->id, rotMode);
                    }
                    event->accept();
                    return;
                }
            }
            else if (editTarget == Arc::Editor::ColliderEditTarget::CharacterController
                && scene.isAlive(selected)
                && scene.hasComponent<Arc::Scene::CharacterControllerComponent>(selected))
            {
                const auto& cc = scene.getComponent<Arc::Scene::CharacterControllerComponent>(selected);
                const glm::vec3 anchor = scene.getComponent<Arc::Scene::TransformComponent>(selected).translation;
                const auto eye = glm::vec3(renderContext_->spatialCameraWorld()[3]);
                const auto handles = Arc::Editor::PlatformColliderEditHandles::buildCharacterControllerHandles(
                    anchor, cc, eye, spatialOrthoHeight(), false);
                const auto sm = spatialMatrices();
                const auto hit = Arc::Editor::PlatformColliderEditHandles::pickHandle(
                    handles,
                    {static_cast<float>(event->position().x()), static_cast<float>(event->position().y())},
                    sm.projection * sm.view,
                    static_cast<float>(std::max(1, width())),
                    static_cast<float>(std::max(1, height())));
                if (hit.has_value())
                {
                    colliderHandleDrag_ = true;
                    colliderDragTarget_ = Arc::Editor::ColliderEditTarget::CharacterController;
                    platformColliderHandleActive_ = *hit;
                    colliderDragEntity_ = selected;
                    characterBefore_ = cc;
                    colliderDragStartScreen_ = event->position();
                    colliderDragDoc_ = editorServices_->documentId();
                    colliderDragEpoch_ = editorServices_->editEpoch();
                    renderContext_->setColliderEditHandleState(-1, hit->id, false);
                    event->accept();
                    return;
                }
            }
        }
    }
    if(role_==EditorViewportRole::Scene && editorServices_ && editorServices_->isEditing() && event->button()==Qt::LeftButton) {
        if(levelPointer_&&levelPointer_(0,event->position())){event->accept();return;}
        if(event->modifiers().testFlag(Qt::ShiftModifier)) {
            marqueeStart_=event->position();
            renderContext_->selectionRectangleEpoch=editorServices_->editEpoch();
            updateMarquee(event->position());event->accept();return;
        }
        if(event->modifiers().testFlag(Qt::ControlModifier)) {
            selectAt(event);
            return;
        }
    }
    if (role_ == EditorViewportRole::Game && editorServices_ != nullptr)
    {
        editorServices_->handleGameInput(Arc::Runtime::MouseButtonPressedEvent{gameButton(event->button()),
            static_cast<float>(event->position().x() / std::max(1, width())),
            static_cast<float>(event->position().y() / std::max(1, height())), true});
        event->accept();
        return;
    }
    if(role_==EditorViewportRole::Scene && renderContext_->spatialEditing()) {
        if(event->button()==Qt::LeftButton && editorServices_ && editorServices_->isEditing()) {
            // 1) If a preview joint is selected and visible, check its temporary Gizmo first.
            if (const auto selJoint = renderContext_->selectedPreviewJoint();
                selJoint && canUseJointGizmo(selJoint->owner))
            {
                if (const auto joint = renderContext_->findPreviewJoint(*selJoint))
                {
                    const Arc::Scene::GizmoPart pickedPart = pickSpatialGizmoPart(joint->world, event->position(), true);
                    if (pickedPart == Arc::Scene::GizmoPart::AxisX
                        || pickedPart == Arc::Scene::GizmoPart::AxisY
                        || pickedPart == Arc::Scene::GizmoPart::AxisZ)
                    {
                        jointGizmoDrag_ = true;
                        jointDragRef_ = *selJoint;
                        jointDragWorldBefore_ = joint->world;
                        jointDragStartScreen_ = event->position();
                        jointDragAxis_ = static_cast<int>(pickedPart);
                        jointDragRotPrev_ = 0.0F;
                        jointDragRotAccum_ = 0.0F;
                        jointDragRotStartVec_.reset();
                        if (spatialTool_ == 1)
                        {
                            const glm::vec3 axis = Arc::Scene::gizmoDirection(joint->world, jointDragAxis_, 1, true);
                            jointDragRotStartVec_ = colliderRotationVector(event->position(), glm::vec3(joint->world[3]), axis);
                        }
                        renderContext_->setGizmoActivePart(jointDragAxis_);
                        if (spatialTool_ == 1 && jointDragRotStartVec_)
                            renderContext_->setGizmoDragFeedback(jointDragRotStartVec_, 0.0F);
                        if (previewJointDragHandler_)
                            previewJointDragHandler_(jointDragRef_.owner, jointDragRef_.skeleton, jointDragRef_.node, spatialTool_, jointDragAxis_, 0.0F, true);
                        event->accept();
                        return;
                    }
                    if (pickedPart != Arc::Scene::GizmoPart::None)
                    {
                        event->accept();
                        return;
                    }
                }
            }
            // 2) Viewport joint point-picking when skeleton overlay is visible (changes joint selection only).
            if (const auto hitJoint = pickVisiblePreviewJoint(event->position()))
            {
                renderContext_->setSelectedPreviewJoint(hitJoint->owner, hitJoint->skeleton, hitJoint->node);
                if (previewJointSelectedHandler_)
                    previewJointSelectedHandler_(hitJoint->owner, hitJoint->skeleton, hitJoint->node);
                event->accept();
                return;
            }
            // Clicking away from joints clears active preview joint selection so entity selection works normally.
            if (renderContext_->selectedPreviewJoint().has_value())
                renderContext_->setSelectedPreviewJoint({}, {}, std::nullopt);
            const auto selected=editorServices_->selectedEntity();
            if(selected && canUseTransform()) {
                const auto world=editorServices_->editScene().worldTransform(*selected);
                const Arc::Scene::GizmoPart pickedPart = pickSpatialGizmoPart(world, event->position());
                if (pickedPart != Arc::Scene::GizmoPart::None)
                {
                    if (pickedPart == Arc::Scene::GizmoPart::AxisX
                        || pickedPart == Arc::Scene::GizmoPart::AxisY
                        || pickedPart == Arc::Scene::GizmoPart::AxisZ)
                    {
                        spatialAxis_ = static_cast<int>(pickedPart);
                        spatialAxisLocked_ = false;
                    }
                    else if (pickedPart == Arc::Scene::GizmoPart::PlaneXY
                        || pickedPart == Arc::Scene::GizmoPart::PlaneYZ
                        || pickedPart == Arc::Scene::GizmoPart::PlaneXZ)
                    {
                        spatialAxisLocked_ = false;
                    }
                    startSpatialDrag(*selected, event->position(), pickedPart);
                    event->accept();
                    return;
                }
            }
            selectAt(event);
            return;
        }
    }
    if (role_ == EditorViewportRole::Scene && editorServices_ != nullptr)
    {
        if (event->button() == Qt::RightButton || event->button() == Qt::MiddleButton)
        {
            panning_ = true;
            panStartScreen_ = event->position();
            panStartCenter_ = renderContext_->sceneCameraCenter();
            setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
        if (event->button() == Qt::LeftButton && editorServices_->isEditing())
        {
            const glm::vec2 world = screenToWorld(event->position());
            const auto selected = editorServices_->selectedEntity();
            if (renderContext_->colliderEditMode()
                && editorServices_->selectedEntities().size() == 1
                && canUseCollider())
            {
                auto& scene = editorServices_->editScene();
                const auto editTarget = renderContext_->colliderEditTarget();
                const auto m2d = ortho2DMatrices();
                const glm::mat4 vp2d = m2d.projection * m2d.view;
                const glm::vec2 px(static_cast<float>(event->position().x()), static_cast<float>(event->position().y()));
                if (editTarget == Arc::Editor::ColliderEditTarget::BoxCollider2D
                    && scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(*selected))
                {
                    const auto entWorld = scene.worldTransform(*selected);
                    const auto& col2d = scene.getComponent<Arc::Scene::BoxCollider2DComponent>(*selected);
                    std::string err;
                    const auto handles = Arc::Editor::PlatformColliderEditHandles::buildBoxCollider2DHandles(
                        entWorld, col2d, renderContext_->sceneCameraHeight(), err);
                    if (const auto hit = Arc::Editor::PlatformColliderEditHandles::pickHandle(
                            handles, px, vp2d, static_cast<float>(std::max(1, width())), static_cast<float>(std::max(1, height()))))
                    {
                        colliderHandleDrag_ = true;
                        colliderDragTarget_ = Arc::Editor::ColliderEditTarget::BoxCollider2D;
                        platformColliderHandleActive_ = *hit;
                        colliderDragEntity_ = *selected;
                        collider2DBefore_ = col2d;
                        collider2DWorldBefore_ = entWorld;
                        collider2DDragStartWorld_ = world;
                        colliderDragStartScreen_ = event->position();
                        colliderDragDoc_ = editorServices_->documentId();
                        colliderDragEpoch_ = editorServices_->editEpoch();
                        renderContext_->setColliderEditHandleState(-1, hit->id, false);
                        event->accept();
                        return;
                    }
                }
                else if (editTarget == Arc::Editor::ColliderEditTarget::CharacterController
                    && scene.hasComponent<Arc::Scene::CharacterControllerComponent>(*selected))
                {
                    const auto& cc = scene.getComponent<Arc::Scene::CharacterControllerComponent>(*selected);
                    const glm::vec3 anchor = scene.getComponent<Arc::Scene::TransformComponent>(*selected).translation;
                    const auto handles = Arc::Editor::PlatformColliderEditHandles::buildCharacterControllerHandles(
                        anchor, cc, glm::vec3(renderContext_->sceneCameraCenter(), 10.0F), renderContext_->sceneCameraHeight(), true);
                    if (const auto hit = Arc::Editor::PlatformColliderEditHandles::pickHandle(
                            handles, px, vp2d, static_cast<float>(std::max(1, width())), static_cast<float>(std::max(1, height()))))
                    {
                        colliderHandleDrag_ = true;
                        colliderDragTarget_ = Arc::Editor::ColliderEditTarget::CharacterController;
                        platformColliderHandleActive_ = *hit;
                        colliderDragEntity_ = *selected;
                        characterBefore_ = cc;
                        collider2DDragStartWorld_ = world;
                        colliderDragStartScreen_ = event->position();
                        colliderDragDoc_ = editorServices_->documentId();
                        colliderDragEpoch_ = editorServices_->editEpoch();
                        renderContext_->setColliderEditHandleState(-1, hit->id, false);
                        event->accept();
                        return;
                    }
                }
            }
            if (selected && canUseTransform())
            {
                const glm::mat4 selectedTransform = editorServices_->editScene().worldTransform(*selected);
                const auto geom = Arc::Editor::TransformGizmo2D::makeGeometry(
                    selectedTransform, renderContext_->sceneCameraHeight());
                const auto handle = Arc::Editor::TransformGizmo2D::hitTest(geom, spatialTool_, world);
                if (handle != Arc::Editor::TransformGizmo2D::Handle::None)
                {
                    drag2DHandle_ = handle;
                    draggedEntity_ = selected;
                    dragDocument_ = editorServices_->documentId();
                    dragEpoch_ = editorServices_->editEpoch();
                    dragStartWorld_ = world;
                    drag2DStartScreen_ = event->position();
                    drag2DOrigin_ = geom.origin;
                    drag2DAxisX_ = geom.axisX;
                    drag2DAxisY_ = geom.axisY;
                    const glm::vec2 rel = world - geom.origin;
                    drag2DStartAngle_ = std::atan2(rel.y, rel.x);
                    drag2DPrevAngle_ = 0.0F;
                    drag2DAccumAngle_ = 0.0F;
                    drag2DBefore_ = editorServices_->editScene()
                                        .getComponent<Arc::Scene::TransformComponent>(*selected);
                    if (spatialTool_ == 0)
                        renderContext_->setGizmoActivePart(Arc::Editor::TransformGizmo2D::toGizmoPart2DMove(handle));
                    renderContext_->setGizmo2DState(
                        static_cast<int>(hover2DHandle_),
                        static_cast<int>(handle),
                        handle == Arc::Editor::TransformGizmo2D::Handle::RotateZ ? std::optional<float>(drag2DStartAngle_) : std::nullopt,
                        handle == Arc::Editor::TransformGizmo2D::Handle::RotateZ ? std::optional<float>(0.0F) : std::nullopt);
                    event->accept();
                    return;
                }
            }

            selectAt(event);
            return;
        }
        if (event->button() == Qt::LeftButton && !editorServices_->isEditing()
            && !event->modifiers().testFlag(Qt::ShiftModifier) && selectAt(event))
            return;
    }
    QWidget::mousePressEvent(event);
}
catch (const std::logic_error& error)
{
    finishSpatialDrag(false);
    cancel2DDrag();
    qWarning("Scene Gizmo hierarchy query failed: %s", error.what());
    event->accept();
}

void BgfxViewport::mouseMoveEvent(QMouseEvent* event) try
{
    if (candidatePress_ && event->position() != *candidatePress_) candidatePress_.reset();
    if (draggedEntity_ && event->position() != (spatialDrag_ ? spatialMouseStart_ : drag2DStartScreen_))
        handleMoved_ = true;
    if ((navigationActive() && !candidatePress_) || (draggedEntity_ && handleMoved_)) cycle_ = {};
    if (cancelFilteredDrag()) { event->accept(); return; }
    if (role_ == EditorViewportRole::Scene
        && renderContext_->spatialEditing()
        && spatialNavMode_ != SpatialNavMode::None)
    {
        const QPointF delta = event->position() - spatialLookStart_;
        spatialLookStart_ = event->position();
        if (spatialNavMode_ == SpatialNavMode::Orbit)
            renderContext_->orbitSpatial({static_cast<float>(delta.x()), static_cast<float>(delta.y())});
        else if (spatialNavMode_ == SpatialNavMode::Pan)
            renderContext_->panSpatial({static_cast<float>(delta.x()), static_cast<float>(delta.y())}, height());
        event->accept();
        return;
    }
    if (role_ == EditorViewportRole::Scene && colliderHandleDrag_)
    {
        const bool baseValid = editorServices_ != nullptr
            && editorServices_->isEditing()
            && colliderDragEntity_.has_value()
            && editorServices_->editScene().isAlive(*colliderDragEntity_)
            && colliderDragDoc_ == editorServices_->documentId()
            && colliderDragEpoch_ == editorServices_->editEpoch();
        if (!baseValid)
        {
            cancelColliderHandleDrag();
            event->accept();
            return;
        }
        if (colliderDragTarget_ == Arc::Editor::ColliderEditTarget::Collider3D)
        {
            if (!editorServices_->editScene().hasComponent<Arc::Scene::Collider3DComponent>(*colliderDragEntity_))
            {
                cancelColliderHandleDrag();
                event->accept();
                return;
            }
            const auto& handle = colliderHandleActive_;
            float worldAxisDelta = 0.0F;
            float angleDeltaRad = 0.0F;
            if (handle.kind == Arc::Editor::Collider3DEditHandles::HandleKind::RotationAxis)
            {
                if (const auto current = colliderRotationVector(event->position(), handle.worldOrigin, handle.worldAxis);
                    current && colliderRotStartVec_)
                {
                    constexpr float kPi = 3.14159265359F;
                    constexpr float kTwoPi = 6.28318530718F;
                    const float rawAngle = std::atan2(
                        glm::dot(handle.worldAxis, glm::cross(*colliderRotStartVec_, *current)),
                        glm::dot(*colliderRotStartVec_, *current));
                    float step = rawAngle - colliderRotPrevAngle_;
                    while (step > kPi) step -= kTwoPi;
                    while (step < -kPi) step += kTwoPi;
                    colliderRotAccumRad_ += step;
                    colliderRotPrevAngle_ = rawAngle;
                    angleDeltaRad = colliderRotAccumRad_;
                }
                else
                {
                    const QPointF delta = event->position() - colliderDragStartScreen_;
                    angleDeltaRad = static_cast<float>(delta.x() - delta.y()) * 0.01F;
                }
                renderContext_->setColliderEditHandleState(-1, handle.id, true, colliderRotStartVec_, angleDeltaRad);
            }
            else
            {
                const auto matrices = spatialMatrices();
                const auto metrics = spatialMetrics();
                const QPointF delta = event->position() - colliderDragStartScreen_;
                const auto a = Arc::Scene::worldToScreen(matrices, metrics, handle.worldPos);
                const auto b = Arc::Scene::worldToScreen(matrices, metrics, handle.worldPos + handle.worldAxis);
                if (a && b)
                {
                    const glm::vec2 dir(*b - *a);
                    const float sq = glm::dot(dir, dir);
                    if (sq > 1e-4F)
                        worldAxisDelta = glm::dot(glm::vec2(static_cast<float>(delta.x()), static_cast<float>(delta.y())), dir) / sq;
                }
            }
            const auto updated = Arc::Editor::Collider3DEditHandles::applyHandleDrag(
                colliderBefore_, handle, worldAxisDelta, angleDeltaRad);
            editorServices_->editScene().getComponent<Arc::Scene::Collider3DComponent>(*colliderDragEntity_) = updated;
        }
        else if (colliderDragTarget_ == Arc::Editor::ColliderEditTarget::BoxCollider2D)
        {
            if (!editorServices_->editScene().hasComponent<Arc::Scene::BoxCollider2DComponent>(*colliderDragEntity_))
            {
                cancelColliderHandleDrag();
                event->accept();
                return;
            }
            const glm::vec2 worldDelta2D = screenToWorld(event->position()) - collider2DDragStartWorld_;
            const auto updated = Arc::Editor::PlatformColliderEditHandles::applyBoxCollider2DDrag(
                collider2DBefore_, platformColliderHandleActive_, collider2DWorldBefore_, worldDelta2D);
            editorServices_->editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(*colliderDragEntity_) = updated;
        }
        else if (colliderDragTarget_ == Arc::Editor::ColliderEditTarget::CharacterController)
        {
            if (!editorServices_->editScene().hasComponent<Arc::Scene::CharacterControllerComponent>(*colliderDragEntity_))
            {
                cancelColliderHandleDrag();
                event->accept();
                return;
            }
            glm::vec3 worldDelta(0.0F);
            if (!renderContext_->spatialEditing())
            {
                const glm::vec2 delta2d = screenToWorld(event->position()) - collider2DDragStartWorld_;
                worldDelta = glm::vec3(delta2d, 0.0F);
            }
            else
            {
                const auto& handle = platformColliderHandleActive_;
                const auto matrices = spatialMatrices();
                const auto metrics = spatialMetrics();
                const QPointF delta = event->position() - colliderDragStartScreen_;
                const auto a = Arc::Scene::worldToScreen(matrices, metrics, handle.worldPos);
                const auto b = Arc::Scene::worldToScreen(matrices, metrics, handle.worldPos + handle.worldAxis);
                if (a && b)
                {
                    const glm::vec2 dir(*b - *a);
                    const float sq = glm::dot(dir, dir);
                    if (sq > 1e-4F)
                    {
                        const float units = glm::dot(glm::vec2(static_cast<float>(delta.x()), static_cast<float>(delta.y())), dir) / sq;
                        worldDelta = handle.worldAxis * units;
                    }
                }
            }
            const auto updated = Arc::Editor::PlatformColliderEditHandles::applyCharacterControllerDrag(
                characterBefore_, platformColliderHandleActive_, worldDelta);
            editorServices_->editScene().getComponent<Arc::Scene::CharacterControllerComponent>(*colliderDragEntity_) = updated;
        }
        renderContext_->invalidatePhysicsDebugCache();
        emit liveTransformChanged();
        event->accept();
        return;
    }
    if (role_ == EditorViewportRole::Scene
        && renderContext_->spatialEditing()
        && renderContext_->colliderEditMode()
        && !colliderHandleDrag_
        && !spatialDrag_
        && editorServices_ != nullptr
        && editorServices_->isEditing()
        && editorServices_->selectedEntities().size() == 1
        && canUseCollider())
    {
        const auto selected = *editorServices_->selectedEntity();
        const auto& scene = editorServices_->editScene();
        const auto editTarget = renderContext_->colliderEditTarget();
        if (editTarget == Arc::Editor::ColliderEditTarget::Collider3D
            && scene.isAlive(selected)
            && scene.hasComponent<Arc::Scene::Collider3DComponent>(selected))
        {
            const auto world = scene.worldTransform(selected);
            const auto& col = scene.getComponent<Arc::Scene::Collider3DComponent>(selected);
            const auto eye = glm::vec3(renderContext_->spatialCameraWorld()[3]);
            const bool rotMode = (spatialTool_ == 1);
            const auto handles = Arc::Editor::Collider3DEditHandles::buildHandles(
                world, col, eye, spatialOrthoHeight(), rotMode);
            const auto hit = Arc::Editor::Collider3DEditHandles::pickHandle(
                handles,
                spatialMatrices(),
                spatialMetrics(),
                {static_cast<float>(event->position().x()), static_cast<float>(event->position().y())},
                eye);
            const int newHovered = hit.has_value() ? hit->id : -1;
            if (newHovered != colliderHoveredHandleId_)
            {
                colliderHoveredHandleId_ = newHovered;
                renderContext_->setColliderEditHandleState(colliderHoveredHandleId_, -1, rotMode);
            }
        }
        else if (editTarget == Arc::Editor::ColliderEditTarget::CharacterController
            && scene.isAlive(selected)
            && scene.hasComponent<Arc::Scene::CharacterControllerComponent>(selected))
        {
            const auto& cc = scene.getComponent<Arc::Scene::CharacterControllerComponent>(selected);
            const glm::vec3 anchor = scene.getComponent<Arc::Scene::TransformComponent>(selected).translation;
            const auto eye = glm::vec3(renderContext_->spatialCameraWorld()[3]);
            const auto handles = Arc::Editor::PlatformColliderEditHandles::buildCharacterControllerHandles(
                anchor, cc, eye, spatialOrthoHeight(), false);
            const auto sm = spatialMatrices();
            const auto hit = Arc::Editor::PlatformColliderEditHandles::pickHandle(
                handles,
                {static_cast<float>(event->position().x()), static_cast<float>(event->position().y())},
                sm.projection * sm.view,
                static_cast<float>(std::max(1, width())),
                static_cast<float>(std::max(1, height())));
            const int newHovered = hit.has_value() ? hit->id : -1;
            if (newHovered != colliderHoveredHandleId_)
            {
                colliderHoveredHandleId_ = newHovered;
                renderContext_->setColliderEditHandleState(colliderHoveredHandleId_, -1, false);
            }
        }
    }
    if(role_==EditorViewportRole::Scene) {
        if(levelPointer_&&levelPointer_(1,event->position())){event->accept();return;}
        if(marqueeStart_){updateMarquee(event->position());event->accept();return;}
    }
    if (role_ == EditorViewportRole::Game && editorServices_ != nullptr && hasFocus())
    {
        const auto point = event->position();
        const auto delta = lastGameMouse_ ? point - *lastGameMouse_ : QPointF{};
        editorServices_->handleGameInput(Arc::Runtime::MouseMovedEvent{
            static_cast<float>(point.x()), static_cast<float>(point.y()),
            static_cast<float>(delta.x()), static_cast<float>(delta.y()),
            static_cast<float>(point.x() / std::max(1, width())),
            static_cast<float>(point.y() / std::max(1, height())), true});
        lastGameMouse_ = point;
        event->accept();
        return;
    }
    if (role_ != EditorViewportRole::Scene || editorServices_ == nullptr)
    {
        QWidget::mouseMoveEvent(event);
        return;
    }

    if(renderContext_->spatialEditing()) {
        if (jointGizmoDrag_)
        {
            const glm::vec3 origin = glm::vec3(jointDragWorldBefore_[3]);
            const glm::vec3 axis = Arc::Scene::gizmoDirection(jointDragWorldBefore_, jointDragAxis_, spatialTool_, true);
            const QPointF delta = event->position() - jointDragStartScreen_;
            float amount = static_cast<float>(delta.x() - delta.y()) * 0.01F;
            const auto matrices = spatialMatrices();
            const auto metrics = spatialMetrics();
            const auto a = Arc::Scene::worldToScreen(matrices, metrics, origin);
            const auto b = Arc::Scene::worldToScreen(matrices, metrics, origin + axis);
            const glm::vec2 dir = (a && b) ? glm::vec2(*b - *a) : glm::vec2(0.0F);
            const float sq = glm::dot(dir, dir);
            if (spatialTool_ == 0)
            {
                const float worldUnits = sq > 1e-4F
                    ? glm::dot(glm::vec2(static_cast<float>(delta.x()), static_cast<float>(delta.y())), dir) / sq
                    : amount * Arc::Scene::gizmoLength(origin, glm::vec3(renderContext_->spatialCameraWorld()[3]), spatialOrthoHeight());
                const float axisScale = std::max(1e-5F, glm::length(glm::vec3(jointDragWorldBefore_[jointDragAxis_])));
                amount = worldUnits / axisScale;
            }
            else if (spatialTool_ == 1)
            {
                if (const auto current = colliderRotationVector(event->position(), origin, axis);
                    current && jointDragRotStartVec_)
                {
                    constexpr float kPi = 3.14159265359F;
                    constexpr float kTwoPi = 6.28318530718F;
                    const float rawAngle = std::atan2(
                        glm::dot(axis, glm::cross(*jointDragRotStartVec_, *current)),
                        glm::dot(*jointDragRotStartVec_, *current));
                    float step = rawAngle - jointDragRotPrev_;
                    while (step > kPi) step -= kTwoPi;
                    while (step < -kPi) step += kTwoPi;
                    jointDragRotAccum_ += step;
                    jointDragRotPrev_ = rawAngle;
                    amount = jointDragRotAccum_;
                }
                renderContext_->setGizmoDragFeedback(jointDragRotStartVec_, amount);
            }
            else if (sq > 1e-4F)
            {
                amount = glm::dot(glm::vec2(static_cast<float>(delta.x()), static_cast<float>(delta.y())), glm::normalize(dir)) * 0.01F;
            }
            if (previewJointDragHandler_)
                previewJointDragHandler_(jointDragRef_.owner, jointDragRef_.skeleton, jointDragRef_.node, spatialTool_, jointDragAxis_, amount, false);
            event->accept();
            return;
        }
        if(spatialDrag_ && draggedEntity_ && editorServices_->editScene().isAlive(*draggedEntity_)) {
            using Arc::Scene::GizmoPart;
            auto& scene=editorServices_->editScene();
            if(levelDragBefore_)scene=*levelDragBefore_;
            auto t=spatialBefore_;
            const auto axis=Arc::Scene::gizmoDirection(spatialWorldBefore_,spatialAxis_,spatialTool_,levelOptions_.local);
            const auto delta=event->position()-spatialMouseStart_;
            float amount=static_cast<float>(delta.x()-delta.y())*.01F;
            const auto origin=glm::vec3(spatialWorldBefore_[3]);
            const auto matrices=spatialMatrices();const auto metrics=spatialMetrics();
            const auto a=Arc::Scene::worldToScreen(matrices,metrics,origin),b=Arc::Scene::worldToScreen(matrices,metrics,origin+axis);
            const auto direction=a&&b?glm::vec2(*b-*a):glm::vec2(0);const float square=glm::dot(direction,direction);
            if(spatialTool_==0) {
                const auto parent=t.parent?scene.worldTransform({*t.parent}):glm::mat4(1);
                if(std::abs(glm::determinant(parent))<1e-12F){finishSpatialDrag(false);return;}
                glm::vec3 worldDelta(0.0F);
                if (spatialActivePart_ == GizmoPart::PlaneXY
                    || spatialActivePart_ == GizmoPart::PlaneYZ
                    || spatialActivePart_ == GizmoPart::PlaneXZ)
                {
                    const auto pair = Arc::Scene::gizmoPartAxes(spatialActivePart_);
                    const glm::vec3 u = Arc::Scene::gizmoDirection(spatialWorldBefore_, pair[0], 0, levelOptions_.local);
                    const glm::vec3 v = Arc::Scene::gizmoDirection(spatialWorldBefore_, pair[1], 0, levelOptions_.local);
                    const glm::vec3 normal = glm::cross(u, v);
                    if (spatialPlaneStartValid_ && glm::length(normal) > 1e-5F)
                    {
                        if (const auto hit = spatialPlaneIntersection(event->position(), origin, glm::normalize(normal)))
                            worldDelta = *hit - spatialPlaneStartHit_;
                    }
                }
                else if (spatialActivePart_ == GizmoPart::Center && !spatialAxisLocked_)
                {
                    const glm::vec3 camNormal = glm::normalize(glm::vec3(renderContext_->spatialCameraWorld()[2]));
                    if (spatialPlaneStartValid_)
                    {
                        if (const auto hit = spatialPlaneIntersection(event->position(), origin, camNormal))
                            worldDelta = *hit - spatialPlaneStartHit_;
                    }
                }
                else
                {
                    const float units=square>1e-4F?glm::dot(glm::vec2(delta.x(),delta.y()),direction)/square
                        :amount*Arc::Scene::gizmoLength(origin,glm::vec3(renderContext_->spatialCameraWorld()[3]),spatialOrthoHeight());
                    worldDelta = axis * units;
                }
                t.translation=glm::vec3(glm::inverse(parent)*glm::vec4(origin+worldDelta,1));
            } else if(spatialTool_==1) {
                if(const auto current=rotationVector(event->position());current&&spatialRotationVector_)
                {
                    constexpr float kPi = 3.14159265359F;
                    constexpr float kTwoPi = 6.28318530718F;
                    const float rawAngle = std::atan2(
                        glm::dot(axis, glm::cross(*spatialRotationVector_, *current)),
                        glm::dot(*spatialRotationVector_, *current));
                    float step = rawAngle - spatialRotationPrevAngle_;
                    while (step > kPi) step -= kTwoPi;
                    while (step < -kPi) step += kTwoPi;
                    spatialRotationAccumRad_ += step;
                    spatialRotationPrevAngle_ = rawAngle;
                    amount = spatialRotationAccumRad_;
                }
                if (renderContext_)
                    renderContext_->setGizmoDragFeedback(spatialRotationVector_, amount);
                if (levelOptions_.local)
                {
                    glm::vec3 localAxis(0.0F);
                    localAxis[spatialAxis_] = 1.0F;
                    t.rotation = glm::normalize(spatialBefore_.rotation * glm::angleAxis(amount, localAxis));
                }
                else
                {
                    const glm::quat parentWorldRot = t.parent
                        ? scene.worldTransformComponents({*t.parent}).rotation
                        : glm::quat(1.0F, 0.0F, 0.0F, 0.0F);
                    const glm::quat beforeWorldRot = glm::normalize(parentWorldRot * spatialBefore_.rotation);
                    const glm::quat afterWorldRot = glm::normalize(glm::angleAxis(amount, axis) * beforeWorldRot);
                    t.rotation = glm::normalize(glm::inverse(parentWorldRot) * afterWorldRot);
                }
            } else {
                if (spatialActivePart_ == GizmoPart::Center)
                {
                    const float factor = std::exp(std::clamp(amount, -8.0F, 8.0F));
                    t.scale = glm::max(glm::vec3(0.001F), spatialBefore_.scale * factor);
                }
                else if (spatialActivePart_ == GizmoPart::PlaneXY
                    || spatialActivePart_ == GizmoPart::PlaneYZ
                    || spatialActivePart_ == GizmoPart::PlaneXZ)
                {
                    const auto pair = Arc::Scene::gizmoPartAxes(spatialActivePart_);
                    const glm::vec3 u = Arc::Scene::gizmoDirection(spatialWorldBefore_, pair[0], 2, levelOptions_.local);
                    const glm::vec3 v = Arc::Scene::gizmoDirection(spatialWorldBefore_, pair[1], 2, levelOptions_.local);
                    const glm::vec3 diag = glm::normalize(u + v);
                    const auto da = Arc::Scene::worldToScreen(matrices, metrics, origin);
                    const auto db = Arc::Scene::worldToScreen(matrices, metrics, origin + diag);
                    if (da && db)
                    {
                        const glm::vec2 ddir(*db - *da);
                        const float dsq = glm::dot(ddir, ddir);
                        if (dsq > 1e-4F)
                            amount = glm::dot(glm::vec2(delta.x(), delta.y()), glm::normalize(ddir)) * 0.01F;
                    }
                    const float factor = std::exp(std::clamp(amount, -8.0F, 8.0F));
                    t.scale[pair[0]] = std::max(0.001F, spatialBefore_.scale[pair[0]] * factor);
                    t.scale[pair[1]] = std::max(0.001F, spatialBefore_.scale[pair[1]] * factor);
                }
                else
                {
                    if (!spatialCenterDrag_ && square > 1e-4F)
                        amount = glm::dot(glm::vec2(delta.x(), delta.y()), glm::normalize(direction)) * .01F;
                    t.scale[spatialAxis_] = std::max(0.001F, spatialBefore_.scale[spatialAxis_] * std::exp(std::clamp(amount, -8.0F, 8.0F)));
                }
            }
            if (!levelDragBefore_)
            {
                static_cast<void>(scene.setTransform(*draggedEntity_, t));
                emit liveTransformChanged();
                event->accept();
                return;
            }
            auto options=levelOptions_;
            if(spatialTool_==0){const auto parent=t.parent?scene.worldTransform({*t.parent}):glm::mat4(1);options.translation=glm::vec3(parent*glm::vec4(t.translation-spatialBefore_.translation,0));if(options.local)options.translation=glm::inverse(scene.worldTransformComponents(*draggedEntity_).rotation)*options.translation;}
            else if(spatialTool_==1) { options.eulerDegrees = glm::vec3(0.0F); options.eulerDegrees[spatialAxis_] = glm::degrees(amount); }
            else { options.local = true; options.scale = t.scale / spatialBefore_.scale; }
            std::string error;
            if(Arc::Editor::transformSelection(scene,editorServices_->selectedEntities(),options,error)){spatialOperation_=options;emit liveTransformChanged();}
            else {if(levelDragBefore_)scene=*levelDragBefore_;spatialOperation_.reset();setToolTip(QString::fromStdString(error));emit liveTransformChanged();}
            event->accept();return;
        }
        // Live 3D Gizmo & visible preview joint hover picking when idle
        if (editorServices_->isEditing() && (!renderContext_->colliderEditMode() || !canUseCollider()))
        {
            if (const auto hitJoint = pickVisiblePreviewJoint(event->position()))
                renderContext_->setHoveredPreviewJoint(hitJoint->owner, hitJoint->skeleton, hitJoint->node);
            else
                renderContext_->setHoveredPreviewJoint({}, {}, std::nullopt);

            Arc::Scene::GizmoPart newHovered = Arc::Scene::GizmoPart::None;
            if (const auto selJoint = renderContext_->selectedPreviewJoint();
                selJoint && canUseJointGizmo(selJoint->owner))
            {
                if (const auto joint = renderContext_->findPreviewJoint(*selJoint))
                    newHovered = pickSpatialGizmoPart(joint->world, event->position(), true);
            }
            else if (const auto selected = editorServices_->selectedEntity();
                selected && canUseTransform())
            {
                const auto world = editorServices_->editScene().worldTransform(*selected);
                newHovered = pickSpatialGizmoPart(world, event->position());
            }
            if (newHovered != spatialHoveredPart_)
            {
                spatialHoveredPart_ = newHovered;
                renderContext_->setGizmoHoveredPart(static_cast<int>(spatialHoveredPart_));
            }
        }
        QWidget::mouseMoveEvent(event);return;
    }
    if (panning_)
    {
        const QPointF pixelDelta = event->position() - panStartScreen_;
        const float height = renderContext_->sceneCameraHeight();
        const float width = height * static_cast<float>(this->width())
            / static_cast<float>(std::max(1, this->height()));
        renderContext_->setSceneCamera(
            panStartCenter_ + glm::vec2{
                -static_cast<float>(pixelDelta.x()) / static_cast<float>(std::max(1, this->width())) * width,
                static_cast<float>(pixelDelta.y()) / static_cast<float>(std::max(1, this->height())) * height},
            height);
        event->accept();
        return;
    }

    using Handle = Arc::Editor::TransformGizmo2D::Handle;
    if (drag2DHandle_ != Handle::None && draggedEntity_.has_value()
        && editorServices_->editScene().isAlive(*draggedEntity_))
    {
        if (dragDocument_ != editorServices_->documentId() || dragEpoch_ != editorServices_->editEpoch())
        {
            cancel2DDrag();
            event->accept();
            return;
        }
        auto& scene = editorServices_->editScene();
        auto t = drag2DBefore_;
        const glm::vec2 world = screenToWorld(event->position());

        if (drag2DHandle_ == Handle::MoveX || drag2DHandle_ == Handle::MoveY
            || drag2DHandle_ == Handle::MoveBoth || drag2DHandle_ == Handle::MovePlaneXY)
        {
            glm::vec2 worldDelta = world - dragStartWorld_;
            if (drag2DHandle_ == Handle::MoveX)
                worldDelta.y = 0.0F;
            else if (drag2DHandle_ == Handle::MoveY)
                worldDelta.x = 0.0F;

            glm::vec2 localDelta = worldDelta;
            if (t.parent.has_value())
            {
                const Arc::Scene::Entity parent{*t.parent};
                const glm::vec4 converted = glm::inverse(scene.worldTransform(parent))
                    * glm::vec4(worldDelta, 0.0F, 0.0F);
                localDelta = {converted.x, converted.y};
            }
            t.translation = drag2DBefore_.translation + glm::vec3(localDelta, 0.0F);
        }
        else if (drag2DHandle_ == Handle::RotateZ)
        {
            const glm::vec2 rel = world - drag2DOrigin_;
            if (glm::length(rel) > 1e-5F)
            {
                constexpr float kPi = 3.14159265359F;
                constexpr float kTwoPi = 6.28318530718F;
                float rawAngle = std::atan2(rel.y, rel.x) - drag2DStartAngle_;
                while (rawAngle > kPi) rawAngle -= kTwoPi;
                while (rawAngle < -kPi) rawAngle += kTwoPi;
                float step = rawAngle - drag2DPrevAngle_;
                while (step > kPi) step -= kTwoPi;
                while (step < -kPi) step += kTwoPi;
                drag2DAccumAngle_ += step;
                drag2DPrevAngle_ = rawAngle;

                float deltaAngle = drag2DAccumAngle_;
                if (event->modifiers().testFlag(Qt::ShiftModifier))
                    deltaAngle *= 0.25F;
                if (levelOptions_.angle > 0.0F)
                {
                    const float stepRad = glm::radians(levelOptions_.angle);
                    deltaAngle = std::round(deltaAngle / stepRad) * stepRad;
                }
                renderContext_->setGizmo2DState(
                    static_cast<int>(hover2DHandle_),
                    static_cast<int>(drag2DHandle_),
                    drag2DStartAngle_,
                    deltaAngle);
                t.rotation = glm::normalize(drag2DBefore_.rotation * glm::angleAxis(deltaAngle, glm::vec3(0.0F, 0.0F, 1.0F)));
            }
        }
        else if (drag2DHandle_ == Handle::ScaleX || drag2DHandle_ == Handle::ScaleY
            || drag2DHandle_ == Handle::ScaleUniform || drag2DHandle_ == Handle::ScalePlaneXY)
        {
            const float unit = std::max(0.05F, renderContext_->sceneCameraHeight() * 0.10F);
            const glm::vec2 worldDelta = world - dragStartWorld_;
            if (drag2DHandle_ == Handle::ScaleX)
            {
                const float proj = glm::dot(worldDelta, drag2DAxisX_);
                const float factor = std::exp(std::clamp(proj / unit, -4.0F, 4.0F));
                t.scale.x = std::max(0.001F, drag2DBefore_.scale.x * factor);
            }
            else if (drag2DHandle_ == Handle::ScaleY)
            {
                const float proj = glm::dot(worldDelta, drag2DAxisY_);
                const float factor = std::exp(std::clamp(proj / unit, -4.0F, 4.0F));
                t.scale.y = std::max(0.001F, drag2DBefore_.scale.y * factor);
            }
            else
            {
                const QPointF pxDelta = event->position() - drag2DStartScreen_;
                const float amount = static_cast<float>(pxDelta.x() - pxDelta.y()) * 0.01F;
                const float factor = std::exp(std::clamp(amount, -4.0F, 4.0F));
                t.scale.x = std::max(0.001F, drag2DBefore_.scale.x * factor);
                t.scale.y = std::max(0.001F, drag2DBefore_.scale.y * factor);
            }
        }

        static_cast<void>(scene.setTransform(*draggedEntity_, t));
        emit liveTransformChanged();
        event->accept();
        return;
    }
    // Live 2D Gizmo or 2D/Character Collider handle hover picking when idle
    if (editorServices_->isEditing())
    {
        if (renderContext_->colliderEditMode()
            && editorServices_->selectedEntities().size() == 1
            && canUseCollider())
        {
            const auto selected = *editorServices_->selectedEntity();
            const auto& scene = editorServices_->editScene();
            const auto editTarget = renderContext_->colliderEditTarget();
            int newHovered = -1;
            if (scene.isAlive(selected))
            {
                const auto m2d = ortho2DMatrices();
                const glm::mat4 vp2d = m2d.projection * m2d.view;
                const glm::vec2 px(static_cast<float>(event->position().x()), static_cast<float>(event->position().y()));
                if (editTarget == Arc::Editor::ColliderEditTarget::BoxCollider2D
                    && scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(selected))
                {
                    std::string err;
                    const auto handles = Arc::Editor::PlatformColliderEditHandles::buildBoxCollider2DHandles(
                        scene.worldTransform(selected),
                        scene.getComponent<Arc::Scene::BoxCollider2DComponent>(selected),
                        renderContext_->sceneCameraHeight(),
                        err);
                    if (const auto hit = Arc::Editor::PlatformColliderEditHandles::pickHandle(
                            handles, px, vp2d, static_cast<float>(std::max(1, width())), static_cast<float>(std::max(1, height()))))
                        newHovered = hit->id;
                }
                else if (editTarget == Arc::Editor::ColliderEditTarget::CharacterController
                    && scene.hasComponent<Arc::Scene::CharacterControllerComponent>(selected))
                {
                    const auto& cc = scene.getComponent<Arc::Scene::CharacterControllerComponent>(selected);
                    const glm::vec3 anchor = scene.getComponent<Arc::Scene::TransformComponent>(selected).translation;
                    const auto handles = Arc::Editor::PlatformColliderEditHandles::buildCharacterControllerHandles(
                        anchor, cc, glm::vec3(renderContext_->sceneCameraCenter(), 10.0F), renderContext_->sceneCameraHeight(), true);
                    if (const auto hit = Arc::Editor::PlatformColliderEditHandles::pickHandle(
                            handles, px, vp2d, static_cast<float>(std::max(1, width())), static_cast<float>(std::max(1, height()))))
                        newHovered = hit->id;
                }
            }
            if (newHovered != colliderHoveredHandleId_)
            {
                colliderHoveredHandleId_ = newHovered;
                renderContext_->setColliderEditHandleState(colliderHoveredHandleId_, -1, false);
            }
        }
        else
        {
            Handle newHover = Handle::None;
            if (const auto selected = editorServices_->selectedEntity();
                selected && canUseTransform())
            {
                const glm::mat4 selectedTransform = editorServices_->editScene().worldTransform(*selected);
                const auto geom = Arc::Editor::TransformGizmo2D::makeGeometry(
                    selectedTransform, renderContext_->sceneCameraHeight());
                newHover = Arc::Editor::TransformGizmo2D::hitTest(geom, spatialTool_, screenToWorld(event->position()));
            }
            if (newHover != hover2DHandle_)
            {
                hover2DHandle_ = newHover;
                renderContext_->setGizmo2DState(static_cast<int>(hover2DHandle_), 0);
                renderContext_->setGizmoHoveredPart(
                    spatialTool_ == 0 ? Arc::Editor::TransformGizmo2D::toGizmoPart2DMove(hover2DHandle_) : -1);
            }
        }
    }
    QWidget::mouseMoveEvent(event);
}
catch (const std::logic_error& error)
{
    finishSpatialDrag(false);
    cancel2DDrag();
    qWarning("Scene Gizmo hierarchy query failed: %s", error.what());
    event->accept();
}

void BgfxViewport::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::RightButton && candidatePress_)
    {
        const auto press = *candidatePress_;
        candidatePress_.reset();
        if (navigationActive() && event->position() == press)
        {
            spatialNavMode_ = SpatialNavMode::None;
            spatialNavButton_ = Qt::NoButton;
            panning_ = false;
            unsetCursor();
            showCandidates(press);
            event->accept();
            return;
        }
    }
    if (cancelFilteredDrag()) { event->accept(); return; }
    if (spatialNavMode_ != SpatialNavMode::None && event->button() == spatialNavButton_)
    {
        spatialNavMode_ = SpatialNavMode::None;
        spatialNavButton_ = Qt::NoButton;
        unsetCursor();
        event->accept();
        return;
    }
    if (colliderHandleDrag_ && event->button() == Qt::LeftButton)
    {
        finishColliderHandleDrag(true);
        event->accept();
        return;
    }
    if(role_==EditorViewportRole::Scene && event->button()==Qt::LeftButton) {
        if(levelPointer_&&levelPointer_(2,event->position())){event->accept();return;}
        if(marqueeStart_) {
            if(!editorServices_->isEditing()||renderContext_->selectionRectangleEpoch!=editorServices_->editEpoch()){cancelMarquee();event->accept();return;}
            const auto rectangle=QRectF(*marqueeStart_,event->position()).normalized().intersected(QRectF(rect()));cancelMarquee();
            auto selected=event->modifiers().testFlag(Qt::ControlModifier)?editorServices_->selectedEntities():std::vector<Arc::Scene::Entity>{};
            const auto projectWorldPoint = [&](const glm::vec3 p) -> std::optional<glm::vec3> {
                if (renderContext_->spatialEditing())
                    return Arc::Scene::worldToScreen(spatialMatrices(), spatialMetrics(), p);
                const auto center = renderContext_->sceneCameraCenter();
                const auto h = renderContext_->sceneCameraHeight();
                const auto w = h * width() / std::max(1, height());
                return glm::vec3(
                    (p.x - center.x) / w * width() + width() * 0.5F,
                    height() * 0.5F - (p.y - center.y) / h * height(),
                    0.5F);
            };
            const auto& scene = editorServices_->editScene();
            const auto filter = renderContext_->sceneFilter();
            const auto icons = sceneIconLayout(*renderContext_,*editorServices_,spatialMetrics());
            const auto iconHits = Arc::Scene::editorIconsInRect(icons,{float(rectangle.x()),float(rectangle.y()),
                                                                    float(rectangle.width()),float(rectangle.height())});
            std::set<Arc::Core::Uuid> included;
            for (auto e : selected) included.insert(e.id);
            for (auto e : iconHits)
                if (scene.isAlive(e) && included.insert(e.id).second) selected.push_back(e);
            for(auto e : scene.borrowEntities()) {
                if (included.contains(e.id) || (filter && !filter->pickable(e.id))) continue;
                if (scene.hasComponent<Arc::Scene::MeshRendererComponent>(e))
                {
                    const auto& mesh = scene.getComponent<Arc::Scene::MeshRendererComponent>(e);
                    if (!mesh.enabled)
                        continue;
                    const auto snapshot = renderContext_->submittedMeshBounds(viewportId_, e.id);
                    if (!snapshot || !renderContext_->meshSnapshotMatches(*snapshot, mesh.meshAsset))
                        continue;
                    const glm::vec3 mn = snapshot->localBounds.minimum;
                    const glm::vec3 mx = snapshot->localBounds.maximum;
                    double minX = std::numeric_limits<double>::max();
                    double minY = std::numeric_limits<double>::max();
                    double maxX = std::numeric_limits<double>::lowest();
                    double maxY = std::numeric_limits<double>::lowest();
                    bool anyVisible = false;
                    for (int corner = 0; corner < 8; ++corner)
                    {
                        const glm::vec3 wp = glm::vec3(snapshot->meshToWorld * glm::vec4(
                            (corner & 1) ? mx.x : mn.x,
                            (corner & 2) ? mx.y : mn.y,
                            (corner & 4) ? mx.z : mn.z,
                            1.0F));
                        if (const auto sp = projectWorldPoint(wp); sp && sp->z >= 0.0F && sp->z <= 1.0F)
                        {
                            minX = std::min(minX, static_cast<double>(sp->x));
                            minY = std::min(minY, static_cast<double>(sp->y));
                            maxX = std::max(maxX, static_cast<double>(sp->x));
                            maxY = std::max(maxY, static_cast<double>(sp->y));
                            anyVisible = true;
                        }
                    }
                    if (anyVisible && rectangle.intersects(QRectF(QPointF(minX, minY), QPointF(maxX, maxY)).normalized()))
                        selected.push_back(e);
                    continue;
                }
                if (!scene.hasComponent<Arc::Scene::SpriteComponent>(e)) continue;
                const auto p = glm::vec3(scene.worldTransform(e)[3]);
                const auto screen = projectWorldPoint(p);
                if(screen&&screen->z>=0&&screen->z<=1&&rectangle.contains(QPointF(screen->x,screen->y))) selected.push_back(e);
            }
            static_cast<void>(editorServices_->selectEntities(std::move(selected)));event->accept();return;
        }
    }
    if (jointGizmoDrag_ && event->button() == Qt::LeftButton)
    {
        const auto ref = jointDragRef_;
        jointGizmoDrag_ = false;
        jointDragRotStartVec_.reset();
        jointDragRotPrev_ = 0.0F;
        jointDragRotAccum_ = 0.0F;
        if (renderContext_)
        {
            renderContext_->setGizmoActivePart(-1);
            renderContext_->setGizmoDragFeedback(std::nullopt, std::nullopt);
        }
        if (previewJointDragEndHandler_)
            previewJointDragEndHandler_(ref.owner, ref.skeleton, ref.node, true);
        event->accept();
        return;
    }
    // A click on a handle over a mesh can continue picking. A drag still owns the gesture.
    if (event->button() == Qt::LeftButton && event->modifiers() == Qt::NoModifier
        && ((spatialDrag_ && event->position() == spatialMouseStart_)
            || (draggedEntity_ && !spatialDrag_ && event->position() == drag2DStartScreen_))
        && !handleMoved_ && dragDocument_ == editorServices_->documentId()
        && dragEpoch_ == editorServices_->editEpoch() && editorServices_->selectedEntities().size() == 1
        && !candidates(event->position(), false).empty())
    {
        finishSpatialDrag(false);
        cancel2DDrag();
        selectAt(event);
        return;
    }
    if(spatialDrag_ && event->button()==Qt::LeftButton){finishSpatialDrag(true);event->accept();return;}
    if (role_ == EditorViewportRole::Game && editorServices_ != nullptr)
    {
        editorServices_->handleGameInput(Arc::Runtime::MouseButtonReleasedEvent{gameButton(event->button())});
        event->accept();
        return;
    }
    if ((event->button() == Qt::RightButton || event->button() == Qt::MiddleButton) && panning_)
    {
        panning_ = false;
        unsetCursor();
        event->accept();
        return;
    }

    using Handle = Arc::Editor::TransformGizmo2D::Handle;
    if (event->button() == Qt::LeftButton && drag2DHandle_ != Handle::None
        && draggedEntity_.has_value() && editorServices_ != nullptr
        && editorServices_->editScene().isAlive(*draggedEntity_))
    {
        const Handle completedHandle = drag2DHandle_;
        const Arc::Scene::Entity target = *draggedEntity_;
        drag2DHandle_ = Handle::None;
        draggedEntity_.reset();
        drag2DPrevAngle_ = 0.0F;
        drag2DAccumAngle_ = 0.0F;
        renderContext_->setGizmo2DState(static_cast<int>(hover2DHandle_), 0);
        renderContext_->setGizmoActivePart(-1);

        if (dragDocument_ != editorServices_->documentId() || dragEpoch_ != editorServices_->editEpoch())
        {
            event->accept();
            return;
        }

        auto& scene = editorServices_->editScene();
        const Arc::Scene::TransformComponent after = scene.getComponent<Arc::Scene::TransformComponent>(target);
        static_cast<void>(scene.setTransform(target, drag2DBefore_));

        const bool changed = after.translation != drag2DBefore_.translation
            || after.rotation != drag2DBefore_.rotation
            || after.scale != drag2DBefore_.scale;
        if (changed)
        {
            const bool isMove = completedHandle == Handle::MoveX
                || completedHandle == Handle::MoveY
                || completedHandle == Handle::MoveBoth
                || completedHandle == Handle::MovePlaneXY;
            const auto parent = drag2DBefore_.parent
                ? scene.worldTransform({*drag2DBefore_.parent})
                : glm::mat4(1);
            const glm::vec3 worldMoveDelta = glm::vec3(parent * glm::vec4(after.translation - drag2DBefore_.translation, 0.0F));

            if (useSingleEntityTransformCommand())
            {
                const bool ok = editorServices_->executeCommand(
                    std::make_unique<Arc::Editor::SetTransformCommand>(target, drag2DBefore_, after));
                if (ok && isMove && levelMove_)
                    levelMove_(worldMoveDelta);
            }
            else
            {
                auto options = levelOptions_;
                if (isMove)
                {
                    options.translation = worldMoveDelta;
                    if (options.local)
                        options.translation = glm::inverse(scene.worldTransformComponents(target).rotation) * options.translation;
                }
                else if (completedHandle == Handle::RotateZ)
                {
                    options.eulerDegrees = glm::degrees(glm::eulerAngles(glm::inverse(drag2DBefore_.rotation) * after.rotation));
                }
                else
                {
                    options.local = true;
                    options.scale = after.scale / drag2DBefore_.scale;
                }
                const auto selected = editorServices_->selectedEntities();
                std::string error;
                const bool ok = Arc::Editor::executeLevelEdit(
                    *editorServices_,
                    isMove ? "Move Selection" : "Transform Selection",
                    [&](auto& s, auto&, auto& reason) {
                        return Arc::Editor::transformSelection(s, selected, options, reason);
                    },
                    error);
                if (ok && isMove && levelMove_)
                    levelMove_(worldMoveDelta);
                if (!ok)
                    setToolTip(QString::fromStdString(error));
            }
        }
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void BgfxViewport::leaveEvent(QEvent* event)
{
    if (!spatialDrag_ && !colliderHandleDrag_
        && drag2DHandle_ == Arc::Editor::TransformGizmo2D::Handle::None)
    {
        clearHoverStates();
    }
    QWidget::leaveEvent(event);
}

void BgfxViewport::wheelEvent(QWheelEvent* event)
{
    if (role_ == EditorViewportRole::Game && editorServices_ != nullptr && hasFocus())
    {
        editorServices_->handleGameInput(Arc::Runtime::MouseWheelEvent{
            static_cast<float>(event->angleDelta().x()) / 120.0F,
            static_cast<float>(event->angleDelta().y()) / 120.0F});
        event->accept();
        return;
    }
    if (role_ == EditorViewportRole::Scene && renderContext_->spatialEditing())
    {
        renderContext_->zoomSpatial(static_cast<float>(event->angleDelta().y()) / 120.0F);
        event->accept();
        return;
    }
    if (role_ == EditorViewportRole::Scene)
    {
        const float steps = static_cast<float>(event->angleDelta().y()) / 120.0F;
        renderContext_->setSceneCamera(
            renderContext_->sceneCameraCenter(),
            renderContext_->sceneCameraHeight() * std::pow(0.85F, steps));
        event->accept();
        return;
    }
    QWidget::wheelEvent(event);
}

void BgfxViewport::keyPressEvent(QKeyEvent* event)
{
    if(role_==EditorViewportRole::Scene&&event->key()==Qt::Key_Escape) {
        if(levelPointer_)levelPointer_(3,{});
        cancelMarquee();
        cancelColliderHandleDrag();
        cancel2DDrag();
    }
    if(role_==EditorViewportRole::Scene && renderContext_->spatialEditing()) {
        if(event->key()==Qt::Key_Escape){cancelJointGizmoDrag();cancelColliderHandleDrag();finishSpatialDrag(false);event->accept();return;}
        if (event->modifiers().testFlag(Qt::KeypadModifier))
        {
            if (event->key() == Qt::Key_1) { renderContext_->setSpatialViewPreset(SpatialViewPreset::Front); event->accept(); return; }
            if (event->key() == Qt::Key_3) { renderContext_->setSpatialViewPreset(SpatialViewPreset::Right); event->accept(); return; }
            if (event->key() == Qt::Key_7) { renderContext_->setSpatialViewPreset(SpatialViewPreset::Top); event->accept(); return; }
            if (event->key() == Qt::Key_5) { renderContext_->toggleSpatialOrthographic(); event->accept(); return; }
        }
        switch(event->key()) {
            case Qt::Key_F: static_cast<void>(focusSelection()); break;
            case Qt::Key_W: setSpatialTool(0,-1); break;
            case Qt::Key_E: setSpatialTool(1,-1); break;
            case Qt::Key_R: setSpatialTool(2,-1); break;
            case Qt::Key_X:
                if (editorServices_ && editorServices_->isEditing() && !spatialDrag_ && !colliderHandleDrag_)
                    setGizmoLocal(!isGizmoLocal());
                break;
            case Qt::Key_Y: setSpatialTool(-1,1); break;
            case Qt::Key_Z: setSpatialTool(-1,2); break;
            default: QWidget::keyPressEvent(event); return;
        }
        event->accept();return;
    }
    if(role_==EditorViewportRole::Scene && !renderContext_->spatialEditing() && editorServices_ && editorServices_->isEditing()) {
        if(event->key()==Qt::Key_W){setSpatialTool(0,-1);event->accept();return;}
        if(event->key()==Qt::Key_E){setSpatialTool(1,-1);event->accept();return;}
        if(event->key()==Qt::Key_R){setSpatialTool(2,-1);event->accept();return;}
    }
    if(role_==EditorViewportRole::Scene&&event->key()==Qt::Key_F&&focusSelection()){event->accept();return;}
    if (role_ == EditorViewportRole::Game && editorServices_ != nullptr)
    {
        editorServices_->handleGameInput(Arc::Runtime::KeyPressedEvent{gameKey(event->key()), event->isAutoRepeat()});
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void BgfxViewport::keyReleaseEvent(QKeyEvent* event)
{
    if (role_ == EditorViewportRole::Game && editorServices_ != nullptr)
    {
        if (!event->isAutoRepeat())
            editorServices_->handleGameInput(Arc::Runtime::KeyReleasedEvent{gameKey(event->key())});
        event->accept();
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void BgfxViewport::attachRendererView()
{
    if (isRendererReady() || !renderContext_->isInitialized() || !isVisible())
    {
        return;
    }

    const QSize physicalSize = pixelSize();
    if (role_ == EditorViewportRole::Scene)
        renderContext_->setScenePixelRatio(static_cast<float>(scaleFactor()));
    viewportId_ = renderContext_->attach(
        reinterpret_cast<void*>(winId()),
        physicalSize,
        role_);
    attachedWindowId_ = isRendererReady() ? winId() : 0;
    emit rendererStateChanged(isRendererReady());
}

void BgfxViewport::reattachRendererView()
{
    if (reattachPending_)
    {
        return;
    }

    reattachPending_ = true;
    renderContext_->detach(viewportId_);
    viewportId_ = Arc::Rendering::invalidViewportId;
    attachedWindowId_ = 0;
    emit rendererStateChanged(false);
    QTimer::singleShot(0, this, [this]() {
        reattachPending_ = false;
        attachRendererView();
    });
}

void BgfxViewport::updateBackbuffer()
{
    const QSize physicalSize = pixelSize();
    if (isRendererReady() && physicalSize.isValid())
    {
        renderContext_->resize(viewportId_, physicalSize);
    }
    publishMetrics();
}

void BgfxViewport::publishMetrics()
{
    const QSize logicalSize = size();
    const QSize physicalSize = pixelSize();
    const qreal scale = scaleFactor();
    if (role_ == EditorViewportRole::Scene)
        renderContext_->setScenePixelRatio(static_cast<float>(scale));
    if (logicalSize == lastLogicalSize_
        && physicalSize == lastPixelSize_
        && std::abs(scale - lastScaleFactor_) < 0.001)
    {
        return;
    }

    lastLogicalSize_ = logicalSize;
    lastPixelSize_ = physicalSize;
    lastScaleFactor_ = scale;
    emit metricsChanged(logicalSize, physicalSize, scale);
}

Arc::Scene::CameraMatrices BgfxViewport::ortho2DMatrices() const
{
    Arc::Scene::CameraComponent camera;
    camera.orthographicHeight = renderContext_->sceneCameraHeight();
    const auto center = renderContext_->sceneCameraCenter();
    glm::mat4 world(1.0F);
    world[3] = glm::vec4(center, 0.0F, 1.0F);
    const float ratio = static_cast<float>(scaleFactor());
    const Arc::Scene::ViewportMetrics metrics{
        static_cast<float>(std::max(1, width())) * ratio,
        static_cast<float>(std::max(1, height())) * ratio,
        ratio};
    return Arc::Scene::cameraMatrices(camera, world, metrics, false);
}

glm::vec2 BgfxViewport::screenToWorld(const QPointF position) const
{
    Arc::Scene::CameraComponent camera;
    camera.orthographicHeight=renderContext_->sceneCameraHeight();
    const auto center=renderContext_->sceneCameraCenter();
    glm::mat4 world(1); world[3]=glm::vec4(center,0,1);
    // Preserve the legacy logical-pixel grid for 2D Gizmo transactions. Qt rounds
    // backing extents independently; applying that rounding here shifts exact drags.
    const float ratio=static_cast<float>(scaleFactor());
    const Arc::Scene::ViewportMetrics metrics{static_cast<float>(std::max(1,width()))*ratio,
        static_cast<float>(std::max(1,height()))*ratio,ratio};
    const auto matrices=Arc::Scene::cameraMatrices(camera,world,metrics,false);
    const auto ray=Arc::Scene::screenToWorldRay(matrices,metrics,{static_cast<float>(position.x()),static_cast<float>(position.y())});
    if(!ray || std::abs(ray->direction.z)<1e-7F) return center;
    return glm::vec2(ray->origin-ray->direction*(ray->origin.z/ray->direction.z));
}

void BgfxViewport::dragEnterEvent(QDragEnterEvent* event)
{
    if(role_==EditorViewportRole::Scene&&editorServices_&&editorServices_->isEditing()&&modelDropHandler_&&event->mimeData()->hasFormat("application/x-arc-asset-uuid"))event->acceptProposedAction();
}
void BgfxViewport::dragMoveEvent(QDragMoveEvent* event)
{
    if(editorServices_&&editorServices_->isEditing()&&modelDropHandler_&&event->mimeData()->hasFormat("application/x-arc-asset-uuid"))event->acceptProposedAction();
}
void BgfxViewport::dropEvent(QDropEvent* event)
{
    if(!editorServices_||!editorServices_->isEditing()||!modelDropHandler_)return;
    auto id=Arc::Core::Uuid::parse(event->mimeData()->data("application/x-arc-asset-uuid").toStdString());if(!id)return;
    glm::vec3 position(screenToWorld(event->position()),0);
    if(renderContext_->spatialEditing()) {
        auto ray=Arc::Scene::screenToWorldRay(spatialMatrices(),spatialMetrics(),{float(event->position().x()),float(event->position().y())});
        if(!ray)return;position=ray->origin+ray->direction*10.0F;
    }
    if(modelDropHandler_(*id,position))event->acceptProposedAction();
}
bool BgfxViewport::focusSelection()
{
    if(!editorServices_||!editorServices_->selectedEntity())return false;
    const auto& scene=editorServices_->editScene();const auto selected=*editorServices_->selectedEntity();
    Arc::Assets::ModelBounds total{glm::vec3(std::numeric_limits<float>::max()),glm::vec3(std::numeric_limits<float>::lowest())};bool found=false;
    for(auto entity:scene.borrowEntities()){
        if (!scene.isAlive(entity)) continue;
        auto cursor=entity;bool descendant=false;
        for(unsigned depth=0;depth<1024;++depth){if(cursor==selected){descendant=true;break;}auto parent=scene.getComponent<Arc::Scene::TransformComponent>(cursor).parent;if(!parent)break;cursor={*parent};}
        if(!descendant||!scene.hasComponent<Arc::Scene::MeshRendererComponent>(entity))continue;
        const auto& mesh = scene.getComponent<Arc::Scene::MeshRendererComponent>(entity);
        if (!mesh.enabled) continue;
        std::optional<Arc::Rendering::MeshBoundsSnapshot> snapshot = renderContext_->submittedMeshBounds(viewportId_, entity.id);
        if (snapshot && !renderContext_->meshSnapshotMatches(*snapshot, mesh.meshAsset))
            snapshot.reset();
        if (!snapshot && !renderContext_->hasSkinPoseOverride(entity.id))
            snapshot = renderContext_->referenceMeshBounds(mesh.meshAsset, scene.worldTransform(entity));
        if (snapshot)
        {
            total.minimum = glm::min(total.minimum, snapshot->worldBounds.minimum);
            total.maximum = glm::max(total.maximum, snapshot->worldBounds.maximum);
            found = true;
        }
    }
    if (!found)
    {
        glm::vec3 origin = glm::vec3(scene.worldTransform(selected)[3]);
        if (scene.hasComponent<Arc::Scene::Collider3DComponent>(selected))
        {
            const auto& col = scene.getComponent<Arc::Scene::Collider3DComponent>(selected);
            origin = glm::vec3(scene.worldTransform(selected) * glm::vec4(col.offset, 1.0F));
        }
        total = {origin - glm::vec3(0.5F), origin + glm::vec3(0.5F)};
    }
    cycle_ = {};
    finishSpatialDrag(false);renderContext_->focusBounds(total);return true;
}

#include "MaterialDocuments.inl"
#include "LightingSmoke.inl"

#include <nlohmann/json.hpp>
#include "SceneGridSmoke.inl"
