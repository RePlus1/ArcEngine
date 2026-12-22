#pragma once
#include <Arc/Scripting/ScriptComponents.h>
#include <Arc/Editor/SelectionService.h>
#include <Arc/Physics/PhysicsTypes.h>

#include <Arc/Editor/EditorCommand.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scene/Prefab.h>
#include <Arc/Scripting/ScriptEngine.h>
#include <Arc/Runtime/InputState.h>
#include <Arc/Runtime/ReplayTape.h>
#include <Arc/Core/FrameProfiler.h>

#include <cstddef>
#include <functional>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

namespace Arc::Assets
{
class AssetRegistry;
}

namespace Arc::Project
{
class ProjectContext;
}

namespace Arc::Scripting
{
class ProjectScriptRuntime;
}

namespace Arc::Editor
{
enum class EditorMode
{
    Edit,
    Play,
    Pause
};

enum class ReplaySessionKind { None, Recording, Replaying };

class EditorServices final
{
public:
    using ListenerId = std::size_t;
    using ModeListener = std::function<void(EditorMode)>;
    using SceneListener = std::function<void(const Scene::Scene&)>;
    using SelectionListener = std::function<void(std::optional<Scene::Entity>)>;
    using HistoryListener = std::function<void(const CommandHistory&)>;
    using DocumentListener = std::function<void()>;

    explicit EditorServices(Scene::Scene editScene = Scene::Scene{});
    ~EditorServices();

    EditorServices(const EditorServices&) = delete;
    EditorServices& operator=(const EditorServices&) = delete;

    [[nodiscard]] bool configureProjectScripting(
        const Project::ProjectContext& project,
        const Assets::AssetRegistry& assets,
        Scripting::AnimationGraphInitializer initializeGraphs = {});

    [[nodiscard]] EditorMode mode() const noexcept { return mode_; }
    [[nodiscard]] bool isEditing() const noexcept { return mode_ == EditorMode::Edit; }
    [[nodiscard]] bool isPlaying() const noexcept { return mode_ == EditorMode::Play; }
    [[nodiscard]] bool isPaused() const noexcept { return mode_ == EditorMode::Pause; }
    [[nodiscard]] bool isRunning() const noexcept { return !isEditing(); }

    [[nodiscard]] const Scene::Scene& editScene() const noexcept { return editScene_; }
    [[nodiscard]] Scene::Scene& editScene() noexcept { return editScene_; }
    [[nodiscard]] const Scene::Scene* runtimeScene() const noexcept;
    [[nodiscard]] Scene::Scene* runtimeScene() noexcept;
    [[nodiscard]] std::size_t runtimeFrame() const noexcept { return runtimeFrame_; }
    [[nodiscard]] Core::FrameProfiler& runtimeFrameProfiler() noexcept { return runtimeFrameProfiler_; }
    [[nodiscard]] const Core::FrameProfiler& runtimeFrameProfiler() const noexcept { return runtimeFrameProfiler_; }
    [[nodiscard]] bool replaceEditScene(Scene::Scene scene);
    [[nodiscard]] std::size_t documentGeneration() const noexcept { return documentGeneration_; }
    [[nodiscard]] Core::Uuid documentId() const noexcept { return documentId_; }
    [[nodiscard]] std::size_t editEpoch() const noexcept { return editEpoch_; }
    [[nodiscard]] const Project::ProjectContext* projectContext() const noexcept { return scriptProject_; }
    [[nodiscard]] const Assets::AssetRegistry* projectAssets() const noexcept { return scriptAssets_; }

    [[nodiscard]] const std::optional<std::filesystem::path>& scenePath() const noexcept
    {
        return scenePath_;
    }
    [[nodiscard]] bool isDirty() const noexcept { return dirty_; }
    [[nodiscard]] bool newScene(std::string name = "Untitled");
    [[nodiscard]] bool openScene(
        const std::filesystem::path& path,
        std::string* errorMessage = nullptr);
    [[nodiscard]] bool saveScene(std::string* errorMessage = nullptr);
    [[nodiscard]] bool saveSceneAs(
        const std::filesystem::path& path,
        std::string* errorMessage = nullptr);
    void setRecoveryPath(std::filesystem::path path);
    [[nodiscard]] const std::filesystem::path& recoveryPath() const noexcept
    {
        return recoveryPath_;
    }
    [[nodiscard]] bool hasRecovery() const;
    [[nodiscard]] bool writeRecovery(std::string* errorMessage = nullptr) const;
    [[nodiscard]] bool recoverScene(std::string* errorMessage = nullptr);
    void discardRecovery() const;

    [[nodiscard]] bool executeCommand(std::unique_ptr<IEditorCommand> command);
    [[nodiscard]] bool undo();
    [[nodiscard]] bool redo();
    [[nodiscard]] bool beginTransaction(std::string label);
    [[nodiscard]] bool commitTransaction();
    [[nodiscard]] bool cancelTransaction();
    [[nodiscard]] const CommandHistory& commandHistory() const noexcept { return commandHistory_; }

    [[nodiscard]] std::optional<Scene::Entity> selectedEntity() const noexcept;
    [[nodiscard]] bool selectEntity(std::optional<Scene::Entity> entity);
    [[nodiscard]] bool selectEntities(std::vector<Scene::Entity> entities);
    [[nodiscard]] const std::vector<Scene::Entity>& selectedEntities() const { return selection_.entities(); }
    void validateSelection();

