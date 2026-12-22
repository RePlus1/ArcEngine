#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/AssistantContext.h>
#include <Arc/Editor/LevelEditing.h>

#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Scripting/ScriptComponents.h>
#include <nlohmann/json.hpp>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Project/ProjectSerializer.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Core/Diagnostics.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include <Arc/Physics/ScenePhysics.h>
#include <Arc/Assets/Model.h>
#include <Arc/Assets/Material.h>
#include <Arc/Renderer/LightingFrame.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <system_error>
#include <utility>
#include <vector>
#include <set>

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#include <Windows.h>
#endif

namespace Arc::Editor
{
namespace
{
constexpr double fixedTimeStepSeconds = 1.0 / 60.0;

bool saveSceneAtomic(const Scene::Scene& scene, const std::filesystem::path& path, std::string* error)
{
    return Scene::SceneSerializer::save(scene, path, error);
}
Core::DiagnosticScope serviceDiagnosticScope(const EditorServices& services,const Project::ProjectContext* project) {
    return {project?project->definition().projectId:Core::Uuid{},project?project->sessionId():Core::Uuid{},services.documentId(),services.documentGeneration(),
        services.editEpoch(),services.runtimeSceneGeneration(),services.isRunning()};
}
}

EditorServices::EditorServices(Scene::Scene editScene)
    : editScene_(std::move(editScene))
{
    if (const char* flag = std::getenv("ARC_FRAME_PROFILING"); flag && std::string_view(flag) == "1")
        runtimeFrameProfiler_.configure(true);
}

EditorServices::~EditorServices()
{
    if (scriptRuntime_ != nullptr)
        scriptRuntime_->close();
}

bool EditorServices::configureProjectScripting(
    const Project::ProjectContext& project,
    const Assets::AssetRegistry& assets,
    Scripting::AnimationGraphInitializer initializeGraphs)
{
    if (!isEditing() || scriptRuntime_ != nullptr)
        return false;
    if (!scriptProject_ || scriptProject_->sessionId() != project.sessionId()) {
        completedReplay_.reset();
        lastReplayStep_.reset();
    }
    scriptProject_ = &project;
    scriptAssets_ = &assets;
    initializeGraphs_ = std::move(initializeGraphs);
    refreshScriptComponents();
    ++editEpoch_;
    return true;
}

bool EditorServices::replaceEditScene(Scene::Scene scene)
{
    if (!isEditing() || commandHistory_.hasActiveTransaction())
        return false;

    replaceDocument(std::move(scene), std::nullopt, true);
    return true;
}

bool EditorServices::newScene(std::string name)
{
    if (!isEditing() || commandHistory_.hasActiveTransaction())
        return false;
    replaceDocument(Scene::Scene(std::move(name)), std::nullopt, false);
    discardRecovery();
    return true;
}

bool EditorServices::openScene(
    const std::filesystem::path& path,
    std::string* errorMessage)
{
    if (!isEditing() || commandHistory_.hasActiveTransaction())
        return false;
    if (path.extension() == ".arcprefab")
    {
        std::string error;
        auto prefab = Scene::PrefabSerializer::load(path, error);
        if (!prefab) {Core::reportDiagnosticFailure(Core::DiagnosticSystem::Project,Core::DiagnosticCode::InvalidData,serviceDiagnosticScope(*this,scriptProject_),error);if(errorMessage)*errorMessage=std::move(error);return false;}
        const auto root = prefab->root.id;
        replaceDocument(std::move(prefab->scene), path, false, root,prefab->collection);
        discardRecovery();
        return true;
    }
    auto loaded = Scene::SceneSerializer::load(path);
    if (!loaded)
    {
        Core::reportDiagnosticFailure(Core::DiagnosticSystem::Project,
            loaded.error==Scene::SceneIoError::UnsupportedVersion?Core::DiagnosticCode::UnsupportedVersion:Core::DiagnosticCode::InvalidData,
            serviceDiagnosticScope(*this,scriptProject_),loaded.message);
        if (errorMessage != nullptr)
            *errorMessage = std::move(loaded.message);
        return false;
    }
    replaceDocument(std::move(*loaded.scene), path, false);
    discardRecovery();
    return true;
}

bool EditorServices::saveScene(std::string* errorMessage)
{
    if (!scenePath_.has_value())
    {
        if (errorMessage != nullptr)
            *errorMessage = "Scene has no file path";
        return false;
    }
    return saveSceneAs(*scenePath_, errorMessage);
}

bool EditorServices::saveSceneAs(
    const std::filesystem::path& path,
    std::string* errorMessage)
{
    if (!isEditing()) return false;
    const auto failSave=[&](std::string message) {
        Core::reportDiagnosticFailure(Core::DiagnosticSystem::Project,Core::DiagnosticCode::OperationFailed,
            serviceDiagnosticScope(*this,scriptProject_),message,Core::DiagnosticDisposition::PreviousRetained);
        if(errorMessage)*errorMessage=std::move(message);return false;
    };
    if (prefabRoot_)
    {
        std::string error;
        if (path.extension() != ".arcprefab"
            || !Scene::PrefabSerializer::save({editScene_, {*prefabRoot_},prefabCollection_}, path, error))
        {return failSave(error.empty()?"Use .arcprefab for prefab documents":error);}
    }
    else {
        if(path.extension()==".arcprefab")return failSave("Use a scene path for a scene document");
        std::string error;if(!saveSceneAtomic(editScene_,path,&error))return failSave(std::move(error));
    }
    try{Core::diagnostics().resolve(serviceDiagnosticScope(*this,scriptProject_),Core::DiagnosticSystem::Project);}catch(...){}
    scenePath_ = path;
    dirty_ = false;
    discardRecovery();
    notifyDocumentChanged();
    return true;
}

void EditorServices::setRecoveryPath(std::filesystem::path path)
{
    recoveryPath_ = std::move(path);
}

bool EditorServices::hasRecovery() const
{
    std::error_code error;
    return !recoveryPath_.empty()
        && std::filesystem::is_regular_file(recoveryPath_, error);
}

bool EditorServices::writeRecovery(std::string* errorMessage) const
{
    if (!dirty_ || recoveryPath_.empty())
        return true;
    const auto parent = recoveryPath_.parent_path();
    std::error_code error;
    if (!parent.empty())
        std::filesystem::create_directories(parent, error);
    if (error)
    {
        Core::reportDiagnosticFailure(Core::DiagnosticSystem::Recovery,Core::DiagnosticCode::RecoveryRejected,
            serviceDiagnosticScope(*this,scriptProject_),error.message(),Core::DiagnosticDisposition::PreviousRetained);
        if (errorMessage != nullptr)
            *errorMessage = "Unable to create the recovery directory";
        return false;
    }
    if (prefabRoot_)
    {
        std::string saveError;
        const bool saved = Scene::PrefabSerializer::save({editScene_, {*prefabRoot_},prefabCollection_}, recoveryPath_, saveError);
        if(!saved)Core::reportDiagnosticFailure(Core::DiagnosticSystem::Recovery,Core::DiagnosticCode::RecoveryRejected,
            serviceDiagnosticScope(*this,scriptProject_),saveError,Core::DiagnosticDisposition::PreviousRetained);
        if (!saved && errorMessage) *errorMessage = std::move(saveError);
        return saved;
    }
    std::string saveError;const bool saved=saveSceneAtomic(editScene_,recoveryPath_,&saveError);
    if(!saved){Core::reportDiagnosticFailure(Core::DiagnosticSystem::Recovery,Core::DiagnosticCode::RecoveryRejected,
        serviceDiagnosticScope(*this,scriptProject_),saveError,Core::DiagnosticDisposition::PreviousRetained);if(errorMessage)*errorMessage=std::move(saveError);}
    return saved;
}

bool EditorServices::recoverScene(std::string* errorMessage)
{
    if (!isEditing() || !hasRecovery())
        return false;
    std::ifstream header(recoveryPath_);
    std::string magic;
    header >> magic;
    if (magic == "ARC_PREFAB")
    {
        std::string error;
        auto prefab = Scene::PrefabSerializer::load(recoveryPath_, error);
        if (!prefab) {Core::reportDiagnosticFailure(Core::DiagnosticSystem::Recovery,Core::DiagnosticCode::RecoveryRejected,
            serviceDiagnosticScope(*this,scriptProject_),error,Core::DiagnosticDisposition::PreviousRetained);if(errorMessage)*errorMessage=std::move(error);return false;}
        const auto root = prefab->root.id;
        try{Core::diagnostics().resolve(serviceDiagnosticScope(*this,scriptProject_),Core::DiagnosticSystem::Recovery);}catch(...){}
        replaceDocument(std::move(prefab->scene), std::nullopt, true, root,prefab->collection);
        return true;
    }
    auto loaded = Scene::SceneSerializer::load(recoveryPath_);
    if (!loaded)
    {
        Core::reportDiagnosticFailure(Core::DiagnosticSystem::Recovery,Core::DiagnosticCode::RecoveryRejected,
            serviceDiagnosticScope(*this,scriptProject_),loaded.message,Core::DiagnosticDisposition::PreviousRetained);
        if (errorMessage != nullptr)
            *errorMessage = std::move(loaded.message);
        return false;
    }
    try{Core::diagnostics().resolve(serviceDiagnosticScope(*this,scriptProject_),Core::DiagnosticSystem::Recovery);}catch(...){}
    replaceDocument(std::move(*loaded.scene), std::nullopt, true);
    return true;
}

void EditorServices::discardRecovery() const
{
    if (recoveryPath_.empty())
        return;
    std::error_code error;
    std::filesystem::remove(recoveryPath_, error);
}

const Scene::Scene* EditorServices::runtimeScene() const noexcept
{
    return runtimeScene_.has_value() ? &*runtimeScene_ : nullptr;
}

Scene::Scene* EditorServices::runtimeScene() noexcept
{
    return runtimeScene_.has_value() ? &*runtimeScene_ : nullptr;
}

void EditorServices::closeProject()
{
    runtimeFrameProfiler_.clear();
    components_ = {}; componentDiagnostics_.clear();
    if (isRunning())
        static_cast<void>(stopPlayMode());
    scriptRuntime_.reset();
    completedReplay_.reset();
    lastReplayStep_.reset();
    startupDiagnostics_.clear();
    scriptProject_ = nullptr;
    scriptAssets_ = nullptr;
    fixedUpdateAccumulator_ = 0.0;
    replaceDocument(Scene::Scene("Closed Project"), std::nullopt, false);
}

bool EditorServices::executeCommand(std::unique_ptr<IEditorCommand> command)
{
    if (!commandHistory_.execute(*this, std::move(command)))
        return false;
    validateSelection();
    notifySceneChanged();
    notifyHistoryChanged();
    markDirty();
    return true;
}

bool EditorServices::undo()
{
    if (!commandHistory_.undo(*this))
        return false;
    validateSelection();
    notifySceneChanged();
    notifyHistoryChanged();
    markDirty();
    return true;
}

bool EditorServices::redo()
{
    if (!commandHistory_.redo(*this))
        return false;
    validateSelection();
    notifySceneChanged();
    notifyHistoryChanged();
    markDirty();
    return true;
}

bool EditorServices::beginTransaction(std::string label)
{
    const bool dirtyBefore = dirty_;
    if (!isEditing() || !commandHistory_.beginTransaction(std::move(label)))
        return false;
    transactionDirtyBefore_ = dirtyBefore;
    notifyHistoryChanged();
    return true;
}

bool EditorServices::commitTransaction()
{
    if (!isEditing() || !commandHistory_.commitTransaction())
        return false;
    transactionDirtyBefore_.reset();
    notifyHistoryChanged();
    return true;
}

bool EditorServices::cancelTransaction()
{
    if (!isEditing() || !commandHistory_.cancelTransaction(*this))
        return false;
    validateSelection();
    notifySceneChanged();
    notifyHistoryChanged();
    if (transactionDirtyBefore_.has_value() && dirty_ != *transactionDirtyBefore_)
    {
        dirty_ = *transactionDirtyBefore_;
        notifyDocumentChanged();
    }
    transactionDirtyBefore_.reset();
    return true;
}

std::optional<Scene::Entity> EditorServices::selectedEntity() const noexcept
{
    if (selection_.primary() && editScene_.isAlive(*selection_.primary()))
        return selection_.primary();
    return std::nullopt;
}

bool EditorServices::selectEntity(const std::optional<Scene::Entity> entity)
{
    return selectEntities(entity ? std::vector<Scene::Entity>{*entity} : std::vector<Scene::Entity>{});
}

bool EditorServices::selectEntities(std::vector<Scene::Entity> entities)
{
    const auto before = selection_.entities();
    if (!selection_.set(editScene_, std::move(entities))) return false;
    if (before != selection_.entities()) notifySelectionChanged();
    return true;
}

void EditorServices::validateSelection()
{
    const auto before = selection_.entities();
    selection_.validate(editScene_);
    if (before != selection_.entities()) notifySelectionChanged();
}

Physics::MeshProvider EditorServices::physicsMeshProvider() const
{
    return scriptProject_ && scriptAssets_ ? Assets::collisionMeshProvider(scriptProject_->assetsPath(),
        scriptProject_->cachePath(),scriptProject_->root(),*scriptAssets_) : Physics::MeshProvider{};
}

bool EditorServices::enterPlayMode()
{
    return startPlayMode(ReplaySessionKind::None, 0, {}, nullptr, nullptr);
}

bool EditorServices::enterRecordReplayMode(std::uint64_t seed, std::string configuration, std::string* error)
{
    return startPlayMode(ReplaySessionKind::Recording, seed, configuration, nullptr, error);
}

bool EditorServices::enterReplayMode(Runtime::ReplayTape tape, std::string_view configuration, std::string* error)
{
    return startPlayMode(ReplaySessionKind::Replaying, 0, configuration, &tape, error);
}

const Runtime::ReplayTape* EditorServices::recordedReplay() const noexcept
{
    if (replaySessionKind_ == ReplaySessionKind::Recording && scriptRuntime_)
        return scriptRuntime_->recordedReplay();
    return completedReplay_ ? &*completedReplay_ : nullptr;
}

std::optional<Runtime::ReplayStep> EditorServices::lastReplayStep() const noexcept
{
    try { return lastReplayStep_; }
    catch (const std::bad_alloc&) {
        // A diagnostic string may allocate. Keep the status and digests available.
        const auto& step = *lastReplayStep_;
        return Runtime::ReplayStep{step.status, step.tick, step.expected, step.actual, {}};
    }
}

bool EditorServices::startPlayMode(ReplaySessionKind kind, std::uint64_t seed, std::string_view configuration,
    Runtime::ReplayTape* tape, std::string* error)
{
    const auto fail = [&](std::string_view message) {
        if (error) *error = message;
        return false;
    };
    if (!isEditing() || commandHistory_.hasActiveTransaction())
        return fail("Starting a runtime requires Edit mode with no active transaction");
    if (kind != ReplaySessionKind::None && (!scriptProject_ || !scriptAssets_))
        return fail("Recording and replay require an open project");
    startupDiagnostics_.clear();
    std::string lightingError;
    if(!Rendering::captureLighting(editScene_,lightingError)
        ||(scriptProject_&&scriptAssets_&&!Assets::resolveSceneMaterials(editScene_,scriptProject_->assetsPath(),*scriptAssets_,lightingError))) {
        Scripting::ScriptDiagnostic diagnostic;diagnostic.callback="lighting";diagnostic.message=lightingError;
        diagnostic.severity=Scripting::ScriptDiagnosticSeverity::Error;startupDiagnostics_.push_back(std::move(diagnostic));
        return fail(lightingError);
    }
    auto meshes = scriptProject_ && scriptAssets_ ? Assets::collisionMeshProvider(scriptProject_->assetsPath(),scriptProject_->cachePath(),scriptProject_->root(),*scriptAssets_) : Physics::MeshProvider{};
    const auto physicsPreflight=Physics::ScenePhysics::preflightDetailed(editScene_,meshes);
    if (!physicsPreflight) {
        Scripting::ScriptDiagnostic diagnostic;
        diagnostic.callback = "physics";
        diagnostic.message = physicsPreflight.error;
        diagnostic.entity=physicsPreflight.entity;
        if (scriptProject_) {
            diagnostic.project = scriptProject_->definition().projectId;
            diagnostic.projectSession = scriptProject_->sessionId();
        }
        startupDiagnostics_.push_back(std::move(diagnostic));
        return fail(physicsPreflight.error);
    }
    runtimeScene_ = editScene_;
    gameInput_ = {};
    runtimeFrame_ = 0;
    fixedUpdateAccumulator_ = 0.0;
    const double timeStep = tape ? tape->timeStep : fixedTimeStepSeconds;
    if (scriptProject_ != nullptr && scriptAssets_ != nullptr)
    {
        Scripting::ScriptEngineConfig config;
        config.initializeAnimationGraphs = initializeGraphs_;
        scriptRuntime_ = std::make_unique<Scripting::ProjectScriptRuntime>(
            *runtimeScene_, *scriptProject_, *scriptAssets_, &gameInput_, nullptr, std::move(config));
        scriptRuntime_->setSceneTransitionHooks(prepareRuntimeScene_, [this](bool replaced) {
            if (replaced) gameInput_ = {};
            if (runtimeSceneCommitted_) runtimeSceneCommitted_(replaced);
        });
        std::string configurationError;
        bool configured = true;
        if (kind == ReplaySessionKind::Recording)
            configured = scriptRuntime_->recordReplay(seed, timeStep, std::string(configuration), configurationError);
        else if (kind == ReplaySessionKind::Replaying)
            configured = scriptRuntime_->replay(std::move(*tape), configuration, configurationError);
        if (!configured || !scriptRuntime_->start()) {
            startupDiagnostics_ = scriptRuntime_->diagnostics();
            scriptRuntime_->close();
            scriptRuntime_.reset();
            runtimeScene_.reset();
            if (!configurationError.empty()) return fail(configurationError);
            const auto diagnostic = std::ranges::find_if(startupDiagnostics_, [](const auto& item) {
                return item.severity == Scripting::ScriptDiagnosticSeverity::Error && !item.message.empty();
            });
            return fail(diagnostic == startupDiagnostics_.end() ? "Unable to start the project runtime" : diagnostic->message);
        }
    }
    if (kind == ReplaySessionKind::Recording) completedReplay_.reset();
    lastReplayStep_.reset();
    replaySessionKind_ = kind;
    replayTimeStep_ = timeStep;
    if (error) error->clear();
    mode_ = EditorMode::Play;
    runtimeFrameProfiler_.clear();
    ++editEpoch_;
    notifyModeChanged();
    return true;
}

bool EditorServices::pausePlayMode()
{
    if (!isPlaying() || !runtimeScene_.has_value())
        return false;
    mode_ = EditorMode::Pause;
    runtimeFrameProfiler_.cancelFrame();
    if (scriptRuntime_) scriptRuntime_->setPaused(true);
    notifyModeChanged();
    return true;
}

bool EditorServices::resumePlayMode()
{
    if (!isPaused() || !runtimeScene_.has_value() || replayStopped())
        return false;
    mode_ = EditorMode::Play;
    runtimeFrameProfiler_.cancelFrame();
    if (scriptRuntime_) scriptRuntime_->setPaused(false);
    notifyModeChanged();
    return true;
}

bool EditorServices::replayStopped() const noexcept
{
    return replaySessionKind_ != ReplaySessionKind::None && lastReplayStep_
        && lastReplayStep_->status != Runtime::ReplayStepStatus::Processed;
}

bool EditorServices::advanceReplayStep()
{
    if (replayStopped()) return false;
    lastReplayStep_ = replaySessionKind_ == ReplaySessionKind::Recording
        ? scriptRuntime_->recordTick(gameInput_) : scriptRuntime_->playTick();
    if (replayStopped()) {
        fixedUpdateAccumulator_ = 0.0;
        if (isPlaying()) static_cast<void>(pausePlayMode());
        return false;
    }
    gameInput_.beginFrame();
    ++runtimeFrame_;
    return true;
}

bool EditorServices::stepPlayMode()
{
    if (!isPaused() || !runtimeScene_.has_value())
        return false;
    Core::FrameCaptureScope frame(runtimeFrameProfiler_);
    Core::FrameProfileBinding binding(runtimeFrameProfiler_);
    if (replaySessionKind_ != ReplaySessionKind::None) return advanceReplayStep();
    if (scriptRuntime_ != nullptr)
    {
        {
            Core::FrameStageScope fixed(&runtimeFrameProfiler_, Core::FrameStage::FixedUpdate);
            scriptRuntime_->fixedUpdate(fixedTimeStepSeconds);
        }
        {
            Core::FrameStageScope update(&runtimeFrameProfiler_, Core::FrameStage::Update);
            scriptRuntime_->update(fixedTimeStepSeconds);
        }
    }
    ++runtimeFrame_;
    gameInput_.beginFrame();
    return true;
}

bool EditorServices::stopPlayMode()
{
    if (!isRunning())
        return false;
    if (scriptRuntime_ != nullptr)
    {
        if (replaySessionKind_ == ReplaySessionKind::Recording)
            if (const auto* replay = scriptRuntime_->recordedReplay()) completedReplay_ = *replay;
        scriptRuntime_->close();
        scriptRuntime_.reset();
    }
    runtimeScene_.reset();
    gameInput_ = {};
    fixedUpdateAccumulator_ = 0.0;
    runtimeFrame_ = 0;
    runtimeFrameProfiler_.clear();
    replaySessionKind_ = ReplaySessionKind::None;
    mode_ = EditorMode::Edit;
    notifyModeChanged();
    return true;
}

bool EditorServices::tickRuntime(const double frameDeltaSeconds)
{
    if (!isPlaying() || !runtimeScene_.has_value()
        || !std::isfinite(frameDeltaSeconds) || frameDeltaSeconds < 0.0)
    {
        return false;
    }

    Core::FrameCaptureScope frame(runtimeFrameProfiler_);
    Core::FrameProfileBinding binding(runtimeFrameProfiler_);

    constexpr double maximumFrameDeltaSeconds = 0.25;
    constexpr std::size_t maximumFixedUpdatesPerFrame = 8;
    const double frameDelta = std::min(frameDeltaSeconds, maximumFrameDeltaSeconds);
    fixedUpdateAccumulator_ += frameDelta;
    const bool deterministic = replaySessionKind_ != ReplaySessionKind::None;
    const auto timeStep = deterministic ? replayTimeStep_ : fixedTimeStepSeconds;
    std::size_t fixedUpdates = 0;
    while (fixedUpdateAccumulator_ + 1.0e-12 >= timeStep
        && fixedUpdates < maximumFixedUpdatesPerFrame)
    {
        Core::FrameStageScope fixed(&runtimeFrameProfiler_, Core::FrameStage::FixedUpdate);
        if (deterministic) {
            if (!advanceReplayStep()) return fixedUpdates != 0;
        } else if (scriptRuntime_ != nullptr)
            scriptRuntime_->fixedUpdate(fixedTimeStepSeconds);
        fixedUpdateAccumulator_ -= timeStep;
        ++fixedUpdates;
    }
    if (fixedUpdates == maximumFixedUpdatesPerFrame
        && fixedUpdateAccumulator_ >= timeStep)
    {
        fixedUpdateAccumulator_ = std::fmod(
            fixedUpdateAccumulator_, timeStep);
    }
    if (deterministic) return fixedUpdates != 0;
    if (scriptRuntime_ != nullptr) {
        Core::FrameStageScope update(&runtimeFrameProfiler_, Core::FrameStage::Update);
        scriptRuntime_->update(frameDelta);
    }
    gameInput_.beginFrame();
    ++runtimeFrame_;
    return true;
}

void EditorServices::handleGameInput(const Runtime::Event& event)
{
    if (isRunning())
        gameInput_.handleEvent(event);
}

bool EditorServices::reloadProjectScript(
    const Core::Uuid scriptAsset,
    const Core::Uuid projectSession)
{
    if (!isRunning() || !scriptRuntime_ || !scriptProject_ || !scriptAssets_
        || projectSession!=scriptProject_->sessionId() || projectSession!=scriptRuntime_->projectSession())return false;
    bool allowed=scriptAssets_->isValidReference(scriptAsset,Assets::AssetType::Script);
    if(!allowed&&runtimeScene_)for(auto entity:runtimeScene_->entities())if(runtimeScene_->hasComponent<Scene::ScriptComponent>(entity))
        if(const auto* script=runtimeScene_->getComponent<Scene::ScriptComponent>(entity).find(scriptAsset))
            allowed=scriptAssets_->isValidReference(script->scriptAsset,Assets::AssetType::Script);
    if(!allowed)return false;
    return scriptRuntime_->reload(scriptAsset);
}

const std::vector<Scripting::ScriptDiagnostic>&
EditorServices::scriptDiagnostics() const noexcept
{
    return scriptRuntime_ == nullptr ? startupDiagnostics_ : scriptRuntime_->diagnostics();
}
std::uint64_t EditorServices::scriptDiagnosticsDropped()const noexcept {
    return scriptRuntime_?scriptRuntime_->droppedDiagnostics():0;
}

EditorServices::ListenerId EditorServices::onModeChanged(ModeListener listener)
{
    const ListenerId id = nextListenerId_++;
    modeListeners_.emplace(id, std::move(listener));
    return id;
}

EditorServices::ListenerId EditorServices::onEditSceneChanged(SceneListener listener)
{
    const ListenerId id = nextListenerId_++;
    sceneListeners_.emplace(id, std::move(listener));
    return id;
}

EditorServices::ListenerId EditorServices::onSelectionChanged(SelectionListener listener)
{
    const ListenerId id = nextListenerId_++;
    selectionListeners_.emplace(id, std::move(listener));
    return id;
}

EditorServices::ListenerId EditorServices::onHistoryChanged(HistoryListener listener)
{
    const ListenerId id = nextListenerId_++;
    historyListeners_.emplace(id, std::move(listener));
    return id;
}

EditorServices::ListenerId EditorServices::onDocumentChanged(DocumentListener listener)
{
    const ListenerId id = nextListenerId_++;
    documentListeners_.emplace(id, std::move(listener));
    return id;
}

void EditorServices::removeListener(const ListenerId id)
{
    modeListeners_.erase(id);
    sceneListeners_.erase(id);
    selectionListeners_.erase(id);
    historyListeners_.erase(id);
    documentListeners_.erase(id);
}

void EditorServices::notifyModeChanged()
{
    std::vector<ModeListener> listeners;
    listeners.reserve(modeListeners_.size());
    for (const auto& [id, listener] : modeListeners_)
    {
        static_cast<void>(id);
        listeners.push_back(listener);
    }
    for (const auto& listener : listeners)
        listener(mode_);
}

void EditorServices::notifySceneChanged()
{
    std::vector<SceneListener> listeners;
    listeners.reserve(sceneListeners_.size());
    for (const auto& [id, listener] : sceneListeners_)
    {
        static_cast<void>(id);
        listeners.push_back(listener);
    }
    for (const auto& listener : listeners)
        listener(editScene_);
}

void EditorServices::notifySelectionChanged()
{
    const auto selection = selectedEntity();
    std::vector<SelectionListener> listeners;
    listeners.reserve(selectionListeners_.size());
    for (const auto& [id, listener] : selectionListeners_)
    {
        static_cast<void>(id);
        listeners.push_back(listener);
    }
    for (const auto& listener : listeners)
        listener(selection);
}

void EditorServices::notifyHistoryChanged()
{
    std::vector<HistoryListener> listeners;
    listeners.reserve(historyListeners_.size());
    for (const auto& [id, listener] : historyListeners_)
    {
        static_cast<void>(id);
        listeners.push_back(listener);
    }
    for (const auto& listener : listeners)
        listener(commandHistory_);
}

void EditorServices::notifyDocumentChanged()
{
    std::vector<DocumentListener> listeners;
    listeners.reserve(documentListeners_.size());
    for (const auto& [id, listener] : documentListeners_)
    {
        static_cast<void>(id);
        listeners.push_back(listener);
    }
    for (const auto& listener : listeners)
        listener();
}

void EditorServices::markDirty()
{
    if (dirty_)
        return;
    dirty_ = true;
    notifyDocumentChanged();
}

void EditorServices::replaceDocument(
    Scene::Scene scene,
    std::optional<std::filesystem::path> path,
    const bool dirty, std::optional<Core::Uuid> prefabRoot, bool prefabCollection)
{
    prefabRoot_ = prefabRoot;
    prefabCollection_ = prefabCollection;
    ++documentGeneration_;
    editScene_ = std::move(scene);
    scenePath_ = std::move(path);
    dirty_ = dirty;
    commandHistory_.clear();
    transactionDirtyBefore_.reset();
    const bool selectionChanged = !selection_.entities().empty();
    selection_.clear();
    notifySceneChanged();
    if (selectionChanged)
        notifySelectionChanged();
    notifyHistoryChanged();
    notifyDocumentChanged();
}
}

