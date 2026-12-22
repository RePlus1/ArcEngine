#pragma once
#include <Arc/Physics/PhysicsTypes.h>

#include <Arc/Scripting/ScriptEngine.h>
#include <Arc/Runtime/GameUi.h>
#include <Arc/Runtime/ReplayTape.h>

#include <memory>
#include <filesystem>

namespace Arc::Assets
{
class AssetRegistry;
}

namespace Arc::Project
{
class ProjectContext;
}

namespace Arc::Scene
{
class Scene;
class SystemSchedule;
class FrameWork;
}

namespace Arc::Scripting
{
[[nodiscard]] bool loadProjectScriptModule(
    const std::filesystem::path& assetsRoot,
    const std::filesystem::path& scriptsRoot,
    const Assets::AssetRegistry& assets,
    std::string_view name, ScriptSource& source, std::string& error);

class ProjectScriptRuntime final
{
public:
    ProjectScriptRuntime(
        Scene::Scene& scene,
        const Project::ProjectContext& project,
        const Assets::AssetRegistry& assets,
        const Runtime::InputState* input = nullptr,
        ScriptAudioApi* audio = nullptr,
        ScriptEngineConfig config = {});
    ~ProjectScriptRuntime();

    ProjectScriptRuntime(const ProjectScriptRuntime&) = delete;
    ProjectScriptRuntime& operator=(const ProjectScriptRuntime&) = delete;

    [[nodiscard]] bool start();
    // Configure before start. While configured, drive the runtime through exactly
    // one recordTick/playTick per fixed timestep instead of fixedUpdate/update.
    [[nodiscard]] bool recordReplay(std::uint64_t seed, double timeStep, std::string configuration, std::string& error);
    [[nodiscard]] bool replay(Runtime::ReplayTape tape, std::string_view configuration, std::string& error);
    [[nodiscard]] Runtime::ReplayStep recordTick(const Runtime::InputState& input, Runtime::ReplayExternalResults external = {});
    [[nodiscard]] Runtime::ReplayStep playTick();
    [[nodiscard]] const Runtime::ReplayTape* recordedReplay() const noexcept;
    [[nodiscard]] std::optional<std::string_view> replayExternal(std::string_view key) const noexcept;
    void fixedUpdate(double timeStepSeconds);
    void update(double frameDeltaSeconds);
    [[nodiscard]] bool reload(Core::Uuid scriptAsset);
    void close();
    void setPaused(bool paused);
    [[nodiscard]] bool gamePaused() const noexcept;
    [[nodiscard]] const Runtime::GameUi& ui() const noexcept;
    [[nodiscard]] Scene::SystemSchedule& systems() noexcept;
    [[nodiscard]] Scene::FrameWork& frameWork() noexcept;
    // Scoped to the current scene. Reacquire after a scene generation change.
    [[nodiscard]] Animation::AnimationGraphSystem* animationGraphs() noexcept;
    [[nodiscard]] const Animation::AnimationGraphSystem* animationGraphs() const noexcept;
    [[nodiscard]] bool requestScene(Core::Uuid asset);
    [[nodiscard]] std::size_t sceneGeneration() const noexcept;
    void setSceneTransitionHooks(
        std::function<bool(const Scene::Scene&, std::string&)> prepare,
        std::function<void(bool)> committed);

    [[nodiscard]] bool running() const noexcept;
    [[nodiscard]] std::vector<Physics::DebugLine> physicsDebugLines() const;
    [[nodiscard]] Core::Uuid projectId() const noexcept;
    [[nodiscard]] Core::Uuid projectSession() const noexcept;
    [[nodiscard]] std::size_t instanceCount() const noexcept;
    [[nodiscard]] const std::vector<ScriptDiagnostic>& diagnostics() const noexcept;
    [[nodiscard]] std::uint64_t droppedDiagnostics()const noexcept;

private:
    [[nodiscard]] Runtime::ReplayStep deterministicTick(const Runtime::ReplayTick& tick);
    class Impl;
    std::unique_ptr<Impl> impl_;
};
}
