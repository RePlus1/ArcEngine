#include "DockTitleBar.h"
#include "EditorRenderContext.h"
#include "FrameProfilerPanel.h"
#include "MainWindow.h"

#include <Arc/Editor/EditorServices.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Core/Path.h>
#include <spdlog/spdlog.h>

#include <QApplication>
#include <QCheckBox>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

void MainWindow::setupProfilerDock(const Qt::DockWidgetAreas allowedDockAreas)
{
    profilerDock_ = new QDockWidget(Arc::Editor::I18n::translate("Profiler"), this);
    profilerDock_->setObjectName("ProfilerDock");
    profilerDock_->setAllowedAreas(allowedDockAreas);
    profilerDock_->setTitleBarWidget(new DockTitleBar(
        profilerDock_, this, Arc::Editor::Icons::Id::Profiler));
    Arc::Editor::FrameProfilerPanel::Backend profilerBackend;
    profilerBackend.runtimeProfiler = [this]() -> Arc::Core::FrameProfiler* {
        return (!projectClosing_ && editorServices_) ? &editorServices_->runtimeFrameProfiler() : nullptr;
    };
    profilerBackend.configureRender = [this](const bool enabled, const double thresholdMs) {
        return (!projectClosing_ && renderContext_)
            ? renderContext_->configureFrameProfiling(enabled, thresholdMs)
            : false;
    };
    profilerBackend.renderSnapshot = [this]() {
        return (!projectClosing_ && renderContext_)
            ? renderContext_->frameProfile()
            : Arc::Core::FrameProfileSnapshot{};
    };
    profilerBackend.clearRender = [this]() {
        if (!projectClosing_ && renderContext_)
            renderContext_->clearFrameProfile();
    };
    profilerPanel_ = new Arc::Editor::FrameProfilerPanel(std::move(profilerBackend), profilerDock_);
    profilerDock_->setWidget(profilerPanel_);
    addDockWidget(Qt::BottomDockWidgetArea, profilerDock_);
    tabifyDockWidget(problemsDock_, profilerDock_);
}

void MainWindow::notifyProfilerContextChanged(const bool clearRender)
{
    if (profilerPanel_ != nullptr)
        profilerPanel_->onContextChanged(clearRender);
}

void MainWindow::refreshProfilerPanel()
{
    if (profilerPanel_ != nullptr)
        profilerPanel_->refreshNow();
}

void MainWindow::shutdownProfilerPanel()
{
    if (profilerPanel_ != nullptr)
        profilerPanel_->shutdown();
}

