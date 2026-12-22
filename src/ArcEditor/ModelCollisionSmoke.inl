#include "BgfxViewport.h"
#include "EditorRenderContext.h"
#include "InspectorPanel.h"
#include "ModelCollisionDialog.h"
#include <Arc/Core/AtomicFile.h>
#include <Arc/Editor/SceneCommands.h>
#include <spdlog/spdlog.h>

#include <QApplication>
#include <QByteArray>
#include <QComboBox>
#include <QElapsedTimer>
#include <QPlainTextEdit>
#include <QPushButton>

#include <cstring>

void MainWindow::openModelCollisionDialog(const Arc::Scene::Entity entity)
{
    if (projectClosing_ || !editorServices_ || !assetRegistry_
        || !editorServices_->isEditing()
        || !editorServices_->editScene().isAlive(entity))
    {
        return;
    }

    const auto session = projectContext_.sessionId();
    Arc::Editor::ModelCollisionDialog dialog(
        *editorServices_,
        projectContext_,
        *assetRegistry_,
        entity,
        [this, session]() {
            return !projectClosing_
                && editorServices_ != nullptr
                && editorServices_->isEditing()
                && projectContext_.sessionId() == session;
        },
        [this](const bool paused) {
            setAssetScanPaused(paused);
        },
        [this,id=entity.id](std::vector<Arc::Physics::DebugLine> lines) {
            if (renderContext_) {
                renderContext_->previewOwner=lines.empty()?Arc::Core::Uuid{}:id;
                renderContext_->previewCategory=Arc::Scene::ViewportHelper::Collider;
                renderContext_->levelPreview = std::move(lines);
            }
        },
        [this]() {
            if (renderContext_ && assetRegistry_)
            {
                renderContext_->setCollisionMeshProvider(Arc::Assets::collisionMeshProvider(
                    projectContext_.assetsPath(), projectContext_.cachePath(), projectContext_.root(), *assetRegistry_));
            }
            scanAssets();
            refreshEditorDiagnostics();
            if (inspectorPanel_ != nullptr)
                inspectorPanel_->refreshAssets();
            if (viewport_ != nullptr)
                viewport_->update();
        },
        this);

    dialog.exec();
    if (renderContext_)
        renderContext_->levelPreview.clear();
}

