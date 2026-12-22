#include <Arc/Assets/Material.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include <Arc/Assets/Flipbook.h>
#include "PhysicsLuaBindings.h"
#include "ScriptRegistration.h"
#include "ScriptRenderResources.h"
#include <Arc/Assets/BuiltinPrimitives.h>

#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Scripting/ScriptComponents.h>
#include <Arc/Assets/Model.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Physics/ScenePhysics.h>
#include <Arc/Audio/ProjectAudio.h>
#include <Arc/Scene/Prefab.h>
#include <Arc/Scripting/ScriptParameterSchema.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scene/SceneSystems.h>
#include <Arc/Project/ProjectSaveStore.h>
#include <Arc/Core/DeterministicRandom.h>
#include <bit>
#include <cmath>

#include <filesystem>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <regex>
#include <utility>
#include <set>
#include "ProjectAnimationGraphs.inl"

namespace Arc::Scripting
{
namespace
{
bool isWithin(
    const std::filesystem::path& root,
    const std::filesystem::path& candidate)
{
    const auto relative = candidate.lexically_normal().lexically_relative(
        root.lexically_normal());
    return !relative.empty() && !relative.is_absolute()
        && *relative.begin() != "..";
}
}

bool loadProjectScriptModule(
    const std::filesystem::path& assetsRoot,
    const std::filesystem::path& scriptsRoot,
    const Assets::AssetRegistry& assets,
    const std::string_view name, ScriptSource& source, std::string& error)
{
    static const std::regex validName("[A-Za-z_][A-Za-z_0-9]*(\\.[A-Za-z_][A-Za-z_0-9]*)*");
    if (name.empty() || name.size() > 256 || !std::regex_match(name.begin(), name.end(), validName))
    {
        error = "Invalid project module name";
        return false;
    }
    std::string relative(name);
    std::replace(relative.begin(), relative.end(), '.', '/');
    const auto path = scriptsRoot / (relative + ".lua");
    const auto* record = assets.find(path.lexically_relative(assetsRoot));
    std::error_code ec;
    const auto root = std::filesystem::weakly_canonical(scriptsRoot, ec);
    const auto resolved = std::filesystem::weakly_canonical(path, ec);
    if (ec || !isWithin(root, resolved) || record == nullptr
        || record->type != Assets::AssetType::Script
        || record->status == Assets::AssetImportStatus::Missing)
    {
        error = "Module is not a registered script below the current project's Scripts root";
        return false;
    }
    const auto size = std::filesystem::file_size(resolved, ec);
    if (ec || size > 4 * 1024 * 1024)
    {
        error = "Module source size limit exceeded or source is unavailable";
        return false;
    }
    std::ifstream input(resolved, std::ios::binary);
    std::string text(std::istreambuf_iterator<char>{input}, {});
    if (!input || input.bad())
    {
        error = "Unable to read project module";
        return false;
    }
    source = {record->id, record->relativePath.generic_string(), std::move(text)};
    error.clear();
    return true;
}

class ProjectScriptRuntime::Impl final
{
public:
    Impl(
        Scene::Scene& scene,
        const Project::ProjectContext& project,
        const Assets::AssetRegistry& assets,
        const Runtime::InputState* input,
        ScriptAudioApi* audio,
        ScriptEngineConfig config)
        : projectId_(project.definition().projectId)
        , projectSession_(project.sessionId())
        , assetsRoot_(project.assetsPath())
        , projectRoot_(project.root()), cacheRoot_(project.cachePath())
        , scriptsRoot_(project.scriptsPath())
        , assets_(&assets)
        , scene_(&scene)
        , input_(input)
        , graphs_(project, assets)
    {
        if (!config.inputMapping.load(project.settingsPath() / "Input.json", startupError_))
        {
            ScriptDiagnostic diagnostic;
            diagnostic.kind = ScriptDiagnosticKind::Source;
            diagnostic.sourceName = "Settings/Input.json";
            diagnostic.callback = "input_mapping";
            diagnostic.message = startupError_;
            diagnostic.project = projectId_;
            diagnostic.projectSession = projectSession_;
            hostDiagnostics_.push_back(std::move(diagnostic));
            return;
        }
        std::vector<std::string> definitionErrors;
        catalog_ = loadScriptComponentCatalog(assetsRoot_, assets, definitionErrors, [this](std::string_view name,ScriptSource& source,std::string& error){return loadProjectScriptModule(assetsRoot_,scriptsRoot_,*assets_,name,source,error);});
        for (const auto& error : definitionErrors) report("component_definition", error);
        config.components = &catalog_;
        config.animations=Assets::flipbookProvider(project.assetsPath(),assets);
        meshes_ = Assets::collisionMeshProvider(project.assetsPath(),project.cachePath(),project.root(),assets);
        physics_ = std::make_unique<Physics::ScenePhysics>(scene,meshes_);
        if (audio == nullptr)
        {
            ownedAudio_ = std::make_unique<Audio::ProjectAudio>(project, assets);
            audio = ownedAudio_.get();
        }
        audio_ = audio;
        saves_ = std::make_unique<Project::ProjectSaveStore>(project);
        config.saves = saves_.get();
        config.ui = &ui_;
        config.pauseGame = [this](bool paused) {
            if (closed_ || transitioning_) return false;
            gamePaused_ = paused;
            if (audio_) audio_->setPaused(paused_ || gamePaused_);
            return true;
        };
        config.gamePaused = [this]() { return gamePaused_; };
        config.requestScene = [this](Core::Uuid id) { return requestScene(id); };
        config.spawnPrefab = [this](Core::Uuid id, float x, float y) { return queuePrefab(id, {x, y}); };
        config.emitSystemEvent = [this](Core::Uuid source, std::string topic, std::string payload) {
            return !closed_ && !transitioning_
                && Scene::enqueueSystemEvent(nextSystemEvents_, {source, std::move(topic), std::move(payload)});
        };
        auto initialize = std::move(config.initializeAnimationGraphs);
        config.initializeAnimationGraphs = [this, initialize = std::move(initialize)](Scene::Scene& scene, Animation::AnimationGraphSystem& system) {
            graphs_.reset();
            synchronizeGraphs(system);
            if (initialize) initialize(scene, system);
            static_cast<void>(system.advance(0));
        };
        config_ = std::move(config);
        buildEngine();
    }

