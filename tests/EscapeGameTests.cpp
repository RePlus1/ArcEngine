#include <Arc/Assets/AssetScanner.h>
#include <Arc/Audio/ProjectAudio.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Project/ProjectSaveStore.h>
#include <Arc/Physics/ScenePhysics.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include <Arc/Runtime/GameUi.h>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <fstream>
#include <glm/geometric.hpp>

namespace
{
using namespace Arc;
const Scene::Entity player{*Core::Uuid::parse("50000000-0000-0000-0000-000000000002")};
const Scene::Entity patrol{*Core::Uuid::parse("50000000-0000-0000-0000-000000000006")};
const std::array<glm::vec2,7> route{{{-4,-2.2F},{-4,2.2F},{0,2.2F},{4,2.2F},{4,-2.2F},{5.7F,-2.2F},{5.7F,2.2F}}};
Project::ProjectDefinition definition()
{
    Project::ProjectDefinition d; d.name="Escape Test"; d.projectId=Core::Uuid::generate();
    d.startupScene=Core::Uuid::parse("a790ce31-f36b-46af-90ab-25e81c6a0052"); return d;
}
struct Game
{
    std::filesystem::path root=std::filesystem::temp_directory_path()/("arc-escape-"+Core::Uuid::generate().toString());
    Project::ProjectContext project;
    Assets::AssetRegistry assets;
    Runtime::InputState input;
    Scene::Scene scene;
    std::unique_ptr<Audio::ProjectAudio> audio;
    std::unique_ptr<Scripting::ProjectScriptRuntime> runtime;
    explicit Game(Project::ProjectDefinition d=definition()) : project(d,root/"Game.arcproj")
    {
        const auto original=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples/SampleGame";
        std::filesystem::create_directories(root);
        std::filesystem::copy(original/"Assets",project.assetsPath(),std::filesystem::copy_options::recursive);
        std::filesystem::create_directories(project.settingsPath());
        std::filesystem::copy_file(original/"Settings/Input.json",project.settingsPath()/"Input.json");
        REQUIRE(Assets::AssetScanner(project.assetsPath(),assets).scan().succeeded());
        audio=std::make_unique<Audio::ProjectAudio>(project,assets,true);
        reopen();
    }
    // Fixtures deliberately remain under the configured D-drive TEMP.
    void reopen()
    {
        if(runtime) runtime->close();
        input={};
        auto loaded=Scene::SceneSerializer::load(project.scenesPath()/"EscapeLevel1.arcscene");
        INFO(loaded.message); REQUIRE(loaded); scene=std::move(*loaded.scene);
        runtime=std::make_unique<Scripting::ProjectScriptRuntime>(scene,project,assets,&input,audio.get());
        runtime->setSceneTransitionHooks({},[this](bool replaced){if(replaced) input={};});
        REQUIRE(runtime->start()); healthy();
    }
    void healthy()
    {
        for(const auto& d:runtime->diagnostics()) {INFO(d.message); REQUIRE(d.severity==Scripting::ScriptDiagnosticSeverity::Info);}
    }
    bool has(std::string_view text) const
    {
        const auto& labels=runtime->ui().labels(); return std::ranges::find(labels,text)!=labels.end();
    }
    void tick(int frames=1)
    {
        for(int i=0;i<frames;++i){runtime->fixedUpdate(1.0/60);runtime->update(1.0/60);input.beginFrame();}
    }
    void click(float x,float y)
    {
        input.handleEvent(Runtime::MouseButtonPressedEvent{Runtime::MouseButton::Left,x/1280,y/720,true});tick();
        input.handleEvent(Runtime::MouseButtonReleasedEvent{Runtime::MouseButton::Left});tick();
    }
    void key(Runtime::KeyCode code)
    {
        input.handleEvent(Runtime::KeyPressedEvent{code});tick();input.handleEvent(Runtime::KeyReleasedEvent{code});tick();
    }
    glm::vec2 position(Scene::Entity e=player) {return scene.getComponent<Scene::TransformComponent>(e).translation;}
    void moveTo(glm::vec2 target)
    {
        const auto generation=runtime->sceneGeneration();
        for(int i=0;i<600;++i)
        {
            const auto delta=target-position();
            if(glm::length(delta)<0.12F || runtime->sceneGeneration()!=generation || runtime->gamePaused()) break;
            const std::array<std::pair<Runtime::KeyCode,bool>,4> directions{{
                {Runtime::KeyCode::A,delta.x < -0.09F},{Runtime::KeyCode::D,delta.x > 0.09F},
                {Runtime::KeyCode::S,delta.y < -0.09F},{Runtime::KeyCode::W,delta.y > 0.09F}}};
            for(const auto& [code,down]:directions)
                if(down!=input.isKeyDown(code))
                {if(down) input.handleEvent(Runtime::KeyPressedEvent{code}); else input.handleEvent(Runtime::KeyReleasedEvent{code});}
            tick();
        }
        input={};tick();
        INFO(scene.name()); INFO(target.x); INFO(target.y); INFO(position().x); INFO(position().y);
        REQUIRE((glm::length(target-position())<0.2F || runtime->sceneGeneration()!=generation || has("YOU ESCAPED!")
            || has("LEVEL LOAD FAILED - RESUME OR LOAD TO RETRY")));
    }
    void finishLevel() {for(const auto point:route) moveTo(point);}
    Project::SaveValues saved(const char* slot="escape-progress")
    {Project::SaveValues values;std::string error;REQUIRE(Project::ProjectSaveStore(project).load(slot,values,error,Physics::ScenePhysics::saveContract(scene)));return values;}
};
}

