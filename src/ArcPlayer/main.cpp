#include <Arc/Core/DiagnosticPath.h>
#include <Arc/Core/AtomicFile.h>
#include <sstream>
#include <Arc/Animation/AnimationGraphSystem.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/BuiltinPrimitives.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Core/BuildInfo.h>
#include <Arc/AI/ProviderSampleEntry.h>
#include <Arc/Core/Path.h>
#include <Arc/Project/ProjectService.h>
#include <Arc/Project/PlayerPackage.h>
#include <Arc/Project/ProjectSaveStore.h>
#include <Arc/Physics/ScenePhysics.h>
#include <Arc/Renderer/Renderer.h>
#include <Arc/Renderer/Screenshot.h>
#include <Arc/Assets/EnvironmentImage.h>
#include "../ArcAssets/IblStorage.h"
#include <Arc/Assets/Model.h>
#include <Arc/Assets/Material.h>
#include <Arc/Renderer/LightingFrame.h>
#include <Arc/Assets/AssetImportQueue.h>
#include <Arc/Runtime/Application.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scene/Components.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include <Arc/Scripting/Diagnostics.h>

#include "SdlEventTranslator.h"
#include "PlayerLogging.h"
#include "PlayerMeasurements.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <bimg/bimg.h>
#include <bimg/decode.h>
#include <bx/allocator.h>
#include <bx/error.h>

#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <stdexcept>
#include <unordered_set>
#include <utility>
#include <vector>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#include <Windows.h>
#endif

namespace
{
#if defined(_WIN32)
bool suppressWindowTransition(void* nativeWindow,bool suppress)
{
    if(!nativeWindow)return false;
    const auto library=LoadLibraryExW(L"dwmapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!library)return false;
    // Public DwmSetWindowAttribute ABI. Avoid uxtheme/GDI's global Arc symbol.
    using SetAttribute=HRESULT(WINAPI*)(HWND,DWORD,LPCVOID,DWORD);
    constexpr DWORD transitionsForceDisabled=3; // DWMWA_TRANSITIONS_FORCEDISABLED
    const auto set=reinterpret_cast<SetAttribute>(GetProcAddress(library,"DwmSetWindowAttribute"));
    const BOOL disabled=suppress?TRUE:FALSE;
    const bool changed=set&&SUCCEEDED(set(static_cast<HWND>(nativeWindow),transitionsForceDisabled,&disabled,sizeof(disabled)));
    FreeLibrary(library);return changed;
}
#endif
bool getBackbufferSize(SDL_Window* window, std::uint32_t& width, std::uint32_t& height)
{
    int pixelWidth = 0;
    int pixelHeight = 0;
    if (!SDL_GetWindowSizeInPixels(window, &pixelWidth, &pixelHeight)
        || pixelWidth <= 0 || pixelHeight <= 0)
    {
        return false;
    }

    width = static_cast<std::uint32_t>(pixelWidth);
    height = static_cast<std::uint32_t>(pixelHeight);
    return true;
}

struct DecodedTexture final
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;
};

std::optional<DecodedTexture> decodeTexture(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    const std::vector<std::uint8_t> bytes(
        std::istreambuf_iterator<char>{input},
        std::istreambuf_iterator<char>{});
    if (input.bad() || bytes.empty()
        || bytes.size() > std::numeric_limits<std::uint32_t>::max())
    {
        return std::nullopt;
    }

    bx::DefaultAllocator allocator;
    bx::Error decodeError;
    bimg::ImageContainer* image = bimg::imageParse(
        &allocator,
        bytes.data(),
        static_cast<std::uint32_t>(bytes.size()),
        bimg::TextureFormat::RGBA8,&decodeError);
    if (!decodeError.isOk() || image == nullptr || image->m_width == 0 || image->m_height == 0)
    {
        if (image != nullptr)
            bimg::imageFree(image);
        return std::nullopt;
    }

    const std::uint64_t byteCount = static_cast<std::uint64_t>(image->m_width)
        * static_cast<std::uint64_t>(image->m_height) * 4U;
    if (byteCount > image->m_size
        || byteCount > std::numeric_limits<std::size_t>::max())
    {
        bimg::imageFree(image);
        return std::nullopt;
    }
    DecodedTexture texture;
    texture.width = image->m_width;
    texture.height = image->m_height;
    const auto* first = static_cast<const std::uint8_t*>(image->m_data);
    texture.pixels.assign(first, first + static_cast<std::size_t>(byteCount));
    bimg::imageFree(image);
    return texture;
}

class PlayerApplication final : public Arc::Runtime::ApplicationDelegate
{
public:
    PlayerApplication(
        Arc::Runtime::Application& application,
        std::optional<std::filesystem::path> projectFile,
        const bool smokeTest, Arc::Player::PlayerLogging* logging = nullptr)
        : application_(&application)
        , projectFile_(std::move(projectFile))
        , smokeTest_(smokeTest)
        , logging_(logging)
    {
        if (const char* frames = std::getenv("ARC_BENCHMARK_FRAMES"))
            benchmarkFrames_ = std::clamp(std::atoi(frames), 0, 600);
    }