    #include "ProjectRenderResources.inl"

    void buildEngine()
    {
        config_.physics = physics_.get();
        config_.renderResources = renderResources();
        engine_ = std::make_unique<ScriptEngine>(*scene_,
            [this](Core::Uuid id, ScriptSource& source, std::string& error) { return loadSource(id, source, error); },
            tape_ ? &replayInput_ : input_, tape_ ? nullptr : audio_, config_,
            [this](std::string_view name, ScriptSource& source, std::string& error) {
                if (closed_) { error = "Project script runtime is closed"; return false; }
                return loadProjectScriptModule(assetsRoot_, scriptsRoot_, *assets_, name, source, error);
            });
    }

    bool configureReplay(Runtime::ReplayTape tape, bool recording, std::string& error)
    {
        if (closed_ || !engine_ || engine_->running() || tape_) {
            error = "Configure replay once, before starting an open runtime";
            return false;
        }
        if (!tape.valid() || tape.project != projectId_) { error = "Invalid replay or project mismatch"; return false; }
        tape_ = std::move(tape);
        recording_ = recording;
        replayRandom_ = Core::DeterministicRandom(tape_->seed);
        replayIds_ = Core::DeterministicRandom(tape_->seed ^ 0x556e697175654964ULL);
        config_.replayRandom = &replayRandom_;
        config_.replayExternal = [this](std::string_view key) -> std::optional<std::string> {
            const auto value = external(key);
            return value ? std::optional<std::string>{*value} : std::nullopt;
        };
        config_.saves = nullptr;
        buildEngine();
        error.clear();
        return true;
    }

    std::optional<std::string_view> external(std::string_view key) const noexcept
    {
        if (!activeReplayTick_) return {};
        const auto value = activeReplayTick_->external.find(key);
        return value == activeReplayTick_->external.end() ? std::nullopt
            : std::optional<std::string_view>{value->second};
    }

    std::uint64_t replayDigest() const
    {
        Core::StateDigest digest;
        Scene::SceneSerializer::summarize(*scene_, digest);
        digest.append(replayRandom_.state());
        digest.append(replayIds_.state());
        digest.append(sceneGeneration_);
        digest.append(static_cast<std::uint64_t>(gamePaused_));
        digest.append(pendingScene_.value_or(Core::Uuid{}));
        digest.append(spawns_.size());
        for (const auto& spawn : spawns_) {
            digest.append(spawn.root);
            digest.append(std::bit_cast<std::uint32_t>(spawn.position.x));
            digest.append(std::bit_cast<std::uint32_t>(spawn.position.y));
            digest.append(Scene::PrefabSerializer::serialize(spawn.prefab));
        }
        for (const auto* events : {&systemEvents_, &nextSystemEvents_}) {
            digest.append(events->size());
            for (const auto& event : *events) {
                digest.append(event.source);
                digest.append(event.topic);
                digest.append(event.payload);
            }
        }
        for (const auto entity : scene_->borrowEntities()) {
            const auto* pool = scene_->findInstancePool(entity);
            if (!pool) continue;
            digest.append(entity.id);
            digest.append(pool->resource());
            digest.append(pool->size());
            for (std::size_t i = 0; i < pool->size(); ++i) {
                const auto p = pool->positions()[i];
                const auto r = pool->rotations()[i];
                const auto s = pool->scales()[i];
                for (float value : {p.x, p.y, p.z, r.x, r.y, r.z, r.w, s.x, s.y, s.z})
                    digest.append(std::bit_cast<std::uint32_t>(value));
            }
        }
        return digest.value();
    }