TEST_CASE("Complete escape sample plays both levels using mapped movement and physical triggers", "[escape][sample]")
{
    Game g; REQUIRE(g.has("KEY ESCAPE"));REQUIRE(g.runtime->gamePaused());
    g.key(Runtime::KeyCode::Enter);REQUIRE_FALSE(g.runtime->gamePaused());
    g.moveTo({5.7F,-2.2F});g.moveTo({5.7F,2.2F});
    REQUIRE(g.runtime->sceneGeneration()==0); // Exit remains locked without three keys.
    g.moveTo({5.7F,-2.2F});g.moveTo({-5.5F,-2.2F});
    g.finishLevel();REQUIRE(g.scene.name()=="Key Escape - Level 2");REQUIRE(g.runtime->sceneGeneration()==1);
    REQUIRE(std::get<std::int64_t>(g.saved().at("level"))==2);
    g.finishLevel();REQUIRE(g.has("YOU ESCAPED!"));REQUIRE(g.runtime->gamePaused());
    REQUIRE(std::get<bool>(g.saved().at("won")));g.healthy();
    g.reopen();g.click(640,374);REQUIRE(g.scene.name()=="Key Escape - Level 2");REQUIRE(g.has("YOU ESCAPED!"));
    g.click(640,376);REQUIRE(g.scene.name()=="Key Escape - Level 1");REQUIRE_FALSE(g.runtime->gamePaused());
    REQUIRE(g.has("KEYS 0/3"));g.healthy();
}

TEST_CASE("Escape patrol reverses pauses damages over time and supports retry", "[escape][sample]")
{
    Game g;g.click(640,306);
    float previous=g.position(patrol).x;bool right=false,left=false;
    for(int i=0;i<500;++i) {g.tick();auto x=g.position(patrol).x;right|=x>previous;left|=x<previous;previous=x;REQUIRE(std::abs(x)<3.1F);}
    REQUIRE(right);REQUIRE(left);
    g.key(Runtime::KeyCode::Escape);REQUIRE(g.has("PAUSED"));
    const auto enemy=g.position(patrol),position=g.position();g.tick(30);
    REQUIRE(g.position(patrol)==enemy);REQUIRE(g.position()==position);
    g.click(640,276);
    for(int i=0;i<360 && !g.has("CAUGHT!");++i)
    {g.scene.getComponent<Scene::TransformComponent>(player).translation=glm::vec3(g.position(patrol),0);g.tick();}
    REQUIRE(g.has("CAUGHT!"));REQUIRE(g.runtime->gamePaused());REQUIRE(std::get<std::int64_t>(g.saved().at("hp"))==0);
    g.click(640,376);REQUIRE_FALSE(g.runtime->gamePaused());REQUIRE(g.has("HP 3"));REQUIRE(g.has("KEYS 0/3"));g.healthy();
}

