#include "AssetThumbnailService.h"
#include <Arc/Assets/EnvironmentImage.h>
#include "AssetsPanel.h"
#include "EditorRenderContext.h"
#include "FlipbookEditorWidget.h"
#include "AtlasMergeSmoke.inl"
#include "ViewportWorkspace.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QWheelEvent>

#include <cmath>
#include <fstream>
#include <string>

void MainWindow::clearFlipbookTextureCache()
{
    flipbookTextureCache_.clear();
}

void MainWindow::refreshSceneTextures()
{
    if (projectClosing_) return;
    syncLighting();
    neededSceneTextures_ = materialTextures_;
    const auto session = projectContext_.sessionId();
    const auto generation = editorServices_->documentGeneration();
    std::error_code rootEc;
    const auto assetsRoot = std::filesystem::weakly_canonical(projectContext_.assetsPath(), rootEc);
    auto isWithinAssets = [&assetsRoot](const std::filesystem::path& candidate) -> bool {
        auto rIt = assetsRoot.begin();
        auto cIt = candidate.begin();
        for (; rIt != assetsRoot.end(); ++rIt, ++cIt)
        {
            if (cIt == candidate.end() || *rIt != *cIt)
                return false;
        }
        return true;
    };
    const auto gather = [this, rootEc, &isWithinAssets](const Arc::Scene::Scene& scene) {
        for (auto entity : scene.borrowEntities())
        {
            if (scene.hasComponent<Arc::Scene::SpriteComponent>(entity))
            {
                const auto id = scene.getComponent<Arc::Scene::SpriteComponent>(entity).textureAsset;
                if (id.isValid())
                    neededSceneTextures_.insert(id);
            }
            if (scene.hasComponent<Arc::Scene::AnimatorComponent>(entity))
            {
                const auto animId = scene.getComponent<Arc::Scene::AnimatorComponent>(entity).animationAsset;
                if (!animId.isValid())
                    continue;
                const auto* flipAsset = assetRegistry_->find(animId);
                if (!flipAsset
                    || flipAsset->type != Arc::Assets::AssetType::Flipbook
                    || flipAsset->status == Arc::Assets::AssetImportStatus::Missing)
                {
                    continue;
                }
                auto cacheIt = flipbookTextureCache_.find(animId);
                if (cacheIt == flipbookTextureCache_.end()
                    || cacheIt->second.contentHash != flipAsset->contentHash)
                {
                    if (rootEc)
                        continue;
                    std::error_code pathEc;
                    const auto flipPath = std::filesystem::weakly_canonical(
                        projectContext_.assetsPath() / flipAsset->relativePath, pathEc);
                    if (pathEc || !isWithinAssets(flipPath))
                        continue;
                    std::string flipError;
                    const auto flipbook = Arc::Assets::loadFlipbook(flipPath, flipError);
                    if (!flipbook)
                        continue;
                    FlipbookTextureCacheEntry entry;
                    entry.contentHash = flipAsset->contentHash;
                    for (const auto& clip : flipbook->clips)
                    {
                        for (const auto& frame : clip.frames)
                        {
                            if (frame.texture.isValid())
                                entry.frameTextures.push_back(frame.texture);
                        }
                    }
                    cacheIt = flipbookTextureCache_.insert_or_assign(animId, std::move(entry)).first;
                }
                for (const auto texId : cacheIt->second.frameTextures)
                    neededSceneTextures_.insert(texId);
            }
        }
    };
    gather(editorServices_->editScene());
    if (const auto* runtime = editorServices_->runtimeScene())
        gather(*runtime);
    for (auto it = residentSceneTextures_.begin(); it != residentSceneTextures_.end();)
    {
        const auto* asset = assetRegistry_->find(it->first);
        if (!neededSceneTextures_.contains(it->first)
            || !asset
            || asset->status == Arc::Assets::AssetImportStatus::Missing)
        {
            renderContext_->removeAssetTexture(it->first);
            it = residentSceneTextures_.erase(it);
        }
        else
        {
            ++it;
        }
    }
    for (const auto id : neededSceneTextures_)
    {
        const auto* asset = assetRegistry_->find(id);
        if (!asset
            || asset->type != Arc::Assets::AssetType::Texture
            || asset->status != Arc::Assets::AssetImportStatus::Ready)
        {
            continue;
        }
        const auto& hash = asset->contentHash;
        if (residentSceneTextures_.contains(id)
            && residentSceneTextures_.at(id) == hash
            && renderContext_->hasAssetTexture(id))
        {
            continue;
        }
        if (pendingSceneTextures_.contains(id) && pendingSceneTextures_.at(id) == hash)
            continue;
        // Environment images are uploaded by prepareMaterials; never replace linear data with a thumbnail.
        if (Arc::Assets::isEnvironmentImage(asset->relativePath))
        {
            if (!materialTextures_.contains(id))
            {
                std::string error;
                if (!uploadSceneTexture(id, error))
                    spdlog::warn("{}", error);
            }
            continue;
        }
        pendingSceneTextures_[id] = hash;
        assetThumbnailService_->request(
            id,
            projectContext_.assetsPath() / asset->relativePath,
            hash,
            this,
            [this, hash, session, generation](Arc::Core::Uuid id, const std::filesystem::path&, QImage thumbnail, QImage texture) {
                if (projectClosing_ || session != projectContext_.sessionId()
                    || generation != editorServices_->documentGeneration()) return;
                const auto pending = pendingSceneTextures_.find(id);
                if (pending == pendingSceneTextures_.end() || pending->second != hash)
                    return;
                pendingSceneTextures_.erase(pending);
                const auto* current = assetRegistry_->find(id);
                if (projectClosing_
                    || !neededSceneTextures_.contains(id)
                    || !current
                    || Arc::Assets::isEnvironmentImage(current->relativePath)
                    || current->contentHash != hash)
                {
                    return;
                }
                if (assetsPanel_)
                    assetsPanel_->setAssetThumbnail(id, std::move(thumbnail));
                if (!texture.isNull() && renderContext_->setAssetTexture(id, texture))
                    residentSceneTextures_[id] = hash;
                else
                    spdlog::warn("Scene texture decode/upload failed: {}", id.toString());
            },
            true,
            [this, hash, session, generation](Arc::Core::Uuid id, std::string message) {
                if (projectClosing_ || session != projectContext_.sessionId()
                    || generation != editorServices_->documentGeneration() || !neededSceneTextures_.contains(id)
                    || !assetRegistry_->find(id) || assetRegistry_->find(id)->contentHash != hash) return;
                reportTextureDecodeFailure(id, hash, std::move(message));
            });
    }
}