bool Arc::Editor::EditorServices::saveSelectedPrefab(const std::filesystem::path& path, std::string& error) const
{
    if (!isEditing() || !selectedEntity()) { error = "Select an entity in Edit mode"; return false; }
    const auto prefab = selectionPrefab(editScene_, selectedEntities(), error);
    return prefab && Scene::PrefabSerializer::save(*prefab, path, error);
}
void Arc::Editor::EditorServices::setRuntimeSceneHooks(
    std::function<bool(const Scene::Scene&, std::string&)> prepare, std::function<void(bool)> committed)
{
    prepareRuntimeScene_ = std::move(prepare);
    runtimeSceneCommitted_ = std::move(committed);
}
std::size_t Arc::Editor::EditorServices::runtimeSceneGeneration() const noexcept
{
    return scriptRuntime_ ? scriptRuntime_->sceneGeneration() : 0;
}

const Arc::Runtime::GameUi* Arc::Editor::EditorServices::gameUi() const noexcept
{
    return scriptRuntime_ ? &scriptRuntime_->ui() : nullptr;
}

const Arc::Animation::AnimationGraphSystem* Arc::Editor::EditorServices::runtimeAnimationGraphs() const noexcept
{
    return scriptRuntime_ ? std::as_const(*scriptRuntime_).animationGraphs() : nullptr;
}

