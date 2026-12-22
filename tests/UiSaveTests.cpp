#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Audio/ProjectAudio.h>
#include <Arc/Project/ProjectSaveStore.h>
#include <Arc/Physics/ScenePhysics.h>
#include <Arc/Runtime/GameUi.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <fstream>
#include <limits>

namespace
{
using namespace Arc;
Project::ProjectDefinition definition()
{
    Project::ProjectDefinition result;
    result.projectId = Core::Uuid::generate(); result.name = "UI Save Test";
    return result;
}
struct SaveFixture
{
    std::filesystem::path root = std::filesystem::temp_directory_path()
        / ("arc-ui-save-" + Core::Uuid::generate().toString());
    Project::ProjectContext project{definition(), root / "Test.arcproj"};
    SaveFixture() { std::filesystem::create_directories(root); }
    std::filesystem::path slot(const char* name = "progress") const
    { return root / ".arc/Saves" / (std::string(name) + ".json"); }
    std::string wire(std::string values, int version = 1) const
    {
        return "{\"formatVersion\":" + std::to_string(version) + ",\"projectUuid\":\""
            + project.definition().projectId.toString() + "\",\"values\":" + values + "}";
    }
};
bool hasText(const Runtime::GameUi& ui, std::string_view text)
{
    return std::any_of(ui.labels().begin(), ui.labels().end(), [&](const auto& label) { return label == text; });
}
}

TEST_CASE("Game UI supports keyboard navigation mouse activation and disabled buttons", "[ui]")
{
    using namespace Arc::Runtime;
    InputState input;
    GameUi ui;
    auto draw = [&]() {
        ui.beginFrame(&input);
        const bool first = ui.button("first", "START", 100,100,300,50);
        const bool disabled = ui.button("disabled", "DISABLED",100,180,300,50,false);
        const bool last = ui.button("last", "CONTINUE",100,260,300,50);
        REQUIRE_FALSE(disabled);
        REQUIRE(ui.error().empty());
        return std::pair{first, last};
    };
    REQUIRE_FALSE(draw().first);
    REQUIRE(ui.focusedId() == "first");
    input.beginFrame(); input.handleEvent(KeyPressedEvent{KeyCode::Down});
    REQUIRE_FALSE(draw().second);
    REQUIRE(ui.focusedId() == "last");
    input.beginFrame(); input.handleEvent(KeyPressedEvent{KeyCode::Enter});
    REQUIRE(draw().second);
    input.beginFrame();
    REQUIRE_FALSE(draw().second);
    input.handleEvent(MouseButtonPressedEvent{MouseButton::Left, 200.0F/1280, 125.0F/720, true});
    REQUIRE(draw().first);
    input.beginFrame();
    input.handleEvent(MouseButtonReleasedEvent{MouseButton::Left});
    input.handleEvent(MouseButtonPressedEvent{MouseButton::Left, 200.0F/1280, 125.0F/720, true});
    input.handleEvent(WindowFocusLostEvent{});
    REQUIRE_FALSE(draw().first);
    REQUIRE_FALSE(input.hasUiPointer());
    REQUIRE_FALSE(ui.quads().empty());
    for (const auto& quad : ui.quads())
    { REQUIRE(quad.x >= 0); REQUIRE(quad.y >= 0); REQUIRE(quad.x + quad.width <= 1280); REQUIRE(quad.y + quad.height <= 720); }
}

TEST_CASE("Game UI rejects invalid layout duplicate IDs and oversized text", "[ui]")
{
    Arc::Runtime::GameUi ui;
    ui.beginFrame(nullptr);
    REQUIRE_FALSE(ui.panel(-1,0,10,10));
    REQUIRE_FALSE(ui.label("Bad",0,0,std::numeric_limits<float>::quiet_NaN()));
    REQUIRE_FALSE(ui.label(std::string(129,'A'),0,0,1));
    ui.beginFrame(nullptr);
    REQUIRE_FALSE(ui.button("button", "OK",0,0,100,40));
    REQUIRE(ui.error().empty());
    REQUIRE_FALSE(ui.button("button", "DUPLICATE",0,50,300,40));
    REQUIRE_FALSE(ui.error().empty());
    REQUIRE(ui.label("RECOVERED",0,120,2));
    REQUIRE(ui.error().empty());
    ui.clear();
    REQUIRE(ui.quads().empty()); REQUIRE(ui.focusedId().empty());
}