    void synchronizeGraphs(Animation::AnimationGraphSystem& system)
    {
        graphs_.synchronize(*scene_, system, [this](std::string error) { report("animation_graph", std::move(error)); });
    }

    void report(const char* callback, std::string error)
    {
        error.resize(std::min<std::size_t>(error.size(),4096));
        for (auto& diagnostic : hostDiagnostics_)
            if (diagnostic.callback == callback && diagnostic.message == error)
            { ++diagnostic.repeatCount; return; }
        if (hostDiagnostics_.size() >= 128){hostDiagnostics_.erase(hostDiagnostics_.begin());++hostDiagnosticsDropped_;}
        ScriptDiagnostic diagnostic;
        diagnostic.kind = ScriptDiagnosticKind::Runtime;
        diagnostic.callback = callback;
        diagnostic.message = std::move(error);
        diagnostic.project = projectId_;
        diagnostic.projectSession = projectSession_;
        hostDiagnostics_.push_back(std::move(diagnostic));
    }

    bool assetPath(Core::Uuid id, Assets::AssetType type, std::filesystem::path& path, std::string& error) const
    {
        const auto* record = assets_->find(id);
        if (!record || record->type != type || record->status == Assets::AssetImportStatus::Missing
            || record->status == Assets::AssetImportStatus::Failed)
        { error = "Asset is unavailable or has the wrong type in the current project"; return false; }
        std::error_code ec;
        const auto root = std::filesystem::weakly_canonical(assetsRoot_, ec);
        if (ec) { error = "Project Assets root is unavailable"; return false; }
        path = std::filesystem::weakly_canonical(assetsRoot_ / record->relativePath, ec);
        if (ec || !isWithin(root, path)) { error = "Asset path escapes the project Assets root"; return false; }
        const auto size = std::filesystem::file_size(path, ec);
        if (ec || size > 16 * 1024 * 1024) { error = "Asset is unavailable or exceeds 16 MiB"; return false; }
        return true;
    }

    bool requestScene(Core::Uuid id)
    {
        if (closed_ || transitioning_ || !engine_ || !engine_->running()) return false;
        std::filesystem::path path;
        std::string error;
        if (!assetPath(id, Assets::AssetType::Scene, path, error))
        { report("Scene.load", error); return false; }
        if (pendingScene_ && *pendingScene_ != id) return false;
        pendingScene_ = id;
        return true;
    }

    Core::Uuid queuePrefab(Core::Uuid id, glm::vec2 position)
    {
        if (closed_ || transitioning_ || !engine_ || !engine_->running() || spawns_.size() >= 32) return {};
        std::filesystem::path path;
        std::string error;
        if (!assetPath(id, Assets::AssetType::Prefab, path, error))
        { report("Prefab.spawn", error); return {}; }
        auto prefab = Scene::PrefabSerializer::load(path, error);
        if (!prefab) { report("Prefab.spawn", error); return {}; }
        std::size_t count = scene_->entityCount() + prefab->scene.entityCount();
        for (const auto& spawn : spawns_) count += spawn.prefab.scene.entityCount();
        if (count > 10000) { report("Prefab.spawn", "Runtime entity limit (10000) exceeded"); return {}; }
        auto root = Core::Uuid::generate();
        spawns_.push_back({std::move(*prefab), position, root});
        return root;
    }

    bool validateAnimations(Scene::Scene& candidate,std::string& error) {
        for(auto entity:candidate.entities())if(candidate.hasComponent<Scene::AnimatorComponent>(entity)) {
            const auto& c=candidate.getComponent<Scene::AnimatorComponent>(entity);
            if(!Scene::validAnimator(c)){error="Invalid Animator";return false;}
            if(!c.animationAsset.isValid())continue;
            if (assets_->isValidReference(c.animationAsset, Assets::AssetType::AnimationGraph)) {
                if (!graphs_.validate(candidate, entity, c, error)) return false;
                continue;
            }
            auto asset=config_.animations?config_.animations(c.animationAsset,error):nullptr;
            if(!candidate.hasComponent<Scene::SpriteComponent>(entity)||!asset||std::size_t(c.initialState)>=asset->clips.size()){if(error.empty())error="Animator requires Sprite and a valid initial state";return false;}
        }
        return true;
    }

