#pragma once
#include <Arc/Animation/JointTransformSpace.h>
#include <Arc/Animation/Skeleton.h>
#include <Arc/Assets/AssetScanner.h>

#include <Arc/Project/ProjectContext.h>

#include <QMainWindow>
#include <QPoint>
#include <QPointer>
#include <QSize>

#include <filesystem>
#include <memory>
#include <optional>
#include <unordered_set>
#include <unordered_map>
#include <QElapsedTimer>

namespace Arc::Core
{
struct Diagnostic;
struct DiagnosticScope;
}
namespace Arc::Editor
{
class CustomTitleBar;
class EditorDiagnostics;
class EditorServices;
class FrameProfilerPanel;
class ViewportWorkspace;
}

namespace Arc::Assets
{
class AssetImportQueue;
class AssetRegistry;
struct ModelAsset;
}
namespace Arc::Scene
{
class Scene;
struct Entity;
}

class BgfxViewport;
class AssetsPanel;
class AssistantPanel;
class AssetThumbnailService;
class ConsolePanel;
class DockTitleBar;
class EditorRenderContext;
class HierarchyPanel;
class InspectorPanel;
class LevelBuilderPanel;
class ProblemsPanel;
class QAction;
class QActionGroup;
class QChildEvent;
class QDialog;
class QLabel;
class QMenu;
class QDockWidget;
class QFileSystemWatcher;
class QTabBar;
class QTabWidget;
class QToolBar;
class QCloseEvent;
class QShowEvent;
class QTimer;

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(
        Arc::Project::ProjectContext projectContext,
        bool restoreSession = true,
        QWidget* parent = nullptr);
    ~MainWindow() override;

    void startViewportSmokeTest();
    void startAssetLoadSmokeTest();
    void startAssistantSmokeTest(const std::filesystem::path& report);
    void startLevelSmokeTest(const std::filesystem::path& report);
    void startDiagnosticsUiSmokeTest(const std::filesystem::path& report);
    void startSceneGridSmokeTest(const std::filesystem::path& report);