TEST_CASE("Project saves round trip scalar types and survive reopening and relocation", "[save]")
{
    using namespace Arc;
    SaveFixture f;
    Project::ProjectSaveStore store(f.project);
    const Project::SaveValues original{{"hp",std::int64_t(3)}, {"elapsed",1.25}, {"won",false},
        {"name",std::string("Player")}, {"large",std::numeric_limits<std::int64_t>::max()}};
    std::string error;
    REQUIRE(store.save("progress", original, error));
    REQUIRE(store.exists("progress"));
    Project::SaveValues loaded;
    Project::ProjectContext reopened(f.project.definition(), f.project.projectFile());
    REQUIRE(Project::ProjectSaveStore(reopened).load("progress",loaded,error));
    REQUIRE(loaded == original);
    const auto movedRoot = f.root / "Relocated";
    std::filesystem::create_directories(movedRoot / ".arc/Saves");
    std::filesystem::copy_file(f.slot(), movedRoot / ".arc/Saves/progress.json");
    Project::ProjectContext moved(f.project.definition(), movedRoot / "Test.arcproj");
    loaded.clear();
    REQUIRE(Project::ProjectSaveStore(moved).load("progress",loaded,error)); REQUIRE(loaded == original);
    Project::ProjectContext foreign(definition(), f.project.projectFile());
    REQUIRE_FALSE(Project::ProjectSaveStore(foreign).load("progress",loaded,error));
    REQUIRE(loaded == original);
    SaveFixture isolated;
    Project::ProjectContext sameId(f.project.definition(), isolated.project.projectFile());
    REQUIRE_FALSE(Project::ProjectSaveStore(sameId).exists("progress"));
}

TEST_CASE("Invalid or corrupt saves preserve existing files and output values", "[save]")
{
    using namespace Arc;
    SaveFixture f;
    Project::ProjectSaveStore store(f.project);
    std::string error;
    const Project::SaveValues original{{"hp",std::int64_t(3)}};
    REQUIRE(store.save("progress",original,error));
    REQUIRE_FALSE(store.save("../escape",original,error));
    REQUIRE_FALSE(store.save("CON",original,error));
    REQUIRE_FALSE(store.save("progress",{{"bad",std::numeric_limits<double>::infinity()}},error));
    REQUIRE_FALSE(store.save("progress",{{"bad",std::string(4097,'x')}},error));
    Project::SaveValues loaded;
    REQUIRE(store.load("progress",loaded,error)); REQUIRE(loaded == original);
    for (const auto& corrupt : {std::string("{"), f.wire("{}",2), f.wire("{\"x\":[],\"hp\":3}"),
        f.wire("{\"hp\":3,\"hp\":4}"), f.wire("{\"big\":18446744073709551615}"), std::string(65537,' ')})
    {
        std::ofstream(f.slot()) << corrupt;
        loaded = original;
        REQUIRE_FALSE(store.load("progress",loaded,error));
        REQUIRE_FALSE(error.empty()); REQUIRE(loaded == original);
        std::ifstream input(f.slot());
        const std::string after(std::istreambuf_iterator<char>{input},{});
        REQUIRE(after == corrupt);
    }
    REQUIRE_FALSE(store.exists("C:/outside"));
    REQUIRE_FALSE(store.load("missing",loaded,error));
}