std::vector<Arc::Physics::DebugLine> Arc::Editor::EditorServices::physicsDebugLines() const
{
    if(scriptRuntime_&&!isEditing())return scriptRuntime_->physicsDebugLines();
    std::vector<Physics::DebugLine> lines;
    for(auto e:editScene_.borrowEntities())if(editScene_.hasComponent<Scene::CharacterControllerComponent>(e))
        Physics::appendCharacterDebugLines(lines,glm::vec3(editScene_.worldTransform(e)[3]),editScene_.getComponent<Scene::CharacterControllerComponent>(e),{},e.id);
    return lines;
}

namespace Arc::Editor::Assistant
{
bool matchesDocument(const ContextIdentity& identity,
    const Project::ProjectContext& project, const EditorServices& services)
{
    const auto* owner = services.projectContext();
    return owner && owner->definition().projectId == project.definition().projectId
        && owner->sessionId() == project.sessionId()
        && services.isEditing() && identity.version == contractVersion
        && identity.snapshot.isValid() && identity.project.isValid()
        && identity.project == project.definition().projectId
        && identity.projectSession == project.sessionId()
        && identity.document == services.documentId()
        && identity.documentGeneration == services.documentGeneration()
        && identity.editEpoch == services.editEpoch();
}

ContextResult captureContext(const Project::ProjectContext& project,
    const EditorServices& services, const Assets::AssetRegistry& assets,
    const ContextScope& scope, ContextLimits limits)
{
    const auto fail = [](ErrorCode code) { return ContextResult{std::nullopt, code}; };
    if (!services.isEditing()) return fail(ErrorCode::NotEditing);
    if (!project.definition().projectId.isValid() || !project.sessionId().isValid())
        return fail(ErrorCode::InvalidIdentity);
    const auto* owner = services.projectContext();
    if (!owner || services.projectAssets() != &assets
        || owner->definition().projectId != project.definition().projectId
        || owner->sessionId() != project.sessionId())
        return fail(ErrorCode::InvalidIdentity);
    // Caller may lower budgets, never raise these hard ceilings.
    if (limits.entities > 64 || limits.assets > 64 || limits.scripts > 4
        || limits.diagnostics > 16 || limits.textBytes > 64 * 1024
        || scope.entities.size() > limits.entities || scope.assets.size() > limits.assets
        || scope.scripts.size() > limits.scripts
        || scope.diagnosticIndices.size() > limits.diagnostics)
        return fail(ErrorCode::ResourceLimit);
    ContextSnapshot result;
    result.identity = {contractVersion, Core::Uuid::generate(), project.definition().projectId,
        project.sessionId(), services.documentId(), services.documentGeneration(), services.editEpoch()};
    const auto retain = [&](std::string_view text) {
        if (text.size() > limits.textBytes - result.textBytes) return false;
        result.textBytes += text.size();
        return true;
    };
    const auto& scene = services.editScene();
    result.includeSubtrees = scope.includeSubtrees;
    if (scope.includeSubtrees) {
        result.sceneGuard = Scene::SceneSerializer::serialize(scene);
        if (result.sceneGuard.size() > 8 * 1024 * 1024) return fail(ErrorCode::ResourceLimit);
    }
    std::set<Core::Uuid> seen;
    for (const auto entity : scope.entities)
    {
        if (!scene.isAlive(entity) || !seen.insert(entity.id).second)
            return fail(ErrorCode::InvalidScope);
        if (!retain(scene.entityName(entity))) return fail(ErrorCode::ResourceLimit);
        EntitySnapshot item{entity.id, std::string(scene.entityName(entity)), {}};
        if (scope.includeSubtrees) {
            std::set<Core::Uuid> subtree{entity.id};
            bool changed = true;
            while (changed) {
                changed = false;
                for (auto child : scene.borrowEntities()) {
                    const auto parent = scene.getComponent<Scene::TransformComponent>(child).parent;
                    if (parent && subtree.contains(*parent)) changed |= subtree.insert(child.id).second;
                }
            }
            item.subtreeEntities = subtree.size();
            if (item.subtreeEntities > 2048) return fail(ErrorCode::ResourceLimit);
        }
        for (const auto id : componentWhitelist)
        {
            const auto* descriptor = ReflectionRegistry::findComponent(id);
            if (!descriptor || !descriptor->contains(scene, entity)) continue;
            if (!retain(id)) return fail(ErrorCode::ResourceLimit);
            ComponentSnapshot component{std::string(id), {}};
            for (const auto& property : descriptor->properties)
            {
                if (!retain(property.id)) return fail(ErrorCode::ResourceLimit);
                component.properties.push_back({property.id, property.type,
                    property.read(descriptor->read(scene, entity))});
            }
            item.components.push_back(std::move(component));
        }
        item.extensions=Scene::serializeExtensions(scene,entity);
        if(!retain(item.extensions))return fail(ErrorCode::ResourceLimit);
        result.entities.push_back(std::move(item));
    }
    seen.clear();
    for (const auto id : scope.assets)
    {
        const auto* asset = assets.find(id);
        if (!asset || !seen.insert(id).second
            || !Project::isSafeProjectRelativePath(asset->relativePath))
            return fail(ErrorCode::InvalidScope);
        const auto pathBytes = asset->relativePath.generic_u8string();
        const std::string path(pathBytes.begin(), pathBytes.end());
        const auto type = Assets::assetTypeName(asset->type);
        const auto status = Assets::assetImportStatusName(asset->status);
        if (!retain(path) || !retain(type) || !retain(status))
            return fail(ErrorCode::ResourceLimit);
        result.assets.push_back({id, std::string(type), path, std::string(status)});
    }
    seen.clear();
    for (const auto& excerpt : scope.scripts)
    {
        const auto* asset = assets.find(excerpt.asset);
        if (!asset || asset->type != Assets::AssetType::Script || excerpt.firstLine == 0
            || !seen.insert(excerpt.asset).second)
            return fail(ErrorCode::InvalidScope);
        if (!retain(excerpt.text)) return fail(ErrorCode::ResourceLimit);
        result.scripts.push_back(excerpt);
    }
    std::set<std::size_t> diagnosticIndices;
    const auto& diagnostics = services.scriptDiagnostics();
    for (const auto index : scope.diagnosticIndices)
    {
        if (index >= diagnostics.size() || !diagnosticIndices.insert(index).second)
            return fail(ErrorCode::InvalidScope);
        const auto& diagnostic = diagnostics[index];
        if (diagnostic.project != project.definition().projectId
            || diagnostic.projectSession != project.sessionId())
            return fail(ErrorCode::InvalidScope);
        if (!retain(diagnostic.message)) return fail(ErrorCode::ResourceLimit);
        result.diagnostics.push_back({diagnostic.scriptAsset, diagnostic.entity,
            diagnostic.line, diagnostic.message});
    }
    if (scope.includeReflection)
    {
        for (const auto id : componentWhitelist)
        {
            const auto* descriptor = ReflectionRegistry::findComponent(id);
            if (!descriptor) return fail(ErrorCode::InvalidScope);
            if (!retain(id)) return fail(ErrorCode::ResourceLimit);
            ComponentSchema schema{std::string(id), {}};
            for (const auto& property : descriptor->properties)
            {
                if (!retain(property.id)) return fail(ErrorCode::ResourceLimit);
                schema.fields.push_back({property.id, property.type});
            }
            result.reflection.push_back(std::move(schema));
        }
    }
    if(scope.includeReflection) {
        auto schemas=nlohmann::json::array();
        std::vector<std::string> schemaDiagnostics;
        const auto catalog=Scripting::loadScriptComponentCatalog(project.assetsPath(),assets,schemaDiagnostics);
        for(const auto& [id,schema]:catalog.schemas()) {
            if(std::find(scope.assets.begin(),scope.assets.end(),schema.asset)==scope.assets.end())continue;
            auto fields=nlohmann::json::array();for(const auto& f:schema.fields)fields.push_back({{"id",f.id},{"type",f.type},{"default",nlohmann::json::parse(f.defaultJson)},{"min",f.minimum},{"max",f.maximum}});
            schemas.push_back({{"id",id},{"asset",schema.asset.toString()},{"version",schema.version},{"fields",fields},{"requires",schema.requiresTypes},{"excludes",schema.excludes}});
        }
        result.projectSchemas=schemas.dump();if(!retain(result.projectSchemas))return fail(ErrorCode::ResourceLimit);
    }
    return {std::move(result), ErrorCode::None};
}
}

void Arc::Editor::EditorServices::refreshScriptComponents()
{
    components_={};componentDiagnostics_.clear();
    if(scriptProject_&&scriptAssets_)components_=Scripting::loadScriptComponentCatalog(scriptProject_->assetsPath(),*scriptAssets_,componentDiagnostics_);
}

#include "ProjectTemplates.inl"
#include "EditorDiagnostics.inl"
#include "ViewportPreferences.inl"