    bool preflight(Scene::Scene& candidate, std::string& error)
    {
        if (candidate.entityCount() > 10000) { error = "Runtime scene exceeds 10000 entities"; return false; }
        if (!Physics::ScenePhysics::preflight(candidate, error, meshes_)) return false;
        if(!validateAnimations(candidate,error))return false;
        for (auto entity : candidate.entities())
        {
            if (!candidate.hasComponent<Scene::ScriptComponent>(entity)) continue;
            for(auto* item:candidate.getComponent<Scene::ScriptComponent>(entity).instances()) {
            auto& component = *item;
            if (!component.enabled || !component.scriptAsset.isValid()) continue;
            ScriptSource source;
            if (!loadSource(component.scriptAsset, source, error)) return false;
            const auto schema = parseScriptParameterSchema(source.text, source.name,
                [this](std::string_view name, ScriptSource& out, std::string& message) {
                    return loadProjectScriptModule(assetsRoot_, scriptsRoot_, *assets_, name, out, message);
                });
            if (!schema) { error = source.name + ": " + schema.error; return false; }
            if(!prepareScriptComponent(component,schema,error))return false;
            }
            if(!catalog_.validate(candidate,entity,error))return false;
        }
        return true;
    }

    void commitRequests()
    {
        // Never replace a VM or mutate its instance map while a Lua callback is on the stack.
        const auto sceneRequest = std::exchange(pendingScene_, std::nullopt);
        auto spawns = std::move(spawns_);
        spawns_.clear();
        if (sceneRequest)
        {
            std::filesystem::path path;
            std::string error;
            if (!assetPath(*sceneRequest, Assets::AssetType::Scene, path, error))
            { report("Scene.load", error); return; }
            auto loaded = Scene::SceneSerializer::load(path);
            if (!loaded) { report("Scene.load", loaded.message); return; }
            if (!preflight(*loaded.scene, error))
            { report("Scene.load", error); return; }
            auto preparedPhysics = std::make_unique<Physics::ScenePhysics>(*loaded.scene,meshes_);
            if (!preparedPhysics->start(error, tape_.has_value())) { report("Scene.load", error); return; }
            if (prepareScene_ && !prepareScene_(*loaded.scene, error)) { report("Scene.load", error); return; }
            transitioning_ = true;
            engine_->stop();
            engine_.reset();
            if (audio_) audio_->stopAll();
            physics_.reset();
            ui_.clear();
            gamePaused_ = false;
            *scene_ = std::move(*loaded.scene);
            preparedPhysics->rebindScene(*scene_);
            physics_ = std::move(preparedPhysics);
            hostDiagnostics_.clear();
            startupError_.clear();
            ++sceneGeneration_;
            frameWork_.invalidate();
            systemCommands_.clear();
            systemEvents_.clear();
            nextSystemEvents_.clear();
            // Hosts release old scene textures/reset input before the new on_create callbacks.
            if (sceneCommitted_) sceneCommitted_(true);
            transitioning_ = false;
            buildEngine();
            if (!engine_->start()) physics_->stop();
            engine_->drawUi();
            if (audio_) audio_->setPaused(paused_ || gamePaused_);
            return;
        }
        const auto validate = [this](Scene::Scene& candidate, std::string& error) {
            return preflight(candidate, error) && (!prepareScene_ || prepareScene_(candidate, error));
        };
        bool changed = false;
        for (auto& spawn : spawns)
        {
            std::string error;
            Scene::CommandBuffer spawnCommands;
            spawnCommands.enqueue([&spawn](Scene::Scene& candidate, std::string& message) {
                return spawn.prefab.instantiate(candidate, spawn.position, message, false, spawn.root).has_value();
            });
            if (!spawnCommands.commit(*scene_, error, validate))
            { report("Prefab.spawn", error); continue; }
            changed = true;
            if (sceneCommitted_) sceneCommitted_(false);
        }
        if (!systemCommands_.empty()) {
            std::string error;
            if (systemCommands_.commit(*scene_, error, validate)) {
                changed = true;
                if (sceneCommitted_) sceneCommitted_(false);
            } else report("system_commands", error);
        }
        if (changed) {
            synchronizeGraphs(engine_->animationGraphs());
            static_cast<void>(engine_->animationGraphs().advance(0));
        }
    }

    void runSystems(Scene::SystemPhase phase, double seconds)
    {
        std::string error;
        if (!systems_.run(phase, *scene_, seconds, systemCommands_, systemEvents_, nextSystemEvents_, error)) {
            systemCommands_.clear();
            nextSystemEvents_.clear();
            report("system", error);
        }
    }

