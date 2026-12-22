#include "AssetImportDialog.h"
#include "ModelCollisionDialog.h"
#include "SkeletonPreviewDialog.h"
#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorSettings.h"
#include "EditorTheme.h"
#include "WelcomeDialog.h"
#include <Arc/Core/BuildInfo.h>
#include <Arc/Core/CrashCapture.h>
#include <Arc/Core/Diagnostics.h>
#include <Arc/AI/ProviderSampleEntry.h>
#include <Arc/Project/ProjectService.h>
#include <Arc/Editor/ProjectTemplates.h>
#include <Arc/Renderer/Screenshot.h>

#include "MainWindow.h"

#include <QApplication>
#include <QCursor>
#include <QFileInfo>
#include <QMessageBox>
#include <QTimer>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

int main(int argc, char* argv[])
{
    if (const auto sample = Arc::AI::providerSampleEntry(argc, argv, std::filesystem::absolute(Arc::Core::pathFromUtf8(argv[0])).parent_path()))
        return *sample;

    QApplication application(argc, argv);
    QCoreApplication::setOrganizationName("ArcEngine");
    QCoreApplication::setApplicationName("ArcEditor");

    bool runViewportSmokeTest = false;
    bool runAssetLoadSmokeTest = false;
    bool forceWelcome = false;
    std::optional<std::filesystem::path> assistantSmokeReport;
    std::optional<std::filesystem::path> levelSmokeReport;
    std::optional<std::filesystem::path> diagnosticsUiSmokeReport;
    std::optional<std::filesystem::path> sceneGridSmokeReport;
    std::optional<std::filesystem::path> projectFile;
    QString languageOverride;

    const QStringList arguments = application.arguments();
    for (qsizetype index = 1; index < arguments.size(); ++index)
    {
        const std::string argumentStorage = arguments[index].toUtf8().toStdString();
        const std::string_view argument(argumentStorage);
        if (argument == "--viewport-smoke-test")
        {
            runViewportSmokeTest = true;
        }
        else if (argument == "--asset-load-smoke-test")
            runAssetLoadSmokeTest = true;
        else if (argument == "--welcome")
            forceWelcome = true;
        else if (argument == "--editor-ai-smoke-report" && index + 1 < arguments.size())
            assistantSmokeReport = std::filesystem::path(arguments[++index].toStdWString());
        else if (argument == "--level-smoke-report" && index + 1 < arguments.size())
            levelSmokeReport = std::filesystem::path(arguments[++index].toStdWString());
        else if (argument == "--diagnostics-ui-smoke-report" && index + 1 < arguments.size())
            diagnosticsUiSmokeReport = std::filesystem::path(arguments[++index].toStdWString());
        else if (argument == "--scene-grid-smoke-report" && index + 1 < arguments.size())
            sceneGridSmokeReport = std::filesystem::path(arguments[++index].toStdWString());
        else if (argument == "--language" && index + 1 < arguments.size())
        {
            languageOverride = arguments[++index];
            if (languageOverride != "auto" && languageOverride != "zh_CN" && languageOverride != "en")
                return 2;
        }
        else if (argument == "--project" && index + 1 < arguments.size())
        {
            projectFile = std::filesystem::path(arguments[++index].toStdWString());
        }
        else if (!argument.starts_with('-') && !projectFile.has_value())
        {
            projectFile = std::filesystem::path(arguments[index].toStdWString());
        }
    }

    // Initialize language from global ArcEditor.ini (with optional CLI override)
    Arc::Editor::Settings::initializeLanguage({}, languageOverride);
    Arc::Editor::I18n::StandardButtonTranslator buttonTranslator;
    application.installTranslator(&buttonTranslator);
    Arc::Editor::Theme::applyToApplication(application);
    application.setWindowIcon(Arc::Editor::Icons::appWindowIcon());
    // Qt 6.11.3 Debug asserts while materializing bitmap-based dock and
    // splitter cursors on Windows. An override keeps all interactions on the
    // native arrow cursor without changing drag or resize behavior.
    QApplication::setOverrideCursor(QCursor(Qt::ArrowCursor));
    Arc::Core::initializeLogging();

    // Install process-wide native crash capture while process is healthy
    Arc::Core::CrashCapture crashCapture;
    {
        const std::filesystem::path crashDir =
            std::filesystem::path(QCoreApplication::applicationDirPath().toStdWString()) / "Logs" / "Crashes";
        const std::string buildId =
            std::string(Arc::Core::version()) + " (" + __DATE__ + " " + __TIME__ + ")";
        std::string crashError;
        if (!crashCapture.install(crashDir, buildId, crashError))
        {
            Arc::Core::Diagnostic d;
            d.code = Arc::Core::DiagnosticCode::CrashCaptureUnavailable;
            d.severity = Arc::Core::DiagnosticSeverity::Warning;
            d.system = Arc::Core::DiagnosticSystem::Core;
            d.disposition = Arc::Core::DiagnosticDisposition::None;
            d.message = crashError.empty() ? "Native crash capture could not be installed." : crashError;
            Arc::Core::diagnostics().publish(std::move(d));
        }
    }

    Arc::Project::ProjectService projects;
    std::string projectError;
    if (diagnosticsUiSmokeReport && qEnvironmentVariableIsSet("ARC_EXTERNAL_SCRIPT_SMOKE"))
    {
        const auto batch = std::filesystem::path(application.applicationDirPath().toStdWString());
        const auto target = batch / "UI062 Project" / "UI062.arcproj";
        if (!std::filesystem::is_regular_file(batch / ".ui062-fixture")
            || !Arc::Editor::createProjectFromTemplate(projects, target, "UI062", "blank-2d", {}, projectError))
            return 3;
    }
    else if (projectFile.has_value())
    {
        if (!projects.open(*projectFile, &projectError))
        {
            QMessageBox::critical(
                nullptr,
                Arc::Editor::I18n::translate("Unable to Open Project"),
                QString::fromStdString(projectError));
            return 2;
        }
    }
    else
    {
        // Zero-popup fast path: reopen last valid project automatically unless --welcome or disabled
        bool reopened = false;
        if (!forceWelcome && Arc::Editor::Settings::reopenLastProject())
        {
            const QStringList recents = Arc::Editor::Settings::recentProjects();
            if (!recents.isEmpty())
            {
                const QString lastPath = recents.front();
                const QFileInfo info(lastPath);
                if (info.exists() && info.isFile()
                    && projects.open(std::filesystem::path(lastPath.toStdWString()), &projectError))
                {
                    reopened = true;
                }
            }
        }
        if (!reopened)
        {
            Arc::Editor::WelcomeDialog welcome(projects, languageOverride);
            if (welcome.exec() != QDialog::Accepted || !projects.context())
                return 0;
        }
    }

    // Migrate legacy per-project interface/language once if global ArcEditor.ini had no preference yet
    Arc::Editor::Settings::initializeLanguage(
        QString::fromStdWString((projects.context()->settingsPath() / "Editor.ini").wstring()),
        languageOverride);

    const bool restoreSession = !runViewportSmokeTest
        && !runAssetLoadSmokeTest
        && !assistantSmokeReport
        && !levelSmokeReport
        && !diagnosticsUiSmokeReport
        && !sceneGridSmokeReport;
    // Declare only the GPU events used by this opt-in smoke path. Respect an
    // explicit event selection (including an empty one for negative tests).
    if (!qEnvironmentVariableIsEmpty("ARC_SCREENSHOT_DIR") &&
        !qEnvironmentVariableIsSet("ARC_SCREENSHOT_EVENTS"))
    {
        const auto mode = qgetenv("ARC_VIEWPORT_FILTER_SMOKE");
        if (levelSmokeReport)
            qputenv("ARC_SCREENSHOT_EVENTS", "marquee");
        else if (runViewportSmokeTest && qEnvironmentVariableIsSet("ARC_LIGHTING_SMOKE") &&
                 !qEnvironmentVariableIsSet("ARC_LIGHT_PRESET_SMOKE"))
            qputenv("ARC_SCREENSHOT_EVENTS", "transition");
        else if (sceneGridSmokeReport && qEnvironmentVariableIsSet("ARC_HD2D_SMOKE"))
            qputenv("ARC_SCREENSHOT_EVENTS", qEnvironmentVariableIsSet("ARC_HD2D_HOLD") ? "gizmo" : "transition");
        else if (sceneGridSmokeReport && !qEnvironmentVariableIsSet("ARC_ATLAS_MERGE_SMOKE") &&
                 !qEnvironmentVariableIsSet("ARC_ICON_REOPEN") &&
                 mode != "legacy" && mode != "corrupt" && mode != "extra")
            qputenv("ARC_SCREENSHOT_EVENTS", "transition");
    }

    int exitCode;
    {
        MainWindow window(*projects.context(), restoreSession);
        if (restoreSession)
        {
            const bool maximized = Arc::Editor::Settings::restoreWindowGeometry(window);
            if (maximized)
                window.showMaximized();
            else
                window.show();
        }
        else
        {
            window.show();
        }

        if (runViewportSmokeTest)
            QTimer::singleShot(0, &window, &MainWindow::startViewportSmokeTest);
        if (runAssetLoadSmokeTest)
            QTimer::singleShot(0, &window, &MainWindow::startAssetLoadSmokeTest);
        if (assistantSmokeReport)
            QTimer::singleShot(500, &window, [&window, path = *assistantSmokeReport] { window.startAssistantSmokeTest(path); });
        if (levelSmokeReport)
            QTimer::singleShot(500, &window, [&window, path = *levelSmokeReport] { window.startLevelSmokeTest(path); });
        if (diagnosticsUiSmokeReport)
            QTimer::singleShot(500, &window, [&window, path = *diagnosticsUiSmokeReport] { window.startDiagnosticsUiSmokeTest(path); });
        if (sceneGridSmokeReport)
            QTimer::singleShot(500, &window, [&window, path = *sceneGridSmokeReport] { window.startSceneGridSmokeTest(path); });

        QObject::connect(&application, &QCoreApplication::aboutToQuit, []() {
            Arc::Editor::AssetImportPreviewExecutor::instance().shutdown();
            Arc::Editor::ModelCollisionPreviewExecutor::instance().shutdown();
            Arc::Editor::SkeletonPreviewExecutor::instance().shutdown();
        });

        exitCode = application.exec();
        Arc::Editor::AssetImportPreviewExecutor::instance().shutdown();
        Arc::Editor::ModelCollisionPreviewExecutor::instance().shutdown();
        Arc::Editor::SkeletonPreviewExecutor::instance().shutdown();
    } // MainWindow owns the renderer. Drain GPU callbacks before closing the manifest.
    return Arc::Rendering::Screenshot::finish(exitCode);
}

#include "ModelCollisionSmoke.inl"
#include "CompoundCollisionSmoke.inl"
#include "AssetImportSmoke.inl"
#include "SkeletonPreviewSmoke.inl"