void MainWindow::openFlipbookEditor(const Arc::Core::Uuid assetId)
{
    if (projectClosing_ || !editorServices_ || !assetRegistry_ || !assetId.isValid() || viewportWorkspace_ == nullptr)
        return;

    QString tabTitle = Arc::Editor::I18n::translate("Flipbook");
    if (const auto* rec = assetRegistry_->find(assetId))
        tabTitle = QString::fromStdWString(rec->relativePath.filename().wstring());
    const QIcon tabIcon = Arc::Editor::Icons::icon(
        Arc::Editor::Icons::Id::Play, 14, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentPrimary));

    if (flipbookEditorDialog_ != nullptr)
    {
        if (flipbookEditorAssetId_ == assetId)
        {
            if (auto* existingTab = dynamic_cast<Arc::Editor::FlipbookEditorWidget*>(flipbookEditorDialog_.data()))
                existingTab->refreshAssetList();
            viewportWorkspace_->openDocumentTab(flipbookEditorDialog_.data(), tabIcon, tabTitle);
            return;
        }
        if(!viewportWorkspace_->closeDocumentTab(flipbookEditorDialog_.data()))return;
        flipbookEditorDialog_.clear();
        flipbookEditorAssetId_ = {};
    }

    auto* tab = new Arc::Editor::FlipbookEditorWidget(
        *editorServices_,
        projectContext_,
        *assetRegistry_,
        assetId,
        [this]() {
            scanAssets();
            refreshEditorDiagnostics();
            if (inspectorPanel_ != nullptr)
                inspectorPanel_->refreshAssets();
        },
        workspaceTabs_);
    tab->setScanPauseHandler([this](const bool paused) {
        // The watcher is detached during an atomic metadata save.
        if (!paused) scheduleAssetRescan();
        setAssetScanPaused(paused);
    });
    flipbookEditorDialog_ = tab;
    flipbookEditorAssetId_ = assetId;
    viewportWorkspace_->openDocumentTab(tab, tabIcon, tabTitle);
}

