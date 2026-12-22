#include "BgfxViewport.h"
#include "EditorRenderContext.h"
#include "InspectorPanel.h"
#include "PlatformColliderEditHandles.h"

#include <Arc/Editor/SceneCommands.h>

#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>

#include <cmath>
#include <spdlog/spdlog.h>

bool MainWindow::runPlatformColliderUiSmokeTest()
{
    if (editorServices_ == nullptr || inspectorPanel_ == nullptr || viewport_ == nullptr || renderContext_ == nullptr)
        return false;

    // The skeleton smoke drives the viewport directly, leaving the menu unchecked.
    // Both handle fixtures below project their mouse coordinates in the 2D view.
    if (auto* action = findChild<QAction*>("SpatialEditingAction"))
        action->setChecked(false);
    if (renderContext_->spatialEditing())
        viewport_->setSpatialEditing(false);

    auto pump = []() {
        QApplication::processEvents();
        QApplication::processEvents();
    };

    auto hasEditor = [this](const char* objName) -> bool {
        return inspectorPanel_->findChild<QWidget*>(objName) != nullptr;
    };

    auto sendViewportDrag = [this, &pump](const QPointF startPos, const QPointF endPos, const bool pressEscape) {
        QMouseEvent press(QEvent::MouseButtonPress, startPos, viewport_->mapToGlobal(startPos),
            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(viewport_, &press);
        pump();
        QMouseEvent move(QEvent::MouseMove, endPos, viewport_->mapToGlobal(endPos),
            Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(viewport_, &move);
        pump();
        if (pressEscape)
        {
            QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QApplication::sendEvent(viewport_, &esc);
            pump();
        }
        QMouseEvent release(QEvent::MouseButtonRelease, endPos, viewport_->mapToGlobal(endPos),
            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(viewport_, &release);
        pump();
    };

    // Put a pickable, disabled light directly under the handle. A premature icon
    // pick would change the selection and prevent the original drag transaction.
    auto lightUnderHandle = [this](glm::vec3 at) {
        auto& scene = editorServices_->editScene();
        const auto lamp = scene.createEntity("Handle priority probe");
        scene.getComponent<Arc::Scene::TransformComponent>(lamp).translation = {at.x, at.y, 0};
        scene.addComponent<Arc::Scene::LightComponent>(lamp).enabled = false;
        return lamp;
    };
    // ===== 1. BoxCollider2D shape switching, property hiding, non-uniform warning & 2D handle drag =====
    bool box2dShapeUiOk = false;
    bool box2dDragUndoEscOk = false;
    {
        const auto ent = editorServices_->editScene().createEntity("SmokeBoxCollider2D");
        auto& col = editorServices_->editScene().addComponent<Arc::Scene::BoxCollider2DComponent>(ent);
        col.size = {2.0F, 1.5F};
        col.offset = {0.0F, 0.0F};
        col.shape = 0;
        col.radius = 0.6F;
        col.halfHeight = 0.5F;

        static_cast<void>(editorServices_->selectEntity(ent));
        renderContext_->setSceneCamera({0.0F, 0.0F}, 8.0F);
        pump();

        auto* editBtn = inspectorPanel_->findChild<QPushButton*>("BoxCollider2DEditHandles");
        auto* shapeCombo = inspectorPanel_->findChild<QComboBox*>("BoxCollider2D_shape");
        const bool boxFieldsOk = editBtn != nullptr && shapeCombo != nullptr && shapeCombo->count() == 3
            && hasEditor("BoxCollider2D_size")
            && !hasEditor("BoxCollider2D_radius")
            && !hasEditor("BoxCollider2D_halfHeight")
            && hasEditor("BoxCollider2D_offset");

        // Switch to Circle (1)
        bool circleFieldsOk = false;
        bool nonUniformWarnOk = false;
        if (shapeCombo != nullptr)
        {
            shapeCombo->setCurrentIndex(1);
            pump();
            const auto c1 = editorServices_->editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(ent);
            circleFieldsOk = c1.shape == 1
                && std::abs(c1.size.x - 2.0F) < 1e-4F
                && !hasEditor("BoxCollider2D_size")
                && hasEditor("BoxCollider2D_radius")
                && !hasEditor("BoxCollider2D_halfHeight")
                && hasEditor("BoxCollider2D_offset");

            // Non-uniform scale should reject round handles and show warning banner
            auto t = editorServices_->editScene().getComponent<Arc::Scene::TransformComponent>(ent);
            t.scale = {2.0F, 1.0F, 1.0F};
            static_cast<void>(editorServices_->editScene().setTransform(ent, t));
            inspectorPanel_->refreshAssets();
            pump();
            std::string geomErr;
            const auto badHandles = Arc::Editor::PlatformColliderEditHandles::buildBoxCollider2DHandles(
                editorServices_->editScene().worldTransform(ent), c1, renderContext_->sceneCameraHeight(), geomErr);
            nonUniformWarnOk = badHandles.empty() && !geomErr.empty()
                && inspectorPanel_->findChild<QLabel*>("BoxCollider2DGeometryError") != nullptr;

            t.scale = {1.0F, 1.0F, 1.0F};
            static_cast<void>(editorServices_->editScene().setTransform(ent, t));
            inspectorPanel_->refreshAssets();
            pump();
        }

        // Switch to Capsule (2)
        bool capsuleFieldsOk = false;
        if (auto* sc2 = inspectorPanel_->findChild<QComboBox*>("BoxCollider2D_shape"))
        {
            sc2->setCurrentIndex(2);
            pump();
            const auto& c2 = editorServices_->editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(ent);
            capsuleFieldsOk = c2.shape == 2
                && !hasEditor("BoxCollider2D_size")
                && hasEditor("BoxCollider2D_radius")
                && hasEditor("BoxCollider2D_halfHeight")
                && hasEditor("BoxCollider2D_offset");
        }

        // Switch back to Box (0) and test real handle drag + Undo/Redo + Esc cancel
        if (auto* sc0 = inspectorPanel_->findChild<QComboBox*>("BoxCollider2D_shape"))
        {
            sc0->setCurrentIndex(0);
            pump();
        }
        box2dShapeUiOk = boxFieldsOk && circleFieldsOk && nonUniformWarnOk && capsuleFieldsOk;

        if (auto* btn = inspectorPanel_->findChild<QPushButton*>("BoxCollider2DEditHandles"))
        {
            btn->setChecked(true);
            pump();
            const auto& cBefore = editorServices_->editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(ent);
            const glm::vec2 origSize = cBefore.size;
            const glm::vec2 origOffset = cBefore.offset;

            std::string err;
            const auto handles = Arc::Editor::PlatformColliderEditHandles::buildBoxCollider2DHandles(
                editorServices_->editScene().worldTransform(ent), cBefore, renderContext_->sceneCameraHeight(), err);
            const auto m2d = viewport_->ortho2DMatrices();
            const glm::mat4 vp2d = m2d.projection * m2d.view;
            std::optional<QPointF> startPt;
            glm::vec3 handlePosition{};
            for (const auto& h : handles)
            {
                if (h.kind == Arc::Editor::PlatformColliderEditHandles::HandleKind::BoxEdge && h.axis == 0 && h.sign > 0.0F)
                {
                    if (const auto sp = Arc::Editor::PlatformColliderEditHandles::projectPoint(
                            h.worldPos, vp2d, static_cast<float>(viewport_->width()), static_cast<float>(viewport_->height())))
                        startPt = QPointF(sp->x, sp->y);
                    handlePosition = h.worldPos;
                    break;
                }
            }
            if (startPt.has_value())
            {
                const auto lamp = lightUnderHandle(handlePosition);
                pump();
                const QPointF endPt(startPt->x() + 40.0, startPt->y());
                sendViewportDrag(*startPt, endPt, false);
                const auto cAfter = editorServices_->editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(ent);
                const bool dragMoved = cAfter.size.x > origSize.x + 0.05F && cAfter.offset.x > origOffset.x + 0.02F;

                const bool undone = editorServices_->undo();
                pump();
                const auto cUndone = editorServices_->editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(ent);
                const bool undoRestored = undone
                    && std::abs(cUndone.size.x - origSize.x) < 1e-4F
                    && std::abs(cUndone.offset.x - origOffset.x) < 1e-4F;

                const bool redone = editorServices_->redo();
                pump();
                const auto cRedone = editorServices_->editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(ent);
                const bool redoApplied = redone
                    && std::abs(cRedone.size.x - cAfter.size.x) < 1e-4F
                    && std::abs(cRedone.offset.x - cAfter.offset.x) < 1e-4F;

                // Esc cancel restores zero-write
                const std::size_t epochBeforeEsc = editorServices_->editEpoch();
                sendViewportDrag(endPt, QPointF(endPt.x() + 50.0, endPt.y()), true);
                const auto cAfterEsc = editorServices_->editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(ent);
                const bool escRestored = editorServices_->editEpoch() == epochBeforeEsc
                    && std::abs(cAfterEsc.size.x - cRedone.size.x) < 1e-4F;

                const bool retained = editorServices_->selectedEntity() == ent;
                static_cast<void>(editorServices_->editScene().destroyEntity(lamp));
                box2dDragUndoEscOk = retained && dragMoved && undoRestored && redoApplied && escRestored;
            }
            // Undo/redo may rebuild the card and destroy the original button.
            auto* current = inspectorPanel_->findChild<QPushButton*>("BoxCollider2DEditHandles");
            if (!current)
                return false;
            current->setChecked(false);
            pump();
        }
        static_cast<void>(editorServices_->editScene().destroyEntity(ent));
        pump();
    }

    // ===== 2. CharacterController shape switching (Capsule/Box) + upright handles + drag/Undo/Esc =====
    bool ccShapeUiOk = false;
    bool ccDragUndoEscOk = false;
    {
        const auto ent = editorServices_->editScene().createEntity("SmokeCharacterController");
        auto& cc = editorServices_->editScene().addComponent<Arc::Scene::CharacterControllerComponent>(ent);
        cc.shape = 0;
        cc.radius = 0.35F;
        cc.halfHeight = 0.6F;
        cc.offset = {0.0F, 0.2F, 0.0F};
        cc.size = {0.8F, 1.8F, 0.8F};
        // Rotate visual transform 45 deg to verify upright world Y-up handles ignore visual rotation
        auto tr = editorServices_->editScene().getComponent<Arc::Scene::TransformComponent>(ent);
        tr.rotation = glm::angleAxis(0.785398F, glm::vec3(0.0F, 0.0F, 1.0F));
        static_cast<void>(editorServices_->editScene().setTransform(ent, tr));

        static_cast<void>(editorServices_->selectEntity(ent));
        renderContext_->setSceneCamera({0.0F, 0.0F}, 8.0F);
        pump();

        auto* editBtn = inspectorPanel_->findChild<QPushButton*>("CharacterControllerEditHandles");
        auto* shapeCombo = inspectorPanel_->findChild<QComboBox*>("CharacterController_shape");
        const bool capsuleFieldsOk = editBtn != nullptr && shapeCombo != nullptr && shapeCombo->count() == 2
            && !hasEditor("CharacterController_size")
            && hasEditor("CharacterController_radius")
            && hasEditor("CharacterController_halfHeight")
            && hasEditor("CharacterController_offset");

        bool boxFieldsOk = false;
        if (shapeCombo != nullptr)
        {
            shapeCombo->setCurrentIndex(1);
            pump();
            const auto& cc1 = editorServices_->editScene().getComponent<Arc::Scene::CharacterControllerComponent>(ent);
            boxFieldsOk = cc1.shape == 1
                && hasEditor("CharacterController_size")
                && !hasEditor("CharacterController_radius")
                && !hasEditor("CharacterController_halfHeight")
                && hasEditor("CharacterController_offset");
        }
        ccShapeUiOk = capsuleFieldsOk && boxFieldsOk;

        if (auto* btn = inspectorPanel_->findChild<QPushButton*>("CharacterControllerEditHandles"))
        {
            btn->setChecked(true);
            pump();
            const auto& ccBefore = editorServices_->editScene().getComponent<Arc::Scene::CharacterControllerComponent>(ent);
            const glm::vec3 origSize = ccBefore.size;
            const glm::vec3 origOffset = ccBefore.offset;
            const glm::vec3 anchor = editorServices_->editScene().getComponent<Arc::Scene::TransformComponent>(ent).translation;
            const auto handles = Arc::Editor::PlatformColliderEditHandles::buildCharacterControllerHandles(
                anchor, ccBefore, glm::vec3(renderContext_->sceneCameraCenter(), 10.0F), renderContext_->sceneCameraHeight(), true);

            // Verify upright center includes characterPadding and ignores visual rotation
            const glm::vec3 expectedCenter = anchor + ccBefore.offset + glm::vec3(0.0F, Arc::Physics::characterPadding, 0.0F);
            bool uprightOk = !handles.empty() && glm::length(handles.front().worldOrigin - expectedCenter) < 1e-5F;

            const auto m2d = viewport_->ortho2DMatrices();
            const glm::mat4 vp2d = m2d.projection * m2d.view;
            std::optional<QPointF> startPt;
            glm::vec3 handlePosition{};
            for (const auto& h : handles)
            {
                if (h.kind == Arc::Editor::PlatformColliderEditHandles::HandleKind::BoxEdge && h.axis == 0 && h.sign > 0.0F)
                {
                    if (const auto sp = Arc::Editor::PlatformColliderEditHandles::projectPoint(
                            h.worldPos, vp2d, static_cast<float>(viewport_->width()), static_cast<float>(viewport_->height())))
                        startPt = QPointF(sp->x, sp->y);
                    handlePosition = h.worldPos;
                    break;
                }
            }
            if (startPt.has_value())
            {
                const auto lamp = lightUnderHandle(handlePosition);
                pump();
                const QPointF endPt(startPt->x() + 40.0, startPt->y());
                sendViewportDrag(*startPt, endPt, false);
                const auto ccAfter = editorServices_->editScene().getComponent<Arc::Scene::CharacterControllerComponent>(ent);
                const bool dragMoved = ccAfter.size.x > origSize.x + 0.05F && ccAfter.offset.x > origOffset.x + 0.02F;

                const bool undone = editorServices_->undo();
                pump();
                const auto ccUndone = editorServices_->editScene().getComponent<Arc::Scene::CharacterControllerComponent>(ent);
                const bool undoRestored = undone
                    && std::abs(ccUndone.size.x - origSize.x) < 1e-4F
                    && std::abs(ccUndone.offset.x - origOffset.x) < 1e-4F;

                const bool redone = editorServices_->redo();
                pump();
                const auto ccRedone = editorServices_->editScene().getComponent<Arc::Scene::CharacterControllerComponent>(ent);
                const bool redoApplied = redone
                    && std::abs(ccRedone.size.x - ccAfter.size.x) < 1e-4F
                    && std::abs(ccRedone.offset.x - ccAfter.offset.x) < 1e-4F;

                const std::size_t epochBeforeEsc = editorServices_->editEpoch();
                sendViewportDrag(endPt, QPointF(endPt.x() + 45.0, endPt.y()), true);
                const auto ccAfterEsc = editorServices_->editScene().getComponent<Arc::Scene::CharacterControllerComponent>(ent);
                const bool escRestored = editorServices_->editEpoch() == epochBeforeEsc
                    && std::abs(ccAfterEsc.size.x - ccRedone.size.x) < 1e-4F;

                const bool retained = editorServices_->selectedEntity() == ent;
                static_cast<void>(editorServices_->editScene().destroyEntity(lamp));
                ccDragUndoEscOk = retained && uprightOk && dragMoved && undoRestored && redoApplied && escRestored;
                if (!ccDragUndoEscOk)
                    spdlog::info("CC drag detail: upright={}, moved={}, undo={}, redo={}, esc={}, shape={}",
                        uprightOk, dragMoved, undoRestored, redoApplied, escRestored, ccAfter.shape);
            }
            else
            {
                spdlog::info("CC drag detail: startPt missing, handles={}, shape={}", handles.size(), ccBefore.shape);
            }
            auto* current = inspectorPanel_->findChild<QPushButton*>("CharacterControllerEditHandles");
            if (!current)
                return false;
            current->setChecked(false);
            pump();
        }
        static_cast<void>(editorServices_->editScene().destroyEntity(ent));
        pump();
    }

    const bool passed = box2dShapeUiOk && box2dDragUndoEscOk && ccShapeUiOk && ccDragUndoEscOk;
    spdlog::info(
        "Platform collider 9I UI smoke: passed={} (box2dShapeUi={}, box2dDragUndoEsc={}, ccShapeUi={}, ccDragUndoEsc={})",
        passed, box2dShapeUiOk, box2dDragUndoEscOk, ccShapeUiOk, ccDragUndoEscOk);
    return passed;
}
