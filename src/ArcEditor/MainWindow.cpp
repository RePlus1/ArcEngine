#include "EditorLanguage.h"
#include "EditorSettings.h"
#include <QFile>
#include "MainWindow.h"
#include "CustomTitleBar.h"
#include "DockTitleBar.h"
#include "EditorIcons.h"
#include "EditorTheme.h"
#include "ViewportWorkspace.h"
#include <QProcess>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>

#include "AssetsPanel.h"
#include "LogicGraphDialog.h"
#include "AssistantPanel.h"
#include "AssetThumbnailService.h"
#include "BgfxViewport.h"
#include "ConsolePanel.h"
#include "EditorRenderContext.h"
#include "HierarchyPanel.h"
#include "InspectorPanel.h"
#include "LevelBuilderPanel.h"
#include "SmokeScreenshots.h"
#include "ProblemsPanel.h"
#include "ProjectTemplateDialog.h"

#include <Arc/AI/CompatibleProvider.h>
#include <Arc/Assets/AssetDatabaseSerializer.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/EnvironmentImage.h>
#include <Arc/Assets/AssetImportQueue.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Assets/Flipbook.h>
#include <bimg/bimg.h>
#include <bimg/decode.h>
#include <bx/allocator.h>
#include <bx/error.h>
#include <Arc/Editor/EditorDiagnostics.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/ProjectTemplates.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Scene/Prefab.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scene/TransformGizmo.h>
#include <Arc/Project/ProjectSerializer.h>
#include <Arc/Project/ProjectSaveStore.h>
#include <Arc/Project/ProjectService.h>
#include <Arc/Physics/ScenePhysics.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include <Arc/Export/WindowsExport.h>

#include <QAbstractSpinBox>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QListView>
#include <QDir>
#include <QTreeWidget>
#include <QTextEdit>
#include <QChildEvent>
#include <QClipboard>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTreeWidget>
#include <QEventLoop>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QLabel>
#include <QInputDialog>
#include <QKeySequence>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QFocusEvent>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QShowEvent>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOGDI
#define NOGDI
#endif
#include <windows.h>
#include <windowsx.h>
#include <psapi.h>
#endif

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <thread>

#include <spdlog/spdlog.h>

#include <fstream>
#include <iterator>
#include <cmath>
#include <algorithm>
#include <glm/geometric.hpp>
#include <filesystem>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace
{
AssistantPanel* ensureAssistantPanel(AssistantPanel*& panel,QDockWidget* dock,
    const Arc::Project::ProjectContext& project,Arc::Editor::EditorServices& services,
    Arc::Assets::AssetRegistry& assets,std::function<void()> filesChanged)
{
    if(!panel) {
        panel=new AssistantPanel(project,services,assets,dock,std::move(filesChanged));
        dock->setWidget(panel);
    }
    return panel;
}

// Opt-in attribution only. Keep startup sampling out of budget acceptance runs.
void profileStartupMemory(const char* stage, QWidget* window)
{
    static const bool enabled=[] {
        const auto* flag=std::getenv("ARC_EDITOR_PROFILE_STARTUP");
        return flag&&std::string_view(flag)=="1";
    }();
    if(!enabled)return;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);
    if(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory)))
        spdlog::info("Editor startup memory: stage={} working-set={} private={} peak={} widgets={} width={} height={} dpr={}",
            stage,memory.WorkingSetSize,memory.PrivateUsage,memory.PeakWorkingSetSize,
            window->findChildren<QWidget*>().size(),window->width(),window->height(),window->devicePixelRatioF());
#endif
}

QString lastScenePathKey(const Arc::Project::ProjectContext& project)
{
    return QString("projects/%1/document/lastScenePath")
        .arg(QString::fromStdString(project.definition().projectId.toString()));
}

QString projectSettingsFile(const Arc::Project::ProjectContext& project)
{
    return QString::fromStdWString(
        (project.settingsPath() / "Editor.ini").wstring());
}

bool isWithin(
    const std::filesystem::path& root,
    const std::filesystem::path& candidate)
{
    const std::filesystem::path normalizedRoot =
        std::filesystem::absolute(root).lexically_normal();
    const std::filesystem::path normalizedCandidate =
        std::filesystem::absolute(candidate).lexically_normal();
    const std::filesystem::path relative =
        normalizedCandidate.lexically_relative(normalizedRoot);
    return !relative.empty() && !relative.is_absolute()
        && *relative.begin() != "..";
}

struct ViewportSmokeState
{
    QSize initialPixelSize;
    int dockWidthBeforeResize = 0;
    bool resized = false;
    bool tabsValid = false;
    bool sceneReady = false;
    bool gameReady = false;
    bool panelResize = false;
    bool panelFloat = false;
    bool panelRedock = false;
    bool dpiValid = false;
    bool focused = false;
    bool textureReady = false;
    bool gameInputReady = true;
    Arc::Core::Uuid textureId;
};
}