    bool initialize() override
    {
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
        {
            SDL_Log("SDL initialization failed: %s", SDL_GetError());
            return false;
        }
        sdlInitialized_ = true;

        window_ = SDL_CreateWindow(
            "ArcPlayer",
            1280,
            720,
            SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
        if (window_ == nullptr)
        {
            SDL_Log("Window creation failed: %s", SDL_GetError());
            shutdown();
            return false;
        }

        Arc::Rendering::RendererConfig rendererConfig;
#if defined(_WIN32)
        const SDL_PropertiesID windowProperties = SDL_GetWindowProperties(window_);
        rendererConfig.nativeWindow = SDL_GetPointerProperty(
            windowProperties,
            SDL_PROP_WINDOW_WIN32_HWND_POINTER,
            nullptr);
        startupTransitionsSuppressed_=suppressWindowTransition(rendererConfig.nativeWindow,true);
#else
        SDL_Log("ArcPlayer currently supports only Windows native windows");
#endif

        const char* basePath = SDL_GetBasePath();
        if (!getBackbufferSize(window_, rendererConfig.width, rendererConfig.height)
            || basePath == nullptr)
        {
            SDL_Log("Unable to determine the renderer configuration");
            shutdown();
            return false;
        }

        rendererConfig.shaderDirectory = std::string(basePath) + "shaders";
        measurements_.phase("platform");
        std::string projectError;
        const auto bundledProject = projectFile_ ? projectFile_
            : Arc::Project::resolvePlayerProject(Arc::Core::pathFromUtf8(basePath), projectError);
        if (!bundledProject)
        {
            SDL_Log("Game boot failed: %s", projectError.c_str());
            shutdown();
            return false;
        }
        const auto& projectFile = *bundledProject;
        if (!projectService_.open(projectFile, &projectError))
        {
            SDL_Log(
                "Project loading failed for %s: %s",
                projectFile.string().c_str(),
                projectError.c_str());
            shutdown();
            return false;
        }

        const Arc::Project::ProjectContext* project = projectService_.context();
        if (project == nullptr || !project->definition().startupScene)
        {
            SDL_Log("Project does not define a startup scene");
            shutdown();
            return false;
        }

        measurements_.phase("project_open");
        Arc::Assets::AssetScanner scanner(project->assetsPath(), assetRegistry_);
        const Arc::Assets::AssetScanResult scanResult = scanner.scan();
        if (!scanResult.succeeded())
        {
            SDL_Log("Project asset scan failed: %s", scanResult.issues.front().message.c_str());
            shutdown();
            return false;
        }
        measurements_.phase("asset_scan");
        measurements_.beginLoad();
        const Arc::Assets::AssetRecord* startupScene =
            assetRegistry_.find(*project->definition().startupScene);
        if (startupScene == nullptr
            || startupScene->type != Arc::Assets::AssetType::Scene)
        {
            Arc::Core::DiagnosticLocation location;location.asset=*project->definition().startupScene;
            Arc::Core::reportDiagnosticFailure(Arc::Core::DiagnosticSystem::Assets,Arc::Core::DiagnosticCode::ResourceMissing,
                {project->definition().projectId,project->sessionId(),{},0},"Project startup scene is not registered",Arc::Core::DiagnosticDisposition::Rejected,location);
            SDL_Log("Project startup scene is not registered as a scene asset");
            shutdown();
            return false;
        }

        const std::filesystem::path scenePath =
            project->assetsPath() / startupScene->relativePath;
        auto loadedScene = Arc::Scene::SceneSerializer::load(scenePath);
        if (!loadedScene)
        {
            SDL_Log(
                "Scene loading failed for %s: %s",
                scenePath.string().c_str(),
                loadedScene.message.c_str());
            shutdown();
            return false;
        }
        scene_ = std::move(*loadedScene.scene);
        if (smokeTest_ && scene_.name() == "SampleGame Script Playground")
        {
            smokePlayer_ = Arc::Scene::Entity{*Arc::Core::Uuid::parse("00000000-0000-0000-0000-000000000003")};
            if (!scene_.isAlive(*smokePlayer_))
                return false;
            const auto& transform = scene_.getComponent<Arc::Scene::TransformComponent>(*smokePlayer_);
            smokeStartX_ = transform.translation.x;
            smokeStartRotation_ = transform.rotation2D();
        }

        if (smokeTest_ && scene_.name() == "SampleGame Physics and Audio")
        {
            smokePhysics_ = true;
            smokePlayer_ = Arc::Scene::Entity{*Arc::Core::Uuid::parse("10000000-0000-0000-0000-000000000002")};
            if (!scene_.isAlive(*smokePlayer_)) return false;
        }

        smokeFlow_ = smokeTest_ && scene_.name() == "SampleGame Scene A";
        smokeUi_ = smokeTest_ && scene_.name() == "SampleGame UI and Save";
        smokeEscape_ = smokeTest_ && scene_.name() == "Key Escape - Level 1";
        smokeSpatial_=smokeTest_ && scene_.name()=="SampleGame Spatial Mixed";
        smokeCharacters_=smokeTest_ && scene_.name()=="Character Course";
        if(smokeSpatial_)smokeSpatialMode_=scene_.getComponent<Arc::Scene::CameraComponent>({*Arc::Core::Uuid::parse("60000000-0000-0000-0000-000000000001")}).projectionMode;
        measurements_.phase("scene_load");
        if (!renderer_.initialize(rendererConfig))
        {
            SDL_Log("Renderer initialization failed");
            shutdown();
            return false;
        }
        measurements_.phase("renderer_init");
        if (!prepareSceneTextures(*project, scene_))
        {
            shutdown();
            return false;
        }

        commitSceneTextures(false);
        measurements_.phase("resources");
        scriptRuntime_ = std::make_unique<Arc::Scripting::ProjectScriptRuntime>(
            scene_, *project, assetRegistry_, &application_->input());
        scriptRuntime_->setSceneTransitionHooks(
            [this, project](const Arc::Scene::Scene& scene, std::string& error) {
                return prepareSceneTextures(*project, scene, &error);
            }, [this](bool replaced) { commitSceneTextures(replaced); });
        if (!scriptRuntime_->start())
        {
            SDL_Log("Project script runtime failed to start");
            for (const auto& diagnostic : scriptRuntime_->diagnostics()) {
                Arc::Core::diagnostics().publish(Arc::Scripting::diagnosticRecord(diagnostic,
                    {project->definition().projectId,project->sessionId(),{},scriptRuntime_->sceneGeneration()}));
                SDL_Log("%s: %s", diagnostic.callback.c_str(), diagnostic.message.c_str());
            }
            shutdown();
            return false;
        }
        // Publish a usable window after resources/scripts are ready. Showing it
        // remains inside startup/load measurements, rather than exposing a
        // blank swap chain while the graphics device is being initialized.
        if (!SDL_ShowWindow(window_))
        {
            SDL_Log("Window display failed: %s", SDL_GetError());
            shutdown();
            return false;
        }
        measurements_.ready();
        return true;
    }

    void processEvents(Arc::Runtime::Application& application) override
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            if (auto translated = Arc::Player::translateSdlEvent(
                event,
                SDL_GetWindowID(window_)))
                application.postEvent(std::move(*translated));
        }
        if (smokeUi_)
        {
            auto key = [&](SDL_Scancode code, bool pressed) {
                SDL_Event event{};
                event.type = pressed ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                event.key.windowID = SDL_GetWindowID(window_); event.key.scancode = code;
                if (auto translated = Arc::Player::translateSdlEvent(event, SDL_GetWindowID(window_)))
                    application.postEvent(std::move(*translated));
            };
            auto click = [&](float x, float y) {
                int width = 0, height = 0; SDL_GetWindowSize(window_, &width, &height);
                for (const auto type : {SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP})
                {
                    SDL_Event event{}; event.type = type; event.button.windowID = SDL_GetWindowID(window_);
                    event.button.button = SDL_BUTTON_LEFT;
                    event.button.x = x / 1280 * width; event.button.y = y / 720 * height;
                    if (auto translated = Arc::Player::translateSdlEvent(event, SDL_GetWindowID(window_)))
                        application.postEvent(std::move(*translated));
                }
            };
            const auto has = [&](std::string_view text) {
                const auto& labels = scriptRuntime_->ui().labels();
                return std::any_of(labels.begin(), labels.end(), [&](const auto& label) { return label == text; });
            };
            if (uiSmokePhase_ == 0) { click(640,306); uiSmokePhase_ = 1; }
            else if (uiSmokePhase_ == 1 && has("PAUSE"))
            { key(SDL_SCANCODE_D,true); uiMoveUntil_ = smokeSeconds_ + 0.3; uiSmokePhase_ = 2; }
            else if (uiSmokePhase_ == 2 && smokeSeconds_ >= uiMoveUntil_)
            { key(SDL_SCANCODE_D,false); key(SDL_SCANCODE_ESCAPE,true); key(SDL_SCANCODE_ESCAPE,false); uiSmokePhase_ = 3; }
            else if (uiSmokePhase_ == 3 && has("PAUSED")) { click(640,342); uiSmokePhase_ = 4; }
            else if (uiSmokePhase_ == 4)
            {
                Arc::Project::SaveValues saved; std::string error;
                Arc::Project::ProjectSaveStore store(*projectService_.context());
                if (store.load("progress",saved,error,Arc::Physics::ScenePhysics::saveContract(scene_)))
                {
                    const auto found = saved.find("x");
                    if (found != saved.end())
                        if (const auto* value = std::get_if<double>(&found->second)) uiSavedX_ = *value;
                    uiSmokeValid_ = uiSavedX_ > -2.6 && scriptRuntime_->requestScene(
                        *Arc::Core::Uuid::parse("a790ce31-f36b-46af-90ab-25e81c6a0041"));
                    uiSmokePhase_ = 5;
                }
            }
            else if (uiSmokePhase_ == 5 && scriptRuntime_->sceneGeneration() == 1 && has("CONTINUE"))
            { click(640,374); uiSmokePhase_ = 6; }
            else if (uiSmokePhase_ == 6 && !scriptRuntime_->gamePaused() && has("PAUSE"))
            {
                const Arc::Scene::Entity player{*Arc::Core::Uuid::parse("40000000-0000-0000-0000-000000000002")};
                uiSmokeValid_ = uiSmokeValid_ && std::abs(scene_.getComponent<Arc::Scene::TransformComponent>(player).translation.x - uiSavedX_) < 0.05;
                key(SDL_SCANCODE_D,true); uiSmokePhase_ = 7;
            }
            else if (uiSmokePhase_ == 7 && has("YOU WIN!")) { key(SDL_SCANCODE_D,false); uiSmokePhase_ = 8; }
        }
        if (smokeEscape_)
        {
            const auto key = [&](SDL_Scancode code, bool down) {
                SDL_Event event{}; event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                event.key.windowID = SDL_GetWindowID(window_); event.key.scancode = code;
                if (auto translated = Arc::Player::translateSdlEvent(event, SDL_GetWindowID(window_)))
                    application.postEvent(std::move(*translated));
            };
            if (renderedFrames_ == 0) { key(SDL_SCANCODE_RETURN,true); key(SDL_SCANCODE_RETURN,false); }
            const auto& labels = scriptRuntime_->ui().labels();
            escapeDone_ = std::ranges::find(labels,"YOU ESCAPED!") != labels.end();
            if (escapeGeneration_ != scriptRuntime_->sceneGeneration())
            { escapeGeneration_ = scriptRuntime_->sceneGeneration(); escapeWaypoint_ = 0; escapeHeld_ = {}; }
            static const std::array<glm::vec2,7> route{{{-4,-2.2F},{-4,2.2F},{0,2.2F},
                {4,2.2F},{4,-2.2F},{5.7F,-2.2F},{5.7F,2.2F}}};
            const Arc::Scene::Entity player{*Arc::Core::Uuid::parse("50000000-0000-0000-0000-000000000002")};
            if (!scriptRuntime_->gamePaused() && escapeWaypoint_ < route.size())
            {
                const auto delta = route[escapeWaypoint_] - glm::vec2(scene_.getComponent<Arc::Scene::TransformComponent>(player).translation);
                if (glm::length(delta) < 0.13F) ++escapeWaypoint_;
                const std::array<bool,4> down{{delta.x < -0.09F,delta.x > 0.09F,delta.y < -0.09F,delta.y > 0.09F}};
                const std::array<SDL_Scancode,4> codes{{SDL_SCANCODE_A,SDL_SCANCODE_D,SDL_SCANCODE_S,SDL_SCANCODE_W}};
                for (std::size_t i=0;i<down.size();++i)
                    if (escapeHeld_[i] != down[i]) { key(codes[i],down[i]); escapeHeld_[i]=down[i]; }
            }
        }
        if (smokeFlow_ && renderedFrames_ == 0)
        {
            SDL_Event key{};
            key.type = SDL_EVENT_KEY_DOWN;
            key.key.windowID = SDL_GetWindowID(window_);
            key.key.scancode = SDL_SCANCODE_N;
            if (auto translated = Arc::Player::translateSdlEvent(key, SDL_GetWindowID(window_)))
                application.postEvent(std::move(*translated));
        }
        if (smokePlayer_ && renderedFrames_ == 0)
        {
            SDL_Event key{};
            key.type = SDL_EVENT_KEY_DOWN;
            key.key.windowID = SDL_GetWindowID(window_);
            key.key.scancode = SDL_SCANCODE_D;
            SDL_Event mouse{};
            mouse.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            mouse.button.windowID = SDL_GetWindowID(window_);
            mouse.button.button = SDL_BUTTON_LEFT;
            for (const auto& input : {key, mouse})
                if (auto translated = Arc::Player::translateSdlEvent(input, SDL_GetWindowID(window_)))
                    application.postEvent(std::move(*translated));
        }
    }