    bool loadSource(
        const Core::Uuid id,
        ScriptSource& source,
        std::string& error) const
    {
        if (closed_)
        {
            error = "Project script runtime is closed";
            return false;
        }
        const Assets::AssetRecord* record = assets_->find(id);
        if (record == nullptr || record->type != Assets::AssetType::Script
            || record->status == Assets::AssetImportStatus::Missing)
        {
            error = "Script asset is not registered in the current project";
            return false;
        }

        const std::filesystem::path path =
            (assetsRoot_ / record->relativePath).lexically_normal();
        std::error_code pathError;
        const auto canonicalRoot = std::filesystem::weakly_canonical(scriptsRoot_, pathError);
        const auto canonicalPath = std::filesystem::weakly_canonical(path, pathError);
        if (pathError || !isWithin(scriptsRoot_, path)
            || !isWithin(canonicalRoot, canonicalPath))
        {
            error = "Script asset is outside the current project's script root";
            return false;
        }
        std::ifstream input(path, std::ios::binary);
        if (!input)
        {
            error = "Unable to open project script source";
            return false;
        }
        const auto size = std::filesystem::file_size(path, pathError);
        if (pathError || size > 4 * 1024 * 1024)
        {
            error = "Script source size limit exceeded or source is unavailable";
            return false;
        }
        std::string text(
            std::istreambuf_iterator<char>{input},
            std::istreambuf_iterator<char>{});
        if (!input.good() && !input.eof())
        {
            error = "Unable to read project script source";
            return false;
        }
        source = {id, record->relativePath.generic_string(), std::move(text)};
        error.clear();
        return true;
    }

    Core::Uuid projectId_;
    Core::Uuid projectSession_;
    std::filesystem::path assetsRoot_;
    std::filesystem::path projectRoot_, cacheRoot_;
    std::filesystem::path scriptsRoot_;
    const Assets::AssetRegistry* assets_ = nullptr;
    std::unique_ptr<ScriptEngine> engine_;
    ProjectAnimationGraphs graphs_;
    std::unique_ptr<Physics::ScenePhysics> physics_;
    Physics::MeshProvider meshes_;
    std::unique_ptr<Audio::ProjectAudio> ownedAudio_;
    ScriptAudioApi* audio_ = nullptr;
    bool paused_ = false;
    bool gamePaused_ = false;
    Runtime::GameUi ui_;
    std::unique_ptr<Project::ProjectSaveStore> saves_;
    Scene::Scene* scene_ = nullptr;
    const Runtime::InputState* input_ = nullptr;
    ScriptComponentCatalog catalog_;
    ScriptEngineConfig config_;
    std::optional<Core::Uuid> pendingScene_;
    struct Spawn { Scene::Prefab prefab; glm::vec2 position; Core::Uuid root; };
    std::vector<Spawn> spawns_;
    Scene::SystemSchedule systems_;
    Scene::FrameWork frameWork_;
    Scene::CommandBuffer systemCommands_;
    std::vector<Scene::SystemEvent> systemEvents_, nextSystemEvents_;
    bool transitioning_ = false;
    std::size_t sceneGeneration_ = 0;
    std::function<bool(const Scene::Scene&, std::string&)> prepareScene_;
    std::function<void(bool)> sceneCommitted_;
    std::vector<ScriptDiagnostic> hostDiagnostics_;
    std::uint64_t hostDiagnosticsDropped_=0;

