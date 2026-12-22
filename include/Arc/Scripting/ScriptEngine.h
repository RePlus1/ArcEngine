#pragma once
#include <Arc/Scene/DataComponent.h>
#include <Arc/Animation/Flipbook.h>
#include <Arc/Scene/PhysicsSettings.h>

#include <Arc/Core/Uuid.h>
#include <Arc/Audio/AudioApi.h>
#include <Arc/Runtime/InputMapping.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Arc::Runtime
{
class InputState;
class GameUi;
}

namespace Arc::Project { class ProjectSaveStore; }
namespace Arc::Core { class DeterministicRandom; }
namespace Arc::Physics { class ScenePhysics; }
namespace Arc::Animation { class AnimationGraphSystem; }

namespace Arc::Scene
{
class Scene;
struct SystemEvent;
}

namespace Arc::Scripting
{
// Syntax only; never executes the chunk or opens libraries. Source <= 32 KiB.
[[nodiscard]] bool validateScriptSyntax(std::string_view source);
struct ScriptSource final
{
    Core::Uuid id;
    std::string name;
    std::string text;
};

using ScriptSourceProvider = std::function<bool(
    Core::Uuid,
    ScriptSource&,
    std::string&)>;

using ScriptModuleProvider = std::function<bool(
    std::string_view, ScriptSource&, std::string&)>;

enum class ScriptDiagnosticSeverity
{
    Info,
    Warning,
    Error
};

enum class ScriptDiagnosticKind
{
    Output,
    Source,
    Compile,
    Runtime,
    Limit,
    AudioUnavailable,
    GraphObservation
};

struct ScriptDiagnostic final
{
    ScriptDiagnosticSeverity severity = ScriptDiagnosticSeverity::Error;
    ScriptDiagnosticKind kind = ScriptDiagnosticKind::Runtime;
    Core::Uuid scriptAsset;
    Core::Uuid entity;
    std::string sourceName;
    std::string callback;
    std::string message;
    std::size_t line = 0;
    std::string stackTrace;
    std::size_t repeatCount = 1;
    Core::Uuid project;
    Core::Uuid projectSession;
    Core::Uuid scriptInstance;
    bool resolved=false; // Historical Console entry; excluded from current Problems after a successful reload.
};

using ScriptAudioApi = Audio::AudioApi;

class ScriptComponentCatalog;
struct ScriptRenderResources;

using AnimationGraphInitializer = std::function<void(Scene::Scene&, Animation::AnimationGraphSystem&)>;

struct ScriptEngineConfig final
{
    const ScriptComponentCatalog* components = nullptr;
    Animation::FlipbookProvider animations;
    std::function<void(Core::Uuid,const Animation::Event&)> animationEvent;
    Physics::ScenePhysics* physics = nullptr;
    Runtime::GameUi* ui = nullptr;
    Project::ProjectSaveStore* saves = nullptr;
    std::function<bool(bool)> pauseGame;
    std::function<bool()> gamePaused;
    std::function<bool(Core::Uuid)> requestScene;
    std::function<Core::Uuid(Core::Uuid, float, float)> spawnPrefab;
    Runtime::InputMapping inputMapping = Runtime::InputMapping::defaults();
    std::size_t instructionLimitPerCallback = 100'000;
    std::size_t maximumSourceBytes = 4 * 1024 * 1024;
    std::size_t maximumMemoryBytes = 32 * 1024 * 1024;
    std::size_t maximumTasksPerInstance = 64;
    std::size_t maximumTaskResumesPerFrame = 16;
    std::size_t maximumModuleDepth = 32;
    std::size_t maximumPendingMessages = 256;
    std::size_t maximumEventSubscriptions = 4096;
    // Host supplies its graph definitions before scene scripts receive on_create.
    AnimationGraphInitializer initializeAnimationGraphs;
    std::function<bool(Core::Uuid, std::string, std::string)> emitSystemEvent;
    Core::DeterministicRandom* replayRandom = nullptr;
    std::function<std::optional<std::string>(std::string_view)> replayExternal;
    std::shared_ptr<ScriptRenderResources> renderResources;
};

class ScriptEngine final
{
public:
    ScriptEngine(
        Scene::Scene& scene,
        ScriptSourceProvider sourceProvider,
        const Runtime::InputState* input = nullptr,
        ScriptAudioApi* audio = nullptr,
        ScriptEngineConfig config = {},
        ScriptModuleProvider moduleProvider = {});
    ~ScriptEngine();

    ScriptEngine(const ScriptEngine&) = delete;
    ScriptEngine& operator=(const ScriptEngine&) = delete;
    ScriptEngine(ScriptEngine&&) noexcept;
    ScriptEngine& operator=(ScriptEngine&&) noexcept;

    [[nodiscard]] bool start();
    void fixedUpdate(double timeStepSeconds);
    void update(double frameDeltaSeconds);
    void deliverSystemEvents(std::span<const Scene::SystemEvent> events);
    void drawUi();
    void stop();
    void collision(Core::Uuid first, Core::Uuid second, bool trigger, bool began,
        Scene::PhysicsBackend backend = Scene::PhysicsBackend::Box2D, Core::Uuid worldSession = {}, Core::Uuid firstCollider = {}, Core::Uuid secondCollider = {});
    void beginCollisionEvents();
    void characterEvents();
    void endCollisionEvents();

    [[nodiscard]] bool reload(Core::Uuid scriptAsset);
    [[nodiscard]] bool running() const noexcept;
    [[nodiscard]] std::size_t instanceCount() const noexcept;
    [[nodiscard]] const std::vector<ScriptDiagnostic>& diagnostics() const noexcept;
    [[nodiscard]] std::uint64_t droppedDiagnostics() const noexcept;
    void clearDiagnostics();
    [[nodiscard]] Animation::AnimationGraphSystem& animationGraphs() noexcept;
    [[nodiscard]] const Animation::AnimationGraphSystem& animationGraphs() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
}