    void onEvent(const Arc::Runtime::Event& event) override
    {
        if (const auto* resized = std::get_if<Arc::Runtime::WindowResizedEvent>(&event))
            renderer_.resize(resized->width, resized->height);
    }

    void fixedUpdate(const Arc::Runtime::Duration timeStep) override
    {
        if (scriptRuntime_ != nullptr)
            scriptRuntime_->fixedUpdate(timeStep.count());
    }

    void update(const Arc::Runtime::Duration frameDelta) override
    {
        measurements_.frame(frameDelta.count());
        if(smokeSpatial_ && (renderedFrames_==30||renderedFrames_==75||renderedFrames_==100)) {
            const auto code=renderedFrames_==100?Arc::Runtime::KeyCode::R:Arc::Runtime::KeyCode::P;
            application_->postEvent(Arc::Runtime::KeyPressedEvent{code});
            application_->postEvent(Arc::Runtime::KeyReleasedEvent{code});
        }
        if (scriptRuntime_ != nullptr)
        {
            scriptRuntime_->update(frameDelta.count());
            if (sceneGeneration_ != scriptRuntime_->sceneGeneration())
            {
                renderer_.discardSceneSnapshots();
                const Arc::Core::DiagnosticScope previous{scriptRuntime_->projectId(),scriptRuntime_->projectSession(),{},sceneGeneration_};
                Arc::Core::diagnostics().resolve(previous,Arc::Core::DiagnosticSystem::Scripting);
                Arc::Core::diagnostics().resolve(previous,Arc::Core::DiagnosticSystem::Physics);
                sceneGeneration_ = scriptRuntime_->sceneGeneration();
                publishedDiagnostics_ = 0;
            }
            const auto& diagnostics = scriptRuntime_->diagnostics();
            std::vector<Arc::Core::Diagnostic> issues,physicsIssues;
            const Arc::Core::DiagnosticScope scope{scriptRuntime_->projectId(),scriptRuntime_->projectSession(),{},scriptRuntime_->sceneGeneration()};
            for(const auto& diagnostic:diagnostics)if(!diagnostic.resolved && diagnostic.severity!=Arc::Scripting::ScriptDiagnosticSeverity::Info) {
                auto record=Arc::Scripting::diagnosticRecord(diagnostic,scope);
                (record.system==Arc::Core::DiagnosticSystem::Physics?physicsIssues:issues).push_back(std::move(record));
            }
            if(const auto dropped=scriptRuntime_->droppedDiagnostics()) {
                Arc::Core::Diagnostic record;record.scope=scope;record.system=Arc::Core::DiagnosticSystem::Scripting;record.code=Arc::Core::DiagnosticCode::LogOverflow;
                record.severity=Arc::Core::DiagnosticSeverity::Warning;record.repeats=dropped;record.message="Script diagnostic retention overflow";issues.push_back(std::move(record));
            }
            Arc::Core::diagnostics().reconcile(scope,Arc::Core::DiagnosticSystem::Scripting,std::move(issues));
            Arc::Core::diagnostics().reconcile(scope,Arc::Core::DiagnosticSystem::Physics,std::move(physicsIssues));
            while (publishedDiagnostics_ < diagnostics.size())
            {
                const auto& diagnostic = diagnostics[publishedDiagnostics_++];
                SDL_Log("Script [%s:%zu] %s: %s", diagnostic.sourceName.c_str(), diagnostic.line,
                    diagnostic.callback.c_str(), diagnostic.message.c_str());
            }
        }
        if(logging_)logging_->pump();
        if (smokeTest_) { ++renderedFrames_; smokeSeconds_ += frameDelta.count(); }
        bool characterComplete=false,characterFailed=false;
        if(smokeCharacters_)for(const auto& d:scriptRuntime_->diagnostics()) {
            characterComplete|=d.message=="Character5 free passed";characterFailed|=d.severity==Arc::Scripting::ScriptDiagnosticSeverity::Error;
        }
        if (smokeTest_ && (smokeCharacters_ ? (characterComplete||characterFailed||smokeSeconds_>25) : benchmarkFrames_ > 0 ? renderedFrames_ >= benchmarkFrames_ : smokeEscape_ ? (escapeDone_ || smokeSeconds_ > 45)
            : smokeUi_ ? (uiSmokePhase_ == 8 || smokeSeconds_ > 12)
            : smokeSpatial_ ? renderedFrames_>=120
            : ((smokePhysics_ || smokeFlow_) ? smokeSeconds_ >= 3.0 : renderedFrames_ >= 3)))
        {
            bool passed = true;
            if(smokeCharacters_) {
                passed=characterComplete&&scriptRuntime_->sceneGeneration()==1;
                for(const auto& d:scriptRuntime_->diagnostics())passed=passed&&d.severity!=Arc::Scripting::ScriptDiagnosticSeverity::Error;
                SDL_Log("Character5 Player course/free/transition smoke: %s",passed?"passed":"failed");
            }
            if(smokeSpatial_) {
                const Arc::Scene::Entity root{*Arc::Core::Uuid::parse("60000000-0000-0000-0000-000000000002")};
                const Arc::Scene::Entity camera{*Arc::Core::Uuid::parse("60000000-0000-0000-0000-000000000001")};
                passed=scriptRuntime_->sceneGeneration()==1 && std::abs(scene_.getComponent<Arc::Scene::TransformComponent>(root).translation.x)>0.001F
                    && scene_.getComponent<Arc::Scene::CameraComponent>(camera).projectionMode==smokeSpatialMode_;
                for(const auto& d:scriptRuntime_->diagnostics())passed=passed&&d.severity!=Arc::Scripting::ScriptDiagnosticSeverity::Error;
                SDL_Log("Spatial motion/projection/reload smoke: %s",passed?"passed":"failed");
            }
            if (smokeEscape_)
            {
                Arc::Project::SaveValues saved; std::string error;
                passed = escapeDone_ && scriptRuntime_->sceneGeneration() == 1
                    && Arc::Project::ProjectSaveStore(*projectService_.context()).load("escape-progress",saved,error,Arc::Physics::ScenePhysics::saveContract(scene_))
                    && std::get<bool>(saved.at("won"));
                for (const auto& diagnostic : scriptRuntime_->diagnostics())
                    passed = passed && diagnostic.severity == Arc::Scripting::ScriptDiagnosticSeverity::Info;
                SDL_Log("SampleGame SDL two-level escape smoke: %s", passed ? "passed" : "failed");
            }
            if (smokeUi_)
            {
                Arc::Project::SaveValues saved; std::string error;
                Arc::Project::ProjectSaveStore store(*projectService_.context());
                passed = uiSmokeValid_ && uiSmokePhase_ == 8 && scriptRuntime_->gamePaused()
                    && store.load("progress",saved,error,Arc::Physics::ScenePhysics::saveContract(scene_)) && std::get<bool>(saved.at("won"));
                for (const auto& diagnostic : scriptRuntime_->diagnostics())
                    passed = passed && diagnostic.severity == Arc::Scripting::ScriptDiagnosticSeverity::Info;
                SDL_Log("SampleGame SDL UI/pause/save/reload/result smoke: %s", passed ? "passed" : "failed");
            }
            if (smokeFlow_)
            {
                bool spawned = false, activated = false;
                for (auto entity : scene_.entities()) spawned |= scene_.entityName(entity) == "Spawned Pickup";
                for (const auto& diagnostic : scriptRuntime_->diagnostics())
                {
                    passed = passed && diagnostic.severity == Arc::Scripting::ScriptDiagnosticSeverity::Info;
                    activated |= diagnostic.message.starts_with("Prefab sample instance ready");
                }
                passed = passed && scriptRuntime_->sceneGeneration() == 1
                    && scene_.name() == "SampleGame Scene B" && spawned && activated;
                SDL_Log("SampleGame SDL scene transition/prefab smoke: %s", passed ? "passed" : "failed");
            }
            if (smokePlayer_)
            {
                const auto& transform = scene_.getComponent<Arc::Scene::TransformComponent>(*smokePlayer_);
                if (smokePhysics_)
                {
                    bool contact = false, trigger = false;
                    passed = transform.translation.x > 1.0F && transform.translation.x < 1.15F;
                    for (const auto& diagnostic : scriptRuntime_->diagnostics())
                    {
                        passed = passed && diagnostic.severity == Arc::Scripting::ScriptDiagnosticSeverity::Info;
                        contact = contact || diagnostic.message.starts_with("Physics sample collision enter");
                        trigger = trigger || diagnostic.message.starts_with("Physics sample trigger enter");
                    }
                    passed = passed && contact && trigger;
                    SDL_Log("SampleGame SDL physics/collision/audio smoke: %s", passed ? "passed" : "failed");
                }
                else
                {
                    passed = transform.translation.x > smokeStartX_
                        && transform.rotation2D() > smokeStartRotation_;
                    for (const auto& diagnostic : scriptRuntime_->diagnostics())
                        passed = passed && diagnostic.severity != Arc::Scripting::ScriptDiagnosticSeverity::Error;
                    SDL_Log("SampleGame SDL input/movement/script smoke: %s", passed ? "passed" : "failed");
                }
            }
            application_->requestExit(passed ? 0 : 2);
        }
        const auto* graphs = scriptRuntime_ ? scriptRuntime_->animationGraphs() : nullptr;
        renderer_.publishScene(scene_, scriptRuntime_ ? &scriptRuntime_->ui() : nullptr,
            graphs ? graphs->skinPoses() : std::span<const Arc::Animation::SkinPoseOverride>{});
    }