TEST_CASE("UI callbacks remain interactive while gameplay and tasks are paused", "[ui][save][scripting]")
{
    using namespace Arc;
    SaveFixture f;
    std::filesystem::create_directories(f.project.scriptsPath());
    const auto id = Core::Uuid::generate();
    std::ofstream(f.project.scriptsPath() / "Ui.lua") << R"(
        return {
            on_create=function()
                assert(Game.pause(true))
                Task.spawn(function() Task.wait_frames(1); Transform.set_local_position(Vec3(Transform.get_local_position().x + (0), Transform.get_local_position().y + (1), Transform.get_local_position().z)) end)
                local ok, err = Save.write('numbers',{integer=9223372036854775807, real=1.5, flag=true, text='test'})
                assert(ok, err)
                assert(not Save.write('../outside',{}))
                assert(not Save.write('bad',{nested={}}))
                local data = Save.load('numbers')
                assert(data.integer == 9223372036854775807 and data.real == 1.5 and data.flag and data.text == 'test')
            end,
            update=function() Transform.set_local_position(Vec3(Transform.get_local_position().x + (1), Transform.get_local_position().y + (0), Transform.get_local_position().z)) end,
            on_ui=function()
                UI.panel(0,0,1280,720)
                UI.label('PAUSE TEST',20,20,3)
                if UI.button('resume','RESUME',20,60,300,50) then Game.pause(false) end
            end
        }
    )";
    Assets::AssetRegistry assets;
    REQUIRE(assets.registerAsset(id,Assets::AssetType::Script,"Scripts/Ui.lua"));
    Scene::Scene scene;
    const auto entity = scene.createEntity("UI");
    scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset = id;
    Runtime::InputState input;
    Scripting::ProjectScriptRuntime runtime(scene,f.project,assets,&input);
    REQUIRE(runtime.start()); REQUIRE(runtime.gamePaused());
    for (int i=0; i<5; ++i) { runtime.fixedUpdate(1.0/60); runtime.update(1.0/60); }
    REQUIRE(scene.getComponent<Scene::TransformComponent>(entity).translation == glm::vec3(0,0,0));
    REQUIRE(hasText(runtime.ui(),"PAUSE TEST"));
    input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::Enter});
    runtime.update(1.0/60);
    REQUIRE_FALSE(runtime.gamePaused());
    REQUIRE(scene.getComponent<Scene::TransformComponent>(entity).translation.x == 1);
    input.beginFrame();
    runtime.update(1.0/60);
    REQUIRE(scene.getComponent<Scene::TransformComponent>(entity).translation.y == 1);
    REQUIRE(runtime.diagnostics().empty());
    runtime.close(); REQUIRE(runtime.ui().quads().empty());
}