TEST_CASE("Escape saves restore level position keys and volume across fresh runtimes and isolate projects", "[escape][save][isolation]")
{
    Game g;g.click(740,509);g.click(640,306);g.finishLevel();
    g.moveTo({-4,-2.2F});g.key(Runtime::KeyCode::Escape);g.click(640,342);
    const auto saved=g.saved();const auto position=g.position();
    REQUIRE(std::get<bool>(saved.at("k1")));
    g.reopen();REQUIRE(g.has("VOLUME: 60"));g.click(640,374);
    REQUIRE(g.scene.name()=="Key Escape - Level 2");REQUIRE(glm::length(g.position()-position)<0.02F);
    REQUIRE(g.has("KEYS 1/3"));
    const Scene::Entity key{*Core::Uuid::parse("50000000-0000-0000-0000-000000000003")};
    REQUIRE(g.scene.getComponent<Scene::SpriteComponent>(key).tint.a==0);
    Game isolated(g.project.definition());REQUIRE(isolated.project.sessionId()!=g.project.sessionId());
    REQUIRE_FALSE(Project::ProjectSaveStore(isolated.project).exists("escape-progress"));REQUIRE(isolated.has("VOLUME: 50"));
    isolated.click(640,374);REQUIRE(isolated.runtime->gamePaused());
    isolated.click(640,306);REQUIRE(isolated.has("LEVEL 1/2"));REQUIRE(g.saved()==saved);g.healthy();isolated.healthy();
}

TEST_CASE("Escape saves remain loadable when the player touches both boundary walls", "[escape][save]")
{
    Game g;g.click(640,306);g.moveTo({5.7F,-2.2F});g.moveTo({5.7F,2.2F});
    g.input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::D});
    g.input.handleEvent(Runtime::KeyPressedEvent{Runtime::KeyCode::W});g.tick(90);g.input={};
    REQUIRE(g.position().x>6.2F);REQUIRE(g.position().y>2.9F);
    const auto position=g.position();g.key(Runtime::KeyCode::Escape);g.click(640,342);
    g.reopen();g.click(640,374);REQUIRE_FALSE(g.runtime->gamePaused());
    REQUIRE(glm::length(g.position()-position)<0.02F);g.healthy();
}

TEST_CASE("Escape corrupt saves remain intact and scene failures retain a usable menu", "[escape][save]")
{
    Game g;g.click(640,306);g.key(Runtime::KeyCode::Escape);g.click(640,342);
    const auto slot=g.root/".arc/Saves/escape-progress.json";
    std::ofstream(slot)<<"{broken";g.reopen();g.click(640,374);
    REQUIRE(g.has("NEW GAME"));REQUIRE(g.runtime->gamePaused());
    std::ifstream input(slot);const std::string text(std::istreambuf_iterator<char>{input},{});REQUIRE(text=="{broken");
    g.click(640,306);
    std::ofstream(g.project.scenesPath()/"EscapeLevel2.arcscene")<<"bad scene";
    g.finishLevel();g.tick();REQUIRE(g.scene.name()=="Key Escape - Level 1");REQUIRE(g.has("PAUSED"));
    REQUIRE(g.has("RESUME"));REQUIRE(g.has("MENU"));
}

TEST_CASE("Escape Editor Stop restores edit state after cross level play", "[escape][editor]")
{
    Game g;g.runtime->close();
    Editor::EditorServices editor(g.scene);REQUIRE(editor.configureProjectScripting(g.project,g.assets));
    REQUIRE(editor.enterPlayMode());
    editor.handleGameInput(Runtime::KeyPressedEvent{Runtime::KeyCode::Enter});REQUIRE(editor.tickRuntime());
    REQUIRE(editor.pausePlayMode());
    // Simulate actual trigger overlaps while exercising the editor's Step host.
    for(const auto pos:std::array<glm::vec2,4>{{{-4,-2.2F},{0,2.2F},{4,-2.2F},{5.7F,2.2F}}})
    {
        editor.runtimeScene()->getComponent<Scene::TransformComponent>(player).translation=glm::vec3(pos,0);
        for(int i=0;i<3;++i) REQUIRE(editor.stepPlayMode());
    }
    REQUIRE(editor.runtimeScene()->name()=="Key Escape - Level 2");
    REQUIRE(editor.stopPlayMode());REQUIRE(editor.editScene().name()=="Key Escape - Level 1");
    REQUIRE(editor.editScene().getComponent<Scene::TransformComponent>(player).translation==glm::vec3(-5.5F,-2.2F,0));
    REQUIRE(editor.enterPlayMode());REQUIRE(editor.gameUi()!=nullptr);REQUIRE(editor.stopPlayMode());
}