    void render() override
    {
        renderer_.presentScene();
#if defined(_WIN32)
        // Suppress only the initial show transition; restore ordinary native
        // minimize/maximize transitions after the first presented frames.
        if(startupTransitionsSuppressed_&&++startupTransitionFrames_>=32) {
            const auto properties=SDL_GetWindowProperties(window_);
            suppressWindowTransition(SDL_GetPointerProperty(properties,SDL_PROP_WINDOW_WIN32_HWND_POINTER,nullptr),false);
            startupTransitionsSuppressed_=false;
        }
#endif
    }

    void shutdown() override
    {
        measurements_.finish();
        if (scriptRuntime_ != nullptr)
        {
            const Arc::Core::DiagnosticScope scope{scriptRuntime_->projectId(),scriptRuntime_->projectSession(),{},scriptRuntime_->sceneGeneration()};
            Arc::Core::diagnostics().resolve(scope,Arc::Core::DiagnosticSystem::Scripting);
            Arc::Core::diagnostics().resolve(scope,Arc::Core::DiagnosticSystem::Physics);
            scriptRuntime_->close();
            scriptRuntime_.reset();
        }
        renderer_.shutdown();
        if (const auto* context=projectService_.context()) {
            for (auto id:sceneEnvironments_) Arc::Assets::IblStorage::unbindPlayer(id,context->sessionId());
            for (auto id:pendingEnvironments_) Arc::Assets::IblStorage::unbindPlayer(id,context->sessionId());
        }
        projectService_.close();
        if (window_ != nullptr)
        {
            SDL_DestroyWindow(window_);
            window_ = nullptr;
        }
        if (sdlInitialized_)
        {
            SDL_Quit();
            sdlInitialized_ = false;
        }
    }

private:
    void commitSceneTextures(bool replaced)
    {
        if(!renderer_.setMaterials(pendingMaterials_))throw std::logic_error("Material catalog commit failed");
        pendingMaterials_.clear();
        for(auto id:sceneModels_)if(!pendingModels_.contains(id))renderer_.removeModel(id);
        sceneModels_=std::move(pendingModels_);pendingModels_.clear();
        for (auto id:sceneEnvironments_)
            if (!pendingEnvironments_.contains(id))
                Arc::Assets::IblStorage::unbindPlayer(id,projectService_.context()->sessionId());
        sceneEnvironments_=std::move(pendingEnvironments_);
        pendingEnvironments_.clear();
        for (auto id : sceneTextures_)
            if (!pendingTextures_.contains(id)) renderer_.removeTexture(id);
        sceneTextures_ = std::move(pendingTextures_);
        pendingTextures_.clear();
        if (replaced) application_->resetInput();
    }
    bool prepareSceneTextures(const Arc::Project::ProjectContext& project,
        const Arc::Scene::Scene& scene, std::string* error = nullptr)
    {
        const auto prepareStart=SDL_GetTicks();
        std::unordered_set<Arc::Core::Uuid> textureIds;
        for (auto entity : scene.entities())
            if (scene.hasComponent<Arc::Scene::SpriteComponent>(entity))
            {
                auto id = scene.getComponent<Arc::Scene::SpriteComponent>(entity).textureAsset;
                if (id.isValid()) textureIds.emplace(id);
            }
        const auto flipbooks = Arc::Assets::flipbookProvider(project.assetsPath(), assetRegistry_);
        for (const auto entity : scene.borrowEntities()) {
            if (!scene.hasComponent<Arc::Scene::AnimatorComponent>(entity)) continue;
            const auto id = scene.getComponent<Arc::Scene::AnimatorComponent>(entity).animationAsset;
            if (!id.isValid()) continue;
            std::string message;
            auto flipbook = id;
            if (assetRegistry_.isValidReference(id, Arc::Assets::AssetType::AnimationGraph)) {
                const auto graph = Arc::Assets::loadAnimationGraph(project.assetsPath(), assetRegistry_, id, message);
                if (graph && graph->skeleton.isValid()) continue;
                flipbook = graph ? graph->source : Arc::Core::Uuid{};
            }
            const auto asset = flipbook.isValid() ? flipbooks(flipbook, message) : nullptr;
            if (!asset) {
                SDL_Log("Animator resource %s: %s", id.toString().c_str(), message.c_str());
                if (error) *error = message;
                return false;
            }
            for (const auto& clip : asset->clips)
                for (const auto& frame : clip.frames) textureIds.emplace(frame.texture);
        }
        std::vector<Arc::Core::Uuid> uploaded,newModels;
        auto fail = [&](std::string message,Arc::Core::Uuid asset=Arc::Core::Uuid{},Arc::Core::DiagnosticCode code=Arc::Core::DiagnosticCode::ResourceLoadFailed) {
            pendingMaterials_.clear();
            for (auto id : uploaded) renderer_.removeTexture(id);
            for (auto id:pendingEnvironments_)
                if (!sceneEnvironments_.contains(id)) Arc::Assets::IblStorage::unbindPlayer(id,project.sessionId());
            pendingEnvironments_.clear();
            pendingTextures_.clear();
            for(auto id:newModels)renderer_.removeModel(id);pendingModels_.clear();
            Arc::Core::DiagnosticLocation location;location.asset=asset;
            Arc::Core::reportDiagnosticFailure(Arc::Core::DiagnosticSystem::Assets,code,{project.definition().projectId,project.sessionId(),{},sceneGeneration_},message,
                scriptRuntime_?Arc::Core::DiagnosticDisposition::PreviousRetained:Arc::Core::DiagnosticDisposition::Rejected,location);
            SDL_Log("%s", message.c_str());
            if (error) *error = std::move(message);
            return false;
        };
        std::unordered_set<Arc::Core::Uuid> models;
        std::string lightingError;
        if(!Arc::Rendering::captureLighting(scene,lightingError))return fail(lightingError);
        auto materialResources=Arc::Assets::resolveSceneMaterials(scene,project.assetsPath(),assetRegistry_,lightingError);
        if(!materialResources)return fail(lightingError);
        textureIds.insert(materialResources->textures.begin(),materialResources->textures.end());
        for(auto id:materialResources->modelMaterials) {
            if(Arc::Assets::isBuiltinPrimitiveResource(id))continue;
            const auto* owner=Arc::Assets::modelResourceOwner(assetRegistry_,id);
            if(!owner)return fail("Material has no model owner: "+id.toString(),id);
            models.emplace(owner->id);
        }
        for(auto entity:scene.entities())if(scene.hasComponent<Arc::Scene::MeshRendererComponent>(entity)) {
            const auto& mesh=scene.getComponent<Arc::Scene::MeshRendererComponent>(entity);
            if(!mesh.meshAsset.isValid())continue;
            // Lua may enable a dormant mesh after the scene's resource set is committed.
            if(!mesh.enabled && !Arc::Assets::isBuiltinPrimitiveResource(mesh.meshAsset)
                && !Arc::Assets::modelResourceOwner(assetRegistry_,mesh.meshAsset)) continue;
            std::vector<Arc::Core::Uuid> refs{mesh.meshAsset};for(auto id:mesh.materials)if(id.isValid())refs.push_back(id);
            for(auto ref:refs){if(Arc::Assets::isBuiltinPrimitiveResource(ref)||materialResources->materials.contains(ref))continue;const auto* owner=Arc::Assets::modelResourceOwner(assetRegistry_,ref);if(!owner)return fail("Mesh/material has no model owner: "+ref.toString(),ref,Arc::Core::DiagnosticCode::ResourceMissing);models.emplace(owner->id);}
        }
        for(auto id:models)if(!sceneModels_.contains(id)) {
            const auto* record=assetRegistry_.find(id);
            const bool bundled=std::filesystem::exists(project.root()/"RuntimeModels/catalog.json");
            std::string modelError;std::optional<std::filesystem::path> bundle;
            if(bundled){bundle=Arc::Assets::packagedModelPath(project.root(),id,modelError);if(!bundle)return fail("Packaged model is unavailable: "+modelError,id);}
            if(!bundled&&record->cachePath.empty()) {
                Arc::Assets::AssetImportQueue queue(project.assetsPath(),project.cachePath(),project.sessionId());
                queue.enqueue(*record);queue.waitIdle();auto results=queue.drainCompleted();
                if(results.size()!=1||!queue.commit(results[0],assetRegistry_)||!results[0].succeeded){return fail("Model import failed",id);}
                record=assetRegistry_.find(id);
            }
            const auto modelStart=SDL_GetTicks();
            auto model=Arc::Assets::loadModel(bundled?*bundle:project.cachePath()/record->cachePath,modelError);
            const auto decodedAt=SDL_GetTicks();
            if(model&&model->id!=id)return fail("Packaged model UUID mismatch",id);
            if(!model||!renderer_.setModel(*model)){return fail("Model "+id.toString()+" load/upload failed: "+modelError,id);}newModels.push_back(id);
            SDL_Log("Model %s: cache-read-ms=%llu GPU-submit-ms=%llu",id.toString().c_str(),static_cast<unsigned long long>(decodedAt-modelStart),static_cast<unsigned long long>(SDL_GetTicks()-decodedAt));
        }
        pendingModels_=std::move(models);
        for (auto id : textureIds)
        {
            const auto& env=scene.environmentSettings();
            const bool environment=id==env.sky.texture || id==env.ibl.texture;
            if (sceneTextures_.contains(id) && !environment) continue;
            const auto* record = assetRegistry_.find(id);
            if (!record || record->type != Arc::Assets::AssetType::Texture
                || record->status == Arc::Assets::AssetImportStatus::Missing
                || record->status == Arc::Assets::AssetImportStatus::Failed)
                return fail("Scene texture is missing from this project: " + id.toString(),id,Arc::Core::DiagnosticCode::ResourceMissing);
            std::error_code ec;
            const auto root = std::filesystem::weakly_canonical(project.assetsPath(), ec);
            if (ec) return fail("Assets root unavailable");
            const auto path = std::filesystem::weakly_canonical(project.assetsPath() / record->relativePath, ec);
            const auto relative = path.lexically_relative(root);
            if (ec || relative.empty() || relative.is_absolute() || *relative.begin() == "..")
                return fail("Texture path escapes the current project");
            if (environment) {
                try {
                    const bool packaged=!projectFile_ || std::filesystem::exists(project.root().parent_path()/"export-manifest.json");
                    Arc::Assets::IblStorage::bindPlayer(*record,path,project.cachePath(),
                        packaged?project.root():std::filesystem::path{},project.sessionId());
                    pendingEnvironments_.insert(id);
                } catch (const std::exception& e) { return fail(e.what(),id); }
                if (sceneTextures_.contains(id)) continue;
            }
            if (Arc::Assets::isEnvironmentImage(path)) {
                Arc::Assets::EnvironmentImage image;
                std::string message;
                if (!Arc::Assets::loadEnvironmentImage(path,image,message)) return fail(message,id);
                if (!renderer_.setLinearTexture(id,image.width,image.height,image.rgba))
                    return fail("ENV_FLOAT_UPLOAD_FAILED: "+id.toString(),id);
                uploaded.push_back(id);
                continue;
            }
            auto texture = decodeTexture(path);
            if (!texture || !renderer_.setTexture(id, texture->width, texture->height, texture->pixels))
                return fail("Texture decoding/upload failed: " + path.generic_string(),id);
            uploaded.push_back(id);
        }
        pendingTextures_ = std::move(textureIds);
        pendingMaterials_=std::move(materialResources->materials);
        SDL_Log("Scene resources prepared: models=%zu textures=%zu load-upload-ms=%llu",pendingModels_.size(),pendingTextures_.size(),static_cast<unsigned long long>(SDL_GetTicks()-prepareStart));
        return true;
    }
    std::unordered_set<Arc::Core::Uuid> sceneTextures_, pendingTextures_, sceneModels_, pendingModels_;
    std::unordered_set<Arc::Core::Uuid> sceneEnvironments_, pendingEnvironments_;
    std::map<Arc::Core::Uuid,Arc::Core::SurfaceMaterial> pendingMaterials_;
    std::size_t sceneGeneration_ = 0;