MainWindow::MainWindow(
    Arc::Project::ProjectContext projectContext,
    const bool restoreSession,
    QWidget* parent)
    : QMainWindow(parent)
    , projectContext_(std::move(projectContext))
    , editorServices_(std::make_unique<Arc::Editor::EditorServices>())
    , editorDiagnostics_(std::make_unique<Arc::Editor::EditorDiagnostics>())
    , assetRegistry_(std::make_unique<Arc::Assets::AssetRegistry>())
    , renderContext_(std::make_shared<EditorRenderContext>(*editorServices_))
    , workspaceTabs_(new QTabWidget(this))
    , viewport_(new BgfxViewport(
          renderContext_, editorServices_.get(), EditorViewportRole::Scene, workspaceTabs_))
    , gameViewport_(new BgfxViewport(
          renderContext_, editorServices_.get(), EditorViewportRole::Game, workspaceTabs_))
    , statusLabel_(new QLabel(this))
    , restoreSession_(restoreSession)
{
    profileStartupMemory("members",this);
    setObjectName("ArcEditorMainWindow");
    setWindowTitle("ArcEditor");
    resize(1280, 720);
    if (restoreSession_)
        Arc::Editor::Settings::addRecentProject(projectContext_.projectFile());
    setDockNestingEnabled(false);
    setDockOptions(QMainWindow::AllowTabbedDocks);
    setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
    setCorner(Qt::TopLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::TopRightCorner, Qt::RightDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);

    editorServices_->setRecoveryPath(projectContext_.autosavePath());
    std::error_code settingsError;
    std::filesystem::create_directories(
        projectContext_.settingsPath(), settingsError);
    if (settingsError)
    {
        spdlog::warn("Unable to create the project settings directory: {}",
            settingsError.message());
    }

    viewportWorkspace_ = new Arc::Editor::ViewportWorkspace(
        workspaceTabs_, viewport_, gameViewport_, this);
    viewportWorkspace_->setSpatialPresetHandler([this](const int presetIdx) {
        if (renderContext_ != nullptr)
            renderContext_->setSpatialViewPreset(static_cast<SpatialViewPreset>(presetIdx));
        if (viewport_ != nullptr)
            viewport_->setFocus();
    });
    renderContext_->setSpatialViewPresetChangedHandler([this](const SpatialViewPreset preset) {
        if (viewportWorkspace_ != nullptr)
            viewportWorkspace_->setSpatialPresetIndex(static_cast<int>(preset));
    });
    viewportWorkspace_->setModeChangedHandler([this](Arc::Editor::ViewportWorkspace::SplitMode) {
        refreshStatusText();
    });
    setCentralWidget(viewportWorkspace_);

    constexpr Qt::DockWidgetAreas allowedDockAreas =
        Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea | Qt::BottomDockWidgetArea;

    hierarchyDock_ = new QDockWidget(Arc::Editor::I18n::translate("Hierarchy"), this);
    hierarchyDock_->setObjectName("HierarchyDock");
    hierarchyDock_->setAllowedAreas(allowedDockAreas);
    hierarchyDock_->setTitleBarWidget(new DockTitleBar(
        hierarchyDock_, this, Arc::Editor::Icons::Id::Hierarchy));
    hierarchyPanel_ = new HierarchyPanel(*editorServices_, hierarchyDock_);
    hierarchyPanel_->setEntityDoubleClickHandler([this](Arc::Scene::Entity) {
        if (viewportWorkspace_ != nullptr)
            viewportWorkspace_->focusScene();
        if (viewport_ != nullptr)
        {
            static_cast<void>(viewport_->focusSelection());
            viewport_->setFocus();
        }
    });
    hierarchyDock_->setWidget(hierarchyPanel_);
    addDockWidget(Qt::LeftDockWidgetArea, hierarchyDock_);
    profileStartupMemory("hierarchy",this);

    inspectorDock_ = new QDockWidget(Arc::Editor::I18n::translate("Inspector"), this);
    inspectorDock_->setObjectName("InspectorDock");
    inspectorDock_->setAllowedAreas(allowedDockAreas);
    inspectorDock_->setTitleBarWidget(new DockTitleBar(
        inspectorDock_, this, Arc::Editor::Icons::Id::Inspector));
    inspectorPanel_ = new InspectorPanel(
        *editorServices_, *assetRegistry_, projectContext_.assetsPath(), inspectorDock_);
    inspectorPanel_->setScriptModuleProvider(
        [this](std::string_view name, Arc::Scripting::ScriptSource& source, std::string& error) {
            return Arc::Scripting::loadProjectScriptModule(projectContext_.assetsPath(),
                projectContext_.scriptsPath(), *assetRegistry_, name, source, error);
        });
    inspectorPanel_->setModelCollisionHandler([this](Arc::Scene::Entity entity) {
        openModelCollisionDialog(entity);
    });
    inspectorPanel_->setColliderEditTargetHandler([this](const Arc::Editor::ColliderEditTarget target) {
        if (target == Arc::Editor::ColliderEditTarget::Collider3D)
        {
            if (auto* spatialAction = findChild<QAction*>("SpatialEditingAction");
                spatialAction != nullptr && !spatialAction->isChecked())
            {
                spatialAction->setChecked(true);
            }
        }
        else if (target == Arc::Editor::ColliderEditTarget::BoxCollider2D)
        {
            if (auto* spatialAction = findChild<QAction*>("SpatialEditingAction");
                spatialAction != nullptr && spatialAction->isChecked())
            {
                spatialAction->setChecked(false);
            }
        }
        if (viewport_ != nullptr)
            viewport_->setColliderEditTarget(target);
        if (target != Arc::Editor::ColliderEditTarget::None && viewportWorkspace_ != nullptr)
            viewportWorkspace_->focusScene();
    });
    inspectorPanel_->setFlipbookOpenHandler([this](Arc::Core::Uuid assetId) {
        openFlipbookEditor(assetId);
    });
    inspectorPanel_->setAnimationGraphOpenHandler([this](Arc::Core::Uuid assetId) {
        openAnimationGraphEditor(assetId);
    });
    inspectorPanel_->setSpriteSlicePickHandler([this](Arc::Scene::Entity entity, Arc::Core::Uuid textureId, glm::vec4 currentUv) {
        openSpriteSlicePicker(entity, textureId, currentUv);
    });
    inspectorPanel_->setSkeletonInspectHandler([this](Arc::Core::Uuid resourceId, Arc::Scene::Entity entity) {
        openSkeletonPreview(resourceId, entity.id);
    });
    inspectorPanel_->setSkeletonViewportHandlers(
        [this](Arc::Scene::Entity owner) {
            return renderContext_ && renderContext_->isCharacterSkeletonVisible(owner.id);
        },
        [this](Arc::Scene::Entity owner, bool visible) {
            toggleCharacterSkeletonInViewport(owner, visible);
        });
    inspectorPanel_->setModelSnapshotProvider([this](Arc::Core::Uuid resourceId) {
        return cachedModelSnapshotForResource(resourceId);
    });
    inspectorPanel_->setSessionCheckHandler([this, session = projectContext_.sessionId()]() {
        return !projectClosing_ && projectContext_.sessionId() == session;
    });
    setupSkeletonInspectorBridge();
    viewport_->setPreviewJointSelectedHandler([this](Arc::Core::Uuid owner, Arc::Core::Uuid skeleton, std::uint32_t node) {
        onViewportPreviewJointSelected(owner, skeleton, node);
    });
    viewport_->setPreviewJointDragHandler([this](Arc::Core::Uuid owner, Arc::Core::Uuid skeleton, std::uint32_t node, int tool, int axis, float amount, bool beginDrag) {
        onViewportPreviewJointDrag(owner, skeleton, node, tool, axis, amount, beginDrag);
    });
    viewport_->setPreviewJointDragEndHandler([this](Arc::Core::Uuid owner, Arc::Core::Uuid skeleton, std::uint32_t node, bool commit) {
        onViewportPreviewJointDragEnd(owner, skeleton, node, commit);
    });
    inspectorDock_->setWidget(inspectorPanel_);
    connect(hierarchyPanel_->findChild<QToolButton*>("SceneSettingsEntry"), &QToolButton::clicked,
            this, &MainWindow::openSceneSettings);
    addDockWidget(Qt::RightDockWidgetArea, inspectorDock_);
    profileStartupMemory("inspector",this);
    viewport_->installEventFilter(this);
    if(auto* hierarchyTree=hierarchyPanel_->findChild<QTreeWidget*>("HierarchyTree"))hierarchyTree->installEventFilter(this);

    assetsDock_ = new QDockWidget(Arc::Editor::I18n::translate("Assets"), this);
    assetsDock_->setObjectName("AssetsDock");
    assetsDock_->setAllowedAreas(allowedDockAreas);
    assetsDock_->setTitleBarWidget(new DockTitleBar(
        assetsDock_, this, Arc::Editor::Icons::Id::Assets));
    assetsPanel_ = new AssetsPanel(
        projectContext_.assetsPath(), *assetRegistry_, assetsDock_);
    assetsPanel_->setProjectDirectories(projectContext_.scenesPath(),projectContext_.scriptsPath());
    viewport_->setModelDropHandler([this](Arc::Core::Uuid id,glm::vec3 position){
        const auto* record=assetRegistry_->find(id);
        if(!record||record->type!=Arc::Assets::AssetType::Model||record->status!=Arc::Assets::AssetImportStatus::Ready||record->cachePath.empty())return false;
        auto prefab=renderContext_->modelPlacement(id);
        if(!prefab){QMessageBox::warning(this,Arc::Editor::I18n::translate("Place Model"),Arc::Editor::I18n::translate("Model hierarchy is not ready or exceeds the placement budget."));return false;}
        prefab->scene.setEntityName(prefab->root,QString::fromStdWString(record->relativePath.stem().wstring()).toUtf8().toStdString());
        const bool placed=editorServices_->executeCommand(std::make_unique<Arc::Editor::InstantiatePrefabCommand>(*prefab,position));
        if(placed){if(auto* action=findChild<QAction*>("SpatialEditingAction"))action->setChecked(true);static_cast<void>(viewport_->focusSelection());}
        return placed;
    });
    assetsPanel_->setStartupScene(projectContext_.definition().startupScene);
    assetsPanel_->setStartupSceneHandler(
        [this](std::optional<Arc::Core::Uuid> scene) {
            static_cast<void>(setStartupScene(scene));
        });
    assetsPanel_->setSceneOpenHandler([this](const std::filesystem::path& path) {
        if (maybeSaveDocument())
            static_cast<void>(openSceneAt(path));
    });
    assetsPanel_->setPrefabInstantiateHandler([this](const std::filesystem::path& path) {
        if (!editorServices_->isEditing()) return;
        std::string error;
        const auto prefab = Arc::Scene::PrefabSerializer::load(path, error);
        if (!prefab || !editorServices_->executeCommand(
            std::make_unique<Arc::Editor::InstantiatePrefabCommand>(*prefab)))
            QMessageBox::warning(this, Arc::Editor::I18n::translate("Instantiate Prefab"), QString::fromStdString(
                error.empty() ? "Unable to instantiate prefab" : error));
    });
    auto* savePrefabAction = new QAction("Save Selection as Prefab...", this);
    hierarchyPanel_->addAction(savePrefabAction);
    hierarchyPanel_->setContextMenuPolicy(Qt::ActionsContextMenu);
    connect(savePrefabAction, &QAction::triggered, this, &MainWindow::saveSelectionAsPrefab);
    setupMaterialDocuments();
    setupLighting();
    assetsPanel_->setAssetChangedHandler([this]() { scanAssets(); });
    assetsPanel_->setAssetCacheRebuildHandler([this]() { rebuildAssetCache(); });
    assetsPanel_->setLogicGraphOpenHandler([this](const std::filesystem::path& path) {
        openLogicGraphEditor(path);
    });
    assetsPanel_->setFlipbookOpenHandler([this](Arc::Core::Uuid assetId) {
        openFlipbookEditor(assetId);
    });
    assetsPanel_->setAnimationGraphOpenHandler([this](Arc::Core::Uuid assetId) {
        openAnimationGraphEditor(assetId);
    });
    assetsPanel_->setSpriteAtlasEditHandler([this](Arc::Core::Uuid textureId) {
        openSpriteAtlasEditor(textureId);
    });
    assetsPanel_->setSkeletonInspectHandler([this](Arc::Core::Uuid resourceId) {
        const auto selected = editorServices_ ? editorServices_->selectedEntity() : std::nullopt;
        openSkeletonPreview(resourceId, selected ? std::optional(selected->id) : std::nullopt);
    });
    assetsPanel_->setScanPauseHandler([this](const bool paused) {
        setAssetScanPaused(paused);
    });
    assetsPanel_->setSessionCheckHandler([this, session = projectContext_.sessionId()]() {
        return !projectClosing_
            && editorServices_ != nullptr
            && editorServices_->isEditing()
            && projectContext_.sessionId() == session;
    });
    assetsPanel_->setDocumentContextProvider([this]() -> std::pair<Arc::Core::Uuid, std::size_t> {
        if (projectClosing_ || editorServices_ == nullptr)
            return {};
        return {editorServices_->documentId(), editorServices_->documentGeneration()};
    });
    assetsPanel_->setEditingEnabled(editorServices_->isEditing());
    assetsDock_->setWidget(assetsPanel_);
    addDockWidget(Qt::BottomDockWidgetArea, assetsDock_);

    consoleDock_ = new QDockWidget(Arc::Editor::I18n::translate("Console"), this);
    consoleDock_->setObjectName("ConsoleDock");
    consoleDock_->setAllowedAreas(allowedDockAreas);
    profileStartupMemory("assets",this);
    consoleDock_->setTitleBarWidget(new DockTitleBar(
        consoleDock_, this, Arc::Editor::Icons::Id::Console));
    consolePanel_ = new ConsolePanel(consoleDock_);
    consolePanel_->setSourceOpenHandler(
        [this](const std::filesystem::path& relative, const std::size_t line) {
            const std::filesystem::path source =
                (projectContext_.assetsPath() / relative).lexically_normal();
            if (!isWithin(projectContext_.assetsPath(), source))
                return;
            QFile file(QString::fromStdWString(source.wstring()));
            if (file.open(QIODevice::ReadOnly) && file.read(22).startsWith("-- ARC_LOGIC_GRAPH_V1 "))
                openLogicGraphEditor(source);
            else
                Arc::Editor::Settings::openScriptInExternalEditor(this, source, line);
        });
    consoleDock_->setWidget(consolePanel_);
    addDockWidget(Qt::BottomDockWidgetArea, consoleDock_);
    tabifyDockWidget(assetsDock_, consoleDock_);

    problemsDock_ = new QDockWidget(Arc::Editor::I18n::translate("Problems"), this);
    problemsDock_->setObjectName("ProblemsDock");
    problemsDock_->setAllowedAreas(allowedDockAreas);
    problemsDock_->setTitleBarWidget(new DockTitleBar(
        problemsDock_, this, Arc::Editor::Icons::Id::Filter));
    problemsPanel_ = new ProblemsPanel(problemsDock_);
    problemsPanel_->setNavigateHandler([this](const Arc::Core::Diagnostic& diagnostic) {
        navigateToDiagnostic(diagnostic);
    });
    problemsPanel_->setExportHandler([this]() {
        Arc::Editor::DiagnosticsUi::showDiagnosticBundleExportDialog(this);
    });
    problemsDock_->setWidget(problemsPanel_);
    addDockWidget(Qt::BottomDockWidgetArea, problemsDock_);
    tabifyDockWidget(consoleDock_, problemsDock_);
    setupProfilerDock(allowedDockAreas);
    assetsDock_->raise();
    assetImportQueue_ = std::make_unique<Arc::Assets::AssetImportQueue>(
        projectContext_.assetsPath(),
        projectContext_.cachePath(),
        projectContext_.sessionId(), &Arc::Rendering::Renderer::prepareModelImages);
    assetThumbnailService_ = std::make_unique<AssetThumbnailService>(
        projectContext_.cachePath());
    assetImportTimer_ = new QTimer(this);
    assetImportTimer_->setInterval(50);
    connect(assetImportTimer_, &QTimer::timeout,
        this, &MainWindow::processCompletedAssetImports);
    assetWatcher_ = new QFileSystemWatcher(this);
    assetRescanTimer_ = new QTimer(this);
    assetRescanTimer_->setSingleShot(true);
    assetRescanTimer_->setInterval(250);
    connect(assetWatcher_, &QFileSystemWatcher::directoryChanged,
        this, [this](const QString& path) {
            queueScriptReload(std::filesystem::path(path.toStdWString()));
            scheduleAssetRescan();
        });
    connect(assetWatcher_, &QFileSystemWatcher::fileChanged,
        this, [this](const QString& path) {
            queueScriptReload(std::filesystem::path(path.toStdWString()));
            scheduleAssetRescan();
        });
    connect(assetRescanTimer_, &QTimer::timeout,
        this, [this]() {
            spdlog::debug("Asset filesystem change detected; rescanning resources");
            scanAssets();
            reloadPendingScripts();
        });
    initializeAssetDatabase();
    static_cast<void>(editorServices_->configureProjectScripting(
        projectContext_, *assetRegistry_));
    assetImportTimer_->start();
    inspectorDock_->setMinimumWidth(220);
    if (inspectorPanel_ != nullptr)
        inspectorPanel_->setMinimumWidth(220);
    if (levelDock_ != nullptr)
        levelDock_->setMinimumWidth(220);
    if (levelBuilderPanel_ != nullptr)
        levelBuilderPanel_->setMinimumWidth(220);
    const int initialRightWidth = std::clamp(static_cast<int>(std::max(width(), 1024) * 0.22), 290, 360);
    resizeDocks({hierarchyDock_}, {230}, Qt::Horizontal);
    resizeDocks({inspectorDock_}, {initialRightWidth}, Qt::Horizontal);
    resizeDocks({assetsDock_, consoleDock_}, {190, 190}, Qt::Vertical);
    installEventFilter(this);

    QMenu* fileMenu = menuBar()->addMenu(Arc::Editor::I18n::translate("File"));
    newAction_ = fileMenu->addAction(Arc::Editor::I18n::translate("New Scene"));
    newAction_->setShortcut(QKeySequence::New);
    openAction_ = fileMenu->addAction(Arc::Editor::I18n::translate("Open Scene..."));
    openAction_->setShortcut(QKeySequence::Open);
    fileMenu->addSeparator();
    QAction* newProjectAction = fileMenu->addAction(Arc::Editor::I18n::translate("New Project..."));
    QAction* openProjectAction = fileMenu->addAction(Arc::Editor::I18n::translate("Open Project..."));
    recentProjectsMenu_ = fileMenu->addMenu(Arc::Editor::I18n::translate("Open Recent"));
    connect(recentProjectsMenu_, &QMenu::aboutToShow, this, &MainWindow::rebuildRecentProjectsMenu);
    QAction* closeProjectAction = fileMenu->addAction(Arc::Editor::I18n::translate("Close Project"));
    fileMenu->addSeparator();
    saveAction_ = fileMenu->addAction(Arc::Editor::I18n::translate("Save Scene"));
    saveAction_->setShortcut(QKeySequence::Save);
    saveAsAction_ = fileMenu->addAction(Arc::Editor::I18n::translate("Save Scene As..."));
    fileMenu->addAction(savePrefabAction);
    saveAsAction_->setShortcut(QKeySequence::SaveAs);
    fileMenu->addSeparator();
    QMenu* preferencesMenu = fileMenu->addMenu(Arc::Editor::I18n::translate("Preferences"));
    QAction* settingsAction = preferencesMenu->addAction(
        Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Settings, 14),
        Arc::Editor::I18n::translate("Settings..."));
    settingsAction->setObjectName("EditorSettingsAction");
    settingsAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma));
    connect(settingsAction, &QAction::triggered, this, &MainWindow::openEditorSettings);
    QAction* shortcutsAction = preferencesMenu->addAction(Arc::Editor::I18n::translate("Keyboard Shortcuts..."));
    connect(shortcutsAction, &QAction::triggered, this, [this]() {
        Arc::Editor::Settings::showKeyboardShortcutsDialog(this);
    });
    fileMenu->addSeparator();
    exportWindowsAction_ = fileMenu->addAction(Arc::Editor::I18n::translate("Export Windows Game..."));
    connect(exportWindowsAction_, &QAction::triggered, this, &MainWindow::exportWindowsGame);

    connect(newAction_, &QAction::triggered, this, &MainWindow::createNewScene);
    connect(openAction_, &QAction::triggered, this, &MainWindow::openScene);
    connect(newProjectAction, &QAction::triggered, this, &MainWindow::createNewProject);
    connect(openProjectAction, &QAction::triggered, this, &MainWindow::switchProject);
    connect(closeProjectAction, &QAction::triggered, this, &MainWindow::closeProject);
    connect(saveAction_, &QAction::triggered, this,
        [this]() { static_cast<void>(saveDocument(false)); });
    connect(saveAsAction_, &QAction::triggered, this,
        [this]() { static_cast<void>(saveDocument(true)); });

    QMenu* editMenu = menuBar()->addMenu(Arc::Editor::I18n::translate("Edit"));
    auto* copyEntityAction=editMenu->addAction(Arc::Editor::I18n::translate("Copy Entity (Ctrl+C)"));
    auto* pasteEntityAction=editMenu->addAction(Arc::Editor::I18n::translate("Paste Entity (Ctrl+V)"));
    auto* duplicateEntityAction=editMenu->addAction(Arc::Editor::I18n::translate("Duplicate Entity (Ctrl+D)"));
    copyEntityAction->setObjectName("CopyEntityAction");pasteEntityAction->setObjectName("PasteEntityAction");duplicateEntityAction->setObjectName("DuplicateEntityAction");
    connect(copyEntityAction,&QAction::triggered,this,&MainWindow::copySelectedEntity);
    connect(pasteEntityAction,&QAction::triggered,this,[this]{if(const auto* mime=QApplication::clipboard()->mimeData())pasteEntityClipboard(mime->data("application/x-arc-entity"));});
    connect(duplicateEntityAction,&QAction::triggered,this,[this]{if(levelBuilderPanel_)levelBuilderPanel_->findChild<QPushButton*>("LevelDuplicate")->click();});
    editMenu->addSeparator();
    undoAction_ = editMenu->addAction(Arc::Editor::I18n::translate("Undo"));
    undoAction_->setShortcut(QKeySequence::Undo);
    connect(undoAction_, &QAction::triggered, this, [this]() {
        static_cast<void>(editorServices_->undo());
    });
    redoAction_ = editMenu->addAction(Arc::Editor::I18n::translate("Redo"));
    redoAction_->setShortcut(QKeySequence::Redo);
    connect(redoAction_, &QAction::triggered, this, [this]() {
        static_cast<void>(editorServices_->redo());
    });

    QMenu* projectMenu = menuBar()->addMenu(Arc::Editor::I18n::translate("Project"));
    auto* graphAction=projectMenu->addAction(Arc::Editor::I18n::translate("New Logic Graph (.lua)..."));
    graphAction->setObjectName("NewLogicGraphAction");
    connect(graphAction,&QAction::triggered,assetsPanel_,&AssetsPanel::newLogicGraph);
    clearStartupSceneAction_ = projectMenu->addAction(Arc::Editor::I18n::translate("Clear Startup Scene"));
    clearStartupSceneAction_->setEnabled(
        projectContext_.definition().startupScene.has_value());
    connect(clearStartupSceneAction_, &QAction::triggered, this, [this]() {
        static_cast<void>(setStartupScene(std::nullopt));
    });

    projectMenu->addSeparator();
    auto* replaySubMenu = projectMenu->addMenu(Arc::Editor::I18n::translate("Replay"));
    replayRecordAction_ = replaySubMenu->addAction(Arc::Editor::I18n::translate("Record Replay..."));
    replayRecordAction_->setObjectName("ReplayRecordAction");
    replayOpenAction_ = replaySubMenu->addAction(Arc::Editor::I18n::translate("Open Replay..."));
    replayOpenAction_->setObjectName("ReplayOpenAction");
    replaySaveAction_ = replaySubMenu->addAction(Arc::Editor::I18n::translate("Save Last Recording..."));
    replaySaveAction_->setObjectName("ReplaySaveAction");
    connect(replayRecordAction_, &QAction::triggered, this, [this]() {
        QTimer::singleShot(0, this, [this]() { recordReplay(); });
    });
    connect(replayOpenAction_, &QAction::triggered, this, [this]() {
        QTimer::singleShot(0, this, [this]() { openReplay(); });
    });
    connect(replaySaveAction_, &QAction::triggered, this, [this]() {
        QTimer::singleShot(0, this, [this]() { saveLastReplay(); });
    });

    playbackToolBar_ = new QToolBar(Arc::Editor::I18n::translate("Playback"), this);
    playbackToolBar_->setObjectName("PlaybackToolBar");
    playbackToolBar_->setMovable(false);
    playbackToolBar_->setFloatable(false);
    playbackToolBar_->setIconSize(QSize(14, 14));
    playbackToolBar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    playAction_ = playbackToolBar_->addAction(
        Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Play, 14, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentPrimary)),
        Arc::Editor::I18n::translate("Play"));
    playAction_->setShortcut(QKeySequence(Qt::Key_F5));
    playAction_->setToolTip(Arc::Editor::I18n::translate("Play (F5)"));
    pauseAction_ = playbackToolBar_->addAction(
        Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Pause, 14),
        Arc::Editor::I18n::translate("Pause"));
    pauseAction_->setShortcut(QKeySequence(Qt::Key_F6));
    pauseAction_->setToolTip(Arc::Editor::I18n::translate("Pause (F6)"));
    stepAction_ = playbackToolBar_->addAction(
        Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Step, 14),
        Arc::Editor::I18n::translate("Step"));
    stepAction_->setShortcut(QKeySequence(Qt::Key_F7));
    stepAction_->setToolTip(Arc::Editor::I18n::translate("Step (F7)"));
    stopAction_ = playbackToolBar_->addAction(
        Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Stop, 14, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::statusError)),
        Arc::Editor::I18n::translate("Stop"));
    stopAction_->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F5));
    stopAction_->setToolTip(Arc::Editor::I18n::translate("Stop (Shift+F5)"));

    auto* replayGap = new QWidget(playbackToolBar_);
    replayGap->setFixedWidth(2);
    playbackToolBar_->addWidget(replayGap);
    replayMenuButton_ = new QToolButton(playbackToolBar_);
    replayMenuButton_->setObjectName("ReplayMenuButton");
    replayMenuButton_->setIcon(Arc::Editor::Icons::icon(
        Arc::Editor::Icons::Id::Replay, 14, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::textSecondary)));
    replayMenuButton_->setIconSize(QSize(14, 14));
    replayMenuButton_->setToolTip(Arc::Editor::I18n::translate("Deterministic Record & Replay"));
    replayMenuButton_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    replayMenuButton_->setPopupMode(QToolButton::InstantPopup);
    replayMenuButton_->setMenu(replaySubMenu);
    playbackToolBar_->addWidget(replayMenuButton_);

    connect(playAction_, &QAction::triggered, this, [this]() {
        const bool changed = editorServices_->isPaused()
            ? editorServices_->resumePlayMode()
            : editorServices_->enterPlayMode();
        if (changed)
            viewportWorkspace_->focusGame();
    });
    connect(pauseAction_, &QAction::triggered, this, [this]() {
        static_cast<void>(editorServices_->pausePlayMode());
    });
    connect(stepAction_, &QAction::triggered, this, [this]() {
        if (editorServices_->stepPlayMode()) syncSceneSettings();
        refreshPlaybackActions();
        refreshStatusText();
    });
    connect(stopAction_, &QAction::triggered, this, [this]() {
        if (editorServices_->stopPlayMode())
            viewportWorkspace_->focusScene();
    });

    QMenu* viewMenu = menuBar()->addMenu(Arc::Editor::I18n::translate("View"));
    auto* languageMenu = viewMenu->addMenu(Arc::Editor::I18n::translate("Language"));
    languageMenu->setObjectName("EditorLanguageMenu");
    languageActionGroup_ = new QActionGroup(this);
    const QString preferredLanguage = Arc::Editor::Settings::languagePreference();
    const QStringList languageIds{"auto", "zh_CN", "en"};
    const QStringList languageLabels{
        QString::fromUtf16(u"\u8ddf\u968f\u7cfb\u7edf / System"),
        QString::fromUtf16(u"\u7b80\u4f53\u4e2d\u6587"), QStringLiteral("English")};
    for (qsizetype index = 0; index < languageIds.size(); ++index)
    {
        auto* action = languageMenu->addAction(languageLabels[index]);
        action->setObjectName("EditorLanguage_" + languageIds[index]);
        action->setCheckable(true);
        action->setChecked(preferredLanguage == languageIds[index]);
        languageActionGroup_->addAction(action);
        connect(action, &QAction::triggered, this, [this, language = languageIds[index]] {
            selectLanguagePreference(language);
        });
    }
    profileStartupMemory("menus-tools-diagnostics",this);
    assistantDock_ = new QDockWidget(Arc::Editor::I18n::translate("AI Assistant"), this);
    assistantDock_->setMinimumWidth(220);
    if (assistantPanel_ != nullptr)
        assistantPanel_->setMinimumWidth(220);
    assistantDock_->setObjectName("EditorAssistantDock");
    assistantDock_->setFeatures(
        QDockWidget::DockWidgetClosable
        | QDockWidget::DockWidgetMovable
        | QDockWidget::DockWidgetFloatable);
    assistantDock_->setAllowedAreas(allowedDockAreas);
    auto* assistantTitleBar = new DockTitleBar(
        assistantDock_,
        this,
        Arc::Editor::Icons::Id::AiSparkle,
        Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentAI));
    assistantTitleBar->setLocked(false);
    assistantDock_->setTitleBarWidget(assistantTitleBar);
    assistantDock_->setMinimumSize(220,160);
    assistantDock_->setMaximumSize(QWIDGETSIZE_MAX,QWIDGETSIZE_MAX);
    assistantDock_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    addDockWidget(Qt::RightDockWidgetArea, assistantDock_);
    tabifyDockWidget(inspectorDock_, assistantDock_);
    auto* assistantViewAction = assistantDock_->toggleViewAction();
    assistantViewAction->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_I));
    connect(assistantViewAction, &QAction::triggered, this, [this](bool checked) {
        setAssistantVisible(checked);
    });
    viewMenu->addAction(assistantViewAction);
    assistantDock_->hide();
    // Keep the hidden assistant dormant. Restore-state and dock-tab activation
    // also come through visibilityChanged, not only the View menu action.
    connect(assistantDock_,&QDockWidget::visibilityChanged,this,[this](bool visible) {
        if(visible&&!projectClosing_)
            ensureAssistantPanel(assistantPanel_,assistantDock_,projectContext_,*editorServices_,*assetRegistry_,[this]{scheduleAssetRescan();});
    });
    auto* aiSampleAction = viewMenu->addAction(Arc::Editor::I18n::translate("AI Provider Sample..."));
    aiSampleAction->setObjectName("AIProviderSampleAction");
    connect(aiSampleAction,&QAction::triggered,this,[this] {
        const auto config=projectContext_.settingsPath()/"AI.json";
        QProcess::startDetached(QCoreApplication::applicationFilePath(),QStringList{"--ai-provider-sample","--ai-config",QString::fromStdWString(config.wstring())});
    });
    auto* physicsDebugAction=viewMenu->addAction(Arc::Editor::I18n::translate("Physics Collider Outlines"));
    physicsDebugAction->setObjectName("PhysicsColliderOutlinesAction");physicsDebugAction->setCheckable(true);
    physicsDebugAction->setIcon(Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::PhysicsWireframe, 14));
    connect(physicsDebugAction,&QAction::toggled,this,[this](bool enabled){renderContext_->setPhysicsDebug(enabled);});
    physicsDebugAction->setChecked(qEnvironmentVariableIsSet("ARC_PHYSICS_DEBUG"));
    auto* physicsWorlds=viewMenu->addMenu(Arc::Editor::I18n::translate("Physics Outline Worlds"));
    auto* showBox=physicsWorlds->addAction("Box2D");auto* showJolt=physicsWorlds->addAction("Jolt");
    showBox->setCheckable(true);showJolt->setCheckable(true);showBox->setChecked(true);showJolt->setChecked(true);
    const auto filterPhysics=[this,showBox,showJolt]{renderContext_->setPhysicsDebugWorlds(showBox->isChecked(),showJolt->isChecked());};
    connect(showBox,&QAction::toggled,this,[filterPhysics](bool){filterPhysics();});connect(showJolt,&QAction::toggled,this,[filterPhysics](bool){filterPhysics();});
    auto* focusModelAction=viewMenu->addAction(Arc::Editor::I18n::translate("Focus Selected Model"));
    connect(focusModelAction,&QAction::triggered,this,[this](){viewportWorkspace_->focusScene();static_cast<void>(viewport_->focusSelection());});
    auto* spatialAction=viewMenu->addAction(Arc::Editor::I18n::translate("3D Scene View"));
    spatialAction->setObjectName("SpatialEditingAction");
    spatialAction->setIcon(Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Cube3D, 14));
    spatialAction->setCheckable(true);spatialAction->setShortcut(QKeySequence(Qt::Key_F3));
    static_cast<void>(editorServices_->onModeChanged([spatialAction](Arc::Editor::EditorMode mode){spatialAction->setEnabled(mode==Arc::Editor::EditorMode::Edit);}));
    connect(spatialAction,&QAction::toggled,this,[this](bool enabled){
        viewport_->setSpatialEditing(enabled);
        if (viewportWorkspace_ != nullptr)
            viewportWorkspace_->setSpatialPresetVisible(enabled);
        if (inspectorPanel_ != nullptr && viewport_ != nullptr)
            inspectorPanel_->setColliderEditTarget(viewport_->colliderEditTarget());
        viewportWorkspace_->focusScene();
        saveProjectViewportState();
    });
    auto* gridAction=viewMenu->addAction(Arc::Editor::I18n::translate("3D Ground Grid"));
    gridAction->setObjectName("SceneGridToggle");
    gridAction->setCheckable(true);
    gridAction->setChecked(renderContext_->spatialGridVisible());
    gridAction->setEnabled(spatialAction->isChecked());
    connect(spatialAction,&QAction::toggled,gridAction,&QAction::setEnabled);
    connect(gridAction,&QAction::toggled,this,[this](bool enabled){renderContext_->setSpatialGridVisible(enabled);});
    auto* helpers = viewMenu->addMenu(Arc::Editor::I18n::translate("Scene Helpers"));
    helpers->setObjectName("SceneHelpersMenu");
    const bool legacyIcons = QSettings(projectSettingsFile(projectContext_),QSettings::IniFormat)
        .value(QStringLiteral("viewport/showEntityIcons"),true).toBool();
    hierarchyPanel_->installSceneDisplay(*helpers,projectContext_.settingsPath(),legacyIcons,
        [this]() -> Arc::Core::Uuid {
            if (projectClosing_ || editorServices_->isPrefabDocument() || editorServices_->isPrefabCollection())
                return {};
            const auto& path=editorServices_->scenePath();
            if (!path) return {};
            const auto relative=path->lexically_normal().lexically_relative(projectContext_.assetsPath());
            if (relative.empty() || relative.is_absolute() || *relative.begin()=="..") return {};
            const auto* record=assetRegistry_->find(relative);
            return record && record->type==Arc::Assets::AssetType::Scene &&
                   record->status!=Arc::Assets::AssetImportStatus::Missing ? record->id : Arc::Core::Uuid{};
        },
        [this]{ if (!projectClosing_) viewport_->invalidateSceneInteraction(); },
        [this](const QString& text){ statusBar()->showMessage(text,9000); });
    renderContext_->filterProvider=[this] {
        return projectClosing_ || !hierarchyPanel_ ? nullptr : hierarchyPanel_->sceneFilter();
    };
    viewportWorkspace_->setSceneHelpersMenu(helpers);

    // Sub-toolbar: compact file/history + transform/viewport tools
    newAction_->setIcon(Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::NewFile, 14));
    openAction_->setIcon(Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::OpenFolder, 14));
    saveAction_->setIcon(Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Save, 14));
    undoAction_->setIcon(Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Undo, 14));
    redoAction_->setIcon(Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Redo, 14));

    auto* transformBar=addToolBar(Arc::Editor::I18n::translate("Transform"));
    transformBar->setObjectName("TransformToolbar");
    transformBar->setMovable(false);
    transformBar->setFloatable(false);
    transformBar->setIconSize(QSize(14, 14));
    transformBar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    transformBar->addAction(newAction_);
    transformBar->addAction(openAction_);
    transformBar->addAction(saveAction_);
    transformBar->addSeparator();
    transformBar->addAction(undoAction_);
    transformBar->addAction(redoAction_);
    transformBar->addSeparator();
    auto* transformGroup=new QActionGroup(this);
    const Arc::Editor::Icons::Id transformIcons[3] = {
        Arc::Editor::Icons::Id::Move,
        Arc::Editor::Icons::Id::Rotate,
        Arc::Editor::Icons::Id::Scale,
    };
    for(int tool=0;tool<3;++tool) {
        auto* action=transformBar->addAction(
            Arc::Editor::Icons::icon(transformIcons[tool], 14),
            QStringList{Arc::Editor::I18n::translate("Move (W)"),Arc::Editor::I18n::translate("Rotate (E)"),Arc::Editor::I18n::translate("Scale (R)")}[tool]);
        action->setObjectName(QStringList{"TransformMoveAction","TransformRotateAction","TransformScaleAction"}[tool]);
        action->setCheckable(true);action->setChecked(tool==0);transformGroup->addAction(action);
        connect(action,&QAction::triggered,this,[this,tool]{viewport_->setSpatialTool(tool,-1);viewport_->setFocus();});
        connect(viewport_,&BgfxViewport::transformToolChanged,action,[action,tool](int active){action->setChecked(active==tool);});
        static_cast<void>(editorServices_->onModeChanged([action](Arc::Editor::EditorMode mode){action->setEnabled(mode==Arc::Editor::EditorMode::Edit);}));
    }
    transformBar->addSeparator();
    auto* spaceAction = transformBar->addAction(
        Arc::Editor::Icons::icon(
            viewport_->isGizmoLocal() ? Arc::Editor::Icons::Id::SpaceLocal : Arc::Editor::Icons::Id::SpaceWorld,
            13),
        Arc::Editor::I18n::translate("World"));
    spaceAction->setObjectName("TransformSpaceAction");
    spaceAction->setCheckable(true);
    spaceAction->setChecked(viewport_->isGizmoLocal());
    auto updateSpaceAction = [spaceAction](const bool local) {
        spaceAction->setIcon(Arc::Editor::Icons::icon(
            local ? Arc::Editor::Icons::Id::SpaceLocal : Arc::Editor::Icons::Id::SpaceWorld,
            13));
        spaceAction->setText(local
            ? Arc::Editor::I18n::translate("Local")
            : Arc::Editor::I18n::translate("World"));
        spaceAction->setToolTip(local
            ? Arc::Editor::I18n::translate("Transform Space: Local (X)")
            : Arc::Editor::I18n::translate("Transform Space: World (X)"));
    };
    updateSpaceAction(viewport_->isGizmoLocal());
    if (auto* spaceBtn = qobject_cast<QToolButton*>(transformBar->widgetForAction(spaceAction)))
    {
        spaceBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        spaceBtn->setIconSize(QSize(13, 13));
        spaceBtn->setProperty("spaceModeButton", true);
    }
    connect(spaceAction, &QAction::toggled, this, [this, updateSpaceAction](const bool local) {
        updateSpaceAction(local);
        viewport_->setGizmoLocal(local);
        viewport_->setFocus();
    });
    connect(viewport_, &BgfxViewport::gizmoSpaceChanged, spaceAction, [spaceAction, updateSpaceAction](const bool local) {
        const QSignalBlocker blocker(spaceAction);
        spaceAction->setChecked(local);
        updateSpaceAction(local);
    });
    static_cast<void>(editorServices_->onModeChanged([spaceAction](Arc::Editor::EditorMode mode) {
        spaceAction->setEnabled(mode == Arc::Editor::EditorMode::Edit);
    }));
    transformBar->addSeparator();
    transformBar->addAction(spatialAction);
    transformBar->addAction(physicsDebugAction);

    auto* spatialTools=viewMenu->addMenu(Arc::Editor::I18n::translate("3D Transform"));
    spatialTools->setEnabled(false);
    auto syncSpatialToolsEnabled = [this, spatialTools]() {
        spatialTools->setEnabled(editorServices_->isEditing() && renderContext_->spatialEditing());
    };
    static_cast<void>(editorServices_->onModeChanged([syncSpatialToolsEnabled](Arc::Editor::EditorMode){syncSpatialToolsEnabled();}));
    connect(spatialAction,&QAction::toggled,this,[syncSpatialToolsEnabled](bool){syncSpatialToolsEnabled();});
    for(int tool=0;tool<3;++tool) {
        auto* menu=spatialTools->addMenu(QStringList{Arc::Editor::I18n::translate("Translate (W)"),Arc::Editor::I18n::translate("Rotate (E)"),Arc::Editor::I18n::translate("Scale (R)")}[tool]);
        for(int axis=0;axis<3;++axis) {
            auto* action=menu->addAction(QStringList{"X","Y","Z"}[axis]);
            connect(action,&QAction::triggered,this,[this,tool,axis,spatialAction]{spatialAction->setChecked(true);viewport_->setSpatialTool(tool,axis);viewportWorkspace_->focusScene();});
        }
    }
    viewMenu->addAction(hierarchyDock_->toggleViewAction());
    viewMenu->addAction(inspectorDock_->toggleViewAction());
    viewMenu->addAction(assetsDock_->toggleViewAction());
    viewMenu->addAction(consoleDock_->toggleViewAction());
    viewMenu->addAction(problemsDock_->toggleViewAction());
    viewMenu->addAction(profilerDock_->toggleViewAction());
    levelDock_=new QDockWidget(Arc::Editor::I18n::translate("Level Builder"),this);
    levelDock_->setObjectName("LevelBuilderDock");
    levelDock_->setAllowedAreas(allowedDockAreas);
    levelDock_->setTitleBarWidget(new DockTitleBar(
        levelDock_, this, Arc::Editor::Icons::Id::LevelBuilder));
    auto* levelPanel=new LevelBuilderPanel(projectContext_,*editorServices_,*assetRegistry_,*viewport_,levelDock_);
    levelBuilderPanel_=levelPanel;
    levelDock_->setWidget(levelPanel);
    addDockWidget(Qt::RightDockWidgetArea,levelDock_);
    tabifyDockWidget(inspectorDock_,levelDock_);
    viewMenu->addAction(levelDock_->toggleViewAction());
    inspectorDock_->raise();

    // Integrated frameless custom title bar (embeds menuBar + playbackToolBar)
    profileStartupMemory("assistant-level",this);
    customTitleBar_ = new Arc::Editor::CustomTitleBar(this, menuBar(), playbackToolBar_, this);
    setMenuWidget(customTitleBar_);

    auto regularDocksInArea = [this](const Qt::DockWidgetArea area) {
        QList<QDockWidget*> result;
        for (QDockWidget* dock : findChildren<QDockWidget*>())
        {
            if (dock != nullptr
                && !dock->isFloating() && dockWidgetArea(dock) == area)
            {
                result.push_back(dock);
            }
        }
        return result;
    };

    auto bindAreaToggle = [this, regularDocksInArea](
                              QToolButton* button,
                              const Qt::DockWidgetArea area,
                              const QList<QDockWidget*> fallbackDocks,
                              const int defaultSize) {
        auto syncButton = [this, button, regularDocksInArea, area]() {
            if (projectClosing_)
                return;
            bool anyVisible = false;
            for (QDockWidget* dock : regularDocksInArea(area))
            {
                if (!dock->isHidden())
                {
                    anyVisible = true;
                    break;
                }
            }
            button->setChecked(anyVisible);
        };
        syncButton();

        connect(button, &QToolButton::clicked, this, [this, regularDocksInArea, area, fallbackDocks, defaultSize](bool checked) {
            if (projectClosing_)
                return;
            QList<QDockWidget*> targets = regularDocksInArea(area);
            if (targets.isEmpty() && checked)
                targets = fallbackDocks;
            for (QDockWidget* dock : targets)
            {
                if (dock == nullptr)
                    continue;
                if (checked)
                {
                    const int resolvedSize = (area == Qt::RightDockWidgetArea)
                        ? std::clamp(static_cast<int>(std::max(width(), 1024) * 0.22), 290, 360)
                        : defaultSize;
                    showRegularDock(dock, area, resolvedSize);
                }
                else
                    dock->hide();
            }
        });

        for (QDockWidget* dock : findChildren<QDockWidget*>())
        {
            if (dock == nullptr)
                continue;
            connect(dock, &QDockWidget::visibilityChanged, this, [syncButton](bool) { syncButton(); });
            connect(dock, &QDockWidget::dockLocationChanged, this, [syncButton](Qt::DockWidgetArea) { syncButton(); });
            connect(dock, &QDockWidget::topLevelChanged, this, [syncButton](bool) { syncButton(); });
        }
    };

    bindAreaToggle(customTitleBar_->leftSidebarToggle(), Qt::LeftDockWidgetArea, {hierarchyDock_}, 230);
    bindAreaToggle(customTitleBar_->bottomPanelToggle(), Qt::BottomDockWidgetArea, {assetsDock_, consoleDock_, problemsDock_, profilerDock_}, 190);
    bindAreaToggle(customTitleBar_->rightSidebarToggle(), Qt::RightDockWidgetArea, {inspectorDock_, levelDock_, assistantDock_}, std::clamp(static_cast<int>(std::max(width(), 1024) * 0.22), 290, 360));

    // Left 48px VS Code Activity Bar (LeftToolBarArea, outside LeftDockWidgetArea)
    activityBar_ = new QToolBar(Arc::Editor::I18n::translate("Activity Bar"), this);
    activityBar_->setObjectName("ArcActivityBar");
    activityBar_->setMovable(false);
    activityBar_->setFloatable(false);
    activityBar_->setOrientation(Qt::Vertical);
    activityBar_->setFixedWidth(Arc::Editor::Theme::Metrics::activityBarWidthPx);
    addToolBar(Qt::LeftToolBarArea, activityBar_);

    auto addActivityDockButton = [this](
        QDockWidget* dock,
        Arc::Editor::Icons::Id iconId,
        const QString& tooltip,
        const QColor& iconColor,
        Qt::DockWidgetArea defaultArea,
        int defaultSize,
        bool isAiAccent = false) {
        auto* btn = new QToolButton(activityBar_);
        btn->setIcon(Arc::Editor::Icons::icon(iconId, 20, iconColor, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::textBright)));
        btn->setIconSize(QSize(20, 20));
        btn->setFixedSize(Arc::Editor::Theme::Metrics::activityBarWidthPx - 1, 40);
        btn->setCheckable(true);
        QAction* toggleAction = dock->toggleViewAction();
        btn->setChecked(toggleAction != nullptr ? toggleAction->isChecked() : !dock->isHidden());
        btn->setToolTip(tooltip);
        if (isAiAccent)
            btn->setProperty("aiToggle", true);
        connect(btn, &QToolButton::clicked, this, [this, dock, defaultArea, defaultSize](bool checked) {
            if (projectClosing_)
                return;
            if (checked)
            {
                const int resolvedSize = (defaultArea == Qt::RightDockWidgetArea)
                    ? std::clamp(static_cast<int>(std::max(width(), 1024) * 0.22), 290, 360)
                    : defaultSize;
                showRegularDock(dock, defaultArea, resolvedSize);
            }
            else
                dock->hide();
        });
        if (toggleAction != nullptr)
        {
            connect(toggleAction, &QAction::toggled, btn, [this, btn](bool checked) {
                if (!projectClosing_)
                    btn->setChecked(checked);
            });
        }
        activityBar_->addWidget(btn);
    };

    const QColor activityIconColor = Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::textSecondary);
    addActivityDockButton(hierarchyDock_, Arc::Editor::Icons::Id::Hierarchy, Arc::Editor::I18n::translate("Hierarchy"), activityIconColor, Qt::LeftDockWidgetArea, 230);
    addActivityDockButton(assetsDock_, Arc::Editor::Icons::Id::Assets, Arc::Editor::I18n::translate("Assets"), activityIconColor, Qt::BottomDockWidgetArea, 190);
    addActivityDockButton(problemsDock_, Arc::Editor::Icons::Id::Filter, Arc::Editor::I18n::translate("Problems"), activityIconColor, Qt::BottomDockWidgetArea, 190);
    addActivityDockButton(inspectorDock_, Arc::Editor::Icons::Id::Inspector, Arc::Editor::I18n::translate("Inspector"), activityIconColor, Qt::RightDockWidgetArea, 0);
    addActivityDockButton(levelDock_, Arc::Editor::Icons::Id::LevelBuilder, Arc::Editor::I18n::translate("Level Builder"), activityIconColor, Qt::RightDockWidgetArea, 0);
    addActivityDockButton(
        assistantDock_,
        Arc::Editor::Icons::Id::AiSparkle,
        Arc::Editor::I18n::translate("AI Assistant (Ctrl+Alt+I)"),
        Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentAI),
        Qt::RightDockWidgetArea,
        0,
        true);
    addActivityDockButton(consoleDock_, Arc::Editor::Icons::Id::Console, Arc::Editor::I18n::translate("Console"), activityIconColor, Qt::BottomDockWidgetArea, 190);

    auto* activitySpacer = new QWidget(activityBar_);
    activitySpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    activityBar_->addWidget(activitySpacer);

    auto* logicGraphActivityBtn = new QToolButton(activityBar_);
    logicGraphActivityBtn->setIcon(Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::LogicGraph, 20, activityIconColor));
    logicGraphActivityBtn->setIconSize(QSize(20, 20));
    logicGraphActivityBtn->setFixedSize(Arc::Editor::Theme::Metrics::activityBarWidthPx - 1, 40);
    logicGraphActivityBtn->setToolTip(QString::fromUtf8("新建逻辑图 / New Logic Graph..."));
    connect(logicGraphActivityBtn, &QToolButton::clicked, graphAction, &QAction::trigger);
    activityBar_->addWidget(logicGraphActivityBtn);

    auto* manageActivityBtn = new QToolButton(activityBar_);
    manageActivityBtn->setObjectName("ActivityManageButton");
    manageActivityBtn->setIcon(Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Settings, 20, activityIconColor));
    manageActivityBtn->setIconSize(QSize(20, 20));
    manageActivityBtn->setFixedSize(Arc::Editor::Theme::Metrics::activityBarWidthPx - 1, 40);
    manageActivityBtn->setToolTip(Arc::Editor::I18n::translate("Manage (Settings, Language, AI)"));
    connect(manageActivityBtn, &QToolButton::clicked, this, [this, manageActivityBtn, languageMenu]() {
        QMenu menu(this);
        QAction* openSettings = menu.addAction(
            Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Settings, 14),
            Arc::Editor::I18n::translate("Settings...") + QStringLiteral("\tCtrl+,"));
        connect(openSettings, &QAction::triggered, this, &MainWindow::openEditorSettings);

        QMenu* displayLang = menu.addMenu(
            Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Language, 14),
            Arc::Editor::I18n::translate("Display Language"));
        for (QAction* langAct : languageMenu->actions())
            displayLang->addAction(langAct);

        QAction* openAi = menu.addAction(
            Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::AiSparkle, 14, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentAI)),
            Arc::Editor::I18n::translate("AI Model & API Key..."));
        connect(openAi, &QAction::triggered, this, [this]() {
            if(!projectClosing_)
                ensureAssistantPanel(assistantPanel_,assistantDock_,projectContext_,*editorServices_,*assetRegistry_,[this]{scheduleAssetRescan();})->openSettings();
        });

        QAction* exportDiag = menu.addAction(
            Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::Save, 14, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentPrimary)),
            Arc::Editor::I18n::translate("Export Diagnostic Bundle..."));
        connect(exportDiag, &QAction::triggered, this, [this]() {
            Arc::Editor::DiagnosticsUi::showDiagnosticBundleExportDialog(this);
        });

        menu.addSeparator();
        QAction* openKeys = menu.addAction(Arc::Editor::I18n::translate("Keyboard Shortcuts..."));
        connect(openKeys, &QAction::triggered, this, [this]() {
            Arc::Editor::Settings::showKeyboardShortcutsDialog(this);
        });

        menu.exec(manageActivityBtn->mapToGlobal(QPoint(manageActivityBtn->width(), 0)));
    });
    activityBar_->addWidget(manageActivityBtn);

    // Bottom 22px VS Code partitioned status bar
    statusBar()->setFixedHeight(Arc::Editor::Theme::Metrics::statusBarHeightPx);
    statusBar()->setSizeGripEnabled(false);
    statusBar()->setContentsMargins(6, 0, 6, 0);

    statusModeBadge_ = new QLabel(QStringLiteral("EDIT"), this);
    statusModeBadge_->setProperty("badge", "edit");
    statusDocLabel_ = new QLabel(this);
    statusSelectionLabel_ = new QLabel(this);
    statusSelectionLabel_->setContentsMargins(2, 0, 4, 0);
    statusSelectionLabel_->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
    statusImportLabel_ = new QLabel(this);
    statusImportLabel_->setContentsMargins(2, 0, 4, 0);
    statusImportLabel_->hide();
    replayStatusBadge_ = new QLabel(this);
    replayStatusBadge_->setObjectName("ReplayStatusBadge");
    replayStatusBadge_->hide();

    statusBar()->addWidget(statusModeBadge_);
    statusBar()->addWidget(statusDocLabel_);
    statusBar()->addWidget(statusSelectionLabel_);
    statusBar()->addWidget(statusImportLabel_);
    statusBar()->addWidget(replayStatusBadge_);
    statusBar()->addPermanentWidget(statusLabel_, 1);
    statusLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    static_cast<void>(editorServices_->onModeChanged(
        [this, lastMode = editorServices_->mode()](const Arc::Editor::EditorMode mode) mutable {
            const bool contextReset = (mode == Arc::Editor::EditorMode::Edit)
                || (lastMode == Arc::Editor::EditorMode::Edit && mode == Arc::Editor::EditorMode::Play);
            lastMode = mode;
            syncSceneSettings();
            if (mode == Arc::Editor::EditorMode::Edit)
            {
                publishedScriptDiagnostics_ = 0;
                replayDivergenceLogged_ = false;
            }
            if (assetsPanel_ != nullptr)
                assetsPanel_->setEditingEnabled(mode == Arc::Editor::EditorMode::Edit);
            if (contextReset)
                notifyProfilerContextChanged(true);
            else
                refreshProfilerPanel();
            refreshStatusText();
            refreshHistoryActions();
            refreshPlaybackActions();
            refreshDocumentUi();
        }));
    static_cast<void>(editorServices_->onSelectionChanged(
        [this](std::optional<Arc::Scene::Entity>) { refreshStatusText(); }));
    static_cast<void>(editorServices_->onHistoryChanged(
        [this](const Arc::Editor::CommandHistory&) { refreshHistoryActions(); }));
    static_cast<void>(editorServices_->onDocumentChanged(
        [this]() {
            notifyProfilerContextChanged(true);
            refreshDocumentUi();
        }));

    connect(viewport_, &BgfxViewport::metricsChanged,
        this, &MainWindow::updateViewportStatus);
    connect(viewport_, &BgfxViewport::liveTransformChanged,
        this, [this]() {
            if (renderContext_)
                renderContext_->invalidatePhysicsDebugCache();
            if (inspectorPanel_ != nullptr)
                inspectorPanel_->syncLiveValues();
        });
    connect(viewport_, &BgfxViewport::focusStateChanged,
        this, &MainWindow::updateFocusStatus);
    connect(viewport_, &BgfxViewport::rendererStateChanged,
        this, [this](const bool ready) {
            rendererReady_ = ready;
            refreshStatusText();
        });
    connect(gameViewport_, &BgfxViewport::metricsChanged,
        this, [this](const QSize logical, const QSize pixels, const qreal scale) {
            gameLogicalSize_ = logical;
            gamePixelSize_ = pixels;
            gameScaleFactor_ = scale;
            refreshStatusText();
        });
    connect(gameViewport_, &BgfxViewport::focusStateChanged,
        this, [this](const bool focused) {
            gameFocused_ = focused;
            refreshStatusText();
        });
    connect(gameViewport_, &BgfxViewport::rendererStateChanged,
        this, [this](const bool ready) {
            gameRendererReady_ = ready;
            refreshStatusText();
        });
    connect(workspaceTabs_, &QTabWidget::currentChanged,
        this, [this](int) { refreshStatusText(); });

    autosaveTimer_ = new QTimer(this);
    connect(autosaveTimer_, &QTimer::timeout, this, [this]() {
        if (!editorServices_->isDirty())
            return;
        std::string error;
        if (!editorServices_->writeRecovery(&error))
            spdlog::error("Scene autosave failed: {}", error);
        else
            spdlog::debug("Scene recovery file updated");
    });
    applyAutosaveInterval(Arc::Editor::Settings::autosaveSeconds());

    diagnosticsRefreshTimer_ = new QTimer(this);
    diagnosticsRefreshTimer_->setInterval(250);
    connect(diagnosticsRefreshTimer_, &QTimer::timeout, this, &MainWindow::refreshEditorDiagnostics);
    diagnosticsRefreshTimer_->start();

    for (QTabBar* tabBar : findChildren<QTabBar*>(Qt::FindDirectChildrenOnly))
    {
        if (tabBar != nullptr && tabBar->parentWidget() == this)
        {
            tabBar->installEventFilter(this);
            tabBar->setElideMode(Qt::ElideNone);
            tabBar->setExpanding(false);
            tabBar->setUsesScrollButtons(true);
            tabBar->updateGeometry();
        }
    }

    for (QDockWidget* dock : findChildren<QDockWidget*>())
    {
        if (dock == nullptr)
            continue;
        connect(dock, &QDockWidget::visibilityChanged, this, [this](bool) {
            QTimer::singleShot(0, this, &MainWindow::refreshDockTitleBars);
        });
        connect(dock, &QDockWidget::dockLocationChanged, this, [this](Qt::DockWidgetArea) {
            QTimer::singleShot(0, this, &MainWindow::refreshDockTitleBars);
        });
        connect(dock, &QDockWidget::topLevelChanged, this, [this](bool) {
            QTimer::singleShot(0, this, &MainWindow::refreshDockTitleBars);
        });
    }
    QTimer::singleShot(0, this, &MainWindow::refreshDockTitleBars);

    refreshStatusText();
    refreshHistoryActions();
    refreshPlaybackActions();
    refreshDocumentUi();
    profileStartupMemory("constructor-ready",this);
    if (restoreSession)
    {
        restoreProjectViewportState();
        QTimer::singleShot(0, this, [this]() {
            if (editorServices_->hasRecovery())
                offerRecovery();
            else
                restoreLastScene();
        });
    }
}