#include "DocumentSmoke.h"
bool MainWindow::runFlipbookUiSmokeTest()
{
    if (inspectorPanel_ == nullptr || assetsPanel_ == nullptr || !editorServices_ || !assetRegistry_)
        return false;

    auto waitUntil = [](auto predicate, int timeoutMs = 4000) -> bool {
        QElapsedTimer t;
        t.start();
        while (!predicate() && t.elapsed() < timeoutMs)
            QApplication::processEvents(QEventLoop::AllEvents, 10);
        return predicate();
    };

    auto findVisibleDialog = [](const char* name) -> QDialog* {
        for (QWidget* w : QApplication::topLevelWidgets())
        {
            if (w->objectName() == name && w->isVisible())
                return qobject_cast<QDialog*>(w);
        }
        return nullptr;
    };

    auto readFileBytes = [](const std::filesystem::path& p) -> std::string {
        std::ifstream in(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>{in}, {});
    };

    // Wait for FlipbookSample assets (flipbook + ready textures) to finish initial import
    const bool assetsReady = waitUntil([&]() {
        processCompletedAssetImports();
        bool hasFlip = false;
        bool hasTex = false;
        for (const auto* rec : assetRegistry_->findByType(Arc::Assets::AssetType::Flipbook))
            if (rec != nullptr && rec->status == Arc::Assets::AssetImportStatus::Ready)
                hasFlip = true;
        for (const auto* rec : assetRegistry_->findByType(Arc::Assets::AssetType::Texture))
            if (rec != nullptr && rec->status == Arc::Assets::AssetImportStatus::Ready)
                hasTex = true;
        return hasFlip && hasTex;
    }, 8000);
    if (!assetsReady)
        return false;

    const Arc::Assets::AssetRecord* flipRec = nullptr;
    for (const auto* rec : assetRegistry_->findByType(Arc::Assets::AssetType::Flipbook))
    {
        if (rec != nullptr && rec->status == Arc::Assets::AssetImportStatus::Ready)
        {
            flipRec = rec;
            break;
        }
    }
    if (flipRec == nullptr)
        return false;
    const Arc::Core::Uuid flipId = flipRec->id;
    const std::filesystem::path flipAbs = projectContext_.assetsPath() / flipRec->relativePath;
    const std::string originalBytes = readFileBytes(flipAbs);
    if (originalBytes.empty())
        return false;

    // 1. AssetsNewFlipbook action + 6 dialog anchors: invalid name, cancel zero-write, real creation + .meta, duplicate reject
    bool newFlipbookFlowOk = false;
    {
        auto* newFlipAct = assetsPanel_->findChild<QAction*>("AssetsNewFlipbook");
        const auto smokeId = Arc::Core::Uuid::generate().toString().substr(0, 8);
        const std::string createdStem = "CreatedSmokeFlipbook_" + smokeId;
        const std::filesystem::path createdAbs = projectContext_.assetsPath() / "Animations" / (createdStem + ".arcflipbook");
        const std::filesystem::path createdMetaAbs = projectContext_.assetsPath() / "Animations" / (createdStem + ".arcflipbook.meta");

        bool invalidAndCancelOk = false;
        if (newFlipAct != nullptr && newFlipAct->isEnabled())
        {
            QTimer::singleShot(40, this, [&]() {
                QDialog* dlg = findVisibleDialog("AssetsNewFlipbookDialog");
                if (dlg == nullptr)
                    return;
                auto* nameEdit = dlg->findChild<QLineEdit*>("AssetsNewFlipbookName");
                auto* texCombo = dlg->findChild<QComboBox*>("AssetsNewFlipbookTexture");
                auto* confirmBtn = dlg->findChild<QPushButton*>("AssetsNewFlipbookConfirm");
                auto* cancelBtn = dlg->findChild<QPushButton*>("AssetsNewFlipbookCancel");
                auto* statusLbl = dlg->findChild<QLabel*>("AssetsNewFlipbookStatus");
                if (!nameEdit || !texCombo || !confirmBtn || !cancelBtn || !statusLbl)
                {
                    dlg->reject();
                    return;
                }
                nameEdit->setText(QStringLiteral("bad/name"));
                confirmBtn->click();
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                invalidAndCancelOk = dlg->isVisible()
                    && texCombo->count() > 0
                    && statusLbl->property("warningBanner").toBool()
                    && !statusLbl->text().trimmed().isEmpty();
                cancelBtn->click();
            });
            newFlipAct->trigger();
            static_cast<void>(waitUntil([&]() { return invalidAndCancelOk && findVisibleDialog("AssetsNewFlipbookDialog") == nullptr; }, 3000));
            std::error_code ec;
            invalidAndCancelOk = invalidAndCancelOk && !std::filesystem::exists(createdAbs, ec);
        }

        bool createdAndAutoOpenedOk = false;
        if (invalidAndCancelOk)
        {
            bool confirmed = false;
            bool editorOpenedAfterCreate = false;
            QTimer driver;
            driver.setInterval(25);
            int ticks = 0;
            QObject::connect(&driver, &QTimer::timeout, &driver, [&]() {
                ++ticks;
                if (!confirmed)
                {
                    if (QDialog* dlg = findVisibleDialog("AssetsNewFlipbookDialog"))
                    {
                        auto* nameEdit = dlg->findChild<QLineEdit*>("AssetsNewFlipbookName");
                        auto* confirmBtn = dlg->findChild<QPushButton*>("AssetsNewFlipbookConfirm");
                        if (nameEdit && confirmBtn && confirmBtn->isEnabled())
                        {
                            nameEdit->setText(QString::fromStdString(createdStem));
                            confirmed = true;
                            confirmBtn->click();
                        }
                        return;
                    }
                }
                else
                {
                    if (auto* editorTab = dynamic_cast<Arc::Editor::FlipbookEditorWidget*>(flipbookEditorDialog_.data()))
                    {
                        editorOpenedAfterCreate = (workspaceTabs_->indexOf(editorTab) >= 2);
                        driver.stop();
                        Arc::Editor::closeSmokeDocument(viewportWorkspace_, editorTab);
                        return;
                    }
                }
                if (ticks > 160)
                    driver.stop();
            });
            driver.start();
            newFlipAct->trigger();
            static_cast<void>(waitUntil([&]() { return !driver.isActive(); }, 5000));
            driver.stop();
            std::error_code ec;
            const auto* createdRec = assetRegistry_->find(std::filesystem::path("Animations") / (createdStem + ".arcflipbook"));
            createdAndAutoOpenedOk = confirmed && editorOpenedAfterCreate
                && std::filesystem::is_regular_file(createdAbs, ec)
                && std::filesystem::is_regular_file(createdMetaAbs, ec)
                && createdRec != nullptr && createdRec->id.isValid() && createdRec->id != flipId;
        }

        bool duplicateRejectedOk = false;
        if (createdAndAutoOpenedOk)
        {
            const std::string createdBytesBefore = readFileBytes(createdAbs);
            QTimer::singleShot(40, this, [&]() {
                QDialog* dlg = findVisibleDialog("AssetsNewFlipbookDialog");
                if (dlg == nullptr)
                    return;
                auto* nameEdit = dlg->findChild<QLineEdit*>("AssetsNewFlipbookName");
                auto* confirmBtn = dlg->findChild<QPushButton*>("AssetsNewFlipbookConfirm");
                auto* cancelBtn = dlg->findChild<QPushButton*>("AssetsNewFlipbookCancel");
                auto* statusLbl = dlg->findChild<QLabel*>("AssetsNewFlipbookStatus");
                if (nameEdit && confirmBtn && cancelBtn && statusLbl)
                {
                    nameEdit->setText(QString::fromStdString(createdStem));
                    confirmBtn->click();
                    QApplication::processEvents(QEventLoop::AllEvents, 20);
                    duplicateRejectedOk = dlg->isVisible()
                        && statusLbl->property("warningBanner").toBool()
                        && !statusLbl->text().trimmed().isEmpty();
                    cancelBtn->click();
                }
            });
            newFlipAct->trigger();
            static_cast<void>(waitUntil([&]() { return duplicateRejectedOk && findVisibleDialog("AssetsNewFlipbookDialog") == nullptr; }, 3000));
            duplicateRejectedOk = duplicateRejectedOk && readFileBytes(createdAbs) == createdBytesBefore;
        }

        bool staleDocRejectedOk = false;
        if (duplicateRejectedOk)
        {
            const std::string staleStem = "StaleDocFlipbook_" + smokeId;
            const std::filesystem::path staleAbs = projectContext_.assetsPath() / "Animations" / (staleStem + ".arcflipbook");
            const std::filesystem::path staleMetaAbs = projectContext_.assetsPath() / "Animations" / (staleStem + ".arcflipbook.meta");
            QTimer::singleShot(40, this, [&]() {
                QDialog* dlg = findVisibleDialog("AssetsNewFlipbookDialog");
                if (dlg == nullptr)
                    return;
                auto* nameEdit = dlg->findChild<QLineEdit*>("AssetsNewFlipbookName");
                auto* texCombo = dlg->findChild<QComboBox*>("AssetsNewFlipbookTexture");
                auto* confirmBtn = dlg->findChild<QPushButton*>("AssetsNewFlipbookConfirm");
                auto* cancelBtn = dlg->findChild<QPushButton*>("AssetsNewFlipbookCancel");
                auto* statusLbl = dlg->findChild<QLabel*>("AssetsNewFlipbookStatus");
                if (nameEdit && texCombo && confirmBtn && cancelBtn && statusLbl)
                {
                    const QString expectedName = QString::fromStdString(staleStem);
                    nameEdit->setText(expectedName);
                    const int expectedTexIdx = texCombo->currentIndex();
                    static_cast<void>(editorServices_->newScene("StaleNewFlipbookDocSmoke"));
                    QApplication::processEvents(QEventLoop::AllEvents, 20);
                    confirmBtn->click();
                    QApplication::processEvents(QEventLoop::AllEvents, 20);
                    staleDocRejectedOk = dlg->isVisible()
                        && statusLbl->property("warningBanner").toBool()
                        && !statusLbl->text().trimmed().isEmpty()
                        && nameEdit->text() == expectedName
                        && texCombo->currentIndex() == expectedTexIdx;
                    cancelBtn->click();
                }
            });
            newFlipAct->trigger();
            static_cast<void>(waitUntil([&]() { return staleDocRejectedOk && findVisibleDialog("AssetsNewFlipbookDialog") == nullptr; }, 3000));
            std::error_code ec;
            staleDocRejectedOk = staleDocRejectedOk
                && !std::filesystem::exists(staleAbs, ec)
                && !std::filesystem::exists(staleMetaAbs, ec);
        }
        newFlipbookFlowOk = invalidAndCancelOk && createdAndAutoOpenedOk && duplicateRejectedOk && staleDocRejectedOk;
    }

    // 2. Animator_* Inspector anchors + real entry (AnimatorEditFlipbook) opening FlipbookEditorDialog
    //    + real painted preview, cross-frame image change, playback timer advance, pause hold, stop reset
    bool animatorInspectorOk = false;
    bool realEntryAndPlaybackOk = false;
    if (const auto startup = projectContext_.definition().startupScene; startup.has_value())
    {
        if (const auto* sceneRec = assetRegistry_->find(*startup))
            static_cast<void>(openSceneAt(projectContext_.assetsPath() / sceneRec->relativePath));
    }
    {
        auto& scene = editorServices_->editScene();
        std::optional<Arc::Scene::Entity> animEntity;
        for (const auto e : scene.entities())
        {
            if (scene.hasComponent<Arc::Scene::AnimatorComponent>(e))
            {
                animEntity = e;
                break;
            }
        }
        if (animEntity.has_value())
        {
            static_cast<void>(editorServices_->selectEntity(*animEntity));
            const bool uiReady = waitUntil([&]() {
                return inspectorPanel_->findChild<QComboBox*>("Animator_animation") != nullptr
                    && inspectorPanel_->findChild<QSpinBox*>("Animator_initialState") != nullptr
                    && inspectorPanel_->findChild<QDoubleSpinBox*>("Animator_speed") != nullptr
                    && inspectorPanel_->findChild<QCheckBox*>("Animator_paused") != nullptr
                    && inspectorPanel_->findChild<QComboBox*>("Animator_loopMode") != nullptr
                    && inspectorPanel_->findChild<QPushButton*>("AnimatorEditFlipbook") != nullptr;
            }, 2000);
            if (uiReady)
            {
                auto* loopCombo = inspectorPanel_->findChild<QComboBox*>("Animator_loopMode");
                const int oldMode = scene.getComponent<Arc::Scene::AnimatorComponent>(*animEntity).loopMode;
                const int nextMode = (oldMode == 1) ? 2 : 1;
                loopCombo->setCurrentIndex(nextMode);
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                const bool changed = scene.getComponent<Arc::Scene::AnimatorComponent>(*animEntity).loopMode == nextMode;
                const bool undone = changed && editorServices_->undo()
                    && scene.getComponent<Arc::Scene::AnimatorComponent>(*animEntity).loopMode == oldMode;
                animatorInspectorOk = loopCombo->count() == 3 && changed && undone;

                // Click real AnimatorEditFlipbook button -> wait for queued FlipbookEditorTab in central workspace
                if (auto* editBtn = inspectorPanel_->findChild<QPushButton*>("AnimatorEditFlipbook"))
                {
                    editBtn->click();
                    const bool tabOpened = waitUntil([&]() {
                        return dynamic_cast<Arc::Editor::FlipbookEditorWidget*>(flipbookEditorDialog_.data()) != nullptr;
                    }, 3000);
                    auto* tab = dynamic_cast<Arc::Editor::FlipbookEditorWidget*>(flipbookEditorDialog_.data());
                    if (tabOpened && tab != nullptr)
                    {
                        QApplication::processEvents(QEventLoop::AllEvents, 30);
                        auto* preview = tab->previewCanvas();
                        auto* stateCombo = tab->findChild<QComboBox*>("FlipbookState");
                        auto* timeSpin = tab->findChild<QDoubleSpinBox*>("FlipbookTime");
                        auto* frameDurSpin = tab->findChild<QDoubleSpinBox*>("FlipbookFrameDuration");
                        auto* playBtn = tab->findChild<QPushButton*>("FlipbookPlay");
                        auto* pauseBtn = tab->findChild<QPushButton*>("FlipbookPause");
                        auto* stopBtn = tab->findChild<QPushButton*>("FlipbookStop");
                        auto* crispCheck = tab->findChild<QCheckBox*>("FlipbookPixelCrisp");
                        if (preview && stateCombo && timeSpin && frameDurSpin && playBtn && pauseBtn && stopBtn && crispCheck)
                        {
                            if (stateCombo->count() > 1)
                                stateCombo->setCurrentIndex(1);
                            QApplication::processEvents(QEventLoop::AllEvents, 30);
                            const double f0Dur = frameDurSpin->value() > 0.0 ? frameDurSpin->value() : 0.1;

                            timeSpin->setValue(0.0);
                            QApplication::processEvents(QEventLoop::AllEvents, 25);
                            const bool painted = preview->paintCount() > 0 && crispCheck->isChecked();
                            const auto sample0 = preview->lastSample();
                            const QImage img0 = preview->lastImage();

                            // Seek into frame 1
                            timeSpin->setValue(f0Dur + 0.02);
                            QApplication::processEvents(QEventLoop::AllEvents, 25);
                            const auto sample1 = preview->lastSample();
                            const QImage img1 = preview->lastImage();
                            const bool crossFrameChanged = sample0.has_value() && sample1.has_value()
                                && sample1->frame != sample0->frame
                                && !img0.isNull() && !img1.isNull() && img0 != img1;

                            // Play -> wait for timer advance -> Pause hold -> Stop reset to 0
                            timeSpin->setValue(0.0);
                            playBtn->click();
                            QElapsedTimer playClock;
                            playClock.start();
                            while (playClock.elapsed() < 500 && timeSpin->value() < 0.05)
                                QApplication::processEvents(QEventLoop::AllEvents, 10);
                            const double tPlaying = timeSpin->value();
                            pauseBtn->click();
                            QElapsedTimer pauseClock;
                            pauseClock.start();
                            while (pauseClock.elapsed() < 60)
                                QApplication::processEvents(QEventLoop::AllEvents, 10);
                            const double tPaused = timeSpin->value();
                            stopBtn->click();
                            QApplication::processEvents(QEventLoop::AllEvents, 15);
                            const double tStopped = timeSpin->value();

                            // Verify frame card selection auto-seeks FlipbookTime & updates preview,
                            // central tab index >= 2, FlipbookImportFolder anchor, and drag-drop onto FlipbookFrames
                            bool followOk = false;
                            bool dropOk = false;
                            const bool inCenterTabOk = (workspaceTabs_->indexOf(tab) >= 2) && (workspaceTabs_->count() == 3);
                            auto* importFolderBtn = tab->findChild<QPushButton*>("FlipbookImportFolder");
                            auto* framesList = tab->findChild<QListWidget*>("FlipbookFrames");
                            if (importFolderBtn != nullptr && framesList != nullptr && framesList->count() >= 2)
                            {
                                framesList->setCurrentRow(1);
                                QApplication::processEvents(QEventLoop::AllEvents, 20);
                                followOk = importFolderBtn->isEnabled()
                                    && timeSpin->value() > 0.0
                                    && preview->lastSample().has_value()
                                    && preview->lastSample()->frame == 1
                                    && !preview->lastImage().isNull();

                                const int rowsBeforeDrop = framesList->count();
                                QMimeData folderMime;
                                folderMime.setData("application/x-arc-asset-folders", QByteArray("Textures"));
                                const QPoint dropPos = framesList->viewport()->rect().center();
                                QDragEnterEvent enterEv(dropPos, Qt::CopyAction, &folderMime, Qt::LeftButton, Qt::NoModifier);
                                QApplication::sendEvent(framesList->viewport(), &enterEv);
                                QDropEvent dropEv(QPointF(dropPos), Qt::CopyAction, &folderMime, Qt::LeftButton, Qt::NoModifier);
                                QApplication::sendEvent(framesList->viewport(), &dropEv);
                                QApplication::processEvents(QEventLoop::AllEvents, 20);
                                dropOk = enterEv.isAccepted() && dropEv.isAccepted()
                                    && framesList->count() > rowsBeforeDrop;
                            }

                            // BUG-01: Verify WheelGuardFilter blocks wheel on unfocused SpinBox/ComboBox and allows focused SpinBox
                            bool wheelGuardOk = false;
                            {
                                tab->setFocus();
                                QApplication::processEvents(QEventLoop::AllEvents, 15);
                                const double valBefore = timeSpin->value();
                                const int comboBefore = stateCombo->currentIndex();
                                QWheelEvent spinWheelUnfocused(
                                    QPointF(timeSpin->rect().center()),
                                    QPointF(timeSpin->mapToGlobal(timeSpin->rect().center())),
                                    QPoint(0, 0), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                                QApplication::sendEvent(timeSpin, &spinWheelUnfocused);
                                QWheelEvent comboWheelUnfocused(
                                    QPointF(stateCombo->rect().center()),
                                    QPointF(stateCombo->mapToGlobal(stateCombo->rect().center())),
                                    QPoint(0, 0), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                                QApplication::sendEvent(stateCombo, &comboWheelUnfocused);
                                const bool unfocusedBlocked = !spinWheelUnfocused.isAccepted()
                                    && std::abs(timeSpin->value() - valBefore) < 1e-6
                                    && !comboWheelUnfocused.isAccepted()
                                    && stateCombo->currentIndex() == comboBefore;

                                timeSpin->setFocus();
                                QApplication::processEvents(QEventLoop::AllEvents, 15);
                                const double valFocusedBefore = timeSpin->value();
                                QWheelEvent spinWheelFocused(
                                    QPointF(timeSpin->rect().center()),
                                    QPointF(timeSpin->mapToGlobal(timeSpin->rect().center())),
                                    QPoint(0, 0), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                                QApplication::sendEvent(timeSpin, &spinWheelFocused);
                                const bool focusedChanged = std::abs(timeSpin->value() - valFocusedBefore) > 1e-6;
                                timeSpin->setValue(valFocusedBefore);
                                wheelGuardOk = unfocusedBlocked && focusedChanged;
                                if (!wheelGuardOk)
                                {
                                    QWidget* appFocus = QApplication::focusWidget();
                                    QWidget* winFocus = timeSpin->window() != nullptr ? timeSpin->window()->focusWidget() : nullptr;
                                    spdlog::warn(
                                        "Flipbook wheelGuard detail: unfocusedBlocked={}, focusedChanged={}, isActiveWindow={}, appFocus={}, winFocus={}",
                                        unfocusedBlocked,
                                        focusedChanged,
                                        timeSpin->window() != nullptr && timeSpin->window()->isActiveWindow(),
                                        appFocus != nullptr ? appFocus->objectName().toStdString() : std::string("<null>"),
                                        winFocus != nullptr ? winFocus->objectName().toStdString() : std::string("<null>"));
                                }
                            }

                            // BUG-02: Verify Return/Enter in FlipbookEditorTab does not trigger Add Clip
                            bool enterGuardOk = false;
                            {
                                const int clipsBefore = stateCombo->count();
                                timeSpin->setFocus();
                                QApplication::processEvents(QEventLoop::AllEvents, 15);
                                QKeyEvent retEv(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                                QKeyEvent entEv(QEvent::KeyPress, Qt::Key_Enter, Qt::NoModifier);
                                QApplication::sendEvent(timeSpin, &retEv);
                                QApplication::sendEvent(tab, &retEv);
                                QApplication::sendEvent(timeSpin, &entEv);
                                QApplication::sendEvent(tab, &entEv);
                                QApplication::processEvents(QEventLoop::AllEvents, 15);
                                enterGuardOk = (stateCombo->count() == clipsBefore) && tab->isVisible();
                            }

                            Arc::Editor::closeSmokeDocument(viewportWorkspace_, tab);
                            QApplication::processEvents(QEventLoop::AllEvents, 20);
                            const bool closedToTwoTabs = (workspaceTabs_->count() == 2);

                            realEntryAndPlaybackOk = painted && crossFrameChanged
                                && tPlaying >= 0.04
                                && std::abs(tPaused - tPlaying) < 1e-6
                                && std::abs(tStopped) < 1e-6
                                && inCenterTabOk && followOk && dropOk
                                && wheelGuardOk && enterGuardOk && closedToTwoTabs
                                && readFileBytes(flipAbs) == originalBytes;
                            if (!realEntryAndPlaybackOk)
                            {
                                spdlog::warn(
                                    "Flipbook realEntryAndPlayback detail: painted={}, crossFrame={}, tPlaying={}, tPaused={}, tStopped={}, inCenterTab={}, follow={}, drop={}, wheelGuard={}, enterGuard={}, closedToTwoTabs={}",
                                    painted, crossFrameChanged, tPlaying, tPaused, tStopped, inCenterTabOk, followOk, dropOk, wheelGuardOk, enterGuardOk, closedToTwoTabs);
                            }
                        }
                        else
                        {
                            Arc::Editor::closeSmokeDocument(viewportWorkspace_, tab);
                        }
                    }
                }
            }
        }
    }

    // 3. Marker add/edit + Frame duration edit via stable objectNames:
    //    Cancel zero-write, then Apply + Undo / Redo + restore
    bool markerAndApplyUndoOk = false;
    {
        bool markerCancelZeroWrite = false;
        {
            Arc::Editor::FlipbookEditorWidget tab(*editorServices_, projectContext_, *assetRegistry_, flipId, []() {}, this);
            auto* addMarkerBtn = tab.findChild<QPushButton*>("FlipbookAddMarker");
            auto* markersTable = tab.findChild<QTableWidget*>("FlipbookMarkers");
            if (tab.loaded() && addMarkerBtn && markersTable)
            {
                const int beforeRows = markersTable->rowCount();
                addMarkerBtn->click();
                QApplication::processEvents(QEventLoop::AllEvents, 15);
                const int newIdx = beforeRows;
                auto* mName = tab.findChild<QLineEdit*>(QStringLiteral("FlipbookMarkerName_%1").arg(newIdx));
                auto* mPayload = tab.findChild<QLineEdit*>(QStringLiteral("FlipbookMarkerPayload_%1").arg(newIdx));
                if (mName && mPayload)
                {
                    mName->setText(QStringLiteral("CancelMarker"));
                    mPayload->setText(QStringLiteral("ignored"));
                }
                markerCancelZeroWrite = !tab.applied() && readFileBytes(flipAbs) == originalBytes;
            }
        }

        bool markerApplyUndoRedo = false;
        if (markerCancelZeroWrite)
        {
            int onAppliedCalls = 0;
            Arc::Editor::FlipbookEditorWidget tab(
                *editorServices_, projectContext_, *assetRegistry_, flipId,
                [&]() { ++onAppliedCalls; scanAssets(); },
                this);
            auto* addMarkerBtn = tab.findChild<QPushButton*>("FlipbookAddMarker");
            auto* markersTable = tab.findChild<QTableWidget*>("FlipbookMarkers");
            auto* durSpin = tab.findChild<QDoubleSpinBox*>("FlipbookFrameDuration");
            auto* applyBtn = tab.findChild<QPushButton*>("FlipbookApply");
            if (tab.loaded() && addMarkerBtn && markersTable && durSpin && applyBtn)
            {
                const int newIdx = markersTable->rowCount();
                addMarkerBtn->click();
                QApplication::processEvents(QEventLoop::AllEvents, 15);
                auto* mTime = tab.findChild<QDoubleSpinBox*>(QStringLiteral("FlipbookMarkerTime_%1").arg(newIdx));
                auto* mName = tab.findChild<QLineEdit*>(QStringLiteral("FlipbookMarkerName_%1").arg(newIdx));
                auto* mPayload = tab.findChild<QLineEdit*>(QStringLiteral("FlipbookMarkerPayload_%1").arg(newIdx));
                if (mTime && mName && mPayload)
                {
                    mTime->setValue(0.02);
                    mName->setText(QStringLiteral("SmokeMarker"));
                    mPayload->setText(QStringLiteral("step_left"));
                    durSpin->setValue(std::abs(durSpin->value() - 0.37) < 0.01 ? 0.27 : 0.37);
                    applyBtn->click();
                    QApplication::processEvents(QEventLoop::AllEvents, 30);
                    const std::string afterApply = readFileBytes(flipAbs);
                    const bool appliedOk = tab.applied() && onAppliedCalls == 1
                        && afterApply.find("SmokeMarker") != std::string::npos
                        && afterApply.find("step_left") != std::string::npos;
                    const bool undoOk = appliedOk && editorServices_->undo() && readFileBytes(flipAbs) == originalBytes;
                    const bool redoOk = undoOk && editorServices_->redo() && readFileBytes(flipAbs) == afterApply;
                    const bool restoreOk = redoOk && editorServices_->undo() && readFileBytes(flipAbs) == originalBytes;
                    markerApplyUndoRedo = restoreOk;
                }
            }
        }
        markerAndApplyUndoOk = markerCancelZeroWrite && markerApplyUndoRedo;
    }

    // 4. Stage 9H: SpriteSheet Grid + Automatic slicing -> click-to-append -> UV preview -> Save/Undo/Redo -> Close tab (count == 2)
    bool spriteSheetSliceOk = false;
    {
        const std::filesystem::path sheetRel("Textures/SmokeSpriteSheet9H.tga");
        const std::filesystem::path sheetAbs = projectContext_.assetsPath() / sheetRel;
        std::error_code dirEc;
        std::filesystem::create_directories(sheetAbs.parent_path(), dirEc);
        bool savedSheet = false;
        {
            constexpr std::uint16_t kW = 64;
            constexpr std::uint16_t kH = 32;
            std::vector<std::uint8_t> tga(18ULL + static_cast<std::size_t>(kW) * kH * 4ULL, 0);
            tga[2] = 2; // Uncompressed true-color
            tga[12] = static_cast<std::uint8_t>(kW & 0xFFU);
            tga[13] = static_cast<std::uint8_t>((kW >> 8U) & 0xFFU);
            tga[14] = static_cast<std::uint8_t>(kH & 0xFFU);
            tga[15] = static_cast<std::uint8_t>((kH >> 8U) & 0xFFU);
            tga[16] = 32;   // 32-bit BGRA
            tga[17] = 0x28; // Top-left origin + 8 alpha bits
            auto setBgra = [&](const int x, const int y, const std::uint8_t r, const std::uint8_t g, const std::uint8_t b, const std::uint8_t a) {
                const std::size_t off = 18ULL + (static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)) * 4ULL;
                tga[off + 0] = b;
                tga[off + 1] = g;
                tga[off + 2] = r;
                tga[off + 3] = a;
            };
            for (int y = 2; y < 30; ++y)
            {
                for (int x = 2; x < 30; ++x)
                    setBgra(x, y, 220, 40, 40, 255);
                for (int x = 34; x < 62; ++x)
                    setBgra(x, y, 40, 220, 40, 255);
            }
            std::ofstream out(sheetAbs, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(tga.data()), static_cast<std::streamsize>(tga.size()));
            savedSheet = out.good();
        }
        if (savedSheet)
        {
            scanAssets();
            const bool sheetReady = waitUntil([&]() {
                processCompletedAssetImports();
                const auto* r = assetRegistry_->find(sheetRel);
                return r != nullptr && r->status == Arc::Assets::AssetImportStatus::Ready;
            }, 6000);
            const auto* sheetRec = assetRegistry_->find(sheetRel);
            if (sheetReady && sheetRec != nullptr)
            {
                openFlipbookEditor(flipId);
                QApplication::processEvents(QEventLoop::AllEvents, 30);
                auto* tab = dynamic_cast<Arc::Editor::FlipbookEditorWidget*>(flipbookEditorDialog_.data());
                if (tab != nullptr && tab->loaded())
                {
                    auto* srcCombo = tab->findChild<QComboBox*>("FlipbookSheetSource");
                    auto* modeCombo = tab->findChild<QComboBox*>("FlipbookSliceMode");
                    auto* cellWSpin = tab->findChild<QSpinBox*>("FlipbookSliceCellW");
                    auto* cellHSpin = tab->findChild<QSpinBox*>("FlipbookSliceCellH");
                    auto* sliceBtn = tab->findChild<QPushButton*>("FlipbookSliceApply");
                    auto* pool = tab->findChild<QListWidget*>("FlipbookSlicePool");
                    auto* framesList = tab->findChild<QListWidget*>("FlipbookFrames");
                    auto* applyBtn = tab->findChild<QPushButton*>("FlipbookApply");
                    if (srcCombo && modeCombo && cellWSpin && cellHSpin && sliceBtn && pool && framesList && applyBtn)
                    {
                        const int srcIdx = srcCombo->findData(QString::fromStdString(sheetRec->id.toString()));
                        if (srcIdx >= 0)
                        {
                            srcCombo->setCurrentIndex(srcIdx);
                            // Grid Cell Size 32x32
                            modeCombo->setCurrentIndex(0);
                            cellWSpin->setValue(32);
                            cellHSpin->setValue(32);
                            sliceBtn->click();
                            QApplication::processEvents(QEventLoop::AllEvents, 20);
                            const bool gridOk = (pool->count() == 2);

                            // Automatic (Alpha)
                            modeCombo->setCurrentIndex(2);
                            sliceBtn->click();
                            QApplication::processEvents(QEventLoop::AllEvents, 20);
                            const bool autoOk = (pool->count() == 2);

                            // Click slice 1 then slice 0 -> appends in click order with cropped uvRect
                            const int framesBefore = framesList->count();
                            if (pool->count() == 2)
                            {
                                emit pool->itemClicked(pool->item(1));
                                emit pool->itemClicked(pool->item(0));
                                QApplication::processEvents(QEventLoop::AllEvents, 20);
                            }
                            const bool appendedOk = (framesList->count() == framesBefore + 2);
                            const auto* preview = tab->previewCanvas();
                            const glm::vec4 uv = preview != nullptr ? preview->lastUvRect() : glm::vec4(0, 0, 1, 1);
                            const bool croppedPreviewOk = preview != nullptr
                                && (uv != glm::vec4(0.0F, 0.0F, 1.0F, 1.0F))
                                && !preview->lastImage().isNull()
                                && preview->lastImage().width() < 64;

                            applyBtn->click();
                            QApplication::processEvents(QEventLoop::AllEvents, 30);
                            const std::string afterSliceSave = readFileBytes(flipAbs);
                            const bool savedUvOk = tab->applied()
                                && afterSliceSave.find("uvRect") != std::string::npos
                                && editorServices_->undo() && readFileBytes(flipAbs) == originalBytes
                                && editorServices_->redo() && readFileBytes(flipAbs) == afterSliceSave
                                && editorServices_->undo() && readFileBytes(flipAbs) == originalBytes;

                            Arc::Editor::closeSmokeDocument(viewportWorkspace_, tab);
                            QApplication::processEvents(QEventLoop::AllEvents, 20);
                            const bool tabsRestored = (workspaceTabs_->count() == 2);
                            spriteSheetSliceOk = gridOk && autoOk && appendedOk && croppedPreviewOk && savedUvOk && tabsRestored;
                            if (!spriteSheetSliceOk)
                            {
                                spdlog::warn(
                                    "Flipbook spriteSheetSlice detail: gridOk={}, autoOk={}, appendedOk={}, croppedPreviewOk={}, savedUvOk={}, tabsRestored={}",
                                    gridOk, autoOk, appendedOk, croppedPreviewOk, savedUvOk, tabsRestored);
                            }
                        }
                        else
                        {
                            spdlog::warn("Flipbook spriteSheetSlice: srcIdx < 0 (count={})", srcCombo->count());
                        }
                    }
                    else
                    {
                        spdlog::warn("Flipbook spriteSheetSlice: missing widget anchor");
                    }
                    if (flipbookEditorDialog_ != nullptr)
                        Arc::Editor::closeSmokeDocument(viewportWorkspace_, flipbookEditorDialog_.data());
                }
                else
                {
                    spdlog::warn("Flipbook spriteSheetSlice: tab null or not loaded (tab={}, loaded={})",
                        tab != nullptr, tab != nullptr && tab->loaded());
                }
            }
            else
            {
                spdlog::warn("Flipbook spriteSheetSlice: sheetReady={}, sheetRec={}", sheetReady, sheetRec != nullptr);
            }
        }
    }

    // 5. External file conflict + dynamic Play transition on open tab + stale document switch guard
    bool conflictAndContextGuardOk = false;
    {
        bool externalConflictOk = false;
        {
            Arc::Editor::FlipbookEditorWidget tab(*editorServices_, projectContext_, *assetRegistry_, flipId, []() {}, this);
            auto* applyBtn = tab.findChild<QPushButton*>("FlipbookApply");
            auto* statusLbl = tab.findChild<QLabel*>("FlipbookStatus");
            auto* durSpin = tab.findChild<QDoubleSpinBox*>("FlipbookFrameDuration");
            if (tab.loaded() && applyBtn && statusLbl && durSpin)
            {
                durSpin->setValue(0.55);
                const std::string externalBytes = originalBytes + "\n";
                std::string writeErr;
                setAssetScanPaused(true);
                static_cast<void>(Arc::Core::writeTextFileAtomic(flipAbs, externalBytes, &writeErr));
                applyBtn->click();
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                externalConflictOk = !tab.applied()
                    && statusLbl->property("warningBanner").toBool()
                    && !statusLbl->text().trimmed().isEmpty()
                    && readFileBytes(flipAbs) == externalBytes;
                static_cast<void>(Arc::Core::writeTextFileAtomic(flipAbs, originalBytes, &writeErr));
                setAssetScanPaused(false);
            }
        }

        bool dynamicPlayAndStaleDocOk = false;
        if (externalConflictOk)
        {
            // Ensure flipId has finished reimporting to Ready after the preceding EditFlipbookCommand/undo cycle
            scanAssets();
            static_cast<void>(waitUntil([&]() {
                processCompletedAssetImports();
                const auto* r = assetRegistry_->find(flipId);
                return r != nullptr && r->status == Arc::Assets::AssetImportStatus::Ready;
            }, 5000));

            openFlipbookEditor(flipId);
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            auto* tab = dynamic_cast<Arc::Editor::FlipbookEditorWidget*>(flipbookEditorDialog_.data());
            auto* applyBtn = tab != nullptr ? tab->findChild<QPushButton*>("FlipbookApply") : nullptr;
            auto* statusLbl = tab != nullptr ? tab->findChild<QLabel*>("FlipbookStatus") : nullptr;
            auto* durSpin = tab != nullptr ? tab->findChild<QDoubleSpinBox*>("FlipbookFrameDuration") : nullptr;
            if (tab && tab->loaded() && applyBtn && statusLbl && durSpin)
            {
                bool enteredPlay = false;
                bool turnedReadOnlyInPlay = false;
                if (editorServices_->enterPlayMode())
                {
                    enteredPlay = true;
                    QApplication::processEvents(QEventLoop::AllEvents, 20);
                    turnedReadOnlyInPlay = !applyBtn->isEnabled() && !durSpin->isEnabled();
                    static_cast<void>(editorServices_->stopPlayMode());
                    QApplication::processEvents(QEventLoop::AllEvents, 20);
                }
                durSpin->setValue(0.49);
                static_cast<void>(editorServices_->newScene("StaleFlipbookDocSmoke"));
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                applyBtn->click();
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                const bool tabVisible = tab->isVisible();
                const bool notApplied = !tab->applied();
                const bool warningBanner = statusLbl->property("warningBanner").toBool();
                const bool statusNonEmpty = !statusLbl->text().trimmed().isEmpty();
                const bool durPreserved = std::abs(durSpin->value() - 0.49) < 1e-4;
                const bool fileUnchanged = readFileBytes(flipAbs) == originalBytes;
                dynamicPlayAndStaleDocOk = enteredPlay
                    && turnedReadOnlyInPlay
                    && tabVisible
                    && notApplied
                    && warningBanner
                    && statusNonEmpty
                    && durPreserved
                    && fileUnchanged;
                if (!dynamicPlayAndStaleDocOk)
                {
                    spdlog::warn(
                        "Flipbook dynamicPlayAndStaleDoc detail: enteredPlay={}, turnedReadOnlyInPlay={}, tabVisible={}, notApplied={}, warningBanner={}, statusNonEmpty={}, durPreserved={}, fileUnchanged={}, currentTab={}, tabCount={}",
                        enteredPlay, turnedReadOnlyInPlay, tabVisible, notApplied, warningBanner, statusNonEmpty, durPreserved, fileUnchanged,
                        workspaceTabs_ != nullptr ? workspaceTabs_->currentIndex() : -1,
                        workspaceTabs_ != nullptr ? workspaceTabs_->count() : -1);
                }
            }
            if (flipbookEditorDialog_ != nullptr)
                Arc::Editor::closeSmokeDocument(viewportWorkspace_, flipbookEditorDialog_.data());
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        conflictAndContextGuardOk = externalConflictOk && dynamicPlayAndStaleDocOk && (workspaceTabs_->count() == 2);
        if (!conflictAndContextGuardOk)
        {
            spdlog::warn(
                "Flipbook conflictAndContextGuard detail: externalConflict={}, dynamicPlayAndStaleDoc={}, tabCount={}",
                externalConflictOk, dynamicPlayAndStaleDocOk, workspaceTabs_->count());
        }
    }

    const bool allOk = newFlipbookFlowOk && animatorInspectorOk
        && realEntryAndPlaybackOk && markerAndApplyUndoOk && spriteSheetSliceOk && conflictAndContextGuardOk;
    spdlog::info(
        "Flipbook & SpriteSheet 9H central tab smoke: passed={} (newFlipbookFlow={}, animatorInspector={}, realEntryAndPlayback={}, markerAndApplyUndo={}, spriteSheetSlice={}, conflictAndContextGuard={})",
        allOk, newFlipbookFlowOk, animatorInspectorOk, realEntryAndPlaybackOk, markerAndApplyUndoOk, spriteSheetSliceOk, conflictAndContextGuardOk);
    return allOk;
}