    void reportPhysicsError(const std::string& error)
    {
        startupError_ = error;
        report("physics", error);
    }
    std::string startupError_;
    mutable std::vector<ScriptDiagnostic> diagnosticsCache_;
    bool closed_ = false;
    std::optional<Runtime::ReplayTape> tape_;
    const Runtime::ReplayTick* activeReplayTick_ = nullptr;
    Runtime::InputState replayInput_;
    Core::DeterministicRandom replayRandom_, replayIds_;
    std::optional<Runtime::ReplayStep> replayFailure_;
    std::size_t nextReplayTick_ = 0;
    std::size_t recordedBytes_ = 512;
    bool recording_ = false;
};

ProjectScriptRuntime::ProjectScriptRuntime(
    Scene::Scene& scene,
    const Project::ProjectContext& project,
    const Assets::AssetRegistry& assets,
    const Runtime::InputState* input,
    ScriptAudioApi* audio,
    ScriptEngineConfig config)
    : impl_(std::make_unique<Impl>(
          scene, project, assets, input, audio, config))
{
}

ProjectScriptRuntime::~ProjectScriptRuntime()
{
    close();
}

bool ProjectScriptRuntime::start()
{
    if (impl_->closed_ || !impl_->engine_ || impl_->engine_->running()) return false;
    std::string error;
    std::optional<Core::ScopedDeterministicIds> replayIds;
    if (impl_->tape_) {
        if (impl_->replayFailure_) return false;
        std::uint64_t initial = 0;
        try { initial = impl_->replayDigest(); }
        catch (const std::exception& exception) {
            impl_->replayFailure_ = Runtime::ReplayStep{Runtime::ReplayStepStatus::Rejected, 0, 0, 0, exception.what()};
            impl_->report("replay", impl_->replayFailure_->message);
            return false;
        }
        if (impl_->recording_) impl_->tape_->initialDigest = initial;
        else if (initial != impl_->tape_->initialDigest) {
            impl_->replayFailure_ = Runtime::ReplayStep{Runtime::ReplayStepStatus::Diverged, 0,
                impl_->tape_->initialDigest, initial, "Replay initial state differs"};
            impl_->report("replay", impl_->replayFailure_->message);
            return false;
        }
        replayIds.emplace(impl_->replayIds_);
    }
    if(!impl_->validateAnimations(*impl_->scene_,error)){impl_->report("animation/startup",error);return false;}
    if (!impl_->physics_->start(error, impl_->tape_.has_value())) { impl_->reportPhysicsError(error); return false; }
    const bool started = impl_->engine_->start();
    // A missing/invalid instance remains a diagnosed placeholder. Keep healthy
    // siblings and physics alive; a legacy single broken script still fails boot.
    const bool usable = started || (impl_->engine_->running() && impl_->engine_->instanceCount() != 0);
    if (!usable) impl_->physics_->stop();
    impl_->engine_->drawUi();
    return usable;
}

bool ProjectScriptRuntime::recordReplay(std::uint64_t seed, double timeStep, std::string configuration, std::string& error)
{
    Runtime::ReplayTape tape;
    tape.project = impl_->projectId_;
    tape.configuration = std::move(configuration);
    tape.seed = seed;
    tape.timeStep = timeStep;
    return impl_->configureReplay(std::move(tape), true, error);
}

bool ProjectScriptRuntime::replay(Runtime::ReplayTape tape, std::string_view configuration, std::string& error)
{
    if (tape.configuration != configuration) { error = "Replay build/configuration fingerprint differs"; return false; }
    return impl_->configureReplay(std::move(tape), false, error);
}

const Runtime::ReplayTape* ProjectScriptRuntime::recordedReplay() const noexcept
{ return impl_->tape_ && impl_->recording_ ? &*impl_->tape_ : nullptr; }

std::optional<std::string_view> ProjectScriptRuntime::replayExternal(std::string_view key) const noexcept
{ return impl_->external(key); }

Runtime::ReplayStep ProjectScriptRuntime::deterministicTick(const Runtime::ReplayTick& tick)
{
    using Status = Runtime::ReplayStepStatus;
    const auto index = impl_->nextReplayTick_ + 1;
    if (!running() || impl_->activeReplayTick_ || !impl_->replayInput_.restore(tick.input))
        return {Status::Rejected, index, 0, 0, "Replay runtime or input is invalid"};
    struct TickScope
    {
        const Runtime::ReplayTick*& current;
        ~TickScope() { current = nullptr; }
    } tickScope{impl_->activeReplayTick_};
    impl_->activeReplayTick_ = &tick;
    const Core::ScopedDeterministicIds deterministicIds(impl_->replayIds_);
    try {
        fixedUpdate(impl_->tape_->timeStep);
        update(impl_->tape_->timeStep);
        if (!running()) return {Status::Rejected, index, 0, 0, "Simulation stopped during replay tick"};
        return {Status::Processed, index, tick.digest, impl_->replayDigest(), {}};
    } catch (const std::exception& error) {
        return {Status::Rejected, index, 0, 0, error.what()};
    }
}

Runtime::ReplayStep ProjectScriptRuntime::recordTick(const Runtime::InputState& input, Runtime::ReplayExternalResults external)
{
    using Status = Runtime::ReplayStepStatus;
    if (!impl_->tape_ || !impl_->recording_) return {Status::Rejected, 0, 0, 0, "Replay recording is not configured"};
    if (impl_->replayFailure_) return *impl_->replayFailure_;
    if (!running() || impl_->activeReplayTick_) return {Status::Rejected, 0, 0, 0, "Replay runtime is not ready"};
    Runtime::ReplayTick tick{input.snapshot(), std::move(external)};
    const auto bytes = Runtime::ReplayTape::tickBytes(tick);
    if (!bytes || *bytes > Runtime::ReplayTape::maximumBytes - impl_->recordedBytes_
        || impl_->nextReplayTick_ >= Runtime::ReplayTape::maximumTicks)
        return {Status::Rejected, impl_->nextReplayTick_ + 1, 0, 0, "Replay input or capacity limit exceeded"};
    auto& recorded = impl_->tape_->ticks.emplace_back(std::move(tick));
    const auto result = deterministicTick(recorded);
    if (result.status == Status::Processed) {
        recorded.digest = result.actual;
        impl_->recordedBytes_ += *bytes;
        ++impl_->nextReplayTick_;
    } else {
        impl_->tape_->ticks.pop_back();
        impl_->replayFailure_ = result;
    }
    return result;
}

Runtime::ReplayStep ProjectScriptRuntime::playTick()
{
    using Status = Runtime::ReplayStepStatus;
    if (!impl_->tape_ || impl_->recording_) return {Status::Rejected, 0, 0, 0, "Replay playback is not configured"};
    if (impl_->replayFailure_) return *impl_->replayFailure_;
    if (!running() || impl_->activeReplayTick_)
        return {Status::Rejected, impl_->nextReplayTick_, 0, 0, "Replay runtime is not ready"};
    if (impl_->nextReplayTick_ == impl_->tape_->ticks.size())
        return {Status::Finished, impl_->nextReplayTick_, 0, 0, {}};
    auto result = deterministicTick(impl_->tape_->ticks[impl_->nextReplayTick_]);
    if (result.status == Status::Processed && result.expected != result.actual) {
        result.status = Status::Diverged;
        result.message = "Replay state digest differs";
    }
    if (result.status == Status::Processed) ++impl_->nextReplayTick_;
    else impl_->replayFailure_ = result;
    return result;
}

void ProjectScriptRuntime::fixedUpdate(const double timeStepSeconds)
{
    if (impl_->tape_ && !impl_->activeReplayTick_) return;
    if (impl_->closed_ || impl_->gamePaused_ || !impl_->engine_ || !impl_->engine_->running()
        || !std::isfinite(timeStepSeconds) || timeStepSeconds <= 0) return;
    impl_->synchronizeGraphs(impl_->engine_->animationGraphs());
    impl_->runSystems(Scene::SystemPhase::BeforePhysics, timeStepSeconds);
    impl_->engine_->fixedUpdate(timeStepSeconds);
    std::string error;
    if (!impl_->physics_->step(timeStepSeconds, error))
    {
        impl_->reportPhysicsError(error);
        impl_->engine_->stop();
        impl_->physics_->stop();
        if (impl_->audio_) impl_->audio_->stopAll();
        return;
    }
    impl_->engine_->beginCollisionEvents();
    impl_->engine_->characterEvents();
    impl_->physics_->dispatchEvents([&](const auto& event) {
        impl_->engine_->collision(event.first.id, event.second.id, event.trigger, event.began, event.backend, event.session,event.firstCollider,event.secondCollider);
    });
    impl_->engine_->endCollisionEvents();
    impl_->runSystems(Scene::SystemPhase::AfterPhysics, timeStepSeconds);
}

void ProjectScriptRuntime::update(const double frameDeltaSeconds)
{
    if (impl_->tape_ && !impl_->activeReplayTick_) return;
    if (!impl_->closed_ && impl_->engine_ != nullptr)
    {
        impl_->engine_->drawUi();
        if (!impl_->gamePaused_ && impl_->engine_->running() && std::isfinite(frameDeltaSeconds) && frameDeltaSeconds >= 0) {
            impl_->synchronizeGraphs(impl_->engine_->animationGraphs());
            impl_->engine_->deliverSystemEvents(impl_->systemEvents_);
            impl_->engine_->update(frameDeltaSeconds);
            impl_->runSystems(Scene::SystemPhase::Frame, frameDeltaSeconds);
            std::string error;
            if (!impl_->frameWork_.drain(impl_->systemCommands_, impl_->nextSystemEvents_, error))
                impl_->report("worker_frame", error);
            impl_->systemEvents_ = std::exchange(impl_->nextSystemEvents_, {});
        } else impl_->frameWork_.invalidate();
        if (impl_->audio_) impl_->audio_->update();
        if (impl_->engine_->running()) impl_->commitRequests();
    }
}

Animation::AnimationGraphSystem* ProjectScriptRuntime::animationGraphs() noexcept
{ return impl_->engine_ ? &impl_->engine_->animationGraphs() : nullptr; }

const Animation::AnimationGraphSystem* ProjectScriptRuntime::animationGraphs() const noexcept
{ return impl_->engine_ ? &std::as_const(*impl_->engine_).animationGraphs() : nullptr; }

Scene::SystemSchedule& ProjectScriptRuntime::systems() noexcept { return impl_->systems_; }
Scene::FrameWork& ProjectScriptRuntime::frameWork() noexcept { return impl_->frameWork_; }

bool ProjectScriptRuntime::reload(const Core::Uuid scriptAsset)
{
    return !impl_->tape_ && !impl_->closed_ && impl_->engine_ != nullptr
        && impl_->engine_->reload(scriptAsset);
}

void ProjectScriptRuntime::close()
{
    if (impl_ == nullptr || impl_->closed_)
        return;
    impl_->closed_ = true;
    impl_->pendingScene_.reset();
    impl_->spawns_.clear();
    impl_->frameWork_.invalidate(true);
    impl_->systemCommands_.clear();
    impl_->systemEvents_.clear();
    impl_->nextSystemEvents_.clear();
    if (impl_->engine_ != nullptr)
    {
        impl_->engine_->stop();
        impl_->engine_.reset();
    }
    if (impl_->audio_) impl_->audio_->stopAll();
    impl_->audio_ = nullptr;
    impl_->ownedAudio_.reset();
    impl_->physics_.reset();
    impl_->ui_.clear();
    impl_->saves_.reset();
    impl_->catalog_ = {};
}

bool ProjectScriptRuntime::running() const noexcept
{
    return !impl_->closed_ && impl_->engine_ != nullptr
        && impl_->engine_->running();
}

Core::Uuid ProjectScriptRuntime::projectId() const noexcept
{
    return impl_->projectId_;
}

Core::Uuid ProjectScriptRuntime::projectSession() const noexcept
{
    return impl_->projectSession_;
}

std::size_t ProjectScriptRuntime::instanceCount() const noexcept
{
    return impl_->engine_ == nullptr ? 0 : impl_->engine_->instanceCount();
}

const std::vector<ScriptDiagnostic>& ProjectScriptRuntime::diagnostics() const noexcept
{
    static const std::vector<ScriptDiagnostic> empty;
    if (impl_->closed_) return empty;
    impl_->diagnosticsCache_ = impl_->hostDiagnostics_;
    if (impl_->engine_)
    {
        const auto& diagnostics = impl_->engine_->diagnostics();
        impl_->diagnosticsCache_.insert(impl_->diagnosticsCache_.end(), diagnostics.begin(), diagnostics.end());
    }
    for (auto& diagnostic : impl_->diagnosticsCache_)
    {
        diagnostic.project = impl_->projectId_;
        diagnostic.projectSession = impl_->projectSession_;
    }
    return impl_->diagnosticsCache_;
}
std::uint64_t ProjectScriptRuntime::droppedDiagnostics()const noexcept {
    return impl_->hostDiagnosticsDropped_+(impl_->engine_?impl_->engine_->droppedDiagnostics():0);
}
}

