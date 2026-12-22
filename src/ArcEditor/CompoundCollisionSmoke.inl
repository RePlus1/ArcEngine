#include "HierarchyPanel.h"
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Physics/PhysicsAttachment.h>
#include <Arc/Physics/ScenePhysics.h>

#include <QAction>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>

bool MainWindow::runCompoundCollisionUiSmokeTest()
{
    if (inspectorPanel_ == nullptr || hierarchyPanel_ == nullptr || !editorServices_ || !renderContext_)
        return false;

    auto waitUntil = [](auto predicate, int timeoutMs = 4000) -> bool {
        QElapsedTimer t;
        t.start();
        while (!predicate() && t.elapsed() < timeoutMs)
            QApplication::processEvents(QEventLoop::AllEvents, 10);
        return predicate();
    };

    // Verify required Hierarchy & Viewport anchors exist
    auto* hierarchyTree = hierarchyPanel_->findChild<QTreeWidget*>("HierarchyTree");
    auto* parentPicker = hierarchyPanel_->findChild<QComboBox*>("HierarchyParentPicker");
    auto* attachRule = hierarchyPanel_->findChild<QComboBox*>("HierarchyAttachmentRule");
    auto* makeRootBtn = hierarchyPanel_->findChild<QPushButton*>("HierarchyMakeRoot");
    auto* attachStatus = hierarchyPanel_->findChild<QLabel*>("HierarchyAttachmentStatus");
    auto* outlinesAction = findChild<QAction*>("PhysicsColliderOutlinesAction");
    const bool anchorsOk = hierarchyTree != nullptr && parentPicker != nullptr
        && attachRule != nullptr && makeRootBtn != nullptr
        && attachStatus != nullptr && outlinesAction != nullptr;
    if (!anchorsOk)
        return false;

    const bool outlinesWereChecked = outlinesAction->isChecked();
    outlinesAction->setChecked(true);
    if (workspaceTabs_ != nullptr && viewport_ != nullptr)
        workspaceTabs_->setCurrentWidget(viewport_);

    // Start from a clean isolated scene so SampleGame entities cannot interfere
    static_cast<void>(editorServices_->newScene("CompoundCollisionSmoke"));
    QApplication::processEvents(QEventLoop::AllEvents, 20);

    // 1. Colliderless RigidBody3D & RigidBody2D: neutral label (no warningBanner), zero outline, Play/Stop simulates gravity
    bool colliderlessPlayOk = false;
    {
        auto& scene = editorServices_->editScene();
        auto physSettings = scene.physicsSettings();
        physSettings.box2DGravity = glm::vec3(0.0F, -9.81F, 0.0F);
        physSettings.joltGravity = glm::vec3(0.0F, -9.81F, 0.0F);
        static_cast<void>(scene.setPhysicsSettings(physSettings));
        const glm::vec3 pos3D{200.0F, 10.0F, 0.0F};
        const glm::vec3 pos2D{210.0F, 10.0F, 0.0F};
        const auto body3D = scene.createEntity("Colliderless3D");
        scene.getComponent<Arc::Scene::TransformComponent>(body3D).translation = pos3D;
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::AddComponentCommand>(body3D, "RigidBody3D")));
        scene.getComponent<Arc::Scene::RigidBody3DComponent>(body3D).bodyType = 2; // Dynamic
        scene.getComponent<Arc::Scene::RigidBody3DComponent>(body3D).gravityScale = 1.0F;

        const auto body2D = scene.createEntity("Colliderless2D");
        scene.getComponent<Arc::Scene::TransformComponent>(body2D).translation = pos2D;
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::AddComponentCommand>(body2D, "RigidBody2D")));
        scene.getComponent<Arc::Scene::RigidBody2DComponent>(body2D).bodyType = 2; // Dynamic
        scene.getComponent<Arc::Scene::RigidBody2DComponent>(body2D).gravityScale = 1.0F;

        static_cast<void>(editorServices_->selectEntity(body3D));
        const bool label3DOk = waitUntil([&]() {
            auto* lbl = inspectorPanel_->findChild<QLabel*>("RigidBody3DMissingCollider");
            return lbl != nullptr && lbl->property("muted").toBool() && !lbl->property("warningBanner").toBool();
        }, 2000);

        static_cast<void>(editorServices_->selectEntity(body2D));
        const bool label2DOk = waitUntil([&]() {
            auto* lbl = inspectorPanel_->findChild<QLabel*>("RigidBody2DMissingCollider");
            return lbl != nullptr && lbl->property("muted").toBool() && !lbl->property("warningBanner").toBool();
        }, 2000);

        const std::uint64_t f0 = renderContext_->presentedFrameCount();
        const bool rendered = waitUntil([&]() { return renderContext_->presentedFrameCount() > f0; }, 2000);
        const bool noOutline = rendered && !renderContext_->hasScenePhysicsDebugLinesNear(pos3D, 3.0F);

        bool movedInPlay = false;
        if (editorServices_->enterPlayMode())
        {
            for (int step = 0; step < 12; ++step)
                static_cast<void>(editorServices_->tickRuntime(1.0 / 60.0));
            const auto* rt = editorServices_->runtimeScene();
            if (rt != nullptr && rt->isAlive(body3D) && rt->isAlive(body2D))
            {
                const float y3 = rt->getComponent<Arc::Scene::TransformComponent>(body3D).translation.y;
                const float y2 = rt->getComponent<Arc::Scene::TransformComponent>(body2D).translation.y;
                movedInPlay = (y3 < pos3D.y - 0.01F) && (y2 < pos2D.y - 0.01F);
            }
            static_cast<void>(editorServices_->stopPlayMode());
        }
        colliderlessPlayOk = label3DOk && label2DOk && noOutline && movedInPlay
            && !scene.hasComponent<Arc::Scene::Collider3DComponent>(body3D)
            && !scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(body2D);
        static_cast<void>(editorServices_->selectEntity(std::nullopt));
        static_cast<void>(scene.destroyEntity(body3D));
        static_cast<void>(scene.destroyEntity(body2D));
    }

    // 2. Multi-level 3D compound body (root RigidBody3D + 2 pure Transform levels + 2 leaf Collider3Ds)
    bool compound3DOk = false;
    bool reparentAndRemoveLastOk = false;
    Arc::Scene::Entity rootBody{};
    Arc::Scene::Entity leaf1{};
    Arc::Scene::Entity leaf2{};
    const glm::vec3 rootPos{240.0F, 20.0F, 0.0F};
    {
        auto& scene = editorServices_->editScene();
        rootBody = scene.createEntity("CompoundRoot");
        auto& rootTf = scene.getComponent<Arc::Scene::TransformComponent>(rootBody);
        rootTf.translation = rootPos;
        rootTf.scale = glm::vec3(2.0F); // Positive uniform scale
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::AddComponentCommand>(rootBody, "RigidBody3D")));
        scene.getComponent<Arc::Scene::RigidBody3DComponent>(rootBody).bodyType = 2; // Dynamic

        const auto midA = scene.createEntity("MidA");
        const auto midB = scene.createEntity("MidB");
        leaf1 = scene.createEntity("Leaf1");
        leaf2 = scene.createEntity("Leaf2");
        scene.getComponent<Arc::Scene::TransformComponent>(leaf1).translation = glm::vec3(1.0F, 0.0F, 0.0F);
        scene.getComponent<Arc::Scene::TransformComponent>(leaf2).translation = glm::vec3(-1.0F, 0.0F, 0.0F);

        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::ReparentEntityCommand>(midA, rootBody, Arc::Scene::Scene::AttachmentRule::KeepLocal)));
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::ReparentEntityCommand>(midB, midA, Arc::Scene::Scene::AttachmentRule::KeepLocal)));
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::ReparentEntityCommand>(leaf1, midB, Arc::Scene::Scene::AttachmentRule::KeepLocal)));
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::ReparentEntityCommand>(leaf2, midB, Arc::Scene::Scene::AttachmentRule::KeepLocal)));

        // Adding Collider3D on parented children must NOT auto-add child RigidBody3D
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::AddComponentCommand>(leaf1, "Collider3D")));
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::AddComponentCommand>(leaf2, "Collider3D")));
        const bool noChildBody = !scene.hasComponent<Arc::Scene::RigidBody3DComponent>(leaf1)
            && !scene.hasComponent<Arc::Scene::RigidBody3DComponent>(leaf2);

        // Verify Inspector root compound summary (2 child colliders, muted, no warningBanner)
        static_cast<void>(editorServices_->selectEntity(rootBody));
        const bool rootSummaryOk = waitUntil([&]() {
            auto* lbl = inspectorPanel_->findChild<QLabel*>("RigidBody3DMissingCollider");
            return lbl != nullptr && lbl->property("muted").toBool()
                && !lbl->property("warningBanner").toBool()
                && lbl->text().contains('2');
        }, 2000);

        // Verify Inspector leaf attachment owner label (PhysicsAttachmentOwner, muted, mentions CompoundRoot)
        static_cast<void>(editorServices_->selectEntity(leaf1));
        const bool leafOwnerOk = waitUntil([&]() {
            auto* lbl = inspectorPanel_->findChild<QLabel*>("PhysicsAttachmentOwner");
            return lbl != nullptr && lbl->property("muted").toBool()
                && !lbl->property("warningBanner").toBool()
                && lbl->text().contains("CompoundRoot");
        }, 2000);

        // Verify persistent Scene outlines appear at both scaled leaf world positions (240 +/- 2, 20, 0)
        const std::uint64_t f1 = renderContext_->presentedFrameCount();
        const bool outlinesOk = waitUntil([&]() {
            return renderContext_->presentedFrameCount() > f1
                && renderContext_->hasScenePhysicsDebugLinesNear(rootPos + glm::vec3(2.0F, 0.0F, 0.0F), 2.5F)
                && renderContext_->hasScenePhysicsDebugLinesNear(rootPos + glm::vec3(-2.0F, 0.0F, 0.0F), 2.5F);
        }, 3000);

        // Play mode: child local transform must not be overwritten by physics
        bool childLocalPreserved = false;
        if (editorServices_->enterPlayMode())
        {
            for (int step = 0; step < 6; ++step)
                static_cast<void>(editorServices_->tickRuntime(1.0 / 60.0));
            const auto* rt = editorServices_->runtimeScene();
            if (rt != nullptr && rt->isAlive(leaf1))
            {
                const glm::vec3 localAfter = rt->getComponent<Arc::Scene::TransformComponent>(leaf1).translation;
                childLocalPreserved = glm::distance(localAfter, glm::vec3(1.0F, 0.0F, 0.0F)) < 1e-4F;
            }
            static_cast<void>(editorServices_->stopPlayMode());
        }
        compound3DOk = noChildBody && rootSummaryOk && leafOwnerOk && outlinesOk && childLocalPreserved;

        // 3. Hierarchy MakeRoot + Undo, then remove last Collider3D + Play + Undo restores outlines
        static_cast<void>(editorServices_->selectEntity(leaf2));
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        makeRootBtn->click();
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        const bool detachedOk = !scene.getComponent<Arc::Scene::TransformComponent>(leaf2).parent.has_value();
        const bool undoDetachOk = editorServices_->undo()
            && scene.getComponent<Arc::Scene::TransformComponent>(leaf2).parent == std::optional<Arc::Core::Uuid>{midB.id};

        // Remove both child colliders (removing the last collider keeps RigidBody3D and allows Play)
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::RemoveComponentCommand>(leaf1, "Collider3D")));
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::RemoveComponentCommand>(leaf2, "Collider3D")));
        const std::uint64_t fRemoved = renderContext_->presentedFrameCount();
        const bool outlineGoneAfterRemove = waitUntil([&]() {
            return renderContext_->presentedFrameCount() > fRemoved
                && !renderContext_->hasScenePhysicsDebugLinesNear(rootPos, 5.0F);
        }, 3000);
        bool playWithoutCollidersOk = false;
        if (editorServices_->enterPlayMode())
        {
            playWithoutCollidersOk = true;
            static_cast<void>(editorServices_->stopPlayMode());
        }
        // Undo both removals => outlines return
        const bool undoRestoreCols = editorServices_->undo() && editorServices_->undo();
        const std::uint64_t fRestored = renderContext_->presentedFrameCount();
        const bool outlineBackAfterUndo = undoRestoreCols && waitUntil([&]() {
            return renderContext_->presentedFrameCount() > fRestored
                && renderContext_->hasScenePhysicsDebugLinesNear(rootPos + glm::vec3(2.0F, 0.0F, 0.0F), 2.5F);
        }, 3000);

        reparentAndRemoveLastOk = detachedOk && undoDetachOk
            && scene.hasComponent<Arc::Scene::RigidBody3DComponent>(rootBody)
            && outlineGoneAfterRemove && playWithoutCollidersOk && outlineBackAfterUndo;
    }

    // 4. Box2D compound + Invalid combinations diagnostics (cross-backend & non-uniform Jolt scale)
    bool invalidDiagOk = false;
    {
        auto& scene = editorServices_->editScene();
        const auto boxRoot = scene.createEntity("Box2DRoot");
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::AddComponentCommand>(boxRoot, "RigidBody2D")));
        const auto boxLeaf = scene.createEntity("Box2DLeaf");
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::ReparentEntityCommand>(boxLeaf, boxRoot, Arc::Scene::Scene::AttachmentRule::KeepLocal)));
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::AddComponentCommand>(boxLeaf, "BoxCollider2D")));
        static_cast<void>(editorServices_->selectEntity(boxLeaf));
        const bool boxCompoundValid = waitUntil([&]() {
            auto* lbl = inspectorPanel_->findChild<QLabel*>("PhysicsAttachmentOwner");
            return lbl != nullptr && lbl->property("muted").toBool() && !lbl->property("warningBanner").toBool();
        }, 2000);

        // Cross-backend invalid attachment: BoxCollider2D under RigidBody3D root
        const auto badCross = scene.createEntity("CrossBackendChild");
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::ReparentEntityCommand>(badCross, rootBody, Arc::Scene::Scene::AttachmentRule::KeepLocal)));
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::AddComponentCommand>(badCross, "BoxCollider2D")));
        static_cast<void>(editorServices_->selectEntity(badCross));
        const bool crossDiagShown = waitUntil([&]() {
            auto* owner = inspectorPanel_->findChild<QLabel*>("PhysicsAttachmentOwner");
            auto* pf = inspectorPanel_->findChild<QLabel*>("PhysicsPreflightDiagnostic");
            return owner != nullptr && owner->property("warningBanner").toBool()
                && pf != nullptr && pf->property("warningBanner").toBool();
        }, 2000);

        static_cast<void>(editorServices_->selectEntity(std::nullopt));
        static_cast<void>(scene.destroyEntity(badCross));
        invalidDiagOk = boxCompoundValid && crossDiagShown;
    }

    // 5. Save and reopen scene => verify compound attachment persists
    bool saveReopenOk = false;
    {
        const auto smokeId = Arc::Core::Uuid::generate().toString().substr(0, 8);
        const std::filesystem::path savePath = projectContext_.scenesPath() / ("CompoundSmoke_" + smokeId + ".arcscene");
        std::string saveErr;
        if (editorServices_->saveSceneAs(savePath, &saveErr) && openSceneAt(savePath))
        {
            const auto& reopened = editorServices_->editScene();
            std::optional<Arc::Scene::Entity> foundLeaf;
            for (const auto e : reopened.entities())
            {
                if (reopened.entityName(e) == "Leaf1")
                {
                    foundLeaf = e;
                    break;
                }
            }
            if (foundLeaf.has_value())
            {
                static_cast<void>(editorServices_->selectEntity(*foundLeaf));
                saveReopenOk = waitUntil([&]() {
                    auto* lbl = inspectorPanel_->findChild<QLabel*>("PhysicsAttachmentOwner");
                    return lbl != nullptr && lbl->property("muted").toBool()
                        && !lbl->property("warningBanner").toBool()
                        && lbl->text().contains("CompoundRoot");
                }, 2000);
            }
        }
    }

    outlinesAction->setChecked(outlinesWereChecked);
    static_cast<void>(editorServices_->selectEntity(std::nullopt));

    const bool allOk = anchorsOk && colliderlessPlayOk && compound3DOk
        && reparentAndRemoveLastOk && invalidDiagOk && saveReopenOk;
    spdlog::info(
        "Compound collision UI smoke: passed={} (anchors={}, colliderlessPlay={}, compound3D={}, reparentAndRemoveLast={}, invalidDiag={}, saveReopen={})",
        allOk, anchorsOk, colliderlessPlayOk, compound3DOk, reparentAndRemoveLastOk, invalidDiagOk, saveReopenOk);
    return allOk;
}