TEST_CASE("UI sample saves resumes and completes a run across fresh runtimes", "[ui][save][sample]")
{
    using namespace Arc;
    SaveFixture f;
    const auto original = std::filesystem::path(ARC_TEST_SOURCE_DIR) / "examples/SampleGame";
    std::filesystem::copy(original/"Assets", f.project.assetsPath(), std::filesystem::copy_options::recursive);
    std::filesystem::create_directories(f.project.settingsPath());
    std::filesystem::copy_file(original/"Settings/Input.json",f.project.settingsPath()/"Input.json");
    Assets::AssetRegistry assets;
    REQUIRE(Assets::AssetScanner(f.project.assetsPath(),assets).scan().succeeded());
    const Scene::Entity player{*Core::Uuid::parse("40000000-0000-0000-0000-000000000002")};
    Runtime::InputState input;
    Audio::ProjectAudio audio(f.project,assets,true);
    auto loaded = Scene::SceneSerializer::load(f.project.scenesPath()/"UiSaveSample.arcscene");
    REQUIRE(loaded);
    auto runtime = std::make_unique<Scripting::ProjectScriptRuntime>(*loaded.scene,f.project,assets,&input,&audio);
    auto tick = [&]() { runtime->fixedUpdate(1.0/60); runtime->update(1.0/60); input.beginFrame(); };
    auto key = [&](Runtime::KeyCode code) { input.handleEvent(Runtime::KeyPressedEvent{code}); tick(); input.handleEvent(Runtime::KeyReleasedEvent{code}); tick(); };
    auto click = [&](float x,float y) {
        input.handleEvent(Runtime::MouseButtonPressedEvent{Runtime::MouseButton::Left,x/1280,y/720,true}); tick();
        input.handleEvent(Runtime::MouseButtonReleasedEvent{Runtime::MouseButton::Left}); tick();
    };
    REQUIRE(runtime->start()); REQUIRE(runtime->gamePaused()); REQUIRE(hasText(runtime->ui(),"NEW GAME"));
    key(Runtime::KeyCode::Enter);
    REQUIRE_FALSE(runtime->gamePaused());
    input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::D});
    for (int i=0;i<6;++i) tick();
    input.handleEvent(Runtime::KeyReleasedEvent{Runtime::KeyCode::D});
    key(Runtime::KeyCode::Escape);
    REQUIRE(runtime->gamePaused()); REQUIRE(hasText(runtime->ui(),"PAUSED"));
    const auto position = loaded.scene->getComponent<Scene::TransformComponent>(player).translation;
    for(int i=0;i<10;++i) tick();
    REQUIRE(loaded.scene->getComponent<Scene::TransformComponent>(player).translation == position);
    click(640,342);
    Project::ProjectSaveStore store(f.project);
    REQUIRE(store.exists("progress"));
    click(740,538);
    Project::SaveValues settings;
    std::string error;
    REQUIRE(store.load("settings",settings,error,Physics::ScenePhysics::saveContract(*loaded.scene)));
    REQUIRE(std::abs(std::get<double>(settings.at("volume")) - 0.6) < 1e-6);
    runtime->close();
    loaded = Scene::SceneSerializer::load(f.project.scenesPath()/"UiSaveSample.arcscene");
    REQUIRE(loaded); input = {};
    runtime = std::make_unique<Scripting::ProjectScriptRuntime>(*loaded.scene,f.project,assets,&input,&audio);
    REQUIRE(runtime->start()); REQUIRE(hasText(runtime->ui(),"VOLUME: 60"));
    click(640,374);
    REQUIRE_FALSE(runtime->gamePaused());
    REQUIRE(loaded.scene->getComponent<Scene::TransformComponent>(player).translation == position);
    input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::D});
    for(int i=0;i<160;++i) tick();
    REQUIRE(runtime->gamePaused()); REQUIRE(hasText(runtime->ui(),"YOU WIN!"));
    Project::SaveValues progress;
    REQUIRE(store.load("progress",progress,error,Physics::ScenePhysics::saveContract(*loaded.scene)));
    REQUIRE(std::get<bool>(progress.at("won")));
    REQUIRE(std::get<std::int64_t>(progress.at("unlocked")) == 2);
    for(const auto& diagnostic:runtime->diagnostics())
    { INFO(diagnostic.message); REQUIRE(diagnostic.severity == Scripting::ScriptDiagnosticSeverity::Info); }
    runtime->close();
    // Corrupt saves are shown as a load failure and are never overwritten by Continue.
    std::ofstream(f.slot()) << "{broken";
    loaded = Scene::SceneSerializer::load(f.project.scenesPath()/"UiSaveSample.arcscene"); input = {};
    runtime = std::make_unique<Scripting::ProjectScriptRuntime>(*loaded.scene,f.project,assets,&input,&audio);
    REQUIRE(runtime->start()); click(640,374);
    REQUIRE(runtime->gamePaused()); REQUIRE(hasText(runtime->ui(),"NEW GAME"));
    bool errorShown = false;
    for(const auto& label:runtime->ui().labels()) errorShown |= label.starts_with("LOAD FAILED:");
    REQUIRE(errorShown);
    std::ifstream broken(f.slot()); const std::string text(std::istreambuf_iterator<char>{broken},{});
    REQUIRE(text == "{broken");
}