bool MainWindow::runModelCollisionUiSmokeTest()
{
    if (inspectorPanel_ == nullptr || !assetRegistry_ || !editorServices_)
        return false;

    auto waitUntil = [](auto predicate, int timeoutMs = 6000) -> bool {
        QElapsedTimer t;
        t.start();
        while (!predicate() && t.elapsed() < timeoutMs)
            QApplication::processEvents(QEventLoop::AllEvents, 10);
        return predicate();
    };

    // Build a valid self-contained glTF 2.0 model with 2 off-center cube primitives (16 vertices, 24 triangles)
    auto writeSmokeGltf = [](const std::filesystem::path& path) -> bool {
        const float verts[16][3] = {
            // Cube 0: x in [1,2], y in [0,1], z in [0,1]
            {1,0,0},{2,0,0},{2,1,0},{1,1,0},{1,0,1},{2,0,1},{2,1,1},{1,1,1},
            // Cube 1: x in [-2,-1], y in [0,1], z in [0,1]
            {-2,0,0},{-1,0,0},{-1,1,0},{-2,1,0},{-2,0,1},{-1,0,1},{-1,1,1},{-2,1,1},
        };
        const std::uint16_t idx0[36] = {
            0,2,1, 0,3,2,  4,5,6, 4,6,7,  0,1,5, 0,5,4,
            2,3,7, 2,7,6,  0,4,7, 0,7,3,  1,2,6, 1,6,5
        };
        const std::uint16_t idx1[36] = {
            8,10,9, 8,11,10,  12,13,14, 12,14,15,  8,9,13, 8,13,12,
            10,11,15, 10,15,14,  8,12,15, 8,15,11,  9,10,14, 9,14,13
        };
        QByteArray bin;
        bin.append(reinterpret_cast<const char*>(verts), sizeof(verts));
        bin.append(reinterpret_cast<const char*>(idx0), sizeof(idx0));
        bin.append(reinterpret_cast<const char*>(idx1), sizeof(idx1));
        const std::string b64 = bin.toBase64().toStdString();
        const int posBytes = static_cast<int>(sizeof(verts));
        const int idxBytes = static_cast<int>(sizeof(idx0));
        const std::string gltf =
            "{\n"
            "  \"asset\": {\"version\": \"2.0\"},\n"
            "  \"scene\": 0,\n"
            "  \"scenes\": [{\"nodes\": [0]}],\n"
            "  \"nodes\": [{\"name\": \"DualCube\", \"mesh\": 0}],\n"
            "  \"buffers\": [{\"byteLength\": " + std::to_string(bin.size()) + ", \"uri\": \"data:application/octet-stream;base64," + b64 + "\"}],\n"
            "  \"bufferViews\": [\n"
            "    {\"buffer\": 0, \"byteOffset\": 0, \"byteLength\": " + std::to_string(posBytes) + ", \"target\": 34962},\n"
            "    {\"buffer\": 0, \"byteOffset\": " + std::to_string(posBytes) + ", \"byteLength\": " + std::to_string(idxBytes) + ", \"target\": 34963},\n"
            "    {\"buffer\": 0, \"byteOffset\": " + std::to_string(posBytes + idxBytes) + ", \"byteLength\": " + std::to_string(idxBytes) + ", \"target\": 34963}\n"
            "  ],\n"
            "  \"accessors\": [\n"
            "    {\"bufferView\": 0, \"componentType\": 5126, \"count\": 16, \"type\": \"VEC3\", \"min\": [-2,0,0], \"max\": [2,1,1]},\n"
            "    {\"bufferView\": 1, \"componentType\": 5123, \"count\": 36, \"type\": \"SCALAR\"},\n"
            "    {\"bufferView\": 2, \"componentType\": 5123, \"count\": 36, \"type\": \"SCALAR\"}\n"
            "  ],\n"
            "  \"meshes\": [{\"name\": \"DualCubeMesh\", \"primitives\": [\n"
            "    {\"attributes\": {\"POSITION\": 0}, \"indices\": 1},\n"
            "    {\"attributes\": {\"POSITION\": 0}, \"indices\": 2}\n"
            "  ]}]\n"
            "}\n";
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        return Arc::Core::writeTextFileAtomic(path, gltf);
    };

    const auto smokeId = Arc::Core::Uuid::generate().toString().substr(0, 8);
    const std::filesystem::path modelRel = std::filesystem::path("Models") / ("CollisionSmoke_" + smokeId + ".gltf");
    const std::filesystem::path modelAbs = projectContext_.assetsPath() / modelRel;
    if (!writeSmokeGltf(modelAbs))
        return false;

    scanAssets();
    const bool modelReady = waitUntil([&]() {
        processCompletedAssetImports();
        const auto* rec = assetRegistry_->find(modelRel);
        return rec != nullptr && rec->status == Arc::Assets::AssetImportStatus::Ready && !rec->cachePath.empty();
    }, 8000);
    if (!modelReady)
        return false;

    const auto* modelRec = assetRegistry_->find(modelRel);
    std::string loadErr;
    const auto loadedModel = Arc::Assets::loadModel(projectContext_.cachePath() / modelRec->cachePath, loadErr);
    if (!loadedModel.has_value() || loadedModel->meshes.empty())
        return false;
    const Arc::Core::Uuid meshUuid = loadedModel->meshes.front().id;

    // Create a clean root entity at an isolated world position with MeshRenderer and no Collider3D
    const glm::vec3 targetPos{120.0F, 45.0F, -80.0F};
    auto& scene = editorServices_->editScene();
    const auto target = scene.createEntity("ModelCollisionSmokeEntity");
    scene.getComponent<Arc::Scene::TransformComponent>(target).translation = targetPos;
    auto& mr = scene.addComponent<Arc::Scene::MeshRendererComponent>(target);
    mr.meshAsset = meshUuid;
    static_cast<void>(editorServices_->selectEntity(target));
    QApplication::processEvents(QEventLoop::AllEvents, 30);

    // 1. Inspector anchor (Collider3DGenerateFromModel) only inside Collider3D card & Edit/Play gating
    auto findGenerateBtn = [this]() -> QPushButton* {
        const auto buttons = inspectorPanel_->findChildren<QPushButton*>("Collider3DGenerateFromModel");
        return buttons.size() == 1 ? buttons.front() : nullptr;
    };
    const bool hiddenWithoutCollider = waitUntil([this]() {
        return inspectorPanel_->findChildren<QPushButton*>("Collider3DGenerateFromModel").isEmpty();
    }, 1000);

    // Use a separate entity with Collider3D to verify the sole entry in Collider3D card & Edit/Play gating
    const auto entryFixture = scene.createEntity("ModelCollisionEntryFixture");
    scene.addComponent<Arc::Scene::MeshRendererComponent>(entryFixture).meshAsset = meshUuid;
    scene.addComponent<Arc::Scene::Collider3DComponent>(entryFixture);
    static_cast<void>(editorServices_->selectEntity(entryFixture));
    QApplication::processEvents(QEventLoop::AllEvents, 30);

    const bool inspectorAnchorOk = hiddenWithoutCollider
        && waitUntil([&]() { return findGenerateBtn() != nullptr; }, 2000);
    bool gateOk = inspectorAnchorOk && findGenerateBtn()->isEnabled();
    if (gateOk && editorServices_->enterPlayMode())
    {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        auto* playBtn = findGenerateBtn();
        gateOk = playBtn != nullptr && !playBtn->isEnabled();
        static_cast<void>(editorServices_->stopPlayMode());
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        auto* editBtn = findGenerateBtn();
        gateOk = gateOk && editBtn != nullptr && editBtn->isEnabled();
    }
    static_cast<void>(editorServices_->selectEntity(target));
    static_cast<void>(scene.destroyEntity(entryFixture));
    QApplication::processEvents(QEventLoop::AllEvents, 20);

    // 2. Dialog 7 anchors + model/mesh/submesh selection + all 3 shapes + wireframe preview + cancel zero-write
    bool anchorsOk = inspectorAnchorOk;
    bool shapesAndSubmeshOk = false;
    bool cancelZeroWriteOk = false;
    const std::filesystem::path collisionsDir = projectContext_.assetsPath() / "Collisions";
    auto countCollisionFiles = [&]() -> std::size_t {
        std::error_code ec;
        if (!std::filesystem::exists(collisionsDir, ec))
            return 0;
        std::size_t n = 0;
        for (const auto& entry : std::filesystem::directory_iterator(collisionsDir, ec))
        {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".arccollision")
                ++n;
        }
        return n;
    };
    const std::size_t filesBeforeCancel = countCollisionFiles();
    {
        bool sawWireframe = false;
        Arc::Editor::ModelCollisionDialog dlg(
            *editorServices_, projectContext_, *assetRegistry_, target,
            [this, session = projectContext_.sessionId()]() {
                return !projectClosing_ && editorServices_->isEditing() && projectContext_.sessionId() == session;
            },
            [this](bool paused) { setAssetScanPaused(paused); },
            [&](std::vector<Arc::Physics::DebugLine> lines) {
                if (!lines.empty())
                    sawWireframe = true;
                if (renderContext_)
                    renderContext_->levelPreview = std::move(lines);
            },
            []() {},
            this);

        auto* sourceCombo = dlg.findChild<QComboBox*>("ModelCollisionSource");
        auto* meshCombo = dlg.findChild<QComboBox*>("ModelCollisionMesh");
        auto* submeshCombo = dlg.findChild<QComboBox*>("ModelCollisionSubmesh");
        auto* shapeCombo = dlg.findChild<QComboBox*>("ModelCollisionShape");
        auto* previewEdit = dlg.findChild<QPlainTextEdit*>("ModelCollisionPreview");
        auto* confirmBtn = dlg.findChild<QPushButton*>("ModelCollisionConfirm");
        auto* resultsEdit = dlg.findChild<QPlainTextEdit*>("ModelCollisionResults");

        anchorsOk = anchorsOk
            && sourceCombo != nullptr && meshCombo != nullptr && submeshCombo != nullptr
            && shapeCombo != nullptr && previewEdit != nullptr && confirmBtn != nullptr && resultsEdit != nullptr;

        if (anchorsOk)
        {
            const bool initReady = waitUntil([&]() { return !dlg.isBusy(); });
            const bool boxOk = initReady && dlg.hasValidPreview() && confirmBtn->isEnabled();

            // Select explicit model in Source combo, wait for async source summary + preview, verify mesh & 2 submeshes
            const int modelIdx = sourceCombo->findData(QString::fromStdString(modelRec->id.toString()));
            if (modelIdx > 0)
                sourceCombo->setCurrentIndex(modelIdx);
            const bool sourceLoaded = waitUntil([&]() { return !dlg.isBusy(); });
            const bool modelMeshOk = sourceLoaded && meshCombo->count() >= 1 && submeshCombo->count() >= 3; // All + 2 primitives

            // Select Primitive #0 and switch to ConvexHull
            submeshCombo->setCurrentIndex(1);
            shapeCombo->setCurrentIndex(shapeCombo->findData(static_cast<int>(Arc::Editor::ModelCollisionShape::ConvexHull)));
            const bool hullOk = waitUntil([&]() { return !dlg.isBusy() && dlg.completedPreviewGeneration() == dlg.previewGeneration(); })
                && dlg.hasValidPreview();

            // Select All Primitives and switch to StaticMesh
            submeshCombo->setCurrentIndex(0);
            shapeCombo->setCurrentIndex(shapeCombo->findData(static_cast<int>(Arc::Editor::ModelCollisionShape::StaticMesh)));
            const bool staticOk = waitUntil([&]() { return !dlg.isBusy() && dlg.completedPreviewGeneration() == dlg.previewGeneration(); })
                && dlg.hasValidPreview();

            shapesAndSubmeshOk = boxOk && modelMeshOk && hullOk && staticOk && sawWireframe;
        }

        dlg.reject();
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        const bool wireCleared = !renderContext_ || renderContext_->levelPreview.empty();
        cancelZeroWriteOk = wireCleared
            && !scene.hasComponent<Arc::Scene::Collider3DComponent>(target)
            && countCollisionFiles() == filesBeforeCancel;
    }

    // 3. Stale async request drop & session-switch guard
    bool staleAndSessionOk = false;
    {
        bool sessionValid = true;
        Arc::Editor::ModelCollisionDialog dlg(
            *editorServices_, projectContext_, *assetRegistry_, target,
            [&]() { return sessionValid; },
            [](bool) {}, [](std::vector<Arc::Physics::DebugLine>) {}, []() {}, this);
        auto* shapeCombo = dlg.findChild<QComboBox*>("ModelCollisionShape");
        auto* confirmBtn = dlg.findChild<QPushButton*>("ModelCollisionConfirm");
        if (shapeCombo != nullptr && confirmBtn != nullptr)
        {
            static_cast<void>(waitUntil([&]() { return !dlg.isBusy(); }));
            shapeCombo->setCurrentIndex(1);
            shapeCombo->setCurrentIndex(2);
            shapeCombo->setCurrentIndex(0);
            const auto expectedGen = dlg.previewGeneration();
            const bool coalescedOk = waitUntil([&]() {
                return !dlg.isBusy() && dlg.completedPreviewGeneration() == expectedGen;
            }) && dlg.hasValidPreview();

            // Switch session while preview is in flight
            sessionValid = false;
            shapeCombo->setCurrentIndex(2);
            const bool sessionDropped = waitUntil([&]() { return !dlg.isBusy(); })
                && !confirmBtn->isEnabled();
            staleAndSessionOk = coalescedOk && sessionDropped;
        }
        dlg.reject();
    }

    // 4. Confirm StaticMesh generation (single command) + persistent Scene outline + Undo/Redo + Reopen
    bool confirmCommitOk = false;
    bool persistentOutlineOk = false;
    bool undoRedoRetainOk = false;
    bool reopenOk = false;
    std::filesystem::path generatedResourceAbs;
    Arc::Core::Uuid generatedMeshAsset{};
    auto* outlinesAction = findChild<QAction*>("PhysicsColliderOutlinesAction");
    const bool outlinesWereChecked = outlinesAction != nullptr && outlinesAction->isChecked();
    if (outlinesAction != nullptr)
        outlinesAction->setChecked(true);
    if (workspaceTabs_ != nullptr && viewport_ != nullptr)
        workspaceTabs_->setCurrentWidget(viewport_);
    {
        int pauseTrue = 0;
        int pauseFalse = 0;
        int commitCb = 0;
        Arc::Editor::ModelCollisionDialog dlg(
            *editorServices_, projectContext_, *assetRegistry_, target,
            [this, session = projectContext_.sessionId()]() {
                return !projectClosing_ && editorServices_->isEditing() && projectContext_.sessionId() == session;
            },
            [&](bool paused) {
                if (paused) ++pauseTrue;
                else ++pauseFalse;
                setAssetScanPaused(paused);
            },
            [this](std::vector<Arc::Physics::DebugLine> lines) {
                if (renderContext_)
                    renderContext_->levelPreview = std::move(lines);
            },
            [&]() {
                ++commitCb;
                if (renderContext_ && assetRegistry_)
                {
                    renderContext_->setCollisionMeshProvider(Arc::Assets::collisionMeshProvider(
                        projectContext_.assetsPath(), projectContext_.cachePath(), projectContext_.root(), *assetRegistry_));
                }
                scanAssets();
                refreshEditorDiagnostics();
                if (inspectorPanel_ != nullptr)
                    inspectorPanel_->refreshAssets();
            },
            this);

        auto* shapeCombo = dlg.findChild<QComboBox*>("ModelCollisionShape");
        auto* confirmBtn = dlg.findChild<QPushButton*>("ModelCollisionConfirm");
        auto* resultsEdit = dlg.findChild<QPlainTextEdit*>("ModelCollisionResults");
        if (shapeCombo != nullptr && confirmBtn != nullptr && resultsEdit != nullptr)
        {
            static_cast<void>(waitUntil([&]() { return !dlg.isBusy(); }));
            shapeCombo->setCurrentIndex(shapeCombo->findData(static_cast<int>(Arc::Editor::ModelCollisionShape::StaticMesh)));
            const bool ready = waitUntil([&]() {
                return !dlg.isBusy() && dlg.completedPreviewGeneration() == dlg.previewGeneration();
            });
            if (ready && confirmBtn->isEnabled())
            {
                confirmBtn->click();
                QApplication::processEvents(QEventLoop::AllEvents, 30);
                if (dlg.committed() && !dlg.lastResourceRelativePath().empty())
                {
                    generatedResourceAbs = projectContext_.assetsPath() / dlg.lastResourceRelativePath();
                    std::error_code ec;
                    const bool fileOnDisk = std::filesystem::is_regular_file(generatedResourceAbs, ec);
                    const bool hasCollider = scene.hasComponent<Arc::Scene::Collider3DComponent>(target);
                    if (hasCollider)
                        generatedMeshAsset = scene.getComponent<Arc::Scene::Collider3DComponent>(target).meshAsset;
                    confirmCommitOk = fileOnDisk && hasCollider && generatedMeshAsset.isValid()
                        && pauseTrue == 1 && pauseFalse == 1 && commitCb == 1
                        && !resultsEdit->toPlainText().trimmed().isEmpty();
                }
            }
        }
        dlg.reject();
    }

    if (confirmCommitOk)
    {
        QApplication::processEvents(QEventLoop::AllEvents, 30);
        // Verify Collider3DGenerateFromModel still uniquely present inside Collider3D card
        const bool stillUniqueAnchor = waitUntil([&]() { return findGenerateBtn() != nullptr; }, 2000);

        std::error_code ec;
        const bool undoOk = editorServices_->undo();
        const bool afterUndo = undoOk
            && !scene.hasComponent<Arc::Scene::Collider3DComponent>(target)
            && std::filesystem::is_regular_file(generatedResourceAbs, ec);
        const bool redoOk = editorServices_->redo();
        const bool afterRedo = redoOk
            && scene.hasComponent<Arc::Scene::Collider3DComponent>(target)
            && scene.getComponent<Arc::Scene::Collider3DComponent>(target).meshAsset == generatedMeshAsset
            && std::filesystem::is_regular_file(generatedResourceAbs, ec);
        undoRedoRetainOk = stillUniqueAnchor && afterUndo && afterRedo;

        // Reopen dialog on entity with existing Collider3D, cancel temporary preview,
        // then verify persistent Scene physics debug outlines at targetPos remain visible
        // with levelPreview empty, disappear after Undo, and reappear after Redo.
        Arc::Editor::ModelCollisionDialog reopenDlg(
            *editorServices_, projectContext_, *assetRegistry_, target,
            [this, session = projectContext_.sessionId()]() {
                return !projectClosing_ && editorServices_->isEditing() && projectContext_.sessionId() == session;
            },
            [](bool) {},
            [this](std::vector<Arc::Physics::DebugLine> lines) {
                if (renderContext_)
                    renderContext_->levelPreview = std::move(lines);
            },
            []() {}, this);
        reopenOk = waitUntil([&]() { return !reopenDlg.isBusy(); }) && reopenDlg.hasValidPreview();
        reopenDlg.reject();
        QApplication::processEvents(QEventLoop::AllEvents, 30);

        if (renderContext_ && outlinesAction != nullptr)
        {
            const bool outlinesStillOn = outlinesAction->isChecked();
            const bool tempPreviewCleared = renderContext_->levelPreview.empty();
            const std::uint64_t frameBefore = renderContext_->presentedFrameCount();
            const bool targetOutlineVisible = waitUntil([&]() {
                return renderContext_->presentedFrameCount() > frameBefore
                    && renderContext_->hasScenePhysicsDebugLinesNear(targetPos, 4.0F);
            }, 3000);

            // Undo removes target's Collider3D => outline at targetPos must disappear
            bool targetOutlineGoneOnUndo = false;
            bool targetOutlineBackOnRedo = false;
            if (targetOutlineVisible && editorServices_->undo())
            {
                const std::uint64_t frameAfterUndo = renderContext_->presentedFrameCount();
                targetOutlineGoneOnUndo = waitUntil([&]() {
                    return renderContext_->presentedFrameCount() > frameAfterUndo
                        && !renderContext_->hasScenePhysicsDebugLinesNear(targetPos, 4.0F);
                }, 3000);
                if (editorServices_->redo())
                {
                    const std::uint64_t frameAfterRedo = renderContext_->presentedFrameCount();
                    targetOutlineBackOnRedo = waitUntil([&]() {
                        return renderContext_->presentedFrameCount() > frameAfterRedo
                            && renderContext_->hasScenePhysicsDebugLinesNear(targetPos, 4.0F);
                    }, 3000);
                }
            }
            persistentOutlineOk = outlinesStillOn && tempPreviewCleared
                && targetOutlineVisible && targetOutlineGoneOnUndo && targetOutlineBackOnRedo;
            spdlog::info(
                "Model collision persistentOutline detail: outlinesStillOn={}, tempPreviewCleared={}, visible={}, goneOnUndo={}, backOnRedo={}, lineCount={}",
                outlinesStillOn, tempPreviewCleared, targetOutlineVisible, targetOutlineGoneOnUndo, targetOutlineBackOnRedo,
                renderContext_->lastScenePhysicsDebugLineCount());
        }
    }

    if (outlinesAction != nullptr)
        outlinesAction->setChecked(outlinesWereChecked);
    static_cast<void>(editorServices_->selectEntity(std::nullopt));
    static_cast<void>(scene.destroyEntity(target));
    if (renderContext_)
        renderContext_->levelPreview.clear();

    // 5. Manual Box -> Convex / StaticMesh setup dialogs (10 anchors, out-of-range error retention,
    //    refreshAssets() during modal exec, atomic commit + single-step Undo, stale scene switch guard)
    bool shapeSetupDialogsOk = false;
    {
        // Wait for the generated .arccollision asset to be Ready in assetRegistry_ for StaticMesh picker
        if (generatedMeshAsset.isValid())
        {
            static_cast<void>(waitUntil([&]() {
                processCompletedAssetImports();
                const auto* rec = assetRegistry_->find(generatedMeshAsset);
                return rec != nullptr && rec->status == Arc::Assets::AssetImportStatus::Ready;
            }, 4000));
        }

        const auto boxEntity = scene.createEntity("ShapeSetupSmokeBox");
        static_cast<void>(editorServices_->executeCommand(
            std::make_unique<Arc::Editor::AddComponentCommand>(boxEntity, "Collider3D")));
        static_cast<void>(editorServices_->selectEntity(boxEntity));
        const bool boxUiReady = waitUntil([&]() {
            return inspectorPanel_->findChild<QComboBox*>("Collider3D_shape") != nullptr
                && inspectorPanel_->findChild<QWidget*>("Collider3D_size") != nullptr
                && inspectorPanel_->findChild<QPlainTextEdit*>("ColliderConvexPoints") == nullptr;
        }, 2000);

        // 5a. Out-of-range input keeps dialog open + preserves input + refreshAssets() during exec + Cancel
        bool invalidAndRefreshCancelOk = false;
        if (boxUiReady)
        {
            auto* shapeCombo = inspectorPanel_->findChild<QComboBox*>("Collider3D_shape");
            QTimer::singleShot(30, this, [this, &invalidAndRefreshCancelOk]() {
                QDialog* dlg = nullptr;
                for (QWidget* w : QApplication::topLevelWidgets())
                {
                    if (w->objectName() == "ColliderConvexSetupDialog" && w->isVisible())
                    {
                        dlg = qobject_cast<QDialog*>(w);
                        break;
                    }
                }
                if (dlg == nullptr)
                    return;
                auto* pts = dlg->findChild<QPlainTextEdit*>("ColliderConvexSetupPoints");
                auto* st = dlg->findChild<QLabel*>("ColliderConvexSetupStatus");
                auto* apply = dlg->findChild<QPushButton*>("ColliderConvexSetupApply");
                auto* cancel = dlg->findChild<QPushButton*>("ColliderConvexSetupCancel");
                if (!pts || !st || !apply || !cancel)
                {
                    dlg->reject();
                    return;
                }
                const QString badInput = QStringLiteral("20000 0 0\n20001 0 0\n20000 1 0\n20000 0 1");
                pts->setPlainText(badInput);
                apply->click();
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                const bool keptOpenWithError = dlg->isVisible()
                    && pts->toPlainText() == badInput
                    && st->property("warningBanner").toBool()
                    && !st->text().trimmed().isEmpty();
                // Trigger Inspector rebuild while modal dialog is open to destroy originating combo
                inspectorPanel_->refreshAssets();
                QApplication::processEvents(QEventLoop::AllEvents, 30);
                invalidAndRefreshCancelOk = keptOpenWithError;
                cancel->click();
            });
            shapeCombo->setCurrentIndex(3);
            static_cast<void>(waitUntil([&]() { return invalidAndRefreshCancelOk; }, 2000));
            const auto& c = scene.getComponent<Arc::Scene::Collider3DComponent>(boxEntity);
            invalidAndRefreshCancelOk = invalidAndRefreshCancelOk && c.shape == 0 && c.points.empty();
        }

        // 5b. Valid Convex setup => atomic commit + immediate refresh hides size + single Undo restores Box
        bool convexCommitUndoOk = false;
        if (invalidAndRefreshCancelOk)
        {
            const bool readyAgain = waitUntil([&]() {
                return inspectorPanel_->findChild<QComboBox*>("Collider3D_shape") != nullptr;
            }, 2000);
            if (readyAgain)
            {
                auto* shapeCombo = inspectorPanel_->findChild<QComboBox*>("Collider3D_shape");
                QTimer::singleShot(30, this, []() {
                    for (QWidget* w : QApplication::topLevelWidgets())
                    {
                        if (w->objectName() == "ColliderConvexSetupDialog" && w->isVisible())
                        {
                            auto* pts = w->findChild<QPlainTextEdit*>("ColliderConvexSetupPoints");
                            auto* apply = w->findChild<QPushButton*>("ColliderConvexSetupApply");
                            if (pts && apply)
                            {
                                pts->setPlainText(QStringLiteral("0 0 0\n1 0 0\n0 1 0\n0 0 1"));
                                apply->click();
                            }
                            break;
                        }
                    }
                });
                shapeCombo->setCurrentIndex(3);
                const bool switched = waitUntil([&]() {
                    return scene.getComponent<Arc::Scene::Collider3DComponent>(boxEntity).shape == 3
                        && inspectorPanel_->findChild<QWidget*>("Collider3D_size") == nullptr
                        && inspectorPanel_->findChild<QPlainTextEdit*>("ColliderConvexPoints") != nullptr;
                }, 2000);
                const bool undone = switched && editorServices_->undo() && waitUntil([&]() {
                    return scene.getComponent<Arc::Scene::Collider3DComponent>(boxEntity).shape == 0
                        && inspectorPanel_->findChild<QWidget*>("Collider3D_size") != nullptr;
                }, 2000);
                convexCommitUndoOk = switched && undone;
            }
        }

        // 5c. Static Mesh setup dialog (5 anchors) => atomic commit + single Undo
        bool meshCommitUndoOk = false;
        if (convexCommitUndoOk && generatedMeshAsset.isValid())
        {
            auto* shapeCombo = inspectorPanel_->findChild<QComboBox*>("Collider3D_shape");
            if (shapeCombo != nullptr)
            {
                const QString meshIdStr = QString::fromStdString(generatedMeshAsset.toString());
                QTimer::singleShot(30, this, [meshIdStr]() {
                    for (QWidget* w : QApplication::topLevelWidgets())
                    {
                        if (w->objectName() == "ColliderMeshSetupDialog" && w->isVisible())
                        {
                            auto* picker = w->findChild<QComboBox*>("ColliderMeshSetupAsset");
                            auto* st = w->findChild<QLabel*>("ColliderMeshSetupStatus");
                            auto* apply = w->findChild<QPushButton*>("ColliderMeshSetupApply");
                            auto* cancel = w->findChild<QPushButton*>("ColliderMeshSetupCancel");
                            if (picker && st && apply && cancel)
                            {
                                const int idx = picker->findData(meshIdStr);
                                if (idx > 0)
                                {
                                    picker->setCurrentIndex(idx);
                                    apply->click();
                                }
                                else
                                {
                                    cancel->click();
                                }
                            }
                            break;
                        }
                    }
                });
                shapeCombo->setCurrentIndex(4);
                const bool switched = waitUntil([&]() {
                    const auto& c = scene.getComponent<Arc::Scene::Collider3DComponent>(boxEntity);
                    return c.shape == 4 && c.meshAsset == generatedMeshAsset
                        && inspectorPanel_->findChild<QWidget*>("Collider3D_size") == nullptr;
                }, 2000);
                const bool undone = switched && editorServices_->undo() && waitUntil([&]() {
                    return scene.getComponent<Arc::Scene::Collider3DComponent>(boxEntity).shape == 0
                        && inspectorPanel_->findChild<QWidget*>("Collider3D_size") != nullptr;
                }, 2000);
                meshCommitUndoOk = switched && undone;
            }
        }

        // 5d. Stale scene switch while dialog is open => Apply blocked with warningBanner, zero stale commit
        bool staleDialogGuardOk = false;
        if (meshCommitUndoOk)
        {
            auto* shapeCombo = inspectorPanel_->findChild<QComboBox*>("Collider3D_shape");
            if (shapeCombo != nullptr)
            {
                QTimer::singleShot(30, this, [this, &staleDialogGuardOk]() {
                    QDialog* dlg = nullptr;
                    for (QWidget* w : QApplication::topLevelWidgets())
                    {
                        if (w->objectName() == "ColliderConvexSetupDialog" && w->isVisible())
                        {
                            dlg = qobject_cast<QDialog*>(w);
                            break;
                        }
                    }
                    if (dlg == nullptr)
                        return;
                    auto* pts = dlg->findChild<QPlainTextEdit*>("ColliderConvexSetupPoints");
                    auto* st = dlg->findChild<QLabel*>("ColliderConvexSetupStatus");
                    auto* apply = dlg->findChild<QPushButton*>("ColliderConvexSetupApply");
                    auto* cancel = dlg->findChild<QPushButton*>("ColliderConvexSetupCancel");
                    if (!pts || !st || !apply || !cancel)
                    {
                        dlg->reject();
                        return;
                    }
                    // Switch to a brand new scene while modal dialog is open
                    static_cast<void>(editorServices_->newScene("StaleShapeDialogCheck"));
                    QApplication::processEvents(QEventLoop::AllEvents, 20);
                    pts->setPlainText(QStringLiteral("0 0 0\n1 0 0\n0 1 0\n0 0 1"));
                    apply->click();
                    QApplication::processEvents(QEventLoop::AllEvents, 20);
                    staleDialogGuardOk = dlg->isVisible()
                        && st->property("warningBanner").toBool()
                        && !st->text().trimmed().isEmpty();
                    cancel->click();
                });
                shapeCombo->setCurrentIndex(3);
                static_cast<void>(waitUntil([&]() { return staleDialogGuardOk; }, 2000));
            }
        }

        shapeSetupDialogsOk = boxUiReady && invalidAndRefreshCancelOk
            && convexCommitUndoOk && meshCommitUndoOk && staleDialogGuardOk;
        spdlog::info(
            "Model collision shapeSetupDialogs detail: boxUiReady={}, invalidRefreshCancel={}, convexCommitUndo={}, meshCommitUndo={}, staleDialogGuard={}",
            boxUiReady, invalidAndRefreshCancelOk, convexCommitUndoOk, meshCommitUndoOk, staleDialogGuardOk);
    }

    const bool allOk = anchorsOk && gateOk && shapesAndSubmeshOk && cancelZeroWriteOk
        && staleAndSessionOk && confirmCommitOk && persistentOutlineOk && undoRedoRetainOk && reopenOk && shapeSetupDialogsOk;
    spdlog::info(
        "Model collision UI 8-anchor smoke: passed={} (anchors={}, gate={}, shapesAndSubmesh={}, cancelZeroWrite={}, staleAndSession={}, confirmCommit={}, persistentOutline={}, undoRedoRetain={}, reopen={}, shapeSetupDialogs={})",
        allOk, anchorsOk, gateOk, shapesAndSubmeshOk, cancelZeroWriteOk, staleAndSessionOk, confirmCommitOk, persistentOutlineOk, undoRedoRetainOk, reopenOk, shapeSetupDialogsOk);
    return allOk;
}