MainWindow::~MainWindow()
{
    // QMainWindow teardown emits dock signals after its layout is destroyed.
    // Disconnect callbacks that query that layout before entering base teardown.
    for (QDockWidget* dock : findChildren<QDockWidget*>())
        disconnect(dock, nullptr, this, nullptr);
    // Direct application exit may bypass closeEvent. Deliver focus loss and hide
    // while EditorServices and the viewport interaction handlers are still alive.
    viewport_->hide();
    gameViewport_->hide();
    shutdownProject();
    delete levelBuilderPanel_;levelBuilderPanel_=nullptr;
    delete assistantPanel_;
    assistantPanel_ = nullptr;
    // Panels unsubscribe from EditorServices in their destructors. Destroy them
    // while the service member is still alive instead of waiting for QMainWindow
    // to delete dock children from its base-class destructor.
    delete hierarchyPanel_;
    hierarchyPanel_ = nullptr;
    delete inspectorPanel_;
    inspectorPanel_ = nullptr;
    delete consolePanel_;
    consolePanel_ = nullptr;
    delete problemsPanel_;
    problemsPanel_ = nullptr;

    disconnect(viewport_, nullptr, this, nullptr);
    disconnect(gameViewport_, nullptr, this, nullptr);
    viewport_->shutdownRenderer();
    gameViewport_->shutdownRenderer();
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (!projectSwitchApproved_ && !maybeSaveDocument())
    {
        event->ignore();
        return;
    }
    if (restoreSession_)
    {
        saveProjectViewportState();
        Arc::Editor::Settings::saveWindowGeometry(*this);
    }
    if (editorServices_->isDirty())
        editorServices_->discardRecovery();
    shutdownProject();
    event->accept();
}

void MainWindow::showEvent(QShowEvent* event)
{
    profileStartupMemory("show",this);
    QMainWindow::showEvent(event);
#ifdef _WIN32
    if (!nativeFrameInitialized_)
    {
        nativeFrameInitialized_ = true;
        if (HWND hwnd = reinterpret_cast<HWND>(winId()))
        {
            const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
            SetWindowLongPtrW(
                hwnd,
                GWL_STYLE,
                style | WS_THICKFRAME | WS_CAPTION | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_SYSMENU);

            if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll"))
            {
                using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
                if (auto fn = reinterpret_cast<DwmSetWindowAttributeFn>(
                        GetProcAddress(dwm, "DwmSetWindowAttribute")))
                {
                    const BOOL darkMode = TRUE;
                    fn(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));
                    const DWORD borderColor = 0x002B2B2Bu; // COLORREF BGR for #2B2B2B
                    fn(hwnd, 34 /* DWMWA_BORDER_COLOR */, &borderColor, sizeof(borderColor));
                }
                FreeLibrary(dwm);
            }

            SetWindowPos(
                hwnd,
                nullptr,
                0,
                0,
                0,
                0,
                SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
#endif
    if (customTitleBar_ != nullptr)
        customTitleBar_->updateWindowState(isMaximized());
}

void MainWindow::changeEvent(QEvent* event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange && customTitleBar_ != nullptr)
        customTitleBar_->updateWindowState(isMaximized());
}

bool MainWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
#ifdef _WIN32
    if (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG")
    {
        auto* msg = static_cast<MSG*>(message);
        if (msg->message == WM_NCCALCSIZE && msg->wParam == TRUE)
        {
            auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam);
            if (IsZoomed(msg->hwnd))
            {
                if (HMONITOR monitor = MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST))
                {
                    MONITORINFO mi{};
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(monitor, &mi))
                        params->rgrc[0] = mi.rcWork;
                }
            }
            *result = 0;
            return true;
        }
        if (msg->message == WM_NCHITTEST)
        {
            const int x = GET_X_LPARAM(msg->lParam);
            const int y = GET_Y_LPARAM(msg->lParam);
            RECT wr{};
            GetWindowRect(msg->hwnd, &wr);
            const int border = std::max(6, qRound(6.0 * devicePixelRatioF()));
            if (!IsZoomed(msg->hwnd))
            {
                const bool left = x >= wr.left && x < wr.left + border;
                const bool right = x <= wr.right && x > wr.right - border;
                const bool top = y >= wr.top && y < wr.top + border;
                const bool bottom = y <= wr.bottom && y > wr.bottom - border;
                if (top && left) { *result = HTTOPLEFT; return true; }
                if (top && right) { *result = HTTOPRIGHT; return true; }
                if (bottom && left) { *result = HTBOTTOMLEFT; return true; }
                if (bottom && right) { *result = HTBOTTOMRIGHT; return true; }
                if (left) { *result = HTLEFT; return true; }
                if (right) { *result = HTRIGHT; return true; }
                if (top) { *result = HTTOP; return true; }
                if (bottom) { *result = HTBOTTOM; return true; }
            }
            const qreal dpr = std::max<qreal>(1.0, devicePixelRatioF());
            const QPoint winLocal(qRound((x - wr.left) / dpr), qRound((y - wr.top) / dpr));
            if (customTitleBar_ != nullptr
                && customTitleBar_->isVisible()
                && customTitleBar_->geometry().contains(winLocal)
                && customTitleBar_->isDraggableLocalPos(winLocal - customTitleBar_->pos()))
            {
                *result = HTCAPTION;
                return true;
            }
        }
    }
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

void MainWindow::shutdownProject()
{
    if (projectClosing_)
        return;
    projectClosing_ = true;
    if (viewportWorkspace_ != nullptr)
        viewportWorkspace_->closeAllDocumentTabs();
    if (flipbookEditorDialog_ != nullptr)
    {
        flipbookEditorDialog_->close();
        flipbookEditorDialog_->deleteLater();
        flipbookEditorDialog_.clear();
        flipbookEditorAssetId_ = {};
    }
    if (animationGraphEditorTab_ != nullptr)
    {
        animationGraphEditorTab_->close();
        animationGraphEditorTab_->deleteLater();
        animationGraphEditorTab_.clear();
        animationGraphEditorAssetId_ = {};
    }
    if (skeletonPreviewDialog_ != nullptr)
    {
        skeletonPreviewDialog_->close();
        skeletonPreviewDialog_->deleteLater();
        skeletonPreviewDialog_.clear();
    }
    clearFlipbookTextureCache();
    clearModelSnapshotCache();
    if (assistantPanel_) assistantPanel_->shutdown();
    shutdownProfilerPanel();
    if (renderContext_)
    {
        renderContext_->clearFrameProfile();
        renderContext_->clearAllSkinPoseOverrides();
        renderContext_->clearAllCharacterPosePreviews();
        renderContext_->setSkinningNormalDebug(false);
        renderContext_->detachServicesListener();
        renderContext_->setCollisionMeshProvider({});
        renderContext_->prepareLighting = {};
        renderContext_->clearMaterials();
        materialTextures_.clear();
        renderContext_->clearModels();
    }

    if (editorServices_->isRunning())
        static_cast<void>(editorServices_->stopPlayMode());
    if (autosaveTimer_ != nullptr)
        autosaveTimer_->stop();
    if (diagnosticsRefreshTimer_ != nullptr)
        diagnosticsRefreshTimer_->stop();
    if (editorDiagnostics_)
        editorDiagnostics_->close();
    Arc::Core::diagnostics().closeSession(
        projectContext_.definition().projectId,
        projectContext_.sessionId());
    if (assetRescanTimer_ != nullptr)
        assetRescanTimer_->stop();
    if (assetImportTimer_ != nullptr)
        assetImportTimer_->stop();
    if (assetWatcher_ != nullptr)
    {
        const QStringList directories = assetWatcher_->directories();
        const QStringList files = assetWatcher_->files();
        if (!directories.empty())
            assetWatcher_->removePaths(directories);
        if (!files.empty())
            assetWatcher_->removePaths(files);
    }
    if (assetImportQueue_ != nullptr)
    {
        assetImportQueue_->cancelAll();
        assetImportQueue_->waitIdle();
        assetImportQueue_->shutdown();
    }
    if (assetThumbnailService_ != nullptr)
    {
        assetThumbnailService_->cancelAll();
        assetThumbnailService_->waitIdle();
        assetThumbnailService_->shutdown();
    }
    if (assetRegistry_ != nullptr)
    {
        for (const Arc::Assets::AssetRecord* texture :
             assetRegistry_->findByType(Arc::Assets::AssetType::Texture))
        {
            renderContext_->removeAssetTexture(texture->id);
        }
        static_cast<void>(assetRegistry_->replaceRecords({}));
    }
    editorServices_->closeProject();
}

QByteArray MainWindow::captureEntityClipboard()
{
    if(!editorServices_->isEditing()||!editorServices_->selectedEntity())return {};
    try {
        const auto root=*editorServices_->selectedEntity();const auto& scene=editorServices_->editScene();std::string error;
        auto prefab=Arc::Editor::selectionPrefab(scene,editorServices_->selectedEntities(),error);
        if(!prefab){QMessageBox::warning(this,Arc::Editor::I18n::translate("Copy Entity"),QString::fromStdString(error));return {};}
        const auto local=Arc::Scene::PrefabSerializer::serialize(*prefab);
        if(!prefab->collection)prefab->scene.getComponent<Arc::Scene::TransformComponent>(prefab->root)=scene.worldTransformComponents(root);
        prefab->scene.getComponent<Arc::Scene::TransformComponent>(prefab->root).parent.reset();
        const auto parent=prefab->collection?std::optional<Arc::Core::Uuid>{}:scene.getComponent<Arc::Scene::TransformComponent>(root).parent;
        return QJsonDocument(QJsonObject{{"version",1},{"local",QString::fromStdString(local)},
            {"world",QString::fromStdString(Arc::Scene::PrefabSerializer::serialize(*prefab))},
            {"session",QString::fromStdString(projectContext_.sessionId().toString())},
            {"document",editorServices_->scenePath()?QString::fromStdWString(editorServices_->scenePath()->wstring()):QString{}},
            {"parent",parent?QString::fromStdString(parent->toString()):QString{}}}).toJson(QJsonDocument::Compact);
    }catch(const std::exception& error){QMessageBox::warning(this,Arc::Editor::I18n::translate("Copy Entity"),QString::fromUtf8(error.what()));return {};}
}
void MainWindow::copySelectedEntity()
{
    auto data=captureEntityClipboard();if(data.isEmpty())return;
    auto* mime=new QMimeData;mime->setData("application/x-arc-entity",data);QApplication::clipboard()->setMimeData(mime);
}
void MainWindow::pasteEntityClipboard(const QByteArray& data)
{
    if(!editorServices_->isEditing()||data.isEmpty()||data.size()>9*1024*1024)return;
    const auto object=QJsonDocument::fromJson(data).object();if(object["version"].toInt()!=1)return;
    std::optional<Arc::Scene::Entity> parent;
    const auto document=editorServices_->scenePath()?QString::fromStdWString(editorServices_->scenePath()->wstring()):QString{};
    if(object["session"].toString()==QString::fromStdString(projectContext_.sessionId().toString())&&object["document"].toString()==document)
        if(const auto id=Arc::Core::Uuid::parse(object["parent"].toString().toStdString());id&&editorServices_->editScene().isAlive({*id}))parent=Arc::Scene::Entity{*id};
    const auto text=object[parent?"local":"world"].toString().toStdString();std::string error;
    auto prefab=Arc::Scene::PrefabSerializer::deserialize(text,error);
    if(!prefab){QMessageBox::warning(this,Arc::Editor::I18n::translate("Paste Entity"),QString::fromStdString(error));return;}
    if(!parent&&editorServices_->isPrefabDocument())parent=editorServices_->prefabRoot();
    const auto position=prefab->scene.getComponent<Arc::Scene::TransformComponent>(prefab->root).translation;
    if(!editorServices_->executeCommand(std::make_unique<Arc::Editor::InstantiatePrefabCommand>(std::move(*prefab),position,parent)))
        QMessageBox::warning(this,Arc::Editor::I18n::translate("Paste Entity"),Arc::Editor::I18n::translate("Unable to paste this entity hierarchy."));
}
void MainWindow::setAssistantVisible(const bool visible)
{
    if (assistantDock_ == nullptr)
        return;
    if (!visible)
    {
        assistantDock_->hide();
        if (inspectorDock_ != nullptr && !inspectorDock_->isHidden())
            inspectorDock_->raise();
        return;
    }

    showRegularDock(assistantDock_, Qt::RightDockWidgetArea, 350);
}

void MainWindow::showRegularDock(
    QDockWidget* dock,
    const Qt::DockWidgetArea defaultArea,
    const int defaultSize)
{
    if (dock == nullptr)
        return;

    auto findVisiblePeerInArea = [this](const Qt::DockWidgetArea area, QDockWidget* exclude) -> QDockWidget* {
        for (QDockWidget* candidate : findChildren<QDockWidget*>())
        {
            if (candidate != nullptr && candidate != exclude
                && !candidate->isFloating() && !candidate->isHidden()
                && dockWidgetArea(candidate) == area)
            {
                return candidate;
            }
        }
        return nullptr;
    };

    if (dockWidgetArea(dock) == Qt::NoDockWidgetArea)
    {
        if (QDockWidget* peer = findVisiblePeerInArea(defaultArea, dock))
            tabifyDockWidget(peer, dock);
        else
            addDockWidget(defaultArea, dock);
    }
    else if (!dock->isFloating() && dockWidgetArea(dock) == Qt::BottomDockWidgetArea)
    {
        if (QDockWidget* peer = findVisiblePeerInArea(Qt::BottomDockWidgetArea, dock))
        {
            if (!tabifiedDockWidgets(peer).contains(dock))
                tabifyDockWidget(peer, dock);
        }
    }

    dock->show();
    dock->raise();

    if (!dock->isFloating())
    {
        const Qt::DockWidgetArea area = dockWidgetArea(dock);
        if ((area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea) && dock->width() < 40)
            resizeDocks({dock}, {defaultSize}, Qt::Horizontal);
        else if (area == Qt::BottomDockWidgetArea && dock->height() < 40)
            resizeDocks({dock}, {defaultSize}, Qt::Vertical);
    }
    QTimer::singleShot(0, this, &MainWindow::refreshDockTitleBars);
}

void MainWindow::refreshDockTitleBars()
{
    for (QDockWidget* dock : findChildren<QDockWidget*>())
    {
        if (dock != nullptr)
        {
            if (auto* titleBar = dynamic_cast<DockTitleBar*>(dock->titleBarWidget()))
                titleBar->refreshCollapsedState();
        }
    }
    for (QTabBar* tabBar : findChildren<QTabBar*>(Qt::FindDirectChildrenOnly))
    {
        if (tabBar != nullptr && tabBar->parentWidget() == this)
        {
            tabBar->setElideMode(Qt::ElideNone);
            tabBar->setExpanding(false);
            tabBar->setUsesScrollButtons(true);
            tabBar->updateGeometry();
        }
    }
}

void MainWindow::childEvent(QChildEvent* event)
{
    QMainWindow::childEvent(event);
    if (event != nullptr
        && (event->type() == QEvent::ChildAdded
            || event->type() == QEvent::ChildPolished
            || event->type() == QEvent::ChildRemoved))
    {
        if (auto* tabBar = qobject_cast<QTabBar*>(event->child()))
        {
            if (event->type() != QEvent::ChildRemoved && tabBar->parentWidget() == this)
            {
                tabBar->installEventFilter(this);
                tabBar->setElideMode(Qt::ElideNone);
                tabBar->setExpanding(false);
                tabBar->setUsesScrollButtons(true);
                tabBar->updateGeometry();
            }
            QTimer::singleShot(0, this, &MainWindow::refreshDockTitleBars);
        }
    }
}

bool MainWindow::eventFilter(QObject* watched,QEvent* event)
{
    if (watched == this && event->type() == QEvent::Resize && !projectClosing_)
    {
        QWidget* center = centralWidget();
        if (center != nullptr && center->width() > 0 && center->width() < 420)
        {
            QDockWidget* rightDock = nullptr;
            for (QDockWidget* candidate : {inspectorDock_, levelDock_, assistantDock_})
            {
                if (candidate != nullptr && !candidate->isHidden() && !candidate->isFloating()
                    && dockWidgetArea(candidate) == Qt::RightDockWidgetArea)
                {
                    rightDock = candidate;
                    break;
                }
            }
            if (rightDock != nullptr && rightDock->width() > 300)
            {
                const int deficit = 420 - center->width();
                const int safeRight = std::max(240, rightDock->width() - deficit);
                if (safeRight < rightDock->width())
                    resizeDocks({rightDock}, {safeRight}, Qt::Horizontal);
            }
        }
    }
    if (dockTabDragTitleBar_ != nullptr)
    {
        if (event->type() == QEvent::MouseMove)
        {
            dockTabDragTitleBar_->updateExternalDrag(QCursor::pos());
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease)
        {
            DockTitleBar* activeTitleBar = dockTabDragTitleBar_;
            dockTabBarPressed_ = nullptr;
            dockTabPressedIndex_ = -1;
            dockTabDragTitleBar_ = nullptr;
            qApp->removeEventFilter(this);
            activeTitleBar->finishExternalDrag(QCursor::pos());
            return true;
        }
    }

    if (auto* tabBar = qobject_cast<QTabBar*>(watched);
        tabBar != nullptr && tabBar->parentWidget() == this)
    {
        auto findDockForTab = [this, tabBar](const int tabIndex) -> QDockWidget* {
            if (tabIndex < 0 || tabIndex >= tabBar->count())
                return nullptr;
            QString tabTitle = tabBar->tabText(tabIndex);
            tabTitle.remove(QLatin1Char('&'));
            tabTitle = tabTitle.trimmed();
            for (QDockWidget* candidate : findChildren<QDockWidget*>())
            {
                if (candidate == nullptr || candidate->isFloating())
                    continue;
                QString candidateTitle = candidate->windowTitle();
                candidateTitle.remove(QLatin1Char('&'));
                if (candidateTitle.trimmed() == tabTitle)
                    return candidate;
            }
            return nullptr;
        };

        if (event->type() == QEvent::MouseButtonDblClick)
        {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton)
            {
                if (QDockWidget* targetDock = findDockForTab(tabBar->tabAt(mouse->position().toPoint())))
                {
                    if (auto* titleBar = dynamic_cast<DockTitleBar*>(targetDock->titleBarWidget()))
                    {
                        if (titleBar->isLocked())
                            return true;
                        dockTabBarPressed_ = nullptr;
                        dockTabPressedIndex_ = -1;
                        titleBar->floatOrRestore();
                        return true;
                    }
                }
            }
            return false;
        }
        if (event->type() == QEvent::ContextMenu)
        {
            auto* ctx = static_cast<QContextMenuEvent*>(event);
            if (QDockWidget* targetDock = findDockForTab(tabBar->tabAt(ctx->pos())))
            {
                auto* titleBar = dynamic_cast<DockTitleBar*>(targetDock->titleBarWidget());
                const bool isLocked = titleBar != nullptr && titleBar->isLocked();
                QMenu menu(this);
                QAction* floatAct = nullptr;
                QAction* splitUpAct = nullptr;
                QAction* splitDownAct = nullptr;
                QAction* mergeAct = nullptr;
                if (!isLocked)
                {
                    floatAct = menu.addAction(
                        Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::DockFloat, 13),
                        Arc::Editor::I18n::translate("Float"));
                    const Qt::DockWidgetArea area = dockWidgetArea(targetDock);
                    if (titleBar != nullptr && (area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea))
                    {
                        menu.addSeparator();
                        splitUpAct = menu.addAction(Arc::Editor::I18n::translate("Split Up"));
                        splitUpAct->setEnabled(titleBar->canSplitInSidebar());
                        splitDownAct = menu.addAction(Arc::Editor::I18n::translate("Split Down"));
                        splitDownAct->setEnabled(titleBar->canSplitInSidebar());
                        mergeAct = menu.addAction(Arc::Editor::I18n::translate("Merge Tabs"));
                        mergeAct->setEnabled(titleBar->canMergeInSidebar());
                    }
                }
                menu.addSeparator();
                auto* closeAct = menu.addAction(
                    Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::DockClose, 13),
                    Arc::Editor::I18n::translate("Close"));
                QAction* chosen = menu.exec(ctx->globalPos());
                if (floatAct != nullptr && chosen == floatAct && titleBar != nullptr)
                {
                    titleBar->floatOrRestore();
                }
                else if (splitUpAct != nullptr && chosen == splitUpAct && titleBar != nullptr)
                {
                    titleBar->splitInSidebar(true);
                }
                else if (splitDownAct != nullptr && chosen == splitDownAct && titleBar != nullptr)
                {
                    titleBar->splitInSidebar(false);
                }
                else if (mergeAct != nullptr && chosen == mergeAct && titleBar != nullptr)
                {
                    titleBar->mergeIntoSidebarTabs();
                }
                else if (chosen == closeAct)
                {
                    targetDock->hide();
                }
                return true;
            }
            return false;
        }
        if (event->type() == QEvent::MouseButtonPress)
        {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton)
            {
                const int idx = tabBar->tabAt(mouse->position().toPoint());
                if (idx >= 0)
                {
                    dockTabBarPressed_ = tabBar;
                    dockTabPressedIndex_ = idx;
                    dockTabPressGlobal_ = QCursor::pos();
                    dockTabDragTitleBar_ = nullptr;
                }
            }
            return false;
        }
        if (event->type() == QEvent::MouseMove)
        {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (dockTabBarPressed_ == tabBar
                && dockTabPressedIndex_ >= 0
                && (mouse->buttons() & Qt::LeftButton))
            {
                const QPoint globalPos = QCursor::pos();
                if (dockTabDragTitleBar_ == nullptr)
                {
                    if ((globalPos - dockTabPressGlobal_).manhattanLength()
                        >= QApplication::startDragDistance())
                    {
                        if (QDockWidget* targetDock = findDockForTab(dockTabPressedIndex_))
                        {
                            if (auto* titleBar = dynamic_cast<DockTitleBar*>(targetDock->titleBarWidget()))
                            {
                                dockTabDragTitleBar_ = titleBar;
                                qApp->installEventFilter(this);
                                dockTabDragTitleBar_->beginExternalDrag(globalPos);
                                return true;
                            }
                        }
                    }
                }
                else
                {
                    dockTabDragTitleBar_->updateExternalDrag(globalPos);
                    return true;
                }
            }
            return false;
        }
        if (event->type() == QEvent::MouseButtonRelease)
        {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton && dockTabBarPressed_ == tabBar)
            {
                DockTitleBar* activeTitleBar = dockTabDragTitleBar_;
                dockTabBarPressed_ = nullptr;
                dockTabPressedIndex_ = -1;
                dockTabDragTitleBar_ = nullptr;
                if (activeTitleBar != nullptr)
                {
                    qApp->removeEventFilter(this);
                    activeTitleBar->finishExternalDrag(QCursor::pos());
                    return true;
                }
            }
            return false;
        }
    }

    if(event->type()==QEvent::KeyPress&&editorServices_&&editorServices_->isEditing()) {
        auto* key=static_cast<QKeyEvent*>(event);
        if(key->modifiers()==Qt::ControlModifier) {
            if(key->key()==Qt::Key_C){copySelectedEntity();return true;}
            if(key->key()==Qt::Key_V){if(const auto* mime=QApplication::clipboard()->mimeData())pasteEntityClipboard(mime->data("application/x-arc-entity"));return true;}
            if(key->key()==Qt::Key_D){if(levelBuilderPanel_)levelBuilderPanel_->findChild<QPushButton*>("LevelDuplicate")->click();return true;}
        }
        if (renderContext_ != nullptr
            && renderContext_->spatialEditing()
            && key->modifiers().testFlag(Qt::KeypadModifier))
        {
            QWidget* fw = QApplication::focusWidget();
            const bool inputFocused = fw != nullptr && (
                qobject_cast<QLineEdit*>(fw) != nullptr
                || qobject_cast<QTextEdit*>(fw) != nullptr
                || qobject_cast<QPlainTextEdit*>(fw) != nullptr
                || qobject_cast<QAbstractSpinBox*>(fw) != nullptr);
            if (!inputFocused)
            {
                if (key->key() == Qt::Key_1) { renderContext_->setSpatialViewPreset(SpatialViewPreset::Front); return true; }
                if (key->key() == Qt::Key_3) { renderContext_->setSpatialViewPreset(SpatialViewPreset::Right); return true; }
                if (key->key() == Qt::Key_7) { renderContext_->setSpatialViewPreset(SpatialViewPreset::Top); return true; }
                if (key->key() == Qt::Key_5) { renderContext_->toggleSpatialOrthographic(); return true; }
            }
        }
        if(key->modifiers()==Qt::NoModifier&&!(watched==viewport_&&viewport_->navigationActive())) {
            if(key->key()==Qt::Key_F) {
                QWidget* fw = QApplication::focusWidget();
                const bool inputFocused = fw != nullptr && (
                    qobject_cast<QLineEdit*>(fw) != nullptr
                    || qobject_cast<QTextEdit*>(fw) != nullptr
                    || qobject_cast<QPlainTextEdit*>(fw) != nullptr
                    || qobject_cast<QAbstractSpinBox*>(fw) != nullptr);
                if (!inputFocused)
                {
                    if (viewportWorkspace_ != nullptr)
                        viewportWorkspace_->focusScene();
                    if (viewport_ != nullptr)
                    {
                        static_cast<void>(viewport_->focusSelection());
                        viewport_->setFocus();
                    }
                    return true;
                }
            }
            if(key->key()==Qt::Key_Delete) {
                if(editorServices_->selectedEntities().size()>1) {
                    const auto selected=editorServices_->selectedEntities();std::string error;
                    static_cast<void>(Arc::Editor::executeLevelEdit(*editorServices_,"Delete Selection",[&](auto& scene,auto& selection,auto& reason){selection.clear();return Arc::Editor::eraseTargets(scene,selected,reason);},error));return true;
                }
                const auto selected=editorServices_->selectedEntity();
                if(selected&&(!editorServices_->isPrefabDocument()||selected!=editorServices_->prefabRoot()))
                    static_cast<void>(editorServices_->executeCommand(std::make_unique<Arc::Editor::DeleteEntityCommand>(*selected)));
                return true;
            }
            const int tool=key->key()==Qt::Key_W?0:key->key()==Qt::Key_E?1:key->key()==Qt::Key_R?2:-1;
            if(tool>=0){viewport_->setSpatialTool(tool,-1);viewport_->setFocus();return true;}
        }
    }
    return QMainWindow::eventFilter(watched,event);
}