    [[nodiscard]] bool enterPlayMode();
    [[nodiscard]] bool enterRecordReplayMode(std::uint64_t seed, std::string configuration, std::string* error = nullptr);
    [[nodiscard]] bool enterReplayMode(Runtime::ReplayTape tape, std::string_view configuration, std::string* error = nullptr);
    [[nodiscard]] ReplaySessionKind replaySessionKind() const noexcept { return replaySessionKind_; }
    // Reacquire after a tick or mode change. The last recording survives Stop.
    [[nodiscard]] const Runtime::ReplayTape* recordedReplay() const noexcept;
    [[nodiscard]] std::optional<Runtime::ReplayStep> lastReplayStep() const noexcept;
    [[nodiscard]] Physics::MeshProvider physicsMeshProvider() const;
    [[nodiscard]] std::vector<Physics::DebugLine> physicsDebugLines() const;
    [[nodiscard]] bool pausePlayMode();
    [[nodiscard]] bool resumePlayMode();
    [[nodiscard]] bool stepPlayMode();
    [[nodiscard]] bool stopPlayMode();
    [[nodiscard]] bool tickRuntime(double frameDeltaSeconds = 1.0 / 60.0);
    void handleGameInput(const Runtime::Event& event);
    [[nodiscard]] bool reloadProjectScript(
        Core::Uuid scriptAsset,
        Core::Uuid projectSession);
    [[nodiscard]] const std::vector<Scripting::ScriptDiagnostic>&
        scriptDiagnostics() const noexcept;
    [[nodiscard]] std::uint64_t scriptDiagnosticsDropped()const noexcept;
    void closeProject();
    void refreshScriptComponents();
    [[nodiscard]] const Scripting::ScriptComponentCatalog& components() const { return components_; }
    [[nodiscard]] const std::vector<std::string>& componentDiagnostics() const { return componentDiagnostics_; }
    [[nodiscard]] bool isPrefabDocument() const noexcept { return prefabRoot_.has_value(); }
    [[nodiscard]] bool isPrefabCollection() const noexcept { return prefabCollection_; }
    [[nodiscard]] std::optional<Scene::Entity> prefabRoot() const noexcept
    { return prefabRoot_ ? std::optional(Scene::Entity{*prefabRoot_}) : std::nullopt; }
    [[nodiscard]] bool saveSelectedPrefab(const std::filesystem::path& path, std::string& error) const;
    void setRuntimeSceneHooks(std::function<bool(const Scene::Scene&, std::string&)> prepare,
        std::function<void(bool)> committed);
    [[nodiscard]] std::size_t runtimeSceneGeneration() const noexcept;
    [[nodiscard]] const Runtime::GameUi* gameUi() const noexcept;
    [[nodiscard]] const Animation::AnimationGraphSystem* runtimeAnimationGraphs() const noexcept;

    [[nodiscard]] ListenerId onModeChanged(ModeListener listener);
    [[nodiscard]] ListenerId onEditSceneChanged(SceneListener listener);
    [[nodiscard]] ListenerId onSelectionChanged(SelectionListener listener);
    [[nodiscard]] ListenerId onHistoryChanged(HistoryListener listener);
    [[nodiscard]] ListenerId onDocumentChanged(DocumentListener listener);
    void removeListener(ListenerId id);

private:
    bool startPlayMode(ReplaySessionKind kind, std::uint64_t seed, std::string_view configuration,
        Runtime::ReplayTape* tape, std::string* error);
    bool advanceReplayStep();
    [[nodiscard]] bool replayStopped() const noexcept;
    void notifyModeChanged();
    void notifySceneChanged();
    void notifySelectionChanged();
    void notifyHistoryChanged();
    void notifyDocumentChanged();
    void markDirty();
    void replaceDocument(
        Scene::Scene scene,
        std::optional<std::filesystem::path> path,
        bool dirty, std::optional<Core::Uuid> prefabRoot = std::nullopt, bool prefabCollection = false);

    Scripting::ScriptComponentCatalog components_;
    std::vector<std::string> componentDiagnostics_;
    EditorMode mode_ = EditorMode::Edit;
    Scene::Scene editScene_;
    std::size_t documentGeneration_ = 0;
    Core::Uuid documentId_ = Core::Uuid::generate();
    std::size_t editEpoch_ = 0;
    std::optional<Core::Uuid> prefabRoot_;
    bool prefabCollection_ = false;
    std::function<bool(const Scene::Scene&, std::string&)> prepareRuntimeScene_;
    std::function<void(bool)> runtimeSceneCommitted_;
    std::optional<Scene::Scene> runtimeScene_;
    const Project::ProjectContext* scriptProject_ = nullptr;
    const Assets::AssetRegistry* scriptAssets_ = nullptr;
    Scripting::AnimationGraphInitializer initializeGraphs_;
    std::unique_ptr<Scripting::ProjectScriptRuntime> scriptRuntime_;
    ReplaySessionKind replaySessionKind_ = ReplaySessionKind::None;
    std::optional<Runtime::ReplayTape> completedReplay_;
    std::optional<Runtime::ReplayStep> lastReplayStep_;
    double replayTimeStep_ = 0.0;
    std::vector<Scripting::ScriptDiagnostic> startupDiagnostics_;
    Runtime::InputState gameInput_;
    double fixedUpdateAccumulator_ = 0.0;
    std::size_t runtimeFrame_ = 0;
    Core::FrameProfiler runtimeFrameProfiler_;
    CommandHistory commandHistory_;
    std::optional<std::filesystem::path> scenePath_;
    std::filesystem::path recoveryPath_;
    bool dirty_ = false;
    std::optional<bool> transactionDirtyBefore_;
    SelectionService selection_;
    ListenerId nextListenerId_ = 1;
    std::unordered_map<ListenerId, ModeListener> modeListeners_;
    std::unordered_map<ListenerId, SceneListener> sceneListeners_;
    std::unordered_map<ListenerId, SelectionListener> selectionListeners_;
    std::unordered_map<ListenerId, HistoryListener> historyListeners_;
    std::unordered_map<ListenerId, DocumentListener> documentListeners_;
};
}