void Arc::Scripting::ProjectScriptRuntime::setPaused(bool paused)
{
    if (impl_->closed_) return;
    impl_->paused_ = paused;
    if (impl_->audio_) impl_->audio_->setPaused(paused || impl_->gamePaused_);
}

bool Arc::Scripting::ProjectScriptRuntime::requestScene(Core::Uuid asset)
{
    return impl_->requestScene(asset);
}
std::size_t Arc::Scripting::ProjectScriptRuntime::sceneGeneration() const noexcept
{
    return impl_->sceneGeneration_;
}
void Arc::Scripting::ProjectScriptRuntime::setSceneTransitionHooks(
    std::function<bool(const Scene::Scene&, std::string&)> prepare, std::function<void(bool)> committed)
{
    impl_->prepareScene_ = std::move(prepare);
    impl_->sceneCommitted_ = std::move(committed);
}

bool Arc::Scripting::ProjectScriptRuntime::gamePaused() const noexcept { return impl_->gamePaused_; }
const Arc::Runtime::GameUi& Arc::Scripting::ProjectScriptRuntime::ui() const noexcept { return impl_->ui_; }

std::vector<Arc::Physics::DebugLine> Arc::Scripting::ProjectScriptRuntime::physicsDebugLines() const
{return !impl_->closed_&&impl_->physics_?impl_->physics_->debugLines():std::vector<Physics::DebugLine>{};}

// Isolate sol2 binding template instantiations from the main environment builder.
void Arc::Scripting::installPhysicsBindings(sol::state_view lua,sol::table environment,sol::table physicsApi,
    Scene::Scene& scene,Scene::Entity entity,Physics::ScenePhysics* physics)
{
    const auto vectorValue=[lua](glm::vec3 v){auto t=sol::state_view(lua.lua_state()).create_table();t["x"]=v.x;t["y"]=v.y;t["z"]=v.z;return t;};
    const auto readVector=[](sol::table value){
        const sol::optional<float> x=value["x"],y=value["y"],z=value["z"];
        if(!x||!y||!z||!std::isfinite(*x)||!std::isfinite(*y)||!std::isfinite(*z))throw sol::error("Expected finite Vec3 x/y/z");
        return glm::vec3(*x,*y,*z);
    };
    #include "ScriptPhysicsApi.inl"
}

#include "ScriptComponents.inl"
#include "LogicGraph.inl"
#include "LogicGraphBindings.inl"