void MainWindow::startAssetLoadSmokeTest()
{
    profileStartupMemory("asset-smoke-start",this);
    bool sceneReady=true;
    if(const auto startup=projectContext_.definition().startupScene) {
        const auto* asset=assetRegistry_->find(*startup);
        sceneReady=asset&&editorServices_->openScene(projectContext_.assetsPath()/asset->relativePath);
    }
    auto elapsed=std::make_shared<QElapsedTimer>();elapsed->start();
    auto settled=std::make_shared<int>(0);
    const int settleTicks=qEnvironmentVariableIsSet("ARC_ASSET_IDLE_MS")
        ?std::clamp(qEnvironmentVariableIntValue("ARC_ASSET_IDLE_MS"),1000,10000)/100:10;
    auto* timer=new QTimer(this);timer->setInterval(100);
    connect(timer,&QTimer::timeout,this,[this,timer,elapsed,settled,sceneReady,settleTicks]{
        const auto progress=assetImportQueue_->progress();
        const bool idle=progress.queued==0&&progress.running==0&&progress.completed==0
            &&assetThumbnailService_->pendingRequests()==0&&pendingSceneTextures_.empty();
        *settled=idle?*settled+1:0;
        if(*settled<settleTicks&&elapsed->elapsed()<180000)return;
        std::size_t resident=0,failed=0;
        for(const auto* texture:assetRegistry_->findByType(Arc::Assets::AssetType::Texture))resident+=renderContext_->hasAssetTexture(texture->id)?1:0;
        for(const auto id:assetRegistry_->assetIds())failed+=assetRegistry_->find(id)->status==Arc::Assets::AssetImportStatus::Failed?1:0;
        const auto expectedFailed=qEnvironmentVariableIsSet("ARC_EXPECT_FAILED_ASSETS")?qEnvironmentVariableIntValue("ARC_EXPECT_FAILED_ASSETS"):0;
        bool valid=sceneReady&&*settled>=settleTicks&&failed==static_cast<std::size_t>(expectedFailed);
        if(qEnvironmentVariableIsSet("ARC_EXPECT_GPU_TEXTURES"))valid=valid&&resident==static_cast<std::size_t>(qEnvironmentVariableIntValue("ARC_EXPECT_GPU_TEXTURES"));
        profileStartupMemory("assets-settled",this);
        spdlog::info("Asset load smoke: assets={} failed={} resident-textures={} models={} elapsed-ms={} valid={}",assetRegistry_->size(),failed,resident,renderContext_->assetModelIds().size(),elapsed->elapsed(),valid);
        timer->stop();QApplication::exit(valid?0:3);
    });
    timer->start();
}