    Arc::Runtime::Application* application_ = nullptr;
    std::optional<std::filesystem::path> projectFile_;
    SDL_Window* window_ = nullptr;
    Arc::Rendering::Renderer renderer_;
    Arc::Scene::Scene scene_{"Runtime Regression Scene"};
    Arc::Project::ProjectService projectService_;
    Arc::Assets::AssetRegistry assetRegistry_;
    std::unique_ptr<Arc::Scripting::ProjectScriptRuntime> scriptRuntime_;
    bool sdlInitialized_ = false;
    bool startupTransitionsSuppressed_=false;
    unsigned startupTransitionFrames_=0;
    bool smokeTest_ = false;
    bool smokePhysics_ = false;
    bool smokeFlow_ = false;
    bool smokeUi_ = false;
    bool smokeEscape_ = false, escapeDone_ = false;
    bool smokeSpatial_=false;
    bool smokeCharacters_=false;
    int smokeSpatialMode_=0;
    std::size_t escapeGeneration_ = 0, escapeWaypoint_ = 0;
    std::array<bool,4> escapeHeld_{};
    int uiSmokePhase_ = 0;
    bool uiSmokeValid_ = true;
    double uiMoveUntil_ = 0, uiSavedX_ = -2.6;
    double smokeSeconds_ = 0.0;
    Arc::Player::PlayerMeasurements measurements_;
    Arc::Player::PlayerLogging* logging_=nullptr;
    int benchmarkFrames_ = 0;
    std::size_t renderedFrames_ = 0;
    std::size_t publishedDiagnostics_ = 0;
    std::optional<Arc::Scene::Entity> smokePlayer_;
    float smokeStartX_ = 0.0F;
    float smokeStartRotation_ = 0.0F;
};
}

