#include "BgfxViewport.h"
#include "InspectorPanel.h"
#include "AssetImportDialog.h"
#include "AssetsPanel.h"

#include <QComboBox>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QMimeData>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>

bool MainWindow::runAssetImportUiSmokeTest()
{
    if (assetsPanel_ == nullptr || !assetRegistry_ || !editorServices_)
        return false;

    if(qEnvironmentVariableIsSet("ARC_ASSETS_BROWSER_SMOKE")){
        if(!projectContext_.root().filename().string().starts_with("ui9Q-test-"))return false;
        auto& scene=editorServices_->editScene();
        auto parent=scene.createEntity("Explorer");
        auto child=scene.createEntity("Explorer Sprite");
        scene.addComponent<Arc::Scene::SpriteComponent>(parent,Arc::Scene::SpriteComponent{});
        static_cast<void>(scene.setParent(child,parent));
        static_cast<void>(editorServices_->selectEntity(parent));
        return assetsPanel_->runBrowserSmoke(viewport_,inspectorPanel_);
    }
    auto waitUntil = [](auto predicate, int timeoutMs = 4000) -> bool {
        QElapsedTimer t;
        t.start();
        while (!predicate() && t.elapsed() < timeoutMs)
            QApplication::processEvents(QEventLoop::AllEvents, 10);
        return predicate();
    };

    // 1. Anchor presence & Edit/Play gating for AssetsImportFiles and AssetsImportFolder
    auto* filesAct = assetsPanel_->findChild<QAction*>("AssetsImportFiles");
    auto* folderAct = assetsPanel_->findChild<QAction*>("AssetsImportFolder");
    const auto trees = assetsPanel_->findChildren<QTreeWidget*>();
    const bool anchorsOk = filesAct != nullptr && folderAct != nullptr && trees.size() == 1;
    bool gateOk = anchorsOk && filesAct->isEnabled() && folderAct->isEnabled();
    if (gateOk && editorServices_->enterPlayMode())
    {
        QApplication::processEvents(QEventLoop::AllEvents, 15);
        gateOk = !filesAct->isEnabled() && !folderAct->isEnabled();
        static_cast<void>(editorServices_->stopPlayMode());
        QApplication::processEvents(QEventLoop::AllEvents, 15);
        gateOk = gateOk && filesAct->isEnabled() && folderAct->isEnabled();
    }

    // Prepare isolated external source fixtures in TEMP (retained, never auto-deleted)
    std::error_code ec;
    const auto smokeId = Arc::Core::Uuid::generate().toString().substr(0, 8);
    const std::filesystem::path extRoot = std::filesystem::temp_directory_path(ec) / ("arc_ui_import_smoke_" + smokeId);
    const std::filesystem::path srcFolder = extRoot / "SamplePack";
    const std::filesystem::path srcSub = srcFolder / "Scripts";
    const std::filesystem::path srcLogs = srcFolder / "Logs";
    const std::filesystem::path srcEmpty = extRoot / "EmptyFolder";
    const std::filesystem::path srcLoose = extRoot / "LooseNote.lua";
    const std::filesystem::path srcDropFile = extRoot / "DroppedItem.lua";
    const std::filesystem::path srcDropFolder = extRoot / "DroppedFolder";
    const std::filesystem::path srcLargeDir = extRoot / "LargePreviewDir";
    std::filesystem::create_directories(srcSub, ec);
    std::filesystem::create_directories(srcLogs, ec);
    std::filesystem::create_directories(srcEmpty, ec);
    std::filesystem::create_directories(srcDropFolder, ec);
    static_cast<void>(Arc::Core::writeTextFileAtomic(srcSub / "Hello.lua", "return {}\n"));
    static_cast<void>(Arc::Core::writeTextFileAtomic(srcFolder / "ignored.tmp", "temp\n"));
    static_cast<void>(Arc::Core::writeTextFileAtomic(srcLogs / "trace.log", "log\n"));
    static_cast<void>(Arc::Core::writeTextFileAtomic(srcLoose, "return { ok = true }\n"));
    static_cast<void>(Arc::Core::writeTextFileAtomic(srcDropFile, "return { dropped = true }\n"));
    static_cast<void>(Arc::Core::writeTextFileAtomic(srcDropFolder / "Nested.lua", "return { nested = true }\n"));
    for (int d = 0; d < 12; ++d)
    {
        const auto sub = srcLargeDir / ("Sub_" + std::to_string(d));
        std::filesystem::create_directories(sub, ec);
        for (int f = 0; f < 30; ++f)
        {
            static_cast<void>(Arc::Core::writeTextFileAtomic(
                sub / ("Item_" + std::to_string(f) + ".lua"),
                "return { idx = " + std::to_string(d * 30 + f) + " }\n"));
        }
    }

    const std::filesystem::path destRel = std::filesystem::path("ImportSmoke_" + smokeId);
    const std::filesystem::path destAbs = projectContext_.assetsPath() / destRel;

    // 2. Large directory preview => immediate dialog close (must cancel & close without blocking UI)
    bool largeDirCloseOk = false;
    {
        QElapsedTimer closeTimer;
        {
            Arc::Editor::AssetImportDialog dlg(
                projectContext_.assetsPath(), *assetRegistry_, {srcLargeDir}, destRel / "LargeCancel",
                []() {}, []() { return true; }, [](bool) {}, this);
            closeTimer.start();
            dlg.reject();
        }
        const qint64 closeElapsedMs = closeTimer.elapsed();
        QApplication::processEvents(QEventLoop::AllEvents, 30);
        largeDirCloseOk = closeElapsedMs < 500
            && !std::filesystem::exists(destAbs / "LargeCancel", ec);
    }

    // 3. Rapid consecutive reopen + preview-completion/close race (must stay crash-free and settle cleanly)
    bool reopenAndRaceOk = false;
    {
        for (int round = 0; round < 3; ++round)
        {
            Arc::Editor::AssetImportDialog dlg(
                projectContext_.assetsPath(), *assetRegistry_, {srcLargeDir}, destRel / "ReopenCancel",
                []() {}, []() { return true; }, [](bool) {}, this);
            QApplication::processEvents(QEventLoop::AllEvents, 5);
            dlg.reject();
        }
        // Final reopen completes preview normally and shows entries
        Arc::Editor::AssetImportDialog finalDlg(
            projectContext_.assetsPath(), *assetRegistry_, {srcFolder}, destRel,
            []() {}, []() { return true; }, [](bool) {}, this);
        auto* preview = finalDlg.findChild<QTableWidget*>("AssetsImportPreview");
        auto* confirm = finalDlg.findChild<QPushButton*>("AssetsImportConfirm");
        const bool ready = waitUntil([&]() { return !finalDlg.isBusy(); });
        reopenAndRaceOk = ready && preview != nullptr && confirm != nullptr
            && confirm->isEnabled() && preview->rowCount() >= 3;
        finalDlg.reject();
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        reopenAndRaceOk = reopenAndRaceOk && !std::filesystem::exists(destAbs, ec);
    }

    // 4. Folder import with scan-pause verification, exclusions, and results check
    bool folderImportOk = false;
    int pauseTrueCount = 0;
    int pauseFalseCount = 0;
    int copiedCallbackCount = 0;
    {
        Arc::Editor::AssetImportDialog dlg(
            projectContext_.assetsPath(), *assetRegistry_, {srcFolder}, destRel,
            [&]() { ++copiedCallbackCount; scanAssets(); },
            [this, session = projectContext_.sessionId()]() {
                return !projectClosing_ && editorServices_->isEditing() && projectContext_.sessionId() == session;
            },
            [&](bool paused) {
                if (paused) ++pauseTrueCount;
                else ++pauseFalseCount;
                setAssetScanPaused(paused);
            },
            this);
        auto* confirm = dlg.findChild<QPushButton*>("AssetsImportConfirm");
        auto* results = dlg.findChild<QTableWidget*>("AssetsImportResults");
        const bool ready = waitUntil([&]() { return !dlg.isBusy(); });
        if (ready && confirm != nullptr && confirm->isEnabled())
        {
            confirm->click();
            const bool done = waitUntil([&]() { return !dlg.isBusy() && dlg.copiedAnyFiles(); });
            folderImportOk = done
                && results != nullptr && results->rowCount() >= 3
                && pauseTrueCount == 1 && pauseFalseCount == 1 && copiedCallbackCount == 1
                && std::filesystem::is_regular_file(destAbs / "SamplePack" / "Scripts" / "Hello.lua", ec)
                && !std::filesystem::exists(destAbs / "SamplePack" / "ignored.tmp", ec)
                && !std::filesystem::exists(destAbs / "SamplePack" / "Logs", ec);
        }
    }

    // 5. Conflict Reject vs SkipExisting + coalesced async preview generation stale-drop
    bool conflictAndStaleOk = false;
    {
        Arc::Editor::AssetImportDialog dlg(
            projectContext_.assetsPath(), *assetRegistry_, {srcFolder}, destRel,
            []() {}, []() { return true; }, [](bool) {}, this);
        auto* policy = dlg.findChild<QComboBox*>("AssetsImportConflictPolicy");
        auto* confirm = dlg.findChild<QPushButton*>("AssetsImportConfirm");
        const bool firstDone = waitUntil([&]() { return !dlg.isBusy(); });
        const bool rejectDisabled = firstDone && confirm != nullptr && !confirm->isEnabled();
        if (rejectDisabled && policy != nullptr)
        {
            policy->setCurrentIndex(1); // SkipExisting
            policy->setCurrentIndex(0); // Reject
            policy->setCurrentIndex(1); // SkipExisting
            const auto expectedGen = dlg.previewGeneration();
            const bool settled = waitUntil([&]() {
                return !dlg.isBusy() && dlg.completedPreviewGeneration() == expectedGen;
            });
            conflictAndStaleOk = settled && !confirm->isEnabled();
        }
    }

    // 6. Pure empty directory import allowed & succeeds
    bool emptyDirOk = false;
    {
        Arc::Editor::AssetImportDialog dlg(
            projectContext_.assetsPath(), *assetRegistry_, {srcEmpty}, destRel,
            [this]() { scanAssets(); }, []() { return true; }, [](bool) {}, this);
        auto* confirm = dlg.findChild<QPushButton*>("AssetsImportConfirm");
        const bool ready = waitUntil([&]() { return !dlg.isBusy(); });
        if (ready && confirm != nullptr && confirm->isEnabled())
        {
            confirm->click();
            const bool done = waitUntil([&]() { return !dlg.isBusy() && dlg.lastExecutionSucceeded(); });
            emptyDirOk = done && std::filesystem::is_directory(destAbs / "EmptyFolder", ec);
        }
    }

    // 7. Project switch during preview AND mid-copy session switch guard
    bool sessionSwitchGuardOk = false;
    {
        bool previewSessionValid = true;
        Arc::Editor::AssetImportDialog previewDlg(
            projectContext_.assetsPath(), *assetRegistry_, {srcLoose}, destRel / "PreviewSessionGuard",
            []() {}, [&]() { return previewSessionValid; }, [](bool) {}, this);
        // Switch project while preview is in flight on executor
        previewSessionValid = false;
        const bool previewSettled = waitUntil([&]() { return !previewDlg.isBusy(); });
        auto* previewConfirm = previewDlg.findChild<QPushButton*>("AssetsImportConfirm");
        const bool previewGuarded = previewSettled && previewConfirm != nullptr && !previewConfirm->isEnabled();

        bool copySessionValid = true;
        bool pauseTriggered = false;
        bool resumeTriggered = false;
        int commitCalls = 0;
        const std::filesystem::path guardDest = destRel / "MidCopySessionGuard";
        Arc::Editor::AssetImportDialog copyDlg(
            projectContext_.assetsPath(), *assetRegistry_, {srcLoose}, guardDest,
            [&]() { ++commitCalls; },
            [&]() { return copySessionValid; },
            [&](bool paused) {
                if (paused)
                {
                    pauseTriggered = true;
                    copySessionValid = false; // Invalidate session AFTER copy has started
                }
                else
                {
                    resumeTriggered = true;
                }
            },
            this);
        auto* copyConfirm = copyDlg.findChild<QPushButton*>("AssetsImportConfirm");
        const bool copyReady = waitUntil([&]() { return !copyDlg.isBusy(); });
        bool copyGuarded = false;
        if (copyReady && copyConfirm != nullptr && copyConfirm->isEnabled())
        {
            copyConfirm->click();
            const bool finished = waitUntil([&]() { return resumeTriggered && !copyDlg.isBusy(); });
            copyGuarded = finished && pauseTriggered && resumeTriggered
                && commitCalls == 0 && !copyDlg.copiedAnyFiles();
        }
        sessionSwitchGuardOk = previewGuarded && copyGuarded;
    }

    // 8. Real mixed file + directory Drop on AssetsPanel's sole QTreeWidget using computed geometry
    bool mixedDropImportOk = false;
    if (!trees.isEmpty())
    {
        auto* single=assetsPanel_->findChild<QAction*>("AssetsSingleColumn");
        if(!single)return false;
        const bool prior=single->isChecked();
        single->setChecked(true);
        QTreeWidget* tree = trees.front();
        if(!waitUntil([&]{return tree->isVisible() && tree->viewport()->height()>0;}))return false;
        tree->doItemsLayout();
        QWidget* vp = tree->viewport();
        QPoint dropPoint = vp->rect().center();
        std::filesystem::path expectedDropBase = projectContext_.assetsPath();
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
        {
            QTreeWidgetItem* item = tree->topLevelItem(i);
            if (item != nullptr && item->text(0) == QString::fromStdString(destRel.string()))
            {
                tree->scrollToItem(item);
                const QRect itemRect = tree->visualItemRect(item);
                if (itemRect.isValid() && vp->rect().contains(itemRect.center()))
                {
                    dropPoint = itemRect.center();
                    expectedDropBase = destAbs;
                }
                break;
            }
        }

        QMimeData mime;
        mime.setUrls({
            QUrl::fromLocalFile(QString::fromStdWString(srcDropFile.wstring())),
            QUrl::fromLocalFile(QString::fromStdWString(srcDropFolder.wstring())),
        });

        QDragEnterEvent enter(dropPoint, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &enter);
        QDragMoveEvent move(dropPoint, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &move);

        bool dialogConfirmed = false;
        bool dialogResultsPopulated = false;
        QTimer modalDriver;
        modalDriver.setInterval(25);
        int driverTicks = 0;
        bool confirmClicked = false;
        QObject::connect(&modalDriver, &QTimer::timeout, &modalDriver, [&]() {
            ++driverTicks;
            Arc::Editor::AssetImportDialog* activeDlg = nullptr;
            for (QWidget* w : QApplication::topLevelWidgets())
            {
                if (auto* d = dynamic_cast<Arc::Editor::AssetImportDialog*>(w); d != nullptr && d->isVisible())
                {
                    activeDlg = d;
                    break;
                }
            }
            if (activeDlg == nullptr)
            {
                if (driverTicks > 120)
                    modalDriver.stop();
                return;
            }
            auto* confirm = activeDlg->findChild<QPushButton*>("AssetsImportConfirm");
            auto* results = activeDlg->findChild<QTableWidget*>("AssetsImportResults");
            if (!confirmClicked && !activeDlg->isBusy() && confirm != nullptr && confirm->isEnabled())
            {
                confirmClicked = true;
                confirm->click();
                return;
            }
            if (confirmClicked && !activeDlg->isBusy())
            {
                dialogConfirmed = activeDlg->lastExecutionSucceeded() && activeDlg->copiedAnyFiles();
                dialogResultsPopulated = results != nullptr && results->rowCount() >= 2;
                modalDriver.stop();
                activeDlg->accept();
                return;
            }
            if (driverTicks > 160)
            {
                modalDriver.stop();
                activeDlg->reject();
            }
        });
        modalDriver.start();

        QDropEvent drop(dropPoint, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &drop);
        const bool dropDone = waitUntil([&]() { return !modalDriver.isActive(); }, 5000);
        modalDriver.stop();

        mixedDropImportOk = enter.isAccepted() && move.isAccepted() && drop.isAccepted()
            && dropDone && dialogConfirmed && dialogResultsPopulated
            && std::filesystem::is_regular_file(expectedDropBase / "DroppedItem.lua", ec)
            && std::filesystem::is_regular_file(expectedDropBase / "DroppedFolder" / "Nested.lua", ec);
        single->setChecked(prior);
    }

    // Fixtures are intentionally retained (no remove_all directory cleanup).
    scanAssets();

    const bool allOk = anchorsOk && gateOk && largeDirCloseOk && reopenAndRaceOk
        && folderImportOk && conflictAndStaleOk && emptyDirOk && sessionSwitchGuardOk && mixedDropImportOk;
    spdlog::info(
        "Asset import UI 6-anchor smoke: passed={} (anchors={}, gate={}, largeDirClose={}, reopenRace={}, folder={}, conflictStale={}, emptyDir={}, sessionSwitchGuard={}, mixedDropImport={})",
        allOk, anchorsOk, gateOk, largeDirCloseOk, reopenAndRaceOk, folderImportOk, conflictAndStaleOk, emptyDirOk, sessionSwitchGuardOk, mixedDropImportOk);
    return allOk;
}