void MainWindow::startViewportSmokeTest()
{
    auto state = std::make_shared<ViewportSmokeState>();
    if(qEnvironmentVariableIsSet("ARC_PHYSICS23_SMOKE")||qEnvironmentVariableIsSet("ARC_CHARACTER_SMOKE")) {
        const auto startup=projectContext_.definition().startupScene;
        const auto* asset=startup?assetRegistry_->find(*startup):nullptr;
        std::string error;
        if(!asset||!editorServices_->openScene(projectContext_.assetsPath()/asset->relativePath,&error)) {
            spdlog::error("Physics23 smoke could not open startup scene: {}",error);QApplication::exit(3);return;
        }
    }
    if(const auto startup=projectContext_.definition().startupScene) {
        const auto* modelScene=assetRegistry_->find(*startup);
        if(modelScene&&modelScene->relativePath=="Scenes/ModelMixed.arcscene")
            state->gameInputReady=editorServices_->openScene(projectContext_.assetsPath()/modelScene->relativePath);
    }

    QTimer::singleShot(500, this, [this, state]() {
        setWindowTitle("ArcEditor [smoke: scene]");
        state->textureId = Arc::Core::Uuid::generate();
        QImage texture(2, 2, QImage::Format_RGBA8888);
        texture.fill(QColor(40, 160, 240, 255));
        state->textureReady = renderContext_->setAssetTexture(
            state->textureId, texture);
        workspaceTabs_->setCurrentWidget(viewport_);
        state->sceneReady = viewport_->isVisible() && viewport_->isRendererReady();
        state->initialPixelSize = viewport_->pixelSize();
        resize(width() + 160, height() + 90);
    });

    QTimer::singleShot(900, this, [this, state]() {
        setWindowTitle("ArcEditor [smoke: game tab]");
        state->resized = viewport_->pixelSize() != state->initialPixelSize
            && viewport_->isRendererReady();
        workspaceTabs_->setCurrentWidget(gameViewport_);
    });

    QTimer::singleShot(1300, this, [this, state]() {
        setWindowTitle("ArcEditor [smoke: panel resize]");
        state->gameReady = gameViewport_->isVisible() && gameViewport_->isRendererReady();
        state->tabsValid = workspaceTabs_->count() == 2
            && workspaceTabs_->tabText(0) == Arc::Editor::I18n::translate("Scene")
            && workspaceTabs_->tabText(1) == Arc::Editor::I18n::translate("Game");
        state->dockWidthBeforeResize = hierarchyDock_->width();
        const int targetWidth = state->dockWidthBeforeResize > 320
            ? (state->dockWidthBeforeResize - 70)
            : (state->dockWidthBeforeResize + 70);
        resizeDocks({hierarchyDock_}, {targetWidth}, Qt::Horizontal);
    });

    QTimer::singleShot(1700, this, [this, state]() {
        setWindowTitle("ArcEditor [smoke: panel float]");
        state->panelResize = hierarchyDock_->width() != state->dockWidthBeforeResize;
        hierarchyDock_->setFloating(true);
    });

    QTimer::singleShot(2100, this, [this, state]() {
        setWindowTitle("ArcEditor [smoke: panel redock]");
        state->panelFloat = hierarchyDock_->isFloating();
        hierarchyDock_->setFloating(false);
        addDockWidget(Qt::LeftDockWidgetArea, hierarchyDock_);
        workspaceTabs_->setCurrentWidget(viewport_);
    });

    QTimer::singleShot(2500, this, [this, state]() {
        setWindowTitle("ArcEditor [smoke: dpi/focus]");
        state->panelRedock = !hierarchyDock_->isFloating()
            && dockWidgetArea(hierarchyDock_) == Qt::LeftDockWidgetArea;
        const qreal scale = viewport_->scaleFactor();
        const QSize expected(
            qRound(static_cast<qreal>(viewport_->width()) * scale),
            qRound(static_cast<qreal>(viewport_->height()) * scale));
        state->dpiValid = scale > 0.0 && viewport_->pixelSize() == expected;

        QApplication::setActiveWindow(this);
        activateWindow();
        raise();
        viewport_->setFocus(Qt::OtherFocusReason);
    });

    QTimer::singleShot(2900, this, [this, state]() {
        setWindowTitle("ArcEditor [smoke: shutdown]");
        state->focused = viewport_->hasFocus();
        const auto startup = projectContext_.definition().startupScene;
        const auto* sample = startup ? assetRegistry_->find(*startup) : nullptr;
        if (sample != nullptr && sample->relativePath == "Scenes/ScriptSample.arcscene")
        {
            const Arc::Scene::Entity player{*Arc::Core::Uuid::parse("00000000-0000-0000-0000-000000000003")};
            bool valid = editorServices_->openScene(projectContext_.assetsPath() / sample->relativePath)
                && editorServices_->enterPlayMode() && editorServices_->pausePlayMode();
            workspaceTabs_->setCurrentWidget(gameViewport_);
            gameViewport_->setFocus(Qt::OtherFocusReason);
            if (valid)
            {
                auto transform = [this, player]() {
                    return editorServices_->runtimeScene()->getComponent<Arc::Scene::TransformComponent>(player);
                };
                const auto initial = transform();
                QKeyEvent press(QEvent::KeyPress, Qt::Key_D, Qt::NoModifier);
                QApplication::sendEvent(gameViewport_, &press);
                valid = editorServices_->stepPlayMode() && transform().translation.x > initial.translation.x;
                QKeyEvent release(QEvent::KeyRelease, Qt::Key_D, Qt::NoModifier);
                QApplication::sendEvent(gameViewport_, &release);
                QMouseEvent mouse(QEvent::MouseButtonPress, QPointF(40, 40), QPointF(40, 40),
                    Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(gameViewport_, &mouse);
                valid = editorServices_->stepPlayMode() && valid
                    && transform().rotation2D() > initial.rotation2D();
                QFocusEvent lost(QEvent::FocusOut);
                QApplication::sendEvent(gameViewport_, &lost);
                const auto afterFocus = transform();
                valid = editorServices_->stepPlayMode() && valid
                    && transform().translation == afterFocus.translation
                    && transform().rotation2D() == afterFocus.rotation2D();
                QKeyEvent probe(QEvent::KeyPress, Qt::Key_E, Qt::NoModifier);
                QApplication::sendEvent(gameViewport_, &probe);
                valid = editorServices_->stepPlayMode() && valid;
                publishScriptDiagnostics();
                bool locatedError = false;
                for (const auto& diagnostic : editorServices_->scriptDiagnostics())
                    locatedError = locatedError || (diagnostic.line > 0
                        && diagnostic.message.find("SampleGame diagnostic probe") != std::string::npos);
                const auto script = editorServices_->editScene()
                    .getComponent<Arc::Scene::ScriptComponent>(player).scriptAsset;
                valid = valid && locatedError
                    && editorServices_->reloadProjectScript(script, projectContext_.sessionId());
                static_cast<void>(editorServices_->stopPlayMode());
            }
            state->gameInputReady = valid;
            spdlog::info("SampleGame Qt input/Step/focus/diagnostic/reload smoke: {}", valid);
        }
        if (sample != nullptr && sample->relativePath == "Scenes/PhysicsAudioSample.arcscene")
        {
            const Arc::Scene::Entity player{*Arc::Core::Uuid::parse("10000000-0000-0000-0000-000000000002")};
            bool valid = editorServices_->openScene(projectContext_.assetsPath() / sample->relativePath)
                && editorServices_->enterPlayMode() && editorServices_->pausePlayMode();
            workspaceTabs_->setCurrentWidget(gameViewport_);
            gameViewport_->setFocus(Qt::OtherFocusReason);
            if (valid)
            {
                QKeyEvent press(QEvent::KeyPress, Qt::Key_D, Qt::NoModifier);
                QApplication::sendEvent(gameViewport_, &press);
                for (int i = 0; i < 180; ++i) valid = editorServices_->stepPlayMode() && valid;
                const auto x = editorServices_->runtimeScene()
                    ->getComponent<Arc::Scene::TransformComponent>(player).translation.x;
                bool collision = false, trigger = false;
                for (const auto& diagnostic : editorServices_->scriptDiagnostics())
                {
                    valid = valid && diagnostic.severity == Arc::Scripting::ScriptDiagnosticSeverity::Info;
                    collision = collision || diagnostic.message.starts_with("Physics sample collision enter");
                    trigger = trigger || diagnostic.message.starts_with("Physics sample trigger enter");
                }
                valid = valid && collision && trigger && x > 1.0F && x < 1.15F;
                QFocusEvent lost(QEvent::FocusOut);
                QApplication::sendEvent(gameViewport_, &lost);
                valid = editorServices_->stepPlayMode() && valid;
                const auto velocity = editorServices_->runtimeScene()
                    ->getComponent<Arc::Scene::RigidBody2DComponent>(player).linearVelocity;
                valid = valid && glm::length(velocity) < 0.001F;
                valid = editorServices_->resumePlayMode() && valid;
                valid = editorServices_->stopPlayMode() && valid;
                valid = valid && editorServices_->editScene()
                    .getComponent<Arc::Scene::TransformComponent>(player).translation.x == -2.0F;
            }
            state->gameInputReady = valid;
            spdlog::info("SampleGame Qt physics/collision/audio/Step/Stop smoke: {}", valid);
        }
        if (sample != nullptr && sample->relativePath == "Scenes/SceneFlowA.arcscene")
        {
            bool valid = editorServices_->openScene(projectContext_.assetsPath() / sample->relativePath)
                && editorServices_->enterPlayMode() && editorServices_->pausePlayMode();
            workspaceTabs_->setCurrentWidget(gameViewport_);
            gameViewport_->setFocus(Qt::OtherFocusReason);
            if (valid)
            {
                QKeyEvent press(QEvent::KeyPress, Qt::Key_N, Qt::NoModifier);
                QApplication::sendEvent(gameViewport_, &press);
                valid = editorServices_->stepPlayMode() && valid;
                valid = valid && editorServices_->runtimeSceneGeneration() == 1
                    && editorServices_->runtimeScene()->name() == "SampleGame Scene B";
                for (int i = 0; i < 3; ++i) valid = editorServices_->stepPlayMode() && valid;
                bool spawned = false, activated = false;
                for (auto entity : editorServices_->runtimeScene()->entities())
                    spawned |= editorServices_->runtimeScene()->entityName(entity) == "Spawned Pickup";
                for (const auto& diagnostic : editorServices_->scriptDiagnostics())
                {
                    valid = valid && diagnostic.severity == Arc::Scripting::ScriptDiagnosticSeverity::Info;
                    activated |= diagnostic.message.starts_with("Prefab sample instance ready");
                }
                valid = valid && spawned && activated;
                QKeyEvent again(QEvent::KeyPress, Qt::Key_N, Qt::NoModifier);
                QApplication::sendEvent(gameViewport_, &again);
                valid = editorServices_->stepPlayMode() && valid;
                valid = valid && editorServices_->runtimeSceneGeneration() == 2
                    && editorServices_->runtimeScene()->name() == "SampleGame Scene A";
                valid = editorServices_->stopPlayMode() && valid;
                valid = valid && editorServices_->editScene().name() == "SampleGame Scene A";
            }
            state->gameInputReady = valid;
            spdlog::info("SampleGame Qt scene transition/prefab/Step/Stop smoke: {}", valid);
        }
        if (sample != nullptr && sample->relativePath == "Scenes/UiSaveSample.arcscene")
        {
            bool valid = editorServices_->openScene(projectContext_.assetsPath() / sample->relativePath)
                && editorServices_->enterPlayMode() && editorServices_->pausePlayMode();
            workspaceTabs_->setCurrentWidget(gameViewport_);
            gameViewport_->setFocus(Qt::OtherFocusReason);
            const auto has = [&](std::string_view text) {
                const auto* ui = editorServices_->gameUi();
                if (!ui) return false;
                return std::any_of(ui->labels().begin(), ui->labels().end(), [&](const auto& label) { return label == text; });
            };
            const auto pump = []() {
                QEventLoop loop;
                QTimer::singleShot(40, &loop, &QEventLoop::quit);
                loop.exec(QEventLoop::ExcludeUserInputEvents);
            };
            const auto click = [&](float x, float y) {
                const QPointF point(x / 1280 * gameViewport_->width(), y / 720 * gameViewport_->height());
                QMouseEvent press(QEvent::MouseButtonPress, point, point, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease, point, point, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(gameViewport_, &press); QApplication::sendEvent(gameViewport_, &release);
                valid = editorServices_->stepPlayMode() && valid;
                valid = editorServices_->stepPlayMode() && valid;
            };
            if (valid)
            {
                const Arc::Scene::Entity player{*Arc::Core::Uuid::parse("40000000-0000-0000-0000-000000000002")};
                valid = has("NEW GAME") && valid;
                pump(); click(640,306);
                valid = has("PAUSE") && valid;
                QKeyEvent move(QEvent::KeyPress,Qt::Key_D,Qt::NoModifier);
                QApplication::sendEvent(gameViewport_,&move);
                for (int i=0;i<12;++i) valid = editorServices_->stepPlayMode() && valid;
                QKeyEvent stop(QEvent::KeyRelease,Qt::Key_D,Qt::NoModifier);
                QKeyEvent pause(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                QKeyEvent pauseUp(QEvent::KeyRelease,Qt::Key_Escape,Qt::NoModifier);
                QApplication::sendEvent(gameViewport_,&stop);
                QApplication::sendEvent(gameViewport_,&pause); QApplication::sendEvent(gameViewport_,&pauseUp);
                valid = editorServices_->stepPlayMode() && valid;
                valid = has("PAUSED") && valid;
                const auto position = editorServices_->runtimeScene()->getComponent<Arc::Scene::TransformComponent>(player).translation;
                for (int i=0;i<5;++i) valid = editorServices_->stepPlayMode() && valid;
                valid = valid && editorServices_->runtimeScene()->getComponent<Arc::Scene::TransformComponent>(player).translation == position;
                pump(); click(640,342);
                Arc::Project::ProjectSaveStore store(projectContext_);
                valid = store.exists("progress") && valid;
                valid = editorServices_->stopPlayMode() && valid;
                valid = editorServices_->enterPlayMode() && valid;
                valid = editorServices_->pausePlayMode() && valid;
                gameViewport_->setFocus(Qt::OtherFocusReason);
                click(640,374);
                valid = has("PAUSE") && valid;
                valid = valid && editorServices_->runtimeScene()->getComponent<Arc::Scene::TransformComponent>(player).translation == position;
                QApplication::sendEvent(gameViewport_,&move);
                for (int i=0;i<90;++i) valid = editorServices_->stepPlayMode() && valid;
                valid = has("YOU WIN!") && valid;
                pump();
                for (const auto& diagnostic : editorServices_->scriptDiagnostics())
                    valid = valid && diagnostic.severity == Arc::Scripting::ScriptDiagnosticSeverity::Info;
                valid = editorServices_->stopPlayMode() && valid;
                valid = valid && editorServices_->editScene().getComponent<Arc::Scene::TransformComponent>(player).translation.x == -2.6F;
            }
            state->gameInputReady = valid;
            spdlog::info("SampleGame Qt UI/pause/save/restart/result smoke: {}", valid);
        }
        if (sample != nullptr && sample->relativePath == "Scenes/EscapeLevel1.arcscene")
        {
            bool valid = editorServices_->openScene(projectContext_.assetsPath()/sample->relativePath)
                && editorServices_->enterPlayMode() && editorServices_->pausePlayMode();
            workspaceTabs_->setCurrentWidget(gameViewport_);
            gameViewport_->setFocus(Qt::OtherFocusReason);
            const auto key = [&](int code, bool down) {
                QKeyEvent event(down ? QEvent::KeyPress : QEvent::KeyRelease,code,Qt::NoModifier);
                QApplication::sendEvent(gameViewport_,&event);
            };
            const auto has = [&](std::string_view text) {
                const auto* ui = editorServices_->gameUi();
                return ui && std::ranges::find(ui->labels(),text)!=ui->labels().end();
            };
            const auto pump = []() {
                QEventLoop loop; QTimer::singleShot(40,&loop,&QEventLoop::quit);
                loop.exec(QEventLoop::ExcludeUserInputEvents);
            };
            if (valid)
            {
                key(Qt::Key_Return,true);key(Qt::Key_Return,false);
                valid = editorServices_->stepPlayMode() && valid;
                const Arc::Scene::Entity player{*Arc::Core::Uuid::parse("50000000-0000-0000-0000-000000000002")};
                const std::vector<glm::vec2> route{{-4,-2.2F},{-4,2.2F},{0,2.2F},{4,2.2F},
                    {4,-2.2F},{5.7F,-2.2F},{5.7F,2.2F}};
                for (int level=0;level<2 && valid;++level)
                {
                    for (const auto target : route)
                    {
                        const auto generation = editorServices_->runtimeSceneGeneration();
                        for (int frame=0;frame<600 && valid;++frame)
                        {
                            const auto delta=target-glm::vec2(editorServices_->runtimeScene()->getComponent<Arc::Scene::TransformComponent>(player).translation);
                            if (glm::length(delta)<0.13F || generation!=editorServices_->runtimeSceneGeneration() || has("YOU ESCAPED!")) break;
                            key(Qt::Key_A,delta.x < -0.09F);key(Qt::Key_D,delta.x > 0.09F);
                            key(Qt::Key_S,delta.y < -0.09F);key(Qt::Key_W,delta.y > 0.09F);
                            valid=editorServices_->stepPlayMode() && valid;
                        }
                        for (const auto code : {Qt::Key_A,Qt::Key_D,Qt::Key_S,Qt::Key_W}) key(code,false);
                        pump();
                    }
                }
                valid = has("YOU ESCAPED!") && editorServices_->runtimeSceneGeneration()==1 && valid;
                Arc::Project::SaveValues saved;std::string error;
                valid = Arc::Project::ProjectSaveStore(projectContext_).load("escape-progress",saved,error,Arc::Physics::ScenePhysics::saveContract(*editorServices_->runtimeScene()))
                    && std::get<bool>(saved.at("won")) && valid;
                for (const auto& d : editorServices_->scriptDiagnostics())
                    valid = d.severity==Arc::Scripting::ScriptDiagnosticSeverity::Info && valid;
                valid = editorServices_->stopPlayMode() && valid;
                valid = editorServices_->editScene().name()=="Key Escape - Level 1" && valid;
                valid = editorServices_->enterPlayMode() && editorServices_->pausePlayMode() && valid;
                key(Qt::Key_Down,true);key(Qt::Key_Down,false);
                valid = editorServices_->stepPlayMode() && valid;
                key(Qt::Key_Return,true);key(Qt::Key_Return,false);
                valid = editorServices_->stepPlayMode() && valid;
                valid = has("YOU ESCAPED!") && valid;
                valid = editorServices_->stopPlayMode() && valid;
            }
            state->gameInputReady = valid;
            spdlog::info("SampleGame Qt two-level escape/continue/Stop smoke: {}",valid);
        }
        if(sample!=nullptr && sample->relativePath=="Scenes/SpatialDepthSample.arcscene") {
            const Arc::Scene::Entity root{*Arc::Core::Uuid::parse("60000000-0000-0000-0000-000000000002")};
            const Arc::Scene::Entity camera{*Arc::Core::Uuid::parse("60000000-0000-0000-0000-000000000001")};
            bool valid=editorServices_->openScene(projectContext_.assetsPath()/sample->relativePath);
            const auto canonical=Arc::Scene::SceneSerializer::serialize(editorServices_->editScene());
            const int mode=editorServices_->editScene().getComponent<Arc::Scene::CameraComponent>(camera).projectionMode;
            valid=editorServices_->enterPlayMode()&&editorServices_->pausePlayMode()&&valid;
            workspaceTabs_->setCurrentWidget(gameViewport_);gameViewport_->setFocus();
            const auto pump=[](){QEventLoop loop;QTimer::singleShot(80,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);};
            if(valid) {
                for(int i=0;i<60;++i)valid=editorServices_->stepPlayMode()&&valid;
                valid=std::abs(editorServices_->runtimeScene()->getComponent<Arc::Scene::TransformComponent>(root).translation.x)>0.1F&&valid;
                pump();
                const auto key=[this](int code){QKeyEvent down(QEvent::KeyPress,code,Qt::NoModifier),up(QEvent::KeyRelease,code,Qt::NoModifier);QApplication::sendEvent(gameViewport_,&down);QApplication::sendEvent(gameViewport_,&up);};
                key(Qt::Key_P);valid=editorServices_->stepPlayMode()&&valid;
                valid=editorServices_->runtimeScene()->getComponent<Arc::Scene::CameraComponent>(camera).projectionMode==1-mode&&valid;pump();
                key(Qt::Key_R);valid=editorServices_->stepPlayMode()&&valid;
                valid=editorServices_->runtimeSceneGeneration()==1&&editorServices_->runtimeScene()->getComponent<Arc::Scene::CameraComponent>(camera).projectionMode==mode&&valid;pump();
                for(const auto& d:editorServices_->scriptDiagnostics())valid=d.severity!=Arc::Scripting::ScriptDiagnosticSeverity::Error&&valid;
                valid=editorServices_->stopPlayMode()&&valid;
                valid=Arc::Scene::SceneSerializer::serialize(editorServices_->editScene())==canonical&&valid;
            }
            viewport_->setSpatialEditing(true);
            static_cast<void>(editorServices_->selectEntity(root));workspaceTabs_->setCurrentWidget(viewport_);viewport_->setFocus();pump();
            viewport_->setSpatialEditing(false);
            state->gameInputReady=valid&&state->gameInputReady;
            spdlog::info("Spatial Qt motion/projection/reload/Stop smoke: {}",valid);
        }
        if(sample&&sample->relativePath=="Scenes/ModelMixed.arcscene") {
            bool valid=renderContext_->hasAssetModel(*Arc::Core::Uuid::parse("75000000-0000-0000-0000-000000000001"));
            const auto before=Arc::Scene::SceneSerializer::serialize(editorServices_->editScene());
            const auto count=editorServices_->editScene().entityCount();
            const auto center=renderContext_->sceneCameraCenter();const auto height=renderContext_->sceneCameraHeight();
            const auto eye=glm::vec3(renderContext_->spatialCameraWorld()[3]);
            QMimeData mime;mime.setData("application/x-arc-asset-uuid","75000000-0000-0000-0000-000000000001");
            const QPoint point=viewport_->rect().center();QDragEnterEvent enter(point,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(viewport_,&enter);QDropEvent drop(point,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(viewport_,&drop);
            valid=drop.isAccepted()&&renderContext_->spatialEditing()&&editorServices_->editScene().entityCount()==count+4&&valid;
            if(drop.isAccepted()) {
                auto placed=editorServices_->selectedEntity();
                if(placed)editorServices_->editScene().getComponent<Arc::Scene::TransformComponent>(*placed).translation.z=3;
                viewport_->setSpatialEditing(true);valid=viewport_->focusSelection()&&valid;
                { QEventLoop loop; QTimer::singleShot(50, &loop, &QEventLoop::quit); loop.exec(QEventLoop::ExcludeUserInputEvents); }
                for(auto entity:editorServices_->editScene().entities())if(editorServices_->editScene().entityName(entity)=="Triangle") {
                    const auto world=editorServices_->editScene().worldTransform(entity);
                    const auto size=viewport_->pixelSize();const float ratio=float(viewport_->scaleFactor());
                    const auto matrices=Arc::Scene::cameraMatrices(renderContext_->spatialCamera(),renderContext_->spatialCameraWorld(),{float(size.width()),float(size.height()),ratio},false);
                    const auto screen=Arc::Scene::worldToScreen(matrices,{float(size.width()),float(size.height()),ratio},glm::vec3(world[3]));
                    static_cast<void>(editorServices_->selectEntity(std::nullopt));
                    if(screen){QMouseEvent press(QEvent::MouseButtonPress,QPointF(screen->x,screen->y),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(viewport_,&press);valid=(editorServices_->selectedEntity()==entity)&&valid;}else valid=false;
                }
                renderContext_->setSceneCamera(center,height);
                renderContext_->moveSpatial(glm::inverse(glm::mat3(renderContext_->spatialCameraWorld()))*(eye-glm::vec3(renderContext_->spatialCameraWorld()[3])));
                if(auto* action=findChild<QAction*>("SpatialEditingAction"))action->setChecked(false);
                viewport_->setSpatialTool(0, -1);
                if(auto* action=findChild<QAction*>("TransformMoveAction"))action->setChecked(true);
                viewport_->setSpatialEditing(false);
                valid=editorServices_->undo()&&editorServices_->redo()&&editorServices_->undo()&&valid;
            }
            valid=Arc::Scene::SceneSerializer::serialize(editorServices_->editScene())==before&&valid;
            if(qEnvironmentVariableIsSet("ARC_EDITOR_TOOLS_SMOKE")) {
                auto* previousClipboard=new QMimeData;
                if(const auto* mime=QApplication::clipboard()->mimeData())for(const auto& format:mime->formats())previousClipboard->setData(format,mime->data(format));
                const auto key=[this](int code,Qt::KeyboardModifiers modifiers=Qt::NoModifier){QKeyEvent down(QEvent::KeyPress,code,modifiers);QApplication::sendEvent(viewport_,&down);};
                const auto pump=[](){QEventLoop loop;QTimer::singleShot(90,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);};
                auto& scene=editorServices_->editScene();std::optional<Arc::Scene::Entity> original;
                for(auto e:scene.entities())if(scene.hasComponent<Arc::Scene::MeshRendererComponent>(e)){original=e;break;}
                bool toolsValid=original.has_value();
                if(original) {
                    std::string error;const auto subtree=Arc::Scene::Prefab::capture(scene,*original,error);toolsValid=subtree.has_value()&&toolsValid;
                    static_cast<void>(editorServices_->selectEntity(original));key(Qt::Key_C,Qt::ControlModifier);key(Qt::Key_V,Qt::ControlModifier);
                    const auto pasted=editorServices_->selectedEntity();
                    toolsValid=pasted&&pasted!=original&&scene.entityCount()==count+(subtree?subtree->scene.entityCount():0)&&toolsValid;
                    key(Qt::Key_Delete);toolsValid=pasted&&!scene.isAlive(*pasted)&&editorServices_->undo()&&scene.isAlive(*pasted)&&toolsValid;
                    toolsValid=editorServices_->undo()&&editorServices_->redo()&&editorServices_->selectedEntity()==pasted&&editorServices_->undo()&&toolsValid;
                    static_cast<void>(editorServices_->selectEntity(original));key(Qt::Key_D,Qt::ControlModifier);toolsValid=scene.entityCount()>count&&editorServices_->undo()&&toolsValid;
                }
                QApplication::clipboard()->setMimeData(previousClipboard);
                const auto probe=scene.createEntity("Transform Tool Probe");scene.addComponent<Arc::Scene::SpriteComponent>(probe);
                static_cast<void>(editorServices_->selectEntity(probe));
                // First verify 2D W/E/R does NOT switch to 3D and 2D Move/Rotate/Scale + Undo/Redo work.
                if(auto* action=findChild<QAction*>("SpatialEditingAction"))action->setChecked(false);
                viewport_->setSpatialTool(0, -1);
                if(auto* action=findChild<QAction*>("TransformMoveAction"))action->setChecked(true);
                renderContext_->setSceneCamera({0, 0}, 10);
                pump();
                const auto mouse=[&](QEvent::Type type,QPointF point,Qt::MouseButton button,Qt::MouseButtons buttons){QMouseEvent e(type,point,button,buttons,Qt::NoModifier);QApplication::sendEvent(viewport_,&e);};
                const auto screen2D=[&](glm::vec2 w){
                    const float h=renderContext_->sceneCameraHeight();
                    const float pxPerUnit=static_cast<float>(viewport_->height())/std::max(0.25F,h);
                    return QPointF(viewport_->width()*0.5 + (w.x-renderContext_->sceneCameraCenter().x)*pxPerUnit,
                                   viewport_->height()*0.5 - (w.y-renderContext_->sceneCameraCenter().y)*pxPerUnit);
                };
                for(int tool=0;tool<3;++tool) {
                    key(tool==0?Qt::Key_W:tool==1?Qt::Key_E:Qt::Key_R);pump();
                    toolsValid = !renderContext_->spatialEditing() && viewport_->spatialTool()==tool && toolsValid;
                    const auto initial=scene.getComponent<Arc::Scene::TransformComponent>(probe);
                    QPointF start = screen2D({0.0F, 0.0F}), end = screen2D({1.0F, 0.0F});
                    if(tool==1){start=screen2D({1.4F,0.0F});end=screen2D({0.0F,1.4F});}
                    else if(tool==2){start=screen2D({1.2F,0.0F});end=screen2D({2.2F,0.0F});}
                    mouse(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
                    mouse(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
                    mouse(QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
                    const auto final=scene.getComponent<Arc::Scene::TransformComponent>(probe);
                    const bool changed=tool==0?final.translation.x>initial.translation.x:tool==1?final.rotation!=initial.rotation:final.scale.x>initial.scale.x;
                    toolsValid=changed&&editorServices_->undo()&&toolsValid;
                    spdlog::info("Editor 2D handle tool {} changed: {}",tool,changed);
                }
                // Explicitly switch to 3D and verify 3D W/E/R handles.
                if(auto* action=findChild<QAction*>("SpatialEditingAction"))action->setChecked(true);
                key(Qt::Key_W);static_cast<void>(viewport_->focusSelection());
                const auto screen=[&](glm::vec3 point){const auto size=viewport_->pixelSize();const Arc::Scene::ViewportMetrics metrics{float(size.width()),float(size.height()),float(viewport_->scaleFactor())};
                    const auto matrices=Arc::Scene::cameraMatrices(renderContext_->spatialCamera(),renderContext_->spatialCameraWorld(),metrics,false);
                    const auto p=Arc::Scene::worldToScreen(matrices,metrics,point);return QPointF(p->x,p->y);};
                for(int tool=0;tool<3;++tool) {
                    key(tool==0?Qt::Key_W:tool==1?Qt::Key_E:Qt::Key_R);pump();
                    const auto initial=scene.getComponent<Arc::Scene::TransformComponent>(probe);const auto world=scene.worldTransform(probe);
                    const float length=Arc::Scene::gizmoLength(glm::vec3(world[3]),glm::vec3(renderContext_->spatialCameraWorld()[3]));
                    auto start=screen({length*.5F,0,0}),end=screen({length*.8F,0,0});
                    if(tool==1){start=screen({length*.85F,0,0});end=screen({0,length*.85F,0});}
                    mouse(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);mouse(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);mouse(QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
                    const auto final=scene.getComponent<Arc::Scene::TransformComponent>(probe);
                    const bool changed=tool==0?final.translation.x>initial.translation.x:tool==1?final.rotation!=initial.rotation:final.scale.x>initial.scale.x;
                    toolsValid=changed&&viewport_->spatialTool()==tool&&toolsValid;
                    toolsValid=editorServices_->undo()&&toolsValid;
                    spdlog::info("Editor visible handle tool {} changed: {}",tool,changed);
                }
                static_cast<void>(scene.destroyEntity(probe));
                renderContext_->setSceneCamera(center,height);
                renderContext_->moveSpatial(glm::inverse(glm::mat3(renderContext_->spatialCameraWorld()))*(eye-glm::vec3(renderContext_->spatialCameraWorld()[3])));
                if(auto* action=findChild<QAction*>("SpatialEditingAction"))action->setChecked(false);
                viewport_->setSpatialTool(0, -1);
                if(auto* action=findChild<QAction*>("TransformMoveAction"))action->setChecked(true);
                toolsValid=Arc::Scene::SceneSerializer::serialize(scene)==before&&toolsValid;
                spdlog::info("Editor clipboard WER visible handles smoke: {}",toolsValid);valid=toolsValid&&valid;
            }
            valid=editorServices_->enterPlayMode()&&editorServices_->pausePlayMode()&&valid;
            if(valid){valid=editorServices_->stepPlayMode()&&valid;valid=editorServices_->stopPlayMode()&&valid;}
            valid=Arc::Scene::SceneSerializer::serialize(editorServices_->editScene())==before&&valid;
            state->gameInputReady=valid&&state->gameInputReady;
            spdlog::info("Model Qt drop/hierarchy/focus/undo/shared viewport/Play/Stop smoke: {}",valid);
        }
        // Focused Hierarchy UI check; independent in-memory document, never saved.
        {
            Arc::Editor::EditorServices services;
            auto& scene = services.editScene();
            const auto parent = scene.createEntity("Hierarchy Parent");
            const auto child = scene.createEntity("Hierarchy Child");
            const auto nested = scene.createEntity("Hierarchy Nested");
            static_cast<void>(scene.setParent(nested, parent));
            scene.getComponent<Arc::Scene::TransformComponent>(parent).translation = {3, 4, 5};
            scene.getComponent<Arc::Scene::TransformComponent>(child).translation = {7, 8, 9};
            static_cast<void>(services.selectEntity(child));
            HierarchyPanel panel(services);
            auto* picker = panel.findChild<QComboBox*>("HierarchyParentPicker");
            auto* detach = panel.findChild<QPushButton*>("HierarchyMakeRoot");
            const auto parentId = QString::fromStdString(parent.id.toString());
            auto* tree = panel.findChild<QTreeWidget*>("HierarchyTree");
            const auto parentItem = [&]() -> QTreeWidgetItem* {
                if (tree) for (int i = 0; i < tree->topLevelItemCount(); ++i)
                    if (tree->topLevelItem(i)->data(0, Qt::UserRole).toString() == parentId)
                        return tree->topLevelItem(i);
                return nullptr;
            };
            bool valid = picker && detach && parentItem() && !parentItem()->isExpanded();
            if (valid)
            {
                parentItem()->setExpanded(true);
                valid = services.executeCommand(std::make_unique<Arc::Editor::RenameEntityCommand>(parent, "Renamed Parent")) && valid;
                QCoreApplication::processEvents();
                valid = parentItem() && parentItem()->isExpanded() && valid;
                parentItem()->setExpanded(false);
                valid = services.selectEntity(nested) && valid;
                QCoreApplication::processEvents();
                valid = parentItem() && !parentItem()->isExpanded() && valid;
                valid = services.selectEntity(child) && valid;
                QCoreApplication::processEvents();
            }
            if (valid)
            {
                picker->setCurrentIndex(picker->findData(parentId));
                QCoreApplication::processEvents();
                valid = scene.getComponent<Arc::Scene::TransformComponent>(child).parent == parent.id
                    && glm::length(glm::vec3(scene.worldTransform(child)[3]) - glm::vec3(7, 8, 9)) < 1e-4F;
                valid = services.undo() && valid;
                valid = !scene.getComponent<Arc::Scene::TransformComponent>(child).parent && valid;
                valid = services.redo() && valid;
                QCoreApplication::processEvents();
                detach->click();
                QCoreApplication::processEvents();
                valid = !scene.getComponent<Arc::Scene::TransformComponent>(child).parent
                    && glm::length(glm::vec3(scene.worldTransform(child)[3]) - glm::vec3(7, 8, 9)) < 1e-4F && valid;
                valid = parentItem() && !parentItem()->isExpanded() && valid;
                valid = services.enterPlayMode() && services.pausePlayMode() && services.stopPlayMode() && valid;
                QCoreApplication::processEvents();
                valid = parentItem() && !parentItem()->isExpanded() && valid;
                if (parentItem()) parentItem()->setExpanded(true);
                valid = services.replaceEditScene(scene) && valid;
                QCoreApplication::processEvents();
                valid = parentItem() && !parentItem()->isExpanded() && valid;
            }
            state->gameInputReady = valid && state->gameInputReady;
            spdlog::info("Hierarchy parent picker/detach/Undo/Redo smoke: {}", valid);
            spdlog::info("Hierarchy collapsed startup/refresh/selection/Play/Stop/document reset smoke: {}", valid);
        }
        if(qEnvironmentVariableIsSet("ARC_CHARACTER_SMOKE")) {
            const auto saved=Arc::Scene::SceneSerializer::serialize(editorServices_->editScene());
            const auto savedPath=editorServices_->scenePath();
            bool valid=editorServices_->enterPlayMode()&&editorServices_->pausePlayMode();
            workspaceTabs_->setCurrentWidget(gameViewport_);
            const auto frame=editorServices_->runtimeFrame();valid=!editorServices_->tickRuntime(1.0/60)&&editorServices_->runtimeFrame()==frame&&valid;
            bool completed=false;
            for(int i=0;valid&&i<1200&&!completed;++i) {
                valid=editorServices_->stepPlayMode()&&valid;
                for(const auto& d:editorServices_->scriptDiagnostics()) {
                    valid=valid&&d.severity!=Arc::Scripting::ScriptDiagnosticSeverity::Error;
                    completed=completed||d.message=="Character5 free passed";
                }
                if(i%60==0){QEventLoop loop;QTimer::singleShot(15,&loop,&QEventLoop::quit);loop.exec();}
            }
            valid=completed&&editorServices_->runtimeSceneGeneration()==1&&!editorServices_->physicsDebugLines().empty()&&valid;
            valid=editorServices_->stopPlayMode()&&valid;
            valid=Arc::Scene::SceneSerializer::serialize(editorServices_->editScene())==saved&&valid;
            std::string error;
            valid=savedPath&&editorServices_->saveScene(&error)&&valid;
            if(valid)valid=editorServices_->openScene(*savedPath,&error)
                &&Arc::Scene::SceneSerializer::serialize(editorServices_->editScene())==saved;
            if(valid)valid=editorServices_->enterPlayMode()&&editorServices_->pausePlayMode()
                &&editorServices_->stepPlayMode()&&editorServices_->stopPlayMode();
            state->gameInputReady=state->gameInputReady&&valid;
            spdlog::info("Character5 Editor course/free/pause/Step/Stop smoke: {}",valid);
        }
        if(qEnvironmentVariableIsSet("ARC_PHYSICS23_SMOKE")) {
            bool valid=editorServices_->isEditing()&&editorServices_->enterPlayMode()&&editorServices_->pausePlayMode();
            workspaceTabs_->setCurrentWidget(gameViewport_);
            gameViewport_->setFocus(Qt::OtherFocusReason);
            if(valid)for(int i=0;i<120;++i)valid=editorServices_->stepPlayMode()&&valid;
            if(valid){
                valid=!editorServices_->physicsDebugLines().empty();
                std::size_t cameras=0;for(auto e:editorServices_->runtimeScene()->borrowEntities())if(editorServices_->runtimeScene()->hasComponent<Arc::Scene::CameraComponent>(e)
                    &&editorServices_->runtimeScene()->getComponent<Arc::Scene::CameraComponent>(e).primary)++cameras;
                spdlog::info("Physics23 primary cameras: {}",cameras);
                QEventLoop loop;QTimer::singleShot(250,&loop,&QEventLoop::quit);loop.exec();
            }
            for(const auto& d:editorServices_->scriptDiagnostics())if(d.severity==Arc::Scripting::ScriptDiagnosticSeverity::Error)
                spdlog::error("Physics23 runtime diagnostic {}: {}",d.callback,d.message);
            const auto mode=qEnvironmentVariable("ARC_PHYSICS45_MODE");
            QStringList actors=mode=="Box2D"?QStringList{"Box2D"}:mode=="JoltPlanar"?QStringList{"Planar"}
                :mode=="Jolt3D"?QStringList{"Sphere","Capsule","Convex","CCD","Filter","Sensor"}
                :QStringList{"Sphere","Capsule","Convex","Planar","CCD","Filter","Sensor","Box2D"};
            for(const auto& name:actors) {
                const auto expected=std::string("Physics23 ")+name.toStdString()+" passed";bool found=false;
                for(const auto& d:editorServices_->scriptDiagnostics()) {
                    valid=valid&&d.severity!=Arc::Scripting::ScriptDiagnosticSeverity::Error;
                    found=found||d.message==expected;
                }
                valid=valid&&found;
                if(!found)spdlog::error("Physics23 missing native marker: {}",name.toStdString());
            }
            valid=editorServices_->stopPlayMode()&&valid;
            state->gameInputReady=state->gameInputReady&&valid;
            spdlog::info("Physics23 Qt shapes/mesh/plane/queries/Step/Stop smoke: {}",valid);
        }
        // Exercise real Qt Gizmo writes and picking after a render snapshot was warmed.
        // Fixtures are project copies; the probe is in-memory and never saved as an asset.
        bool matrixPicking = editorServices_->isEditing();
        if (matrixPicking)
        {
            auto& scene = editorServices_->editScene();
            const auto parent = scene.createEntity("Matrix Snapshot Probe Parent");
            const auto probe = scene.createEntity("Matrix Snapshot Pick Probe");
            matrixPicking = scene.setParent(probe, parent) && matrixPicking;
            scene.addComponent<Arc::Scene::SpriteComponent>(probe).layer = std::numeric_limits<int>::max();
            workspaceTabs_->setCurrentWidget(viewport_);
            viewport_->setSpatialEditing(false);
            viewport_->setSpatialTool(0, -1);
            renderContext_->setSceneCamera({0, 0}, 10);
            viewport_->setFocus(Qt::OtherFocusReason);
            { QEventLoop loop; QTimer::singleShot(40, &loop, &QEventLoop::quit); loop.exec(QEventLoop::ExcludeUserInputEvents); }
            matrixPicking = viewport_->height() > 10 && viewport_->width() > 10 && matrixPicking;
            const auto point = [this](float x) {
                return QPointF(viewport_->width() * 0.5 + x * viewport_->height() / 10.0, viewport_->height() * 0.5);
            };
            const auto mouse = [this](QEvent::Type type, QPointF p, Qt::MouseButton button, Qt::MouseButtons buttons) {
                QMouseEvent event(type, p, p, button, buttons, Qt::NoModifier);
                QApplication::sendEvent(viewport_, &event);
            };
            matrixPicking = editorServices_->selectEntity(probe) && matrixPicking;
            { auto warm = scene.synchronizeWorldTransforms(); }
            mouse(QEvent::MouseButtonPress, point(0), Qt::LeftButton, Qt::LeftButton);
            mouse(QEvent::MouseMove, point(2), Qt::NoButton, Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease, point(2), Qt::LeftButton, Qt::NoButton);
            matrixPicking = std::abs(scene.getComponent<Arc::Scene::TransformComponent>(probe).translation.x - 2) < 0.001F && matrixPicking;
            const auto pick = [&](float x) {
                static_cast<void>(editorServices_->selectEntity(std::nullopt));
                mouse(QEvent::MouseButtonPress, point(x), Qt::LeftButton, Qt::LeftButton);
                mouse(QEvent::MouseButtonRelease, point(x), Qt::LeftButton, Qt::NoButton);
                return editorServices_->selectedEntity() == probe;
            };
            matrixPicking = !pick(0) && pick(2) && matrixPicking;
            auto& parentWrite = scene.getComponent<Arc::Scene::TransformComponent>(parent);
            parentWrite.translation.x = 1;
            matrixPicking = !pick(2) && pick(3) && matrixPicking;
            {
                // Undo puts the Sprite exactly on its empty parent's Origin marker.
                // Isolate the body pick without changing project preferences or the 3D probe.
                const bool icons = renderContext_->entityIconsVisible();
                const auto restoreIcons = qScopeGuard([this, icons] { renderContext_->setEntityIconsVisible(icons); });
                renderContext_->setEntityIconsVisible(false);
                matrixPicking = editorServices_->undo() && pick(1) && matrixPicking;
                const auto hit = editorServices_->selectedEntity();
                spdlog::info("Matrix 2D undo pick x=1 hit={} sprite={} parent={}",
                             hit ? hit->id.toString() : "none", probe.id.toString(), parent.id.toString());
            }
            matrixPicking = editorServices_->redo() && pick(3) && matrixPicking;
            // Exercise the new Scene editor independently of the game's Camera.
            spdlog::info("Spatial probe legacy prerequisite: {}",matrixPicking);
            viewport_->setSpatialEditing(true);
            renderContext_->moveSpatial({0.25F,0,0});renderContext_->lookSpatial({4,2});
            {QEventLoop loop;QTimer::singleShot(80,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);}
            const auto pixels=viewport_->pixelSize();
            const Arc::Scene::ViewportMetrics metrics{static_cast<float>(pixels.width()),static_cast<float>(pixels.height()),static_cast<float>(viewport_->scaleFactor())};
            const auto camera=Arc::Scene::cameraMatrices(renderContext_->spatialCamera(),renderContext_->spatialCameraWorld(),metrics,false);
            const auto point3=[&](float x){const auto p=Arc::Scene::worldToScreen(camera,metrics,{x,0,0});return QPointF(p->x,p->y);};
            static_cast<void>(editorServices_->selectEntity(std::nullopt));
            mouse(QEvent::MouseButtonPress,point3(3),Qt::LeftButton,Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease,point3(3),Qt::LeftButton,Qt::NoButton);
            matrixPicking=(editorServices_->selectedEntity()==probe)&&matrixPicking;
            spdlog::info("Spatial probe ray selection: {}",editorServices_->selectedEntity()==probe);
            viewport_->setSpatialTool(0,0);
            mouse(QEvent::MouseButtonPress,point3(3),Qt::LeftButton,Qt::LeftButton);
            mouse(QEvent::MouseMove,point3(4),Qt::NoButton,Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease,point3(4),Qt::LeftButton,Qt::NoButton);
            matrixPicking=(std::abs(scene.worldTransform(probe)[3].x-4)<0.002F)&&matrixPicking;
            spdlog::info("Spatial probe translate world x: {}",scene.worldTransform(probe)[3].x);
            matrixPicking=editorServices_->undo()&&editorServices_->redo()&&matrixPicking;
            for(int tool:{1,2}) {
                viewport_->setSpatialTool(tool,tool==1?1:2);
                const auto begin=scene.getComponent<Arc::Scene::TransformComponent>(probe);
                QPointF dragStart = point3(4);
                if (tool == 1)
                {
                    // Clicking/dragging on already-selected entity body (away from Gizmo) must NOT transform or push Undo.
                    const std::size_t epochBeforeBodyDrag = editorServices_->editEpoch();
                    mouse(QEvent::MouseButtonPress, point3(4), Qt::LeftButton, Qt::LeftButton);
                    mouse(QEvent::MouseMove, point3(4) + QPointF(30, 0), Qt::NoButton, Qt::LeftButton);
                    mouse(QEvent::MouseButtonRelease, point3(4) + QPointF(30, 0), Qt::LeftButton, Qt::NoButton);
                    const auto afterBodyDrag = scene.getComponent<Arc::Scene::TransformComponent>(probe);
                    const bool bodyDragNoOp = (afterBodyDrag.translation == begin.translation)
                        && (afterBodyDrag.rotation == begin.rotation)
                        && (afterBodyDrag.scale == begin.scale)
                        && (editorServices_->editEpoch() == epochBeforeBodyDrag);
                    matrixPicking = bodyDragNoOp && matrixPicking;

                    // Pick an exact point on the visible Y-axis rotation arc from shared Gizmo geometry.
                    const auto probeWorld = scene.worldTransform(probe);
                    const auto eye = glm::vec3(renderContext_->spatialCameraWorld()[3]);
                    const auto gizmoGeom = Arc::Scene::buildTransformGizmoGeometry(probeWorld, eye, 1);
                    for (const auto& tri : gizmoGeom)
                    {
                        if (tri.part == Arc::Scene::GizmoPart::AxisY)
                        {
                            const glm::vec3 mid = (tri.a + tri.b + tri.c) / 3.0F;
                            if (const auto sp = Arc::Scene::worldToScreen(camera, metrics, mid))
                            {
                                dragStart = QPointF(sp->x, sp->y);
                                break;
                            }
                        }
                    }
                }
                mouse(QEvent::MouseButtonPress,dragStart,Qt::LeftButton,Qt::LeftButton);
                mouse(QEvent::MouseMove,dragStart+QPointF(30,0),Qt::NoButton,Qt::LeftButton);
                mouse(QEvent::MouseButtonRelease,dragStart+QPointF(30,0),Qt::LeftButton,Qt::NoButton);
                const auto end=scene.getComponent<Arc::Scene::TransformComponent>(probe);
                matrixPicking=(tool==1 ? end.rotation!=begin.rotation : end.scale.z>begin.scale.z)&&matrixPicking;
                spdlog::info("Spatial probe tool {} changed: {}",tool,tool==1 ? end.rotation!=begin.rotation : end.scale.z>begin.scale.z);
                matrixPicking=editorServices_->undo()&&editorServices_->redo()&&matrixPicking;
            }
            // Empty spatial parents have axis handles too; cancel must not create a command.
            static_cast<void>(editorServices_->selectEntity(parent));viewport_->setSpatialTool(2,2);
            const auto parentBefore=scene.getComponent<Arc::Scene::TransformComponent>(parent);
            mouse(QEvent::MouseButtonPress,point3(1),Qt::LeftButton,Qt::LeftButton);
            mouse(QEvent::MouseMove,point3(1)+QPointF(20,0),Qt::NoButton,Qt::LeftButton);
            QKeyEvent cancel(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(viewport_,&cancel);
            matrixPicking=(scene.getComponent<Arc::Scene::TransformComponent>(parent).scale==parentBefore.scale)&&matrixPicking;
            mouse(QEvent::MouseButtonPress,point3(1),Qt::LeftButton,Qt::LeftButton);
            mouse(QEvent::MouseMove,point3(1)+QPointF(20,0),Qt::NoButton,Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease,point3(1)+QPointF(20,0),Qt::LeftButton,Qt::NoButton);
            matrixPicking=(scene.getComponent<Arc::Scene::TransformComponent>(parent).scale.z>parentBefore.scale.z)&&matrixPicking;
            matrixPicking=editorServices_->undo()&&editorServices_->redo()&&matrixPicking;
            viewport_->setSpatialEditing(false);
            viewport_->setSpatialTool(0, -1);
            static_cast<void>(editorServices_->selectEntity(std::nullopt));
            static_cast<void>(scene.destroyEntity(parent));
        }
        state->gameInputReady = state->gameInputReady && matrixPicking;
        if (qEnvironmentVariableIsSet("ARC_ASSET_IMPORT_SMOKE"))
            state->gameInputReady = runAssetImportUiSmokeTest() && state->gameInputReady;
        if (qEnvironmentVariableIsSet("ARC_MODEL_COLLISION_SMOKE"))
            state->gameInputReady = runModelCollisionUiSmokeTest() && state->gameInputReady;
        if (qEnvironmentVariableIsSet("ARC_COMPOUND_COLLISION_SMOKE"))
            state->gameInputReady = runCompoundCollisionUiSmokeTest() && state->gameInputReady;
        if (qEnvironmentVariableIsSet("ARC_FLIPBOOK_SMOKE"))
            state->gameInputReady = runFlipbookUiSmokeTest() && state->gameInputReady;
        if (qEnvironmentVariableIsSet("ARC_ANIMATION_GRAPH_SMOKE"))
            state->gameInputReady = runAnimationGraphUiSmokeTest() && state->gameInputReady;
        if (qEnvironmentVariableIsSet("ARC_SKINNING_SMOKE"))
            state->gameInputReady = runSkinningUiSmokeTest() && state->gameInputReady;
        if (qEnvironmentVariableIsSet("ARC_PLATFORM_COLLIDER_SMOKE"))
            state->gameInputReady = runPlatformColliderUiSmokeTest() && state->gameInputReady;
        if (qEnvironmentVariableIsSet("ARC_FRAME_PROFILER_SMOKE"))
            state->gameInputReady = runFrameProfilerUiSmokeTest() && state->gameInputReady;
        if (qEnvironmentVariableIsSet("ARC_LIGHTING_SMOKE"))
            state->gameInputReady = runLightingSmoke() && state->gameInputReady;
        spdlog::info("Scene snapshot Gizmo/picking/Undo/Redo smoke: {}", matrixPicking);
        const bool passed = state->resized
            && state->tabsValid
            && state->sceneReady
            && state->gameReady
            && state->panelResize
            && state->panelFloat
            && state->panelRedock
            && state->dpiValid
            && state->focused
            && state->textureReady && state->gameInputReady;

        spdlog::info(
            "Workspace smoke test: resize={}, tabs={}, scene={}, game={}, panel-resize={}, panel-float={}, panel-redock={}, dpi={}, focus={}, texture={}",
            state->resized,
            state->tabsValid,
            state->sceneReady,
            state->gameReady,
            state->panelResize,
            state->panelFloat,
            state->panelRedock,
            state->dpiValid,
            state->focused,
            state->textureReady);
        renderContext_->removeAssetTexture(state->textureId);
        viewport_->shutdownRenderer();
        gameViewport_->shutdownRenderer();
        QCoreApplication::exit(passed ? 0 : 2);
    });
}

void MainWindow::updateViewportStatus(
    const QSize logicalSize,
    const QSize pixelSize,
    const qreal scaleFactor)
{
    logicalSize_ = logicalSize;
    pixelSize_ = pixelSize;
    scaleFactor_ = scaleFactor;
    refreshStatusText();
}

void MainWindow::updateFocusStatus(const bool focused)
{
    focused_ = focused;
    refreshStatusText();
}

void MainWindow::refreshStatusText()
{
    const bool isPlaying = editorServices_->isPlaying();
    const bool isPaused = editorServices_->isPaused();
    const bool isRunning = isPlaying || isPaused;

    QString mode = Arc::Editor::I18n::translate("Edit");
    QString badgeText = QStringLiteral("EDIT");
    if (isPlaying)
    {
        mode = QString(Arc::Editor::I18n::translate("Playing #%1")).arg(editorServices_->runtimeFrame());
        badgeText = QStringLiteral("PLAYING");
    }
    else if (isPaused)
    {
        mode = QString(Arc::Editor::I18n::translate("Paused #%1")).arg(editorServices_->runtimeFrame());
        badgeText = QStringLiteral("PAUSED");
    }

    if (statusBar()->property("playMode").toBool() != isRunning)
    {
        statusBar()->setProperty("playMode", isRunning);
        statusBar()->style()->unpolish(statusBar());
        statusBar()->style()->polish(statusBar());
    }
    if (statusModeBadge_ != nullptr)
    {
        statusModeBadge_->setText(badgeText);
        const char* expectedBadge = isRunning ? "play" : "edit";
        if (statusModeBadge_->property("badge").toString() != QLatin1String(expectedBadge))
        {
            statusModeBadge_->setProperty("badge", expectedBadge);
            statusModeBadge_->style()->unpolish(statusModeBadge_);
            statusModeBadge_->style()->polish(statusModeBadge_);
        }
    }
    if (statusSelectionLabel_ != nullptr)
    {
        const std::size_t count = editorServices_->selectedEntities().size();
        if (count == 0)
            statusSelectionLabel_->setText(Arc::Editor::I18n::translate("Selection: None"));
        else if (count == 1)
            statusSelectionLabel_->setText(Arc::Editor::I18n::translate("Selection: 1 Entity"));
        else
            statusSelectionLabel_->setText(QString(Arc::Editor::I18n::translate("Selection: %1 Entities")).arg(count));
    }
    if (assetImportQueue_ != nullptr)
    {
        const auto progress = assetImportQueue_->progress();
        if (assetsPanel_ != nullptr)
            assetsPanel_->setImportProgress(progress.queued, progress.running, progress.completed);
        if (statusImportLabel_ != nullptr)
        {
            const std::size_t active = progress.queued + progress.running;
            if (active > 0)
            {
                statusImportLabel_->setText(QString(Arc::Editor::I18n::translate("Importing: %1")).arg(active));
                statusImportLabel_->show();
            }
            else
            {
                statusImportLabel_->hide();
            }
        }
    }
    if (viewportWorkspace_ != nullptr)
        viewportWorkspace_->setViewportFocusIndicators(focused_, gameFocused_);

    const QString workspaceLabel = viewportWorkspace_ != nullptr
        ? viewportWorkspace_->activeWorkspaceLabel()
        : workspaceTabs_->tabText(workspaceTabs_->currentIndex());

    statusLabel_->setText(QString(
        Arc::Editor::I18n::translate("Mode: %1 | Selection: %2 | Workspace: %3 | Scene: %4 %5x%6 @%7 | Game: %8 %9x%10 @%11 | Focus: %12"))
        .arg(mode)
        .arg(Arc::Editor::I18n::translate(editorServices_->selectedEntity().has_value() ? "Entity" : "None"))
        .arg(workspaceLabel)
        .arg(rendererReady_ ? QStringLiteral("D3D11") : Arc::Editor::I18n::translate("off"))
        .arg(pixelSize_.width())
        .arg(pixelSize_.height())
        .arg(scaleFactor_, 0, 'f', 2)
        .arg(gameRendererReady_ ? QStringLiteral("D3D11") : Arc::Editor::I18n::translate("off"))
        .arg(gamePixelSize_.width())
        .arg(gamePixelSize_.height())
        .arg(gameScaleFactor_, 0, 'f', 2)
        .arg(Arc::Editor::I18n::translate(focused_ ? "Scene" : (gameFocused_ ? "Game" : "inactive"))));
}

void MainWindow::refreshPlaybackActions()
{
    const auto replayKind = editorServices_->replaySessionKind();
    const auto replayStep = editorServices_->lastReplayStep();
    const bool replayHalted = (replayKind == Arc::Editor::ReplaySessionKind::Replaying)
        && replayStep.has_value()
        && (replayStep->status == Arc::Runtime::ReplayStepStatus::Diverged
            || replayStep->status == Arc::Runtime::ReplayStepStatus::Finished);

    playAction_->setEnabled((editorServices_->isEditing() || editorServices_->isPaused()) && !replayHalted);
    playAction_->setText(editorServices_->isPaused() ? Arc::Editor::I18n::translate("Resume") : Arc::Editor::I18n::translate("Play"));
    pauseAction_->setEnabled(editorServices_->isPlaying());
    stepAction_->setEnabled(editorServices_->isPaused() && !replayHalted);
    stopAction_->setEnabled(editorServices_->isRunning());

    if (replayRecordAction_ != nullptr)
        replayRecordAction_->setEnabled(editorServices_->isEditing());
    if (replayOpenAction_ != nullptr)
        replayOpenAction_->setEnabled(editorServices_->isEditing());
    if (replaySaveAction_ != nullptr)
        replaySaveAction_->setEnabled(editorServices_->recordedReplay() != nullptr);

    refreshReplayUi();
}

void MainWindow::refreshDocumentUi()
{
    QString documentName = "Untitled";
    if (editorServices_->scenePath().has_value())
        documentName = QString::fromStdWString(editorServices_->scenePath()->filename().wstring());
    const QString projectName = QString::fromStdString(projectContext_.definition().name);
    const QString dirtySuffix = editorServices_->isDirty() ? QStringLiteral("*") : QString();
    const QString compactTitle = QString("%1 — %2%3").arg(projectName, documentName, dirtySuffix);
    setWindowTitle(QString("%1%2 — %3 — ArcEditor")
        .arg(documentName, dirtySuffix, projectName));
    if (customTitleBar_ != nullptr)
        customTitleBar_->setDocumentTitle(compactTitle);
    if (statusDocLabel_ != nullptr)
        statusDocLabel_->setText(compactTitle);

    const bool editable = editorServices_->isEditing();
    newAction_->setEnabled(editable);
    openAction_->setEnabled(editable);
    saveAction_->setEnabled(editable && editorServices_->isDirty());
    saveAsAction_->setEnabled(editable);
    exportWindowsAction_->setEnabled(editable);
    saveAction_->setText(editorServices_->isPrefabDocument() ? Arc::Editor::I18n::translate("Save Prefab") : Arc::Editor::I18n::translate("Save Scene"));
    saveAsAction_->setText(editorServices_->isPrefabDocument() ? Arc::Editor::I18n::translate("Save Prefab As...") : Arc::Editor::I18n::translate("Save Scene As..."));
}

bool MainWindow::maybeSaveDocument()
{
    if (!confirmDocumentDrafts()) return false;
    if (!editorServices_->isDirty())
        return true;

    const auto choice = QMessageBox::warning(
        this,
        Arc::Editor::I18n::translate("Unsaved Scene"),
        Arc::Editor::I18n::translate("The current scene has unsaved changes."),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save);
    if (choice == QMessageBox::Cancel)
        return false;
    if (choice == QMessageBox::Discard)
        return true;
    return saveDocument(false);
}

bool MainWindow::saveDocument(const bool saveAs)
{
    std::filesystem::path path;
    const bool prefab = editorServices_->isPrefabDocument();
    bool currentPathIsProjectAsset = false;
    if (editorServices_->scenePath().has_value())
        currentPathIsProjectAsset = isWithin(
            projectContext_.assetsPath(), *editorServices_->scenePath());
    if (!saveAs && currentPathIsProjectAsset)
    {
        path = *editorServices_->scenePath();
    }
    else
    {
        const std::filesystem::path suggestedName = editorServices_->scenePath().has_value()
            ? editorServices_->scenePath()->filename()
            : std::filesystem::path(prefab ? "NewPrefab.arcprefab" : "NewScene.arcscene");
        path=assetsPanel_->chooseSavePath(prefab,suggestedName,
            prefab?Arc::Editor::I18n::translate("Save Prefab"):Arc::Editor::I18n::translate("Save Scene"));
        if(path.empty())return false;
    }

    if (!isWithin(projectContext_.assetsPath(), path))
    {
        QMessageBox::warning(
            this,
            Arc::Editor::I18n::translate("Scene Outside Project"),
            Arc::Editor::I18n::translate("Scenes must be saved inside this project's Assets directory."));
        return false;
    }

    std::string error;
    if (editorServices_->saveSceneAs(path, &error))
    {
        rememberScenePath(path);
        scanAssets();
        if (!projectContext_.definition().startupScene.has_value())
        {
            const std::filesystem::path relative = path.lexically_normal()
                .lexically_relative(projectContext_.assetsPath());
            const Arc::Assets::AssetRecord* savedScene = assetRegistry_->find(relative);
            if (savedScene != nullptr
                && savedScene->type == Arc::Assets::AssetType::Scene)
            {
                static_cast<void>(setStartupScene(savedScene->id));
            }
        }
        return true;
    }
    QMessageBox::critical(this, Arc::Editor::I18n::translate("Save Failed"), QString::fromStdString(error));
    return false;
}

bool MainWindow::setStartupScene(std::optional<Arc::Core::Uuid> scene)
{
    if (scene.has_value()
        && !assetRegistry_->isValidReference(*scene, Arc::Assets::AssetType::Scene))
    {
        QMessageBox::warning(
            this,
            Arc::Editor::I18n::translate("Invalid Startup Scene"),
            Arc::Editor::I18n::translate("The selected asset is not a valid scene in this project."));
        return false;
    }

    std::string error;
    if (!projectContext_.setStartupScene(scene, &error))
    {
        QMessageBox::critical(
            this,
            Arc::Editor::I18n::translate("Project Save Failed"),
            QString::fromStdString(error));
        return false;
    }
    if (assetsPanel_ != nullptr)
        assetsPanel_->setStartupScene(scene);
    if (clearStartupSceneAction_ != nullptr)
        clearStartupSceneAction_->setEnabled(scene.has_value());
    if (scene.has_value())
        spdlog::info("Startup scene set to {}", scene->toString());
    else
        spdlog::info("Startup scene cleared");
    return true;
}

void MainWindow::createNewScene()
{
    if (!maybeSaveDocument())
        return;
    if (!editorServices_->newScene())
        return;
    viewportWorkspace_->closeAllDocumentTabs(true);
    if (editorDiagnostics_)
        editorDiagnostics_->close();
    QSettings(projectSettingsFile(projectContext_), QSettings::IniFormat)
        .remove(lastScenePathKey(projectContext_));
    workspaceTabs_->setCurrentWidget(viewport_);
    refreshEditorDiagnostics();
}

void MainWindow::openScene()
{
    const std::filesystem::path sceneDirectory =
        projectContext_.scenesPath();
    const QString selected = QFileDialog::getOpenFileName(
        this,
        Arc::Editor::I18n::translate("Open Scene"),
        QString::fromStdWString(sceneDirectory.wstring()),
        "ArcEngine Scene or Prefab (*.arcscene *.arcprefab)");
    if (selected.isEmpty() || !maybeSaveDocument())
        return;

    static_cast<void>(openSceneAt(std::filesystem::path(selected.toStdWString())));
}

void MainWindow::exportWindowsGame()
{
    if (!editorServices_->isEditing() || !maybeSaveDocument()) return;
    auto runtime = std::filesystem::path(QCoreApplication::applicationDirPath().toStdWString());
    if (runtime.filename() != "Release") runtime = runtime.parent_path()/"Release";
    const auto options = Arc::Export::defaultWindowsExportOptions(runtime);
    const auto defaultParent = runtime.parent_path().parent_path()/"exports";
    const auto selected = QFileDialog::getExistingDirectory(this, Arc::Editor::I18n::translate("Choose Windows Export Parent Directory"),
        QString::fromStdWString(defaultParent.wstring()));
    if (selected.isEmpty()) return;
    auto name = projectContext_.projectFile().stem();
    name += "-Windows-";
    name += Arc::Core::Uuid::generate().toString().substr(0,8);
    const auto output = std::filesystem::path(selected.toStdWString())/name;
    Arc::Export::WindowsExportPlan plan;
    std::string error;
    if (!Arc::Export::planWindowsExport(projectContext_, options, output, plan, error)
        || !Arc::Export::writeWindowsExport(plan,error))
    {
        QMessageBox::critical(this,Arc::Editor::I18n::translate("Windows Export Failed"),QString::fromStdString(error));
        return;
    }
    spdlog::info("Windows export completed: {} files, {} bytes",plan.files.size(),plan.totalBytes);
    QMessageBox::information(this,Arc::Editor::I18n::translate("Windows Export Complete"),
        "Run ArcPlayer.exe inside:\n"+QString::fromStdWString(output.wstring()));
}

void MainWindow::saveSelectionAsPrefab()
{
    if (!editorServices_->isEditing() || !editorServices_->selectedEntity()) return;
    const auto path=assetsPanel_->chooseSavePath(true,"NewPrefab.arcprefab",Arc::Editor::I18n::translate("Save Selection as Prefab"));
    if(path.empty())return;
    std::error_code ec;
    const auto root = std::filesystem::weakly_canonical(projectContext_.assetsPath(), ec);
    if (ec) return;
    const auto resolved = std::filesystem::weakly_canonical(path, ec);
    if (ec || !isWithin(root, resolved))
    { QMessageBox::warning(this, Arc::Editor::I18n::translate("Save Prefab"), Arc::Editor::I18n::translate("Save prefabs inside the current project's Assets directory.")); return; }
    std::string error;
    if (!editorServices_->saveSelectedPrefab(path, error))
        QMessageBox::warning(this, Arc::Editor::I18n::translate("Save Prefab"), QString::fromStdString(error));
    else scanAssets();
}

void MainWindow::applyAutosaveInterval(int seconds)
{
    if (autosaveTimer_ == nullptr)
        return;
    if (seconds <= 0)
    {
        autosaveTimer_->stop();
        return;
    }
    autosaveTimer_->setInterval(seconds * 1000);
    if (!autosaveTimer_->isActive())
        autosaveTimer_->start();
}

void MainWindow::selectLanguagePreference(const QString& language)
{
    if (Arc::Editor::Settings::saveLanguagePreference(language))
    {
        if (auto* act = findChild<QAction*>("EditorLanguage_" + language))
            act->setChecked(true);
        QMessageBox::information(
            this,
            Arc::Editor::I18n::translate("Restart required"),
            Arc::Editor::I18n::translate("Language saved. Restart ArcEditor to apply it."));
    }
    else
    {
        QMessageBox::warning(
            this,
            Arc::Editor::I18n::translate("Save Failed"),
            Arc::Editor::I18n::translate("Unable to save language settings."));
    }
}

void MainWindow::openEditorSettings()
{
    Arc::Editor::Settings::SettingsDialogCallbacks callbacks;
    callbacks.onLanguageChanged = [this](const QString& lang) {
        if (auto* act = findChild<QAction*>("EditorLanguage_" + lang))
            act->setChecked(true);
    };
    callbacks.onAutosaveChanged = [this](int seconds) {
        applyAutosaveInterval(seconds);
    };
    callbacks.onOpenAiSettings = [this]() {
        if(!projectClosing_)
            ensureAssistantPanel(assistantPanel_,assistantDock_,projectContext_,*editorServices_,*assetRegistry_,[this]{scheduleAssetRescan();})->openSettings();
    };
    Arc::Editor::Settings::showEditorSettingsDialog(this, std::move(callbacks));
}

void MainWindow::rebuildRecentProjectsMenu()
{
    if (recentProjectsMenu_ == nullptr)
        return;
    recentProjectsMenu_->clear();
    const QStringList recents = Arc::Editor::Settings::recentProjects();
    if (recents.isEmpty())
    {
        QAction* empty = recentProjectsMenu_->addAction(Arc::Editor::I18n::translate("No recent projects"));
        empty->setEnabled(false);
        return;
    }
    for (const QString& entry : recents)
    {
        const QFileInfo info(entry);
        const QString label = info.completeBaseName() + QStringLiteral("  —  ") + QDir::toNativeSeparators(entry);
        QAction* item = recentProjectsMenu_->addAction(label);
        item->setToolTip(entry);
        connect(item, &QAction::triggered, this, [this, entry]() {
            if (!QFileInfo::exists(entry))
            {
                Arc::Editor::Settings::removeRecentProject(entry);
                QMessageBox::warning(
                    this,
                    Arc::Editor::I18n::translate("Unable to Open Project"),
                    Arc::Editor::I18n::translate("This project file no longer exists and was removed from recent projects."));
                return;
            }
            openProjectAt(std::filesystem::path(entry.toStdWString()));
        });
    }
    recentProjectsMenu_->addSeparator();
    QAction* clearAct = recentProjectsMenu_->addAction(Arc::Editor::I18n::translate("Clear Recently Opened"));
    connect(clearAct, &QAction::triggered, this, []() {
        Arc::Editor::Settings::clearRecentProjects();
    });
}

void MainWindow::createNewProject()
{
    if (editorServices_->isRunning())
        static_cast<void>(editorServices_->stopPlayMode());
    if (!maybeSaveDocument())
        return;

    Arc::Editor::ProjectTemplateDialog dialog(
        QString::fromStdWString(projectContext_.root().parent_path().wstring()),
        this);
    if (dialog.exec() != QDialog::Accepted || !dialog.selection().has_value())
        return;
    const auto& sel = *dialog.selection();

    Arc::Project::ProjectService tempProjects;
    std::string error;
    if (!Arc::Editor::createProjectFromTemplate(
            tempProjects,
            sel.projectFile,
            sel.name,
            sel.templateId,
            sel.bundledExamples,
            error))
    {
        QMessageBox::critical(
            this,
            Arc::Editor::I18n::translate("Unable to Open Project"),
            QString::fromStdString(error));
        return;
    }
    Arc::Editor::seedTemplateViewportSettings(tempProjects.context(), sel.templateId);
    tempProjects.close();
    openProjectAt(sel.projectFile);
}

void MainWindow::switchProject()
{
    const QString selected = QFileDialog::getOpenFileName(
        this,
        Arc::Editor::I18n::translate("Open ArcEngine Project"),
        QString::fromStdWString(projectContext_.root().parent_path().wstring()),
        "ArcEngine Project (*.arcproj)");
    if (selected.isEmpty())
        return;
    openProjectAt(std::filesystem::path(selected.toStdWString()));
}

void MainWindow::openProjectAt(const std::filesystem::path& rawProjectFile)
{
    const std::filesystem::path projectFile =
        std::filesystem::absolute(rawProjectFile).lexically_normal();
    if (projectFile == projectContext_.projectFile())
        return;

    const Arc::Project::ProjectLoadResult target =
        Arc::Project::ProjectSerializer::load(projectFile);
    if (!target)
    {
        QMessageBox::critical(
            this, Arc::Editor::I18n::translate("Unable to Open Project"), QString::fromStdString(target.message));
        return;
    }
    if (editorServices_->isRunning())
        static_cast<void>(editorServices_->stopPlayMode());
    if (!maybeSaveDocument())
        return;

    if (restoreSession_)
    {
        saveProjectViewportState();
        Arc::Editor::Settings::saveWindowGeometry(*this);
    }
    Arc::Editor::Settings::addRecentProject(projectFile);

    const QString executable = QCoreApplication::applicationFilePath();
    const QStringList arguments{
        "--project",
        QString::fromStdWString(projectFile.wstring())
    };
    if (!QProcess::startDetached(
            executable,
            arguments,
            QString::fromStdWString(projectFile.parent_path().wstring())))
    {
        QMessageBox::critical(
            this, Arc::Editor::I18n::translate("Project Switch Failed"), Arc::Editor::I18n::translate("Unable to start the new editor process."));
        return;
    }

    projectSwitchApproved_ = true;
    close();
}

void MainWindow::closeProject()
{
    if (editorServices_->isRunning())
        static_cast<void>(editorServices_->stopPlayMode());
    if (!maybeSaveDocument())
        return;
    if (restoreSession_)
    {
        saveProjectViewportState();
        Arc::Editor::Settings::saveWindowGeometry(*this);
    }

    const QString executable = QCoreApplication::applicationFilePath();
    if (!QProcess::startDetached(executable, QStringList{QStringLiteral("--welcome")}))
    {
        QMessageBox::critical(
            this, Arc::Editor::I18n::translate("Project Switch Failed"), Arc::Editor::I18n::translate("Unable to start the new editor process."));
        return;
    }

    projectSwitchApproved_ = true;
    close();
}

void MainWindow::saveProjectViewportState()
{
    if (!restoreSession_ || projectClosing_ || restoringViewportState_ || renderContext_ == nullptr)
        return;
    std::error_code ec;
    std::filesystem::create_directories(projectContext_.settingsPath(), ec);
    const auto snap = renderContext_->viewportCameraSnapshot();
    QSettings settings(projectSettingsFile(projectContext_), QSettings::IniFormat);
    settings.setValue(QStringLiteral("viewport/spatialEditing"), snap.spatialEditing);
    settings.setValue(QStringLiteral("viewport/cam2dCenterX"), static_cast<double>(snap.sceneCameraCenter.x));
    settings.setValue(QStringLiteral("viewport/cam2dCenterY"), static_cast<double>(snap.sceneCameraCenter.y));
    settings.setValue(QStringLiteral("viewport/cam2dHeight"), static_cast<double>(snap.sceneCameraHeight));
    settings.setValue(QStringLiteral("viewport/cam3dPivotX"), static_cast<double>(snap.spatialPivot.x));
    settings.setValue(QStringLiteral("viewport/cam3dPivotY"), static_cast<double>(snap.spatialPivot.y));
    settings.setValue(QStringLiteral("viewport/cam3dPivotZ"), static_cast<double>(snap.spatialPivot.z));
    settings.setValue(QStringLiteral("viewport/cam3dDistance"), static_cast<double>(snap.spatialDistance));
    settings.setValue(QStringLiteral("viewport/cam3dYaw"), static_cast<double>(snap.spatialAngles.x));
    settings.setValue(QStringLiteral("viewport/cam3dPitch"), static_cast<double>(snap.spatialAngles.y));
    settings.setValue(QStringLiteral("viewport/cam3dOrtho"), snap.spatialOrthographic);
    settings.setValue(QStringLiteral("viewport/cam3dPreset"), static_cast<int>(snap.spatialViewPreset));
    settings.sync();
}

void MainWindow::restoreProjectViewportState()
{
    if (!restoreSession_ || projectClosing_ || renderContext_ == nullptr)
        return;
    struct RestoreGuard final
    {
        bool& flag;
        explicit RestoreGuard(bool& f) : flag(f) { flag = true; }
        ~RestoreGuard() { flag = false; }
    } guard(restoringViewportState_);

    EditorRenderContext::ViewportCameraSnapshot snap{};
    QSettings settings(projectSettingsFile(projectContext_), QSettings::IniFormat);
    hierarchyPanel_->syncSceneDisplay();
    const auto readFloat = [&settings](const char* key, float& out) {
        const QString k = QString::fromLatin1(key);
        if (!settings.contains(k))
            return;
        bool ok = false;
        const float val = settings.value(k).toFloat(&ok);
        if (ok && std::isfinite(val))
            out = val;
    };

    if (settings.contains(QStringLiteral("viewport/spatialEditing")))
        snap.spatialEditing = settings.value(QStringLiteral("viewport/spatialEditing")).toBool();
    readFloat("viewport/cam2dCenterX", snap.sceneCameraCenter.x);
    readFloat("viewport/cam2dCenterY", snap.sceneCameraCenter.y);
    readFloat("viewport/cam2dHeight", snap.sceneCameraHeight);
    readFloat("viewport/cam3dPivotX", snap.spatialPivot.x);
    readFloat("viewport/cam3dPivotY", snap.spatialPivot.y);
    readFloat("viewport/cam3dPivotZ", snap.spatialPivot.z);
    readFloat("viewport/cam3dDistance", snap.spatialDistance);
    readFloat("viewport/cam3dYaw", snap.spatialAngles.x);
    readFloat("viewport/cam3dPitch", snap.spatialAngles.y);
    if (settings.contains(QStringLiteral("viewport/cam3dOrtho")))
        snap.spatialOrthographic = settings.value(QStringLiteral("viewport/cam3dOrtho")).toBool();
    if (settings.contains(QStringLiteral("viewport/cam3dPreset")))
    {
        bool ok = false;
        const int presetVal = settings.value(QStringLiteral("viewport/cam3dPreset")).toInt(&ok);
        if (ok && presetVal >= static_cast<int>(SpatialViewPreset::Perspective)
            && presetVal <= static_cast<int>(SpatialViewPreset::OrthoFree))
        {
            snap.spatialViewPreset = static_cast<SpatialViewPreset>(presetVal);
        }
    }

    renderContext_->restoreViewportCameraSnapshot(snap);
    if (auto* spatialAction = findChild<QAction*>("SpatialEditingAction"))
    {
        if (spatialAction->isChecked() != snap.spatialEditing)
        {
            spatialAction->setChecked(snap.spatialEditing);
        }
        else
        {
            viewport_->setSpatialEditing(snap.spatialEditing);
            if (viewportWorkspace_ != nullptr)
                viewportWorkspace_->setSpatialPresetVisible(snap.spatialEditing);
        }
    }
}

bool MainWindow::openSceneAt(const std::filesystem::path& path)
{
    if (!isWithin(projectContext_.assetsPath(), path))
    {
        QMessageBox::warning(
            this,
            Arc::Editor::I18n::translate("Scene Outside Project"),
            Arc::Editor::I18n::translate("Only scenes inside the current project's Assets directory can be opened."));
        return false;
    }
    std::string error;
    if (!editorServices_->openScene(path, &error))
    {
        QMessageBox::critical(this, Arc::Editor::I18n::translate("Open Failed"), QString::fromStdString(error));
        return false;
    }
    viewportWorkspace_->closeAllDocumentTabs(true);
    rememberScenePath(path);
    workspaceTabs_->setCurrentWidget(viewport_);
    if (editorDiagnostics_)
        editorDiagnostics_->close();
    refreshEditorDiagnostics();
    return true;
}

void MainWindow::offerRecovery()
{
    if (!editorServices_->hasRecovery())
        return;
    const auto choice = QMessageBox::question(
        this,
        Arc::Editor::I18n::translate("Recover Scene"),
        Arc::Editor::I18n::translate("ArcEditor found an autosaved scene from an earlier session. Recover it?"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::Yes);
    if (choice == QMessageBox::No)
    {
        editorServices_->discardRecovery();
        restoreLastScene();
        return;
    }

    std::string error;
    if (!editorServices_->recoverScene(&error))
    {
        QMessageBox::critical(this, Arc::Editor::I18n::translate("Recovery Failed"), QString::fromStdString(error));
        editorServices_->discardRecovery();
        restoreLastScene();
    }
}

void MainWindow::restoreLastScene()
{
    QSettings settings(
        projectSettingsFile(projectContext_), QSettings::IniFormat);
    const QString key = lastScenePathKey(projectContext_);
    const QString storedPath = settings.value(key).toString();
    if (storedPath.isEmpty())
        return;

    const std::filesystem::path path(storedPath.toStdWString());
    std::error_code error;
    if (!isWithin(projectContext_.assetsPath(), path)
        || !std::filesystem::is_regular_file(path, error))
    {
        settings.remove(key);
        return;
    }

    std::string loadError;
    if (!editorServices_->openScene(path, &loadError))
    {
        spdlog::warn("Unable to restore the last scene '{}': {}",
            path.string(), loadError);
        settings.remove(key);
        return;
    }
    workspaceTabs_->setCurrentWidget(viewport_);
}

void MainWindow::rememberScenePath(const std::filesystem::path& path)
{
    QSettings settings(
        projectSettingsFile(projectContext_), QSettings::IniFormat);
    settings.setValue(
        lastScenePathKey(projectContext_), QString::fromStdWString(path.wstring()));
}

void MainWindow::initializeAssetDatabase()
{
    const std::filesystem::path& databasePath = projectContext_.assetDatabasePath();
    auto loaded = Arc::Assets::AssetDatabaseSerializer::load(databasePath);
    if (loaded)
    {
        if (assetRegistry_->replaceRecords(std::move(*loaded.records)))
        {
            spdlog::info("Loaded {} records from the asset database",
                assetRegistry_->size());
        }
        else
        {
            spdlog::warn("Asset database records were rejected; rebuilding from .meta files");
        }
    }
    else if (loaded.error != Arc::Assets::AssetDatabaseIoError::FileNotFound)
    {
        spdlog::warn("Unable to load the asset database: {}; rebuilding from .meta files",
            loaded.message);
    }
    if (renderContext_ && assetRegistry_)
    {
        renderContext_->setCollisionMeshProvider(Arc::Assets::collisionMeshProvider(
            projectContext_.assetsPath(), projectContext_.cachePath(), projectContext_.root(), *assetRegistry_));
    }
    scanAssets();
}

void MainWindow::scanAssets()
{
    if (projectClosing_)
        return;
    if (assetScanPaused_)
    {
        deferredAssetRescan_ = true;
        return;
    }
    std::vector<Arc::Core::Uuid> previousTextures;
    for (const Arc::Assets::AssetRecord* texture :
        assetRegistry_->findByType(Arc::Assets::AssetType::Texture))
    {
        previousTextures.push_back(texture->id);
    }
    Arc::Assets::AssetScanner scanner(projectContext_.assetsPath(), *assetRegistry_);
    materialsDirty_ = true;
    const Arc::Assets::AssetScanResult result = scanner.scan();
    for(const auto id:renderContext_->assetModelIds()) {
        const auto* record=assetRegistry_->find(id);
        if(!record||record->status==Arc::Assets::AssetImportStatus::Missing) {
            assetImportQueue_->cancel(id);renderContext_->removeAssetModel(id);
        }
    }
    for (const Arc::Core::Uuid id : previousTextures)
    {
        const Arc::Assets::AssetRecord* current = assetRegistry_->find(id);
        if (current == nullptr
            || current->status == Arc::Assets::AssetImportStatus::Missing)
        {
            renderContext_->removeAssetTexture(id);
        }
    }
    for (const auto& issue : result.issues)
    {
        spdlog::warn("Asset scan issue for '{}': {}",
            issue.relativePath.generic_string(), issue.message);
    }
    spdlog::info(
        "Asset scan: discovered={}, generated-meta={}, restored-meta={}, missing={}, ignored={}, issues={}",
        result.discoveredAssets,
        result.generatedMetadata,
        result.restoredMetadata,
        result.missingAssets,
        result.ignoredFiles,
        result.issues.size());

    std::size_t queued = 0;
    for (const Arc::Core::Uuid id : assetRegistry_->assetIds()) {
        const auto* found=assetRegistry_->find(id);
        if(found->status!=Arc::Assets::AssetImportStatus::Missing)continue;
        assetImportQueue_->cancel(id);
        if(found->type==Arc::Assets::AssetType::Model)renderContext_->removeAssetModel(id);
    }
    for (const Arc::Core::Uuid id : assetImportTracker_.pendingImports(projectContext_.assetsPath(),*assetRegistry_))
    {
        const Arc::Assets::AssetRecord* found = assetRegistry_->find(id);
        if (found == nullptr)
            continue;
        if (found->status == Arc::Assets::AssetImportStatus::Missing)
        {
            assetImportQueue_->cancel(id);
            if (found->type == Arc::Assets::AssetType::Texture)
                renderContext_->removeAssetTexture(id);
            continue;
        }
        static_cast<void>(assetRegistry_->setImportStatus(
            id, Arc::Assets::AssetImportStatus::Importing));
        assetImportQueue_->enqueue(*assetRegistry_->find(id));
        ++queued;
    }
    spdlog::info("Asset import: queued {} background task(s)", queued);
    saveAssetDatabase();
    if (renderContext_ && assetRegistry_)
    {
        renderContext_->setCollisionMeshProvider(Arc::Assets::collisionMeshProvider(
            projectContext_.assetsPath(), projectContext_.cachePath(), projectContext_.root(), *assetRegistry_));
    }
    refreshAssetWatchPaths();
    if (assetsPanel_ != nullptr)
        assetsPanel_->refresh();
    syncSceneSettings(true);
}

void MainWindow::scheduleAssetRescan()
{
    if (projectClosing_)
        return;
    if (assetScanPaused_)
    {
        deferredAssetRescan_ = true;
        return;
    }
    if (assetRescanTimer_ != nullptr)
        assetRescanTimer_->start();
}

void MainWindow::setAssetScanPaused(const bool paused)
{
    assetScanPaused_ = paused;
    if (paused)
    {
        if (assetRescanTimer_ != nullptr)
            assetRescanTimer_->stop();
        if (assetWatcher_ != nullptr)
        {
            const QStringList directories = assetWatcher_->directories();
            const QStringList files = assetWatcher_->files();
            if (!directories.empty())
                assetWatcher_->removePaths(directories);
            if (!files.empty())
                assetWatcher_->removePaths(files);
        }
        return;
    }
    if (deferredAssetRescan_ && !projectClosing_)
    {
        deferredAssetRescan_ = false;
        scanAssets();
    }
    else if (!projectClosing_)
    {
        refreshAssetWatchPaths();
    }
}

void MainWindow::refreshAssetWatchPaths()
{
    if (assetWatcher_ == nullptr)
        return;
    const QStringList oldDirectories = assetWatcher_->directories();
    const QStringList oldFiles = assetWatcher_->files();
    if (!oldDirectories.empty())
        assetWatcher_->removePaths(oldDirectories);
    if (!oldFiles.empty())
        assetWatcher_->removePaths(oldFiles);

    QStringList directories;
    QStringList files;
    std::error_code error;
    const std::filesystem::path root = projectContext_.assetsPath();
    if (!std::filesystem::is_directory(root, error))
        return;
    directories.push_back(QString::fromStdWString(root.wstring()));
    for (std::filesystem::recursive_directory_iterator iterator(
             root, std::filesystem::directory_options::skip_permission_denied, error),
         end;
         iterator != end;
         iterator.increment(error))
    {
        if (error)
        {
            error.clear();
            continue;
        }
        if (iterator->is_directory(error))
        {
            directories.push_back(
                QString::fromStdWString(iterator->path().wstring()));
            continue;
        }
        if (!iterator->is_regular_file(error))
            continue;
        const std::filesystem::path& path = iterator->path();
        // Include external model buffers as well as registered source assets.
        if (path.extension() != ".tmp")
        {
            files.push_back(QString::fromStdWString(path.wstring()));
        }
    }
    const QStringList failedDirectories = assetWatcher_->addPaths(directories);
    const QStringList failedFiles = assetWatcher_->addPaths(files);
    if (!failedDirectories.empty() || !failedFiles.empty())
    {
        spdlog::warn("Asset watcher could not monitor {} path(s)",
            failedDirectories.size() + failedFiles.size());
    }
    else
    {
        spdlog::debug("Asset watcher: directories={}, files={}",
            directories.size(), files.size());
    }
}

void MainWindow::processCompletedAssetImports()
{
    if (projectClosing_ || assetImportQueue_ == nullptr)
        return;
    auto completed = assetImportQueue_->drainCompleted();
    std::size_t succeeded = 0;
    std::size_t failed = 0;
    std::size_t cacheHits = 0;
    for (auto& result : completed)
    {
        if (result.projectSession != projectContext_.sessionId())
            continue;
        QElapsedTimer publishClock;publishClock.start();
        if (!assetImportQueue_->commit(result, *assetRegistry_))
            continue;
        if (result.succeeded)
            ++succeeded;
        else
            ++failed;
        if (result.cacheHit)
            ++cacheHits;
        const Arc::Assets::AssetRecord* record = assetRegistry_->find(result.id);
        if(record)assetImportTracker_.acknowledge(projectContext_.assetsPath(),*record);
        const std::string path = record == nullptr
            ? result.id.toString()
            : record->relativePath.generic_string();
        for (const auto& diagnostic : result.diagnostics)
        {
            if (diagnostic.severity == Arc::Assets::AssetImportDiagnosticSeverity::Error)
                spdlog::warn("Asset import issue for '{}': {}", path, diagnostic.message);
            else
                spdlog::info("Asset import note for '{}': {}", path, diagnostic.message);
        }
        if(result.succeeded&&record&&record->type==Arc::Assets::AssetType::Model&&!record->cachePath.empty()&&(!result.cacheHit||!renderContext_->hasAssetModel(record->id))) {
            const auto commitUs=publishClock.nsecsElapsed()/1000;
            QElapsedTimer uploadClock;uploadClock.start();
            const bool uploaded=result.modelAsset
                ?(result.modelPlacementPrepared?renderContext_->setPreparedAssetModel(*result.modelAsset,result.modelPlacement,result.modelImages):renderContext_->setAssetModel(*result.modelAsset))
                :renderContext_->setAssetModel(projectContext_.cachePath()/record->cachePath);
            if(!uploaded)
                spdlog::warn("Model GPU upload failed; previous GPU artifact retained: {}",path);
            spdlog::info("Model preparation '{}': cache-hit={} worker-us={} commit-us={} GPU-submit-us={}",path,result.cacheHit,result.elapsedMicroseconds,commitUs,uploadClock.nsecsElapsed()/1000);
        }
        if (result.succeeded && record != nullptr
            && record->type == Arc::Assets::AssetType::Texture
            && !record->contentHash.empty()
            && !Arc::Assets::isEnvironmentImage(record->relativePath))
        {
            assetThumbnailService_->request(
                record->id,
                projectContext_.assetsPath() / record->relativePath,
                record->contentHash,
                this,
                [this](const Arc::Core::Uuid id,
                    const std::filesystem::path&,
                    QImage thumbnail,
                    QImage) {
                    if (projectClosing_)
                        return;
                    if (assetsPanel_ != nullptr)
                        assetsPanel_->setAssetThumbnail(id, std::move(thumbnail));
                },false,[this,hash=record->contentHash](Arc::Core::Uuid id,std::string message){
                    reportTextureDecodeFailure(id,hash,std::move(message));
                });
        }
        for (const Arc::Core::Uuid dependent : result.invalidatedDependents)
        {
            const Arc::Assets::AssetRecord* dependentRecord = assetRegistry_->find(dependent);
            if (dependentRecord == nullptr
                || dependentRecord->status == Arc::Assets::AssetImportStatus::Missing)
            {
                continue;
            }
            static_cast<void>(assetRegistry_->setImportStatus(
                dependent, Arc::Assets::AssetImportStatus::Importing));
            assetImportQueue_->enqueue(*assetRegistry_->find(dependent), 10);
        }
    }

    const auto progress = assetImportQueue_->progress();
    if (!completed.empty())
    {
        materialsDirty_ = true;
        if (progress.queued == 0 && progress.running == 0)
        {
            // Keep editable documents available; EditorDiagnostics reconciles
            // missing dependencies instead of leaving permanent raw-log issues.
            static_cast<void>(assetRegistry_->applyDependencyValidation());
        }
        assetUiDirty_=true;
        if (renderContext_ && assetRegistry_)
        {
            renderContext_->setCollisionMeshProvider(Arc::Assets::collisionMeshProvider(
                projectContext_.assetsPath(), projectContext_.cachePath(), projectContext_.root(), *assetRegistry_));
        }
        spdlog::info("Background asset import: succeeded={}, failed={}, cache-hits={}",
            succeeded, failed, cacheHits);
    }
    if(assetUiDirty_&&((progress.queued==0&&progress.running==0)||!assetRefreshClock_.isValid()||assetRefreshClock_.hasExpired(500))) {
        saveAssetDatabase();assetsPanel_->refresh();inspectorPanel_->refreshAssets();
        syncSceneSettings(true);
        assetRefreshClock_.start();assetUiDirty_=false;
    }
    assetsPanel_->setImportProgress(
        progress.queued, progress.running, progress.completed);
    if (statusImportLabel_ != nullptr)
    {
        const std::size_t active = progress.queued + progress.running;
        if (active > 0)
        {
            statusImportLabel_->setText(QString(Arc::Editor::I18n::translate("Importing: %1")).arg(active));
            statusImportLabel_->show();
        }
        else
        {
            statusImportLabel_->hide();
        }
    }
    refreshSceneTextures();
    publishScriptDiagnostics();
    if (editorServices_ && editorServices_->replaySessionKind() != Arc::Editor::ReplaySessionKind::None)
        refreshPlaybackActions();
}

// MainWindow::refreshSceneTextures() is defined in FlipbookSmoke.inl (compiled in main.cpp)
// to keep MainWindow.cpp below MSVC's COFF section limit (C1128).

void MainWindow::reportTextureDecodeFailure(Arc::Core::Uuid id,const std::string& hash,std::string message)
{
    const auto* record=assetRegistry_->find(id);
    if(projectClosing_||!record||record->contentHash!=hash)return;
    if(const auto pending=pendingSceneTextures_.find(id);pending!=pendingSceneTextures_.end()&&pending->second==hash)pendingSceneTextures_.erase(pending);
    if(message.empty())message="Invalid or incomplete image";
    const auto path=record->relativePath;
    static_cast<void>(assetRegistry_->setImportStatus(id,Arc::Assets::AssetImportStatus::Failed,"Image decode failed: "+message));
    assetUiDirty_=true;
    spdlog::warn("Image decode failed for '{}': {}",path.generic_string(),message);
}

void MainWindow::queueScriptReload(const std::filesystem::path& changedPath)
{
    if (!editorServices_->isRunning())
        return;
    const std::filesystem::path normalized =
        std::filesystem::absolute(changedPath).lexically_normal();
    const std::filesystem::path scriptsRoot =
        std::filesystem::absolute(projectContext_.scriptsPath()).lexically_normal();
    if (std::filesystem::is_directory(normalized)
        && (normalized == scriptsRoot || isWithin(scriptsRoot, normalized)))
    {
        for (const Arc::Assets::AssetRecord* script :
            assetRegistry_->findByType(Arc::Assets::AssetType::Script))
        {
            pendingScriptReloads_.insert(script->id);
        }
        return;
    }
    if (!isWithin(projectContext_.scriptsPath(), normalized))
        return;
    const std::filesystem::path relative = normalized.lexically_relative(
        projectContext_.assetsPath());
    const Arc::Assets::AssetRecord* record = assetRegistry_->find(relative);
    if (record != nullptr && record->type == Arc::Assets::AssetType::Script)
        pendingScriptReloads_.insert(record->id);
}

void MainWindow::reloadPendingScripts()
{
    if (pendingScriptReloads_.empty())
        return;
    const auto pending = std::move(pendingScriptReloads_);
    pendingScriptReloads_.clear();
    for (const Arc::Core::Uuid id : pending)
    {
        if (editorServices_->reloadProjectScript(id, projectContext_.sessionId()))
            spdlog::info("Hot reloaded script {}", id.toString());
        else
            spdlog::warn("Script hot reload failed; previous instance retained: {}",
                id.toString());
    }
    publishScriptDiagnostics();
}

void MainWindow::publishScriptDiagnostics()
{
    const auto& diagnostics = editorServices_->scriptDiagnostics();
    consolePanel_->updateGraphObservations(diagnostics);
    if (publishedScriptDiagnostics_ > diagnostics.size())
        publishedScriptDiagnostics_ = 0;
    while (publishedScriptDiagnostics_ < diagnostics.size())
        consolePanel_->appendScriptDiagnostic(
            diagnostics[publishedScriptDiagnostics_++]);
}

void MainWindow::saveAssetDatabase()
{
    const std::filesystem::path& databasePath = projectContext_.assetDatabasePath();
    std::string databaseError;
    if (!Arc::Assets::AssetDatabaseSerializer::saveAtomic(
            *assetRegistry_, databasePath, &databaseError))
    {
        spdlog::error("Unable to save the asset database: {}", databaseError);
    }
}

void MainWindow::rebuildAssetCache()
{
    if (QMessageBox::question(
            this,
            "Rebuild Asset Cache",
            "Clear the rebuildable project asset cache and import all resources again?",
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No) != QMessageBox::Yes)
    {
        return;
    }

    Arc::Assets::AssetCache cache(projectContext_.cachePath());
    assetImportQueue_->cancelAll();
    assetImportQueue_->waitIdle();
    std::string error;
    if (!cache.clear(&error))
    {
        QMessageBox::critical(
            this, "Rebuild Asset Cache Failed", QString::fromStdString(error));
        return;
    }
    assetImportTracker_={};
    scanAssets();
}

void MainWindow::startLevelSmokeTest(const std::filesystem::path& report)
{
    std::string error;const auto dock=findChild<QDockWidget*>("LevelBuilderDock");if(dock){dock->show();dock->raise();}
    bool passed=levelBuilderPanel_&&levelBuilderPanel_->runSmoke(error);
    if(passed){scanAssets();assetImportQueue_->waitIdle();processCompletedAssetImports();saveAssetDatabase();passed=std::filesystem::exists(projectContext_.assetsPath()/"LevelBrush.arcprefab.meta");}
    const bool screenshot=levelBuilderPanel_&&Arc::Editor::SmokeScreenshots{}.save(
        QString::fromStdU16String(report.filename().u16string()),levelBuilderPanel_->grab().toImage());
    const nlohmann::json result{{"version",1},{"passed",passed},{"error",error},{"screenshot",screenshot},{"nativeQtControls",true},
        {"marqueePixelsChecked",!qEnvironmentVariableIsEmpty("ARC_SCREENSHOT_DIR")},{"viewportScale",viewport_->scaleFactor()}};
    const bool written=Arc::Core::writeTextFileAtomic(report,result.dump(2));QApplication::exit(passed&&written?0:3);
}

void MainWindow::startAssistantSmokeTest(const std::filesystem::path& report)
{
    const auto dock = findChild<QDockWidget*>("EditorAssistantDock");
    if (dock)
    {
        dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetFloatable);
        dock->show();
    }
    bool resizable=false;
    if(dock) {
        dock->setFloating(true);dock->resize(560,760);QApplication::processEvents();const auto large=dock->size();
        dock->resize(340,420);QApplication::processEvents();const auto small=dock->size();
        resizable=large.width()-small.width()>100&&large.height()-small.height()>150;
        dock->setFloating(false);dock->show();dock->raise();resizeDocks({dock},{380},Qt::Horizontal);QApplication::processEvents();const auto narrow=dock->width();
        resizeDocks({dock},{540},Qt::Horizontal);QApplication::processEvents();resizable=resizable&&dock->width()-narrow>60;
    }
    bool passed = resizable && assistantPanel_ && assistantPanel_->smoke();
    // Exercise the normal scanner/import queue before exporting the newly created script.
    if(passed) {
        QElapsedTimer importWait;importWait.start();
        const auto metadata=projectContext_.scriptsPath()/"AIGenerated.lua.meta";
        while(importWait.elapsed()<5000 && !std::filesystem::exists(metadata))
            QApplication::processEvents(QEventLoop::AllEvents,25);
        passed=std::filesystem::exists(metadata);
    }
    if(passed) {
        std::string error;
        passed=editorServices_->saveSceneAs(projectContext_.assetsPath()/"Scenes/Workshop.arcscene",&error);
    }
    if(dock) { dock->setFloating(true);dock->resize(640,800);QApplication::processEvents(); }
    const bool screenshot = assistantPanel_ && Arc::Editor::SmokeScreenshots{}.save(
        QString::fromStdU16String(report.filename().u16string()),assistantPanel_->grab().toImage());
    const bool pendingClose = passed && assistantPanel_->beginPendingCloseSmoke();
    const nlohmann::json result{{"version",1},{"passed",passed},{"nativeQtControls",true},
        {"offlineOnly",true},{"paidApiCalls",0},{"screenshot",screenshot},{"pendingClose",pendingClose},{"panelResizable",resizable},
        {"liveWorkers",Arc::AI::CompatibleProvider::liveWorkers()}};
    const bool written=Arc::Core::writeTextFileAtomic(report,result.dump(2));
    QApplication::exit(passed&&written&&pendingClose?0:3);
}

Arc::Core::DiagnosticScope MainWindow::currentDiagnosticScope() const
{
    return {
        projectContext_.definition().projectId,
        projectContext_.sessionId(),
        editorServices_->documentId(),
        editorServices_->documentGeneration(),
        editorServices_->editEpoch(),
        editorServices_->runtimeSceneGeneration(),
        editorServices_->isRunning(),
    };
}

void MainWindow::openLogicGraphEditor(const std::filesystem::path& path, const std::string& focusNodeId)
{
    std::error_code ec;
    const std::filesystem::path normalized = std::filesystem::absolute(path, ec).lexically_normal();
    const std::filesystem::path assetsRoot = std::filesystem::absolute(projectContext_.assetsPath(), ec).lexically_normal();
    std::filesystem::path relative;
    if (!ec && isWithin(assetsRoot, normalized))
        relative = normalized.lexically_relative(assetsRoot);

    const Arc::Assets::AssetRecord* record = !relative.empty() ? assetRegistry_->find(relative) : nullptr;
    LogicGraphDialog::GraphDiagnosticContext ctx{
        currentDiagnosticScope(),
        record != nullptr ? record->id : Arc::Core::Uuid{},
        record != nullptr ? record->contentHash : std::string{},
        [this]() {
            if (problemsPanel_ != nullptr)
                problemsPanel_->refreshFromHub();
        },
    };
    LogicGraphDialog dialog(
        path,
        this,
        [this]() {
            scanAssets();
            queueScriptReload(projectContext_.scriptsPath());
            refreshEditorDiagnostics();
        },
        std::move(ctx));
    if (!focusNodeId.empty())
        static_cast<void>(dialog.selectNodeById(focusNodeId));
    dialog.exec();
}

void MainWindow::refreshEditorDiagnostics()
{
    if (projectClosing_ || !editorDiagnostics_ || !editorServices_ || !assetRegistry_)
        return;
    const auto* failure = assistantPanel_ != nullptr ? assistantPanel_->currentFailure() : nullptr;
    editorDiagnostics_->refresh(projectContext_, *editorServices_, *assetRegistry_, failure);
    if (consolePanel_ != nullptr)
        consolePanel_->setScriptDiagnosticsDropped(editorServices_->scriptDiagnosticsDropped());
    if (problemsPanel_ != nullptr)
        problemsPanel_->refreshFromHub();
}

void MainWindow::navigateToDiagnostic(const Arc::Core::Diagnostic& diagnostic)
{
    if (projectClosing_ || !editorDiagnostics_ || !editorServices_ || !assetRegistry_)
        return;

    auto resolveAssetFile = [this](const Arc::Core::Uuid assetId, const Arc::Assets::AssetRecord*& outRecord) -> std::filesystem::path {
        outRecord = assetRegistry_->find(assetId);
        if (outRecord == nullptr)
            return {};
        const std::filesystem::path fullPath =
            (projectContext_.assetsPath() / outRecord->relativePath).lexically_normal();
        std::error_code ec;
        if (!isWithin(projectContext_.assetsPath(), fullPath)
            || !std::filesystem::is_regular_file(fullPath, ec))
        {
            return {};
        }
        return fullPath;
    };

    const auto sourceTargetExists = [resolveAssetFile](const Arc::Core::DiagnosticLocation& loc) -> bool {
        if (!loc.asset.isValid())
            return true;
        const Arc::Assets::AssetRecord* record = nullptr;
        const std::filesystem::path fullPath = resolveAssetFile(loc.asset, record);
        if (fullPath.empty() || record == nullptr)
            return false;

        if (!loc.graphNode.empty())
        {
            if (!loc.sourceRevision.empty() && record->contentHash != loc.sourceRevision)
                return false;
            std::ifstream input(fullPath, std::ios::binary);
            if (!input)
                return false;
            const std::string content((std::istreambuf_iterator<char>(input)), {});
            const std::string doc = Arc::Scripting::logicGraphDocument(content);
            if (doc.empty())
                return false;
            const auto parsed = nlohmann::json::parse(doc, nullptr, false);
            if (parsed.is_discarded() || !parsed.contains("nodes") || !parsed["nodes"].is_array())
                return false;
            for (const auto& node : parsed["nodes"])
            {
                if (node.is_object() && node.value("id", std::string{}) == loc.graphNode)
                    return true;
            }
            return false;
        }

        if (loc.line > 0)
        {
            std::ifstream input(fullPath);
            if (!input)
                return false;
            std::size_t lineCount = 0;
            std::string dummy;
            while (std::getline(input, dummy))
                ++lineCount;
            return loc.line <= std::max<std::size_t>(1, lineCount);
        }
        return true;
    };

    const auto& target = diagnostic.location;
    // Asset-only diagnostics can carry a line without a source string. The
    // service delegates source validation only when that string is present.
    const bool uncheckedLine = target.line && target.source.empty() && target.graphNode.empty()
        && !target.entity.isValid() && target.asset.isValid();
    if ((uncheckedLine && !sourceTargetExists(target)) || !editorDiagnostics_->canNavigate(
            diagnostic,
            projectContext_,
            *editorServices_,
            *assetRegistry_,
            sourceTargetExists))
    {
        if (problemsPanel_ != nullptr)
            problemsPanel_->setStatusMessage(
                Arc::Editor::I18n::translate("Diagnostic target is stale or no longer exists in the current document."));
        return;
    }

    if (problemsPanel_ != nullptr)
        problemsPanel_->setStatusMessage({});

    const auto& loc = diagnostic.location;
    if (!loc.graphNode.empty() && loc.asset.isValid())
    {
        const Arc::Assets::AssetRecord* record = nullptr;
        const std::filesystem::path fullPath = resolveAssetFile(loc.asset, record);
        if (!fullPath.empty() && record != nullptr)
            openLogicGraphEditor(fullPath, loc.graphNode);
        return;
    }

    if (loc.entity.isValid() && editorServices_->editScene().isAlive(Arc::Scene::Entity{loc.entity}))
    {
        static_cast<void>(editorServices_->selectEntity(Arc::Scene::Entity{loc.entity}));
        showRegularDock(hierarchyDock_, Qt::LeftDockWidgetArea, 230);
        showRegularDock(inspectorDock_, Qt::RightDockWidgetArea, std::clamp(static_cast<int>(std::max(width(), 1024) * 0.22), 290, 360));
        return;
    }

    if (loc.asset.isValid() && loc.line > 0)
    {
        const Arc::Assets::AssetRecord* record = nullptr;
        const std::filesystem::path fullPath = resolveAssetFile(loc.asset, record);
        if (!fullPath.empty())
        {
            if (scriptSourceOpenHook_)
                scriptSourceOpenHook_(fullPath, loc.line);
            else
            {
                QFile file(QString::fromStdWString(fullPath.wstring()));
                if (file.open(QIODevice::ReadOnly) && file.read(22).startsWith("-- ARC_LOGIC_GRAPH_V1 "))
                    openLogicGraphEditor(fullPath);
                else
                    Arc::Editor::Settings::openScriptInExternalEditor(this, fullPath, loc.line);
            }
        }
        return;
    }

    if (loc.asset.isValid() && assetsPanel_ != nullptr)
    {
        showRegularDock(assetsDock_, Qt::BottomDockWidgetArea, 190);
        static_cast<void>(assetsPanel_->selectAsset(loc.asset));
    }
}

void MainWindow::startDiagnosticsUiSmokeTest(const std::filesystem::path& report)
{
#include "ExternalScriptSmoke.inl"
    // 1. Verify official 6-template ProjectTemplateDialog anchors
    bool templateSelectorOk = false;
    {
        Arc::Editor::ProjectTemplateDialog dlg(
            QString::fromStdWString(projectContext_.root().parent_path().wstring()),
            this);
        auto* combo = dlg.findChild<QComboBox*>("ProjectTemplateSelector");
        auto* createBtn = dlg.findChild<QPushButton*>("ProjectCreateFromTemplate");
        templateSelectorOk = combo != nullptr && createBtn != nullptr && combo->count() == 6
            && combo->itemData(0).toString() == QStringLiteral("blank-2d")
            && combo->itemData(5).toString() == QStringLiteral("logic-graph");
    }

    // 2. Fixed-rate, fixed-duration background-thread log flood + 16ms UI heartbeat latency & full drain recording
    // Explicitly frozen UI response budget independent of Core 8ms batch budget.
    constexpr double UiHeartbeatP95BudgetMs = 50.0;
    constexpr double UiDrainBatchP95BudgetMs = 33.0;
    constexpr double kTargetFloodRatePerSec = 20000.0;
    constexpr int kFloodDurationMs = 500;
    constexpr int kFloodTickMs = 5;
    constexpr int kEventsPerTick = 100; // 100 events / 5ms = 20,000 events/sec
    const auto preFloodStats = Arc::Core::diagnostics().stats();
    const std::uint64_t droppedBefore = preFloodStats.dropped;
    const std::uint64_t evictedProblemsBefore = preFloodStats.evictedProblems;
    if (consolePanel_ != nullptr)
        consolePanel_->startDrainRecording();

    std::atomic<bool> stopFlood{false};
    std::atomic<std::uint64_t> floodPublishedCount{0};
    std::thread floodWorker([&stopFlood, &floodPublishedCount]() {
        const auto startTime = std::chrono::steady_clock::now();
        const auto deadline = startTime + std::chrono::milliseconds(kFloodDurationMs);
        auto nextTick = startTime;
        int seq = 0;
        while (!stopFlood.load(std::memory_order_relaxed))
        {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline)
                break;
            for (int b = 0; b < kEventsPerTick; ++b)
            {
                Arc::Core::Diagnostic d;
                d.severity = Arc::Core::DiagnosticSeverity::Info;
                d.system = Arc::Core::DiagnosticSystem::Core;
                d.code = Arc::Core::DiagnosticCode::Message;
                d.fingerprint = static_cast<std::uint64_t>(seq + 1);
                d.message = "Diagnostics fixed-rate flood #" + std::to_string(seq++);
                Arc::Core::diagnostics().publish(std::move(d));
                floodPublishedCount.fetch_add(1, std::memory_order_relaxed);
            }
            nextTick += std::chrono::milliseconds(kFloodTickMs);
            if (nextTick < deadline)
                std::this_thread::sleep_until(nextTick);
            else
                break;
        }
    });

    std::vector<double> heartbeatRawMs;
    QElapsedTimer floodDuration;
    QElapsedTimer tickClock;
    floodDuration.start();
    tickClock.start();
    QEventLoop floodLoop;
    QTimer heartbeatTimer;
    heartbeatTimer.setTimerType(Qt::PreciseTimer);
    heartbeatTimer.setInterval(16);
    connect(&heartbeatTimer, &QTimer::timeout, &floodLoop, [&]() {
        heartbeatRawMs.push_back(static_cast<double>(tickClock.restart()));
        if (consolePanel_ != nullptr)
            consolePanel_->drainNow();
        if (floodDuration.elapsed() >= kFloodDurationMs)
        {
            heartbeatTimer.stop();
            floodLoop.quit();
        }
    });
    heartbeatTimer.start();
    floodLoop.exec(QEventLoop::ExcludeUserInputEvents);
    const double floodDurationMs = std::max(1.0, static_cast<double>(floodDuration.elapsed()));
    stopFlood.store(true, std::memory_order_relaxed);
    floodWorker.join();
    const std::uint64_t totalFloodPublished = floodPublishedCount.load(std::memory_order_relaxed);
    const double floodRatePerSec = static_cast<double>(totalFloodPublished) * 1000.0 / floodDurationMs;
    for (int tick = 0; tick < 8; ++tick)
    {
        if (consolePanel_ != nullptr)
            consolePanel_->drainNow();
        QApplication::processEvents(QEventLoop::AllEvents, 5);
    }

    std::vector<ConsolePanel::DrainRecord> allDrainRecords;
    if (consolePanel_ != nullptr)
        allDrainRecords = consolePanel_->stopDrainRecording();

    nlohmann::json drainSamples = nlohmann::json::array();
    std::vector<double> drainDurationsMs;
    drainDurationsMs.reserve(allDrainRecords.size());
    double maxDrainMs = 0.0;
    for (const auto& rec : allDrainRecords)
    {
        drainSamples.push_back({
            {"timestampMs", rec.timestampMs},
            {"count", rec.count},
            {"durationMs", rec.durationMs},
        });
        drainDurationsMs.push_back(rec.durationMs);
        maxDrainMs = std::max(maxDrainMs, rec.durationMs);
    }

    double heartbeatP95Ms = 0.0;
    double heartbeatMaxMs = 0.0;
    if (!heartbeatRawMs.empty())
    {
        std::vector<double> sortedHeartbeat = heartbeatRawMs;
        std::sort(sortedHeartbeat.begin(), sortedHeartbeat.end());
        heartbeatMaxMs = sortedHeartbeat.back();
        const std::size_t p95Idx = std::min(sortedHeartbeat.size() - 1, (sortedHeartbeat.size() * 95) / 100);
        heartbeatP95Ms = sortedHeartbeat[p95Idx];
    }
    double drainP95Ms = 0.0;
    if (!drainDurationsMs.empty())
    {
        std::vector<double> sortedDrain = drainDurationsMs;
        std::sort(sortedDrain.begin(), sortedDrain.end());
        const std::size_t p95Idx = std::min(sortedDrain.size() - 1, (sortedDrain.size() * 95) / 100);
        drainP95Ms = sortedDrain[p95Idx];
    }
    const bool uiResponseBudgetMet = !heartbeatRawMs.empty()
        && !drainDurationsMs.empty()
        && heartbeatP95Ms <= UiHeartbeatP95BudgetMs
        && drainP95Ms <= UiDrainBatchP95BudgetMs;
    auto* droppedLabel = findChild<QLabel*>("DiagnosticDroppedCount");
    const auto postFloodStats = Arc::Core::diagnostics().stats();
    const std::uint64_t evictedProblemsDelta = postFloodStats.evictedProblems - evictedProblemsBefore;
    const bool logFloodOk = droppedLabel != nullptr
        && !droppedLabel->text().isEmpty()
        && postFloodStats.dropped > droppedBefore
        && !heartbeatRawMs.empty()
        && !drainSamples.empty();

    // Save the populated sample scene path & snapshot before Step 3 mutates/clears the scene.
    const std::optional<std::filesystem::path> originalScenePath = editorServices_->scenePath();
    const std::string originalSceneSnapshot = Arc::Scene::SceneSerializer::serialize(editorServices_->editScene());

    // 3. ProblemsPanel filters + real entity / asset / source-line / graph-node navigation + stale interception
    auto* sevFilter = findChild<QComboBox*>("ProblemsSeverityFilter");
    auto* sysFilter = findChild<QComboBox*>("ProblemsSystemFilter");
    const bool problemsFiltersOk = problemsPanel_ != nullptr
        && sevFilter != nullptr
        && sysFilter != nullptr
        && sysFilter->count() == 10; // All + 9 DiagnosticSystem
    const bool resolutionOk = problemsFiltersOk && consolePanel_ && consolePanel_->verifyResolutionSmoke(*problemsPanel_);

    refreshEditorDiagnostics();
    const Arc::Scene::Entity testEntity = editorServices_->editScene().createEntity("DiagSmokeEntity");
    Arc::Core::Diagnostic entityDiag;
    entityDiag.scope = currentDiagnosticScope();
    entityDiag.system = Arc::Core::DiagnosticSystem::Scripting;
    entityDiag.severity = Arc::Core::DiagnosticSeverity::Error;
    entityDiag.code = Arc::Core::DiagnosticCode::ScriptFailed;
    entityDiag.location.entity = testEntity.id;
    entityDiag.message = "Smoke test entity diagnostic";
    Arc::Core::diagnostics().publish(entityDiag);
    if (problemsPanel_ != nullptr)
        problemsPanel_->refreshFromHub();

    Arc::Core::Diagnostic publishedEntityDiag = entityDiag;
    {
        Arc::Core::DiagnosticFilter f;
        f.system = Arc::Core::DiagnosticSystem::Scripting;
        f.minimum = Arc::Core::DiagnosticSeverity::Error;
        for (const auto& item : Arc::Core::diagnostics().problems(f))
        {
            if (item.location.entity == testEntity.id)
            {
                publishedEntityDiag = item;
                break;
            }
        }
    }
    navigateToDiagnostic(publishedEntityDiag);
    const bool entityNavOk = editorServices_->selectedEntity().has_value()
        && *editorServices_->selectedEntity() == testEntity;

    // Create a real Logic Graph asset inside project Assets/Scripts for real asset, source-line & graph-node navigation
    std::error_code fsEc;
    std::filesystem::create_directories(projectContext_.scriptsPath(), fsEc);
    const std::filesystem::path realGraphPath = projectContext_.scriptsPath() / "DiagSmokeGraph.lua";
    const auto compiledDefault = Arc::Scripting::compileLogicGraph(Arc::Scripting::defaultLogicGraph());
    bool realGraphPrepared = compiledDefault
        && Arc::Core::writeTextFileAtomic(realGraphPath, compiledDefault.source);
    if (realGraphPrepared)
    {
        scanAssets();
        if (assetImportQueue_)
            assetImportQueue_->waitIdle();
        processCompletedAssetImports();
        if (assetsPanel_)
            assetsPanel_->refresh();
    }
    const std::filesystem::path realGraphRel = realGraphPath.lexically_relative(projectContext_.assetsPath());
    const Arc::Assets::AssetRecord* graphRecord = assetRegistry_->find(realGraphRel);

    // Real asset navigation (verify selectedAssetId() directly without calling selectAsset() again!)
    bool assetNavOk = false;
    if (graphRecord != nullptr && assetsPanel_ != nullptr)
    {
        Arc::Core::Diagnostic assetDiag;
        assetDiag.scope = currentDiagnosticScope();
        assetDiag.system = Arc::Core::DiagnosticSystem::Assets;
        assetDiag.severity = Arc::Core::DiagnosticSeverity::Error;
        assetDiag.code = Arc::Core::DiagnosticCode::ResourceLoadFailed;
        assetDiag.location.asset = graphRecord->id;
        assetDiag.message = "Smoke test asset diagnostic";
        Arc::Core::diagnostics().publish(assetDiag);
        Arc::Core::DiagnosticFilter f;
        f.system = Arc::Core::DiagnosticSystem::Assets;
        for (const auto& item : Arc::Core::diagnostics().problems(f))
        {
            if (item.location.asset == graphRecord->id)
            {
                assetDiag = item;
                break;
            }
        }
        navigateToDiagnostic(assetDiag);
        assetNavOk = assetsPanel_->selectedAssetId().has_value()
            && *assetsPanel_->selectedAssetId() == graphRecord->id;
    }

    // Real source-line navigation (verify resolved path + line via hook)
    bool sourceNavOk = false;
    if (graphRecord != nullptr)
    {
        std::filesystem::path hookedPath;
        std::size_t hookedLine = 0;
        scriptSourceOpenHook_ = [&](const std::filesystem::path& p, std::size_t line) {
            hookedPath = p;
            hookedLine = line;
        };
        Arc::Core::Diagnostic srcDiag;
        srcDiag.scope = currentDiagnosticScope();
        srcDiag.system = Arc::Core::DiagnosticSystem::Scripting;
        srcDiag.severity = Arc::Core::DiagnosticSeverity::Error;
        srcDiag.code = Arc::Core::DiagnosticCode::ScriptFailed;
        srcDiag.location.asset = graphRecord->id;
        srcDiag.location.source = graphRecord->relativePath.generic_string();
        srcDiag.location.line = 1;
        srcDiag.message = "Smoke test source line diagnostic";
        Arc::Core::diagnostics().publish(srcDiag);
        Arc::Core::DiagnosticFilter f;
        f.system = Arc::Core::DiagnosticSystem::Scripting;
        for (const auto& item : Arc::Core::diagnostics().problems(f))
        {
            if (item.location.asset == graphRecord->id && item.location.line == 1)
            {
                srcDiag = item;
                break;
            }
        }
        navigateToDiagnostic(srcDiag);
        scriptSourceOpenHook_ = nullptr;
        sourceNavOk = hookedLine == 1 && !hookedPath.empty() && std::filesystem::equivalent(hookedPath, realGraphPath, fsEc);
    }

    // Real Logic Graph navigation through Problems -> canNavigate -> openLogicGraphEditor -> verify selected node -> resolve on save
    bool graphNodeSelectOk = false;
    if (graphRecord != nullptr)
    {
        Arc::Scripting::LogicGraphResult fakeCompileErr;
        fakeCompileErr.node = "start";
        fakeCompileErr.error = "Smoke compile error on start node";
        const auto graphDiag = Arc::Scripting::diagnosticRecord(
            fakeCompileErr, currentDiagnosticScope(), graphRecord->id, graphRecord->contentHash);
        Arc::Core::diagnostics().reconcile(currentDiagnosticScope(), Arc::Core::DiagnosticSystem::Graph, {graphDiag});
        if (problemsPanel_ != nullptr)
            problemsPanel_->refreshFromHub();

        Arc::Core::Diagnostic publishedGraphDiag = graphDiag;
        Arc::Core::DiagnosticFilter gf;
        gf.system = Arc::Core::DiagnosticSystem::Graph;
        for (const auto& item : Arc::Core::diagnostics().problems(gf))
        {
            if (item.location.graphNode == "start")
            {
                publishedGraphDiag = item;
                break;
            }
        }

        bool modalSelectedStart = false;
        QTimer::singleShot(150, this, [&]() {
            for (QWidget* w : QApplication::topLevelWidgets())
            {
                if (auto* dlg = dynamic_cast<LogicGraphDialog*>(w); dlg != nullptr && dlg->isVisible())
                {
                    modalSelectedStart = (dlg->selectedNodeId() == "start");
                    if (auto* saveBtn = dlg->findChild<QPushButton*>("LogicGraphSave"))
                        saveBtn->click();
                    dlg->accept();
                    break;
                }
            }
        });
        navigateToDiagnostic(publishedGraphDiag);
        const bool resolvedAfterSave = Arc::Core::diagnostics().problems(gf).empty();
        graphNodeSelectOk = modalSelectedStart && resolvedAfterSave;
    }

    // Clean up temporary smoke graph asset
    if (std::filesystem::exists(realGraphPath, fsEc))
    {
        std::filesystem::remove(realGraphPath, fsEc);
        std::filesystem::remove(realGraphPath.wstring() + L".meta", fsEc);
        scanAssets();
    }

    // Stale document interception after newScene()
    static_cast<void>(editorServices_->newScene());
    if (editorDiagnostics_)
        editorDiagnostics_->close();
    refreshEditorDiagnostics();
    navigateToDiagnostic(publishedEntityDiag);
    auto* problemsStatus = findChild<QLabel*>("ProblemsStatus");
    const bool staleInterceptOk = problemsStatus != nullptr && !problemsStatus->text().isEmpty();

    // Restore original populated sample scene before running 20 Play/Stop cycles (never run on an empty scene)
    std::optional<std::filesystem::path> restorePath = originalScenePath;
    if (!restorePath.has_value() || !std::filesystem::is_regular_file(*restorePath))
    {
        if (assetRegistry_)
        {
            if (const auto startup = projectContext_.definition().startupScene; startup.has_value())
            {
                if (const auto* startupAsset = assetRegistry_->find(*startup); startupAsset != nullptr)
                    restorePath = projectContext_.assetsPath() / startupAsset->relativePath;
            }
            if (!restorePath.has_value() || !std::filesystem::is_regular_file(*restorePath))
            {
                const auto scenes = assetRegistry_->findByType(Arc::Assets::AssetType::Scene);
                if (!scenes.empty() && scenes.front() != nullptr)
                    restorePath = projectContext_.assetsPath() / scenes.front()->relativePath;
            }
        }
    }
    bool sceneRestored = false;
    if (restorePath.has_value() && std::filesystem::is_regular_file(*restorePath))
    {
        sceneRestored = editorServices_->openScene(*restorePath);
    }
    else if (!originalSceneSnapshot.empty())
    {
        if (auto parsed = Arc::Scene::SceneSerializer::deserialize(originalSceneSnapshot); parsed && parsed.scene.has_value())
        {
            editorServices_->editScene() = std::move(*parsed.scene);
            sceneRestored = true;
        }
    }
    std::size_t sampleEntityCount = 0;
    bool sampleHasPrimaryCamera = false;
    bool sampleHasScript = false;
    bool sampleHasTextureOrModel = false;
    if (sceneRestored)
    {
        refreshSceneTextures();
        const auto& restoredScene = editorServices_->editScene();
        sampleEntityCount = restoredScene.entities().size();
        const auto isReadyScript = [this](const Arc::Core::Uuid id) -> bool {
            if (!id.isValid() || !assetRegistry_)
                return false;
            const auto* rec = assetRegistry_->find(id);
            return rec != nullptr
                && rec->type == Arc::Assets::AssetType::Script
                && rec->status == Arc::Assets::AssetImportStatus::Ready;
        };
        const auto checkResidentTextureOrModel = [&]() -> bool {
            if (!renderContext_)
                return false;
            for (const auto e : restoredScene.entities())
            {
                if (restoredScene.hasComponent<Arc::Scene::SpriteComponent>(e))
                {
                    const auto& sp = restoredScene.getComponent<Arc::Scene::SpriteComponent>(e);
                    if (sp.textureAsset.isValid() && renderContext_->hasAssetTexture(sp.textureAsset))
                        return true;
                }
                if (restoredScene.hasComponent<Arc::Scene::MeshRendererComponent>(e))
                {
                    const auto& mr = restoredScene.getComponent<Arc::Scene::MeshRendererComponent>(e);
                    if (mr.meshAsset.isValid())
                    {
                        const auto* owner = assetRegistry_
                            ? Arc::Assets::modelResourceOwner(*assetRegistry_, mr.meshAsset)
                            : nullptr;
                        if (owner != nullptr
                            && renderContext_->hasAssetModel(owner->id)
                            && renderContext_->meshBounds(mr.meshAsset).has_value())
                        {
                            return true;
                        }
                    }
                }
            }
            return false;
        };
        for (const auto e : restoredScene.entities())
        {
            if (restoredScene.hasComponent<Arc::Scene::CameraComponent>(e)
                && restoredScene.getComponent<Arc::Scene::CameraComponent>(e).primary)
            {
                sampleHasPrimaryCamera = true;
            }
            if (restoredScene.hasComponent<Arc::Scene::ScriptComponent>(e))
            {
                const auto& sc = restoredScene.getComponent<Arc::Scene::ScriptComponent>(e);
                if (isReadyScript(sc.scriptAsset))
                    sampleHasScript = true;
                for (const auto& extra : sc.additional)
                {
                    if (isReadyScript(extra.scriptAsset))
                        sampleHasScript = true;
                }
            }
        }
        QElapsedTimer residencyTimer;
        residencyTimer.start();
        while (residencyTimer.elapsed() < 3000)
        {
            processCompletedAssetImports();
            refreshSceneTextures();
            if (checkResidentTextureOrModel())
            {
                sampleHasTextureOrModel = true;
                break;
            }
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 15);
        }
        if (!sampleHasTextureOrModel)
        {
            processCompletedAssetImports();
            refreshSceneTextures();
            sampleHasTextureOrModel = checkResidentTextureOrModel();
        }
    }
    const bool sampleSceneRestoredOk = sceneRestored
        && sampleEntityCount > 0
        && sampleHasPrimaryCamera
        && sampleHasScript
        && sampleHasTextureOrModel;

    // 4. Diagnostic bundle preview & non-overwrite export
    const std::string preview = Arc::Core::diagnostics().bundlePreview();
    std::error_code bundleDirEc;
    std::filesystem::create_directories(report.parent_path(), bundleDirEc);
    const std::filesystem::path bundleDest =
        report.parent_path() / ("diag-smoke-bundle-" + Arc::Core::Uuid::generate().toString().substr(0, 8) + ".json");
    std::string bundleError;
    const bool bundleExportOk = !preview.empty()
        && Arc::Core::diagnostics().exportBundle(bundleDest, bundleError)
        && std::filesystem::is_regular_file(bundleDest);

    // 5. Warmup + 20 consecutive real Game-viewport runtime-presented Play/Pause/Step/Stop cycles + settled 110% WorkingSet check
    if (workspaceTabs_ != nullptr && gameViewport_ != nullptr)
    {
        workspaceTabs_->setCurrentWidget(gameViewport_);
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 30);
    }
    const bool rendererPrereqOk = renderContext_ != nullptr
        && renderContext_->isInitialized()
        && gameViewport_ != nullptr
        && gameViewport_->isVisible()
        && gameViewport_->isRendererReady()
        && gameViewport_->viewportId() != Arc::Rendering::invalidViewportId;
    const Arc::Rendering::ViewportId gameVpId =
        rendererPrereqOk ? gameViewport_->viewportId() : Arc::Rendering::invalidViewportId;

    auto receiptStatusName = [](const Arc::Rendering::GameViewRenderStatus s) -> const char* {
        using S = Arc::Rendering::GameViewRenderStatus;
        switch (s)
        {
        case S::NotInitialized: return "NotInitialized";
        case S::InvalidViewport: return "InvalidViewport";
        case S::ViewportUnavailable: return "ViewportUnavailable";
        case S::MissingPrimaryCamera: return "MissingPrimaryCamera";
        case S::SceneSynchronizationFailed: return "SceneSynchronizationFailed";
        case S::RenderFailed: return "RenderFailed";
        case S::Processed: return "Processed";
        }
        return "Unknown";
    };

    auto waitForPresentedFrame = [this, rendererPrereqOk]() -> bool {
        if (!rendererPrereqOk)
            return false;
        const std::uint64_t before = renderContext_->presentedFrameCount();
        QElapsedTimer waitTimer;
        waitTimer.start();
        while (renderContext_->presentedFrameCount() <= before && waitTimer.elapsed() < 1500)
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 8);
        return renderContext_->presentedFrameCount() > before;
    };
    Arc::Rendering::GameViewRenderReceipt lastObservedReceipt{};
    auto waitForGameRuntimeFrame = [this, rendererPrereqOk, gameVpId, &lastObservedReceipt](const std::uint64_t expectedGen) -> bool {
        if (!rendererPrereqOk)
            return false;
        const std::uint64_t before = renderContext_->gameViewportRuntimeStats(gameVpId).processedFrames;
        QElapsedTimer waitTimer;
        waitTimer.start();
        while (waitTimer.elapsed() < 1500)
        {
            const auto stats = renderContext_->gameViewportRuntimeStats(gameVpId);
            lastObservedReceipt = stats.lastReceipt;
            if (stats.processedFrames > before
                && stats.lastRuntimeGeneration == expectedGen
                && stats.lastReceipt.processed()
                && stats.lastReceipt.viewport == gameVpId)
            {
                return true;
            }
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 8);
        }
        const auto finalStats = renderContext_->gameViewportRuntimeStats(gameVpId);
        lastObservedReceipt = finalStats.lastReceipt;
        return finalStats.processedFrames > before
            && finalStats.lastRuntimeGeneration == expectedGen
            && finalStats.lastReceipt.processed()
            && finalStats.lastReceipt.viewport == gameVpId;
    };
    struct SettledMemorySample final
    {
        bool ok = false;
        std::uint64_t workingSet = 0;
        std::uint64_t peakWorkingSet = 0;
    };
    constexpr int kSettleMs = 300;
    auto sampleSettledWorkingSet = [](const int settleMs) -> SettledMemorySample {
        QElapsedTimer settleTimer;
        settleTimer.start();
        while (settleTimer.elapsed() < settleMs)
            QApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
        SettledMemorySample sample{};
#ifdef _WIN32
        PROCESS_MEMORY_COUNTERS pmc{};
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        {
            sample.workingSet = static_cast<std::uint64_t>(pmc.WorkingSetSize);
            sample.peakWorkingSet = static_cast<std::uint64_t>(pmc.PeakWorkingSetSize);
            sample.ok = sample.workingSet > 0;
        }
#endif
        return sample;
    };

    // Warmup cycle before settled baseline memory sample
    bool warmupOk = false;
    if (rendererPrereqOk && editorServices_->enterPlayMode())
    {
        const auto warmupGen = static_cast<std::uint64_t>(editorServices_->runtimeSceneGeneration());
        const bool warmupFrame = waitForGameRuntimeFrame(warmupGen);
        const bool warmupPause = editorServices_->pausePlayMode();
        const bool warmupStep = editorServices_->stepPlayMode();
        const bool warmupStop = editorServices_->stopPlayMode();
        const bool warmupStopFrame = waitForPresentedFrame();
        warmupOk = warmupFrame && warmupPause && warmupStep && warmupStop && warmupStopFrame;
    }

    const SettledMemorySample beforeSample = sampleSettledWorkingSet(kSettleMs);
    const std::uint64_t workingSetBefore = beforeSample.workingSet;

    bool playStopCyclesOk = rendererPrereqOk && warmupOk;
    int presentedCycles = 0;
    int gameRuntimeRenderedCycles = 0;
    for (int cycle = 0; cycle < 20 && playStopCyclesOk; ++cycle)
    {
        if (!editorServices_->enterPlayMode())
        {
            playStopCyclesOk = false;
            break;
        }
        const auto expectedGen = static_cast<std::uint64_t>(editorServices_->runtimeSceneGeneration());
        const bool runtimeGameFrame = waitForGameRuntimeFrame(expectedGen);
        if (!editorServices_->pausePlayMode() || !editorServices_->stepPlayMode())
        {
            playStopCyclesOk = false;
            break;
        }
        if (!editorServices_->stopPlayMode())
        {
            playStopCyclesOk = false;
            break;
        }
        const bool stopFrame = waitForPresentedFrame();
        if (runtimeGameFrame)
            ++gameRuntimeRenderedCycles;
        if (runtimeGameFrame && stopFrame)
            ++presentedCycles;
    }

    const SettledMemorySample afterSample = sampleSettledWorkingSet(kSettleMs);
    const std::uint64_t workingSetAfter = afterSample.workingSet;
    const std::uint64_t peakWorkingSet = afterSample.peakWorkingSet;
    const bool workingSetSampleOk = beforeSample.ok && beforeSample.workingSet > 0
        && afterSample.ok && afterSample.workingSet > 0;
    const std::int64_t workingSetDelta =
        static_cast<std::int64_t>(workingSetAfter) - static_cast<std::int64_t>(workingSetBefore);
    const double workingSetRatio = workingSetSampleOk
        ? static_cast<double>(workingSetAfter) / static_cast<double>(workingSetBefore)
        : 0.0;
    const bool workingSetWithin110Pct = workingSetSampleOk
        && workingSetAfter * 100ULL <= workingSetBefore * 110ULL;

    const bool functionalPassed = templateSelectorOk
        && logFloodOk
        && problemsFiltersOk
        && resolutionOk
        && entityNavOk
        && assetNavOk
        && sourceNavOk
        && graphNodeSelectOk
        && staleInterceptOk
        && sampleSceneRestoredOk
        && bundleExportOk
        && rendererPrereqOk
        && warmupOk
        && playStopCyclesOk
        && presentedCycles == 20
        && gameRuntimeRenderedCycles == 20;
    const bool performancePassed = uiResponseBudgetMet && workingSetWithin110Pct;
    const bool passed = functionalPassed && performancePassed;

    const nlohmann::json result{
        {"version", 1},
        {"passed", passed},
        {"functionalPassed", functionalPassed},
        {"performancePassed", performancePassed},
        {"templateSelectorOk", templateSelectorOk},
        {"logFloodOk", logFloodOk},
        {"droppedDelta", postFloodStats.dropped - droppedBefore},
        {"evictedProblemsDelta", evictedProblemsDelta},
        {"floodTargetRatePerSec", kTargetFloodRatePerSec},
        {"floodPublishedCount", totalFloodPublished},
        {"floodDurationMs", floodDurationMs},
        {"floodRatePerSec", floodRatePerSec},
        {"heartbeatSamples", heartbeatRawMs.size()},
        {"heartbeatRawMs", heartbeatRawMs},
        {"heartbeatP95Ms", heartbeatP95Ms},
        {"heartbeatMaxMs", heartbeatMaxMs},
        {"drainSamples", drainSamples},
        {"drainP95Ms", drainP95Ms},
        {"maxDrainMs", maxDrainMs},
        {"uiResponseBudget", {
            {"heartbeatP95BudgetMs", UiHeartbeatP95BudgetMs},
            {"drainBatchP95BudgetMs", UiDrainBatchP95BudgetMs},
            {"independentOfCore8ms", true},
        }},
        {"uiResponseBudgetMet", uiResponseBudgetMet},
        {"problemsFiltersOk", problemsFiltersOk},
        {"resolutionOk", resolutionOk},
        {"entityNavOk", entityNavOk},
        {"assetNavOk", assetNavOk},
        {"sourceNavOk", sourceNavOk},
        {"graphNodeSelectOk", graphNodeSelectOk},
        {"staleInterceptOk", staleInterceptOk},
        {"sampleSceneRestoredOk", sampleSceneRestoredOk},
        {"sampleEntityCount", sampleEntityCount},
        {"sampleHasPrimaryCamera", sampleHasPrimaryCamera},
        {"sampleHasScript", sampleHasScript},
        {"sampleHasTextureOrModel", sampleHasTextureOrModel},
        {"bundleExportOk", bundleExportOk},
        {"rendererPrereqOk", rendererPrereqOk},
        {"warmupOk", warmupOk},
        {"gameViewportId", static_cast<int>(gameVpId)},
        {"lastGameViewReceiptStatus", receiptStatusName(lastObservedReceipt.status)},
        {"lastGameViewCameraEntity", lastObservedReceipt.cameraEntity.toString()},
        {"playStopCyclesOk", playStopCyclesOk},
        {"presentedCycles", presentedCycles},
        {"gameRuntimeRenderedCycles", gameRuntimeRenderedCycles},
        {"settleMs", kSettleMs},
        {"workingSetSampleOk", workingSetSampleOk},
        {"workingSetBeforeBytes", workingSetBefore},
        {"workingSetAfterBytes", workingSetAfter},
        {"peakWorkingSetBytes", peakWorkingSet},
        {"workingSetDeltaBytes", workingSetDelta},
        {"workingSetRatio", workingSetRatio},
        {"workingSetWithin110Pct", workingSetWithin110Pct},
    };
    const bool written = Arc::Core::writeTextFileAtomic(report, result.dump(2));
    QApplication::exit(passed && written ? 0 : 3);
}

void MainWindow::refreshHistoryActions()
{
    const auto& history = editorServices_->commandHistory();
    undoAction_->setEnabled(editorServices_->isEditing() && history.canUndo()
        && !history.hasActiveTransaction());
    redoAction_->setEnabled(editorServices_->isEditing() && history.canRedo()
        && !history.hasActiveTransaction());

    undoAction_->setText(history.undoLabel().has_value()
        ? QString(Arc::Editor::I18n::translate("Undo %1")).arg(QString::fromUtf8(history.undoLabel()->data(),
              static_cast<qsizetype>(history.undoLabel()->size())))
        : QString(Arc::Editor::I18n::translate("Undo")));
    redoAction_->setText(history.redoLabel().has_value()
        ? QString(Arc::Editor::I18n::translate("Redo %1")).arg(QString::fromUtf8(history.redoLabel()->data(),
              static_cast<qsizetype>(history.redoLabel()->size())))
        : QString(Arc::Editor::I18n::translate("Redo")));
}