int main(const int argc, char** argv)
{
    const auto* sampleBase = SDL_GetBasePath();
    if (const auto sample = Arc::AI::providerSampleEntry(argc,argv,sampleBase ? Arc::Core::pathFromUtf8(sampleBase) : std::filesystem::path{})) return *sample;
    std::unique_ptr<Arc::Player::PlayerLogging> logging;
    try
    {
        const auto* base = SDL_GetBasePath();
        if (!base) throw std::runtime_error("Cannot locate ArcPlayer.exe");
        logging = std::make_unique<Arc::Player::PlayerLogging>(Arc::Core::pathFromUtf8(base));
    }
    catch (const std::exception& error)
    {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "ArcPlayer startup failed", error.what(), nullptr);
        return 1;
    }
    Arc::Core::initializeLogging();
    std::optional<std::filesystem::path> projectFile;
    bool smokeTest = false;
    for (int index = 1; index < argc; ++index)
    {
        const std::string_view argument(argv[index]);
        if (argument == "--smoke-test")
            smokeTest = true;
        else if (argument == "--project" && index + 1 < argc)
            projectFile = Arc::Core::pathFromUtf8(argv[++index]);
        else
        {
            SDL_Log("Usage: ArcPlayer [--project <file.arcproj>] [--smoke-test]");
            return 2;
        }
    }
    Arc::Runtime::Application application;
    const char* profileFlag = std::getenv("ARC_FRAME_PROFILING");
    application.frameProfiler().configure(profileFlag && std::string_view(profileFlag) == "1");
    std::optional<std::filesystem::path> profileOutput;
    if (const char* file = std::getenv("ARC_RUNTIME_PROFILE_FILE")) {
        const auto path = Arc::Core::pathFromUtf8(file);
        if (Arc::Core::newDiagnosticPath(path)) {
            profileOutput = path;
            application.frameProfiler().configure(true);
        }
    }
    PlayerApplication player(application, std::move(projectFile), smokeTest, logging.get());
    const int result = application.run(player);
    if (profileOutput) {
        if (std::filesystem::exists(*profileOutput)) SDL_Log("Runtime frame profile export target already exists");
        else {
            std::ostringstream output;
            const bool written = application.frameProfiler().writeCsv(output);
            output.flush();
            if (!written || !output || !Arc::Core::writeNewTextFileAtomic(*profileOutput,output.str())) SDL_Log("Runtime frame profile export failed");
        }
    }
    if (result != 0 && !smokeTest)
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "ArcPlayer failed", "See Logs/Player.log beside ArcPlayer.exe for details.", nullptr);
    return Arc::Rendering::Screenshot::finish(result);
}