bool MainWindow::runFrameProfilerUiSmokeTest()
{
    auto waitUntil = [](auto&& predicate, const int timeoutMs) -> bool {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < timeoutMs)
        {
            if (predicate())
                return true;
            QEventLoop loop;
            QTimer::singleShot(25, &loop, &QEventLoop::quit);
            loop.exec();
        }
        return predicate();
    };

    const bool dockPresent = (profilerDock_ != nullptr)
        && (profilerDock_->objectName() == QStringLiteral("ProfilerDock"))
        && (profilerPanel_ != nullptr);
    if (!dockPresent)
    {
        spdlog::warn("FrameProfiler UI smoke: ProfilerDock or FrameProfilerPanel missing");
        return false;
    }

    auto* enabledCheck = profilerPanel_->findChild<QCheckBox*>("FrameProfilerEnabled");
    auto* historyWidget = profilerPanel_->findChild<QWidget*>("FrameProfilerHistory");
    auto* hitchesTable = profilerPanel_->findChild<QTableWidget*>("FrameProfilerHitches");
    auto* stagesTable = profilerPanel_->findChild<QTableWidget*>("FrameProfilerStages");
    auto* gpuStatus = profilerPanel_->findChild<QLabel*>("FrameProfilerGpuStatus");
    auto* clearBtn = profilerPanel_->findChild<QPushButton*>("FrameProfilerClear");
    auto* exportBtn = profilerPanel_->findChild<QPushButton*>("FrameProfilerExport");

    const bool anchorsOk = (enabledCheck != nullptr)
        && (historyWidget != nullptr)
        && (hitchesTable != nullptr)
        && (stagesTable != nullptr)
        && (stagesTable->rowCount() == static_cast<int>(Arc::Core::FrameStage::Count))
        && (gpuStatus != nullptr)
        && (clearBtn != nullptr)
        && (exportBtn != nullptr)
        && (workspaceTabs_ != nullptr && workspaceTabs_->count() == 2);

    const bool envEnabled = qEnvironmentVariable("ARC_FRAME_PROFILING") == QStringLiteral("1");
    const bool defaultOffOk = envEnabled
        || (!enabledCheck->isChecked()
            && !editorServices_->runtimeFrameProfiler().enabled()
            && !renderContext_->frameProfile().enabled);

    const bool dirtyBefore = editorServices_->isDirty();
    const std::size_t undoBefore = editorServices_->commandHistory().undoCount();

    profilerDock_->show();
    profilerDock_->raise();
    QApplication::processEvents(QEventLoop::AllEvents, 20);

    enabledCheck->setChecked(true);
    QApplication::processEvents(QEventLoop::AllEvents, 20);

    const bool noSceneMutationOk = (editorServices_->isDirty() == dirtyBefore)
        && (editorServices_->commandHistory().undoCount() == undoBefore);

    const bool renderFramesOk = waitUntil([this]() {
        return renderContext_ != nullptr && renderContext_->frameProfile().totalFrames > 0;
    }, 2500);
    profilerPanel_->refreshNow();
    QApplication::processEvents(QEventLoop::AllEvents, 20);
    const bool renderUiOk = renderFramesOk && !gpuStatus->text().trimmed().isEmpty();

    // Verify Runtime source in Play mode produces frames and clears on Stop
    profilerPanel_->setSource(Arc::Editor::FrameProfilerPanel::SourceKind::Runtime);
    QApplication::processEvents(QEventLoop::AllEvents, 20);
    bool runtimeFramesOk = false;
    bool stopClearedOk = false;
    if (editorServices_->enterPlayMode())
    {
        for (int i = 0; i < 4; ++i)
            static_cast<void>(editorServices_->tickRuntime(1.0 / 60.0));
        runtimeFramesOk = waitUntil([this]() {
            return editorServices_->runtimeFrameProfiler().snapshot().totalFrames > 0;
        }, 1500);
        profilerPanel_->refreshNow();
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        static_cast<void>(editorServices_->stopPlayMode());
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        stopClearedOk = (editorServices_->runtimeFrameProfiler().snapshot().totalFrames == 0);
    }

    // Switch back to Render, wait for frames, verify CSV export and Clear
    profilerPanel_->setSource(Arc::Editor::FrameProfilerPanel::SourceKind::Render);
    QApplication::processEvents(QEventLoop::AllEvents, 20);
    const bool renderAfterStopOk = waitUntil([this]() {
        return renderContext_ != nullptr && renderContext_->frameProfile().totalFrames > 0;
    }, 2500);
    profilerPanel_->refreshNow();

    const auto output = Arc::Core::pathFromUtf8(qgetenv("ARC_TEST_OUTPUT").toStdString());
    const auto csvPath = output / "frame_profiler_smoke.csv";
    std::error_code ec;
    // The panel exporter truncates its target. Reserve a new file in this case
    // first, and retain the result even if a later assertion fails.
    std::string reservationError;
    const bool reserved = renderAfterStopOk && output.is_absolute()
        && std::filesystem::is_directory(output, ec)
        && Arc::Core::writeNewTextFileAtomic(csvPath, "", &reservationError);
    if (renderAfterStopOk && !reserved)
        spdlog::error("FrameProfiler smoke needs a writable absolute ARC_TEST_OUTPUT and a new CSV: {}",
                      !reservationError.empty() ? reservationError : ec ? ec.message() : "invalid directory");
    QString exportErr;
    bool exportOk = reserved && profilerPanel_->exportCsvToPath(csvPath, &exportErr);
    if (exportOk)
    {
        std::ifstream ifs(csvPath, std::ios::binary);
        std::ostringstream ss;
        ss << ifs.rdbuf();
        const std::string content = ss.str();
        const bool hasHeader = content.rfind("session,sequence,wall_ms,interval_ms,hitch,", 0) == 0;
        std::size_t newlineCount = 0;
        for (const char ch : content)
        {
            if (ch == '\n')
                ++newlineCount;
        }
        const std::string assetsStr = projectContext_.assetsPath().string();
        const bool noPathLeak = assetsStr.empty() || content.find(assetsStr) == std::string::npos;
        exportOk = hasHeader && (newlineCount >= 2) && noPathLeak;
        ifs.close();
    }

    const auto renderBefore = renderContext_->frameProfile();
    const auto runtimeBefore = editorServices_->runtimeFrameProfiler().snapshot();
    clearBtn->click();
    // The next event can already submit a frame. Check reset synchronously.
    const auto renderReset = renderContext_->frameProfile();
    const auto runtimeReset = editorServices_->runtimeFrameProfiler().snapshot();
    const auto reset = [](const auto& before, const auto& after) {
        return before.enabled && after.enabled == before.enabled && after.session > before.session
            && !after.totalFrames && !after.overwrittenFrames && !after.overwrittenHitches
            && after.frames.empty() && after.hitches.empty();
    };
    const bool cleared = renderBefore.totalFrames && !renderBefore.frames.empty()
        && reset(renderBefore, renderReset) && reset(runtimeBefore, runtimeReset);
    QApplication::processEvents(QEventLoop::AllEvents, 20);
    const bool resumed = waitUntil([this] { return renderContext_->frameProfile().totalFrames > 0; }, 2500);
    const auto renderAfter = renderContext_->frameProfile();
    const auto runtimeAfter = editorServices_->runtimeFrameProfiler().snapshot();
    const auto fresh = [](const auto& start, const auto& now) {
        if (now.session != start.session || !now.enabled) return false;
        for (const auto& sample : now.frames) if (sample.session != start.session) return false;
        for (const auto& sample : now.hitches) if (sample.session != start.session) return false;
        return true;
    };
    const bool clearOk = cleared && resumed && !renderAfter.frames.empty()
        && fresh(renderReset, renderAfter) && fresh(runtimeReset, runtimeAfter);
    for (const auto* profile : {&renderBefore, &renderReset, &renderAfter,
                                &runtimeBefore, &runtimeReset, &runtimeAfter})
        spdlog::info("Clear (Render then Runtime, before/reset/after): session={} enabled={} total={} frames={} hitches={} overwritten={}/{}",
            profile->session, profile->enabled, profile->totalFrames, profile->frames.size(),
            profile->hitches.size(), profile->overwrittenFrames, profile->overwrittenHitches);

    // Restore clean default state
    if (!envEnabled)
        enabledCheck->setChecked(false);
    if (assetsDock_ != nullptr)
        assetsDock_->raise();
    QApplication::processEvents(QEventLoop::AllEvents, 20);

    const bool passed = anchorsOk
        && defaultOffOk
        && noSceneMutationOk
        && renderUiOk
        && runtimeFramesOk
        && stopClearedOk
        && exportOk
        && clearOk;

    spdlog::info(
        "FrameProfiler UI smoke: passed={} (anchors={}, defaultOff={}, noSceneMutation={}, renderUi={}, runtimeFrames={}, stopCleared={}, export={}, clear={})",
        passed, anchorsOk, defaultOffOk, noSceneMutationOk, renderUiOk, runtimeFramesOk, stopClearedOk, exportOk, clearOk);
    return passed;
}