protected:
    bool eventFilter(QObject* watched,QEvent* event) override;
    void childEvent(QChildEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    void updateViewportStatus(QSize logicalSize, QSize pixelSize, qreal scaleFactor);
    void updateFocusStatus(bool focused);
    void refreshStatusText();
    void refreshDockTitleBars();
    void setAssistantVisible(bool visible);
    void showRegularDock(QDockWidget* dock, Qt::DockWidgetArea defaultArea, int defaultSize);
    void refreshHistoryActions();
    void refreshPlaybackActions();
    void refreshDocumentUi();
    [[nodiscard]] bool maybeSaveDocument();
    [[nodiscard]] bool saveDocument(bool saveAs);
    void createNewScene();
    void saveSelectionAsPrefab();
    void exportWindowsGame();
    void openScene();
    void switchProject();
    void createNewProject();
    void openProjectAt(const std::filesystem::path& projectFile);
    void closeProject();
    void rebuildRecentProjectsMenu();
    void openEditorSettings();
    void applyAutosaveInterval(int seconds);
    void selectLanguagePreference(const QString& language);
    void refreshEditorDiagnostics();
    void navigateToDiagnostic(const Arc::Core::Diagnostic& diagnostic);
    void openLogicGraphEditor(const std::filesystem::path& path, const std::string& focusNodeId = {});
    [[nodiscard]] Arc::Core::DiagnosticScope currentDiagnosticScope() const;
    [[nodiscard]] bool openSceneAt(const std::filesystem::path& path);
    void offerRecovery();
    void restoreLastScene();
    void rememberScenePath(const std::filesystem::path& path);
    void initializeAssetDatabase();
    void scanAssets();
    void rebuildAssetCache();
    void processCompletedAssetImports();
    void refreshSceneTextures();
    void setupLighting();
    bool syncLighting();
    bool prepareMaterials(const Arc::Scene::Scene* runtime, std::string& error);
    bool uploadSceneTexture(Arc::Core::Uuid, std::string&);
    std::unordered_set<Arc::Core::Uuid> materialTextures_;
    std::size_t materialEpoch_ = 0, materialGeneration_ = 0, materialRuntime_ = 0;
    bool materialsDirty_ = true, materialsReady_ = false;
    std::string materialError_;
    void setupMaterialDocuments();
    void openSceneSettings();
    void syncSceneSettings(bool assetsChanged = false);
    QPointer<QWidget> sceneSettingsPage_;
    bool confirmDocumentDrafts(QWidget* only = nullptr);
    void refreshMaterialDocuments();
    void openMaterial(Arc::Core::Uuid id);
    std::unordered_map<Arc::Core::Uuid,QPointer<QWidget>> materialTabs_;
    bool runLightingSmoke();
    [[nodiscard]] QByteArray captureEntityClipboard();
    void copySelectedEntity();
    void pasteEntityClipboard(const QByteArray& data);
    void reportTextureDecodeFailure(Arc::Core::Uuid id,const std::string& hash,std::string message);
    void saveAssetDatabase();
    void scheduleAssetRescan();
    void setAssetScanPaused(bool paused);
    void openModelCollisionDialog(Arc::Scene::Entity entity);
    void openFlipbookEditor(Arc::Core::Uuid assetId);
    void openAnimationGraphEditor(Arc::Core::Uuid assetId);
    void openSpriteAtlasEditor(Arc::Core::Uuid textureId);
    void openSpriteSlicePicker(Arc::Scene::Entity entity, Arc::Core::Uuid textureId, glm::vec4 currentUv);
    void openSkeletonPreview(Arc::Core::Uuid resourceId, std::optional<Arc::Core::Uuid> preferredEntityId = std::nullopt);
    [[nodiscard]] std::shared_ptr<const Arc::Assets::ModelAsset> cachedModelSnapshotForResource(Arc::Core::Uuid resourceId);
    void clearModelSnapshotCache();
    void toggleCharacterSkeletonInViewport(Arc::Scene::Entity owner, bool visible);
    void setupSkeletonInspectorBridge();
    void clearInlineCharacterPoses();
    void onViewportPreviewJointSelected(Arc::Core::Uuid owner, Arc::Core::Uuid skeleton, std::uint32_t node);
    void onViewportPreviewJointDrag(Arc::Core::Uuid owner, Arc::Core::Uuid skeleton, std::uint32_t node, int tool, int axis, float amount, bool beginDrag);
    void onViewportPreviewJointDragEnd(Arc::Core::Uuid owner, Arc::Core::Uuid skeleton, std::uint32_t node, bool commit);
    void clearFlipbookTextureCache();
    bool runAssetImportUiSmokeTest();
    bool runModelCollisionUiSmokeTest();
    bool runCompoundCollisionUiSmokeTest();
    bool runFlipbookUiSmokeTest();
    bool runAnimationGraphUiSmokeTest();
    bool runSkinningUiSmokeTest();
    bool runPlatformColliderUiSmokeTest();
    bool runFrameProfilerUiSmokeTest();
    void refreshAssetWatchPaths();
    void queueScriptReload(const std::filesystem::path& changedPath);
    void reloadPendingScripts();
    void publishScriptDiagnostics();
    [[nodiscard]] bool setStartupScene(std::optional<Arc::Core::Uuid> scene);
    void saveProjectViewportState();
    void restoreProjectViewportState();
    void shutdownProject();
    [[nodiscard]] static std::string editorReplayConfiguration();
    void recordReplay();
    void openReplay();
    void saveLastReplay();
    void refreshReplayUi();
    void setupProfilerDock(Qt::DockWidgetAreas allowedDockAreas);
    void notifyProfilerContextChanged(bool clearRender);
    void refreshProfilerPanel();
    void shutdownProfilerPanel();

    Arc::Project::ProjectContext projectContext_;
    std::unique_ptr<Arc::Editor::EditorServices> editorServices_;
    std::unique_ptr<Arc::Editor::EditorDiagnostics> editorDiagnostics_;
    std::unique_ptr<Arc::Assets::AssetRegistry> assetRegistry_;
    std::unique_ptr<Arc::Assets::AssetImportQueue> assetImportQueue_;
    Arc::Assets::AssetImportTracker assetImportTracker_;
    std::unique_ptr<AssetThumbnailService> assetThumbnailService_;
    std::shared_ptr<EditorRenderContext> renderContext_;
    Arc::Editor::CustomTitleBar* customTitleBar_ = nullptr;
    Arc::Editor::ViewportWorkspace* viewportWorkspace_ = nullptr;
    QToolBar* activityBar_ = nullptr;
    QTabWidget* workspaceTabs_ = nullptr;
    BgfxViewport* viewport_ = nullptr;
    BgfxViewport* gameViewport_ = nullptr;
    QDockWidget* hierarchyDock_ = nullptr;
    HierarchyPanel* hierarchyPanel_ = nullptr;
    QDockWidget* inspectorDock_ = nullptr;
    InspectorPanel* inspectorPanel_ = nullptr;
    QDockWidget* levelDock_ = nullptr;
    LevelBuilderPanel* levelBuilderPanel_ = nullptr;
    QDockWidget* assetsDock_ = nullptr;
    AssetsPanel* assetsPanel_ = nullptr;
    QDockWidget* assistantDock_ = nullptr;
    AssistantPanel* assistantPanel_ = nullptr;
    QDockWidget* consoleDock_ = nullptr;
    ConsolePanel* consolePanel_ = nullptr;
    QDockWidget* problemsDock_ = nullptr;
    ProblemsPanel* problemsPanel_ = nullptr;
    QDockWidget* profilerDock_ = nullptr;
    Arc::Editor::FrameProfilerPanel* profilerPanel_ = nullptr;
    QLabel* statusModeBadge_ = nullptr;
    QLabel* statusDocLabel_ = nullptr;
    QLabel* statusSelectionLabel_ = nullptr;
    QLabel* statusImportLabel_ = nullptr;
    QLabel* replayStatusBadge_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPointer<QTabBar> dockTabBarPressed_;
    int dockTabPressedIndex_ = -1;
    QPoint dockTabPressGlobal_;
    QPointer<DockTitleBar> dockTabDragTitleBar_;
    bool nativeFrameInitialized_ = false;
    QAction* undoAction_ = nullptr;
    QAction* redoAction_ = nullptr;
    QAction* newAction_ = nullptr;
    QAction* openAction_ = nullptr;
    QAction* saveAction_ = nullptr;
    QAction* saveAsAction_ = nullptr;
    QToolBar* playbackToolBar_ = nullptr;
    QToolButton* replayMenuButton_ = nullptr;
    QAction* replayRecordAction_ = nullptr;
    QAction* replayOpenAction_ = nullptr;
    QAction* replaySaveAction_ = nullptr;
    bool replayDivergenceLogged_ = false;
    QAction* playAction_ = nullptr;
    QAction* pauseAction_ = nullptr;
    QAction* stepAction_ = nullptr;
    QAction* stopAction_ = nullptr;
    QAction* clearStartupSceneAction_ = nullptr;
    QAction* exportWindowsAction_ = nullptr;
    QMenu* recentProjectsMenu_ = nullptr;
    QActionGroup* languageActionGroup_ = nullptr;
    QTimer* autosaveTimer_ = nullptr;
    QTimer* diagnosticsRefreshTimer_ = nullptr;
    QTimer* assetImportTimer_ = nullptr;
    QFileSystemWatcher* assetWatcher_ = nullptr;
    QTimer* assetRescanTimer_ = nullptr;
    QSize logicalSize_;
    QSize pixelSize_;
    QSize gameLogicalSize_;
    QSize gamePixelSize_;
    qreal scaleFactor_ = 1.0;
    qreal gameScaleFactor_ = 1.0;
    bool focused_ = false;
    bool gameFocused_ = false;
    bool rendererReady_ = false;
    bool gameRendererReady_ = false;
    bool projectSwitchApproved_ = false;
    bool projectClosing_ = false;
    bool assetScanPaused_ = false;
    bool deferredAssetRescan_ = false;
    bool restoreSession_ = true;
    std::unordered_set<Arc::Core::Uuid> pendingScriptReloads_;
    std::size_t publishedScriptDiagnostics_ = 0;
    struct FlipbookTextureCacheEntry
    {
        std::string contentHash;
        std::vector<Arc::Core::Uuid> frameTextures;
    };
    std::unordered_set<Arc::Core::Uuid> neededSceneTextures_;
    std::unordered_map<Arc::Core::Uuid,std::string> residentSceneTextures_, pendingSceneTextures_;
    std::unordered_map<Arc::Core::Uuid, FlipbookTextureCacheEntry> flipbookTextureCache_;
    QElapsedTimer assetRefreshClock_;
    bool assetUiDirty_ = false;
    bool restoringViewportState_ = false;
    struct ModelSnapshotCacheEntry
    {
        std::string contentHash;
        std::shared_ptr<const Arc::Assets::ModelAsset> model;
    };
    std::unordered_map<Arc::Core::Uuid, ModelSnapshotCacheEntry> modelSnapshotCache_;
    std::unordered_set<Arc::Core::Uuid> pendingModelSnapshots_;
    struct InlineCharacterPoseEntry
    {
        std::shared_ptr<Arc::Animation::JointPoseHistory> history;
        std::shared_ptr<Arc::Animation::SkeletonPose> pose;
        std::shared_ptr<const Arc::Assets::ModelAsset> model;
        std::uint64_t skeletonRevision = 0;
        bool showInViewport = false;
        std::optional<std::uint32_t> selectedNode;
    };
    std::unordered_map<std::string, InlineCharacterPoseEntry> inlineCharacterPoses_;
    Arc::Core::Uuid inlinePosesDocId_;
    std::size_t inlinePosesDocGen_ = 0;
    Arc::Animation::JointTransform viewportJointDragBefore_{};
    Arc::Animation::JointTransform viewportJointDragLast_{};
    int viewportJointDragTool_ = 0;
    bool viewportJointDragMoved_ = false;
    bool viewportJointDragBaseValid_ = false;
    QPointer<QWidget> flipbookEditorDialog_;
    Arc::Core::Uuid flipbookEditorAssetId_;
    QPointer<QWidget> animationGraphEditorTab_;
    Arc::Core::Uuid animationGraphEditorAssetId_;
    bool spriteAtlasDialogOpen_ = false;
    QPointer<QDialog> skeletonPreviewDialog_;
    std::function<void(const std::filesystem::path&, std::size_t)> scriptSourceOpenHook_;
};
