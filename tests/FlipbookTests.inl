#include <Arc/Animation/AnimatorSystem.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Editor/FlipbookEditing.h>
#include <Arc/Project/ProjectSerializer.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include <Arc/Assets/AssetDatabaseSerializer.h>
#include <set>
namespace {
struct A1Fixture {
    std::filesystem::path root=std::filesystem::temp_directory_path()/("arc-flipbook-a1-"+Arc::Core::Uuid::generate().toString());
    static Arc::Project::ProjectDefinition definition(){Arc::Project::ProjectDefinition d;d.projectId=Arc::Core::Uuid::generate();d.name="Flipbook Sample";return d;}
    Arc::Project::ProjectContext project{definition(),root/"FlipbookSample.arcproj"};
    Arc::Assets::AssetRegistry assets;std::vector<Arc::Core::Uuid> textures;
    Arc::Core::Uuid animation,script,startup;Arc::Animation::Flipbook data;
    A1Fixture() {
        using namespace Arc;std::filesystem::create_directories(project.scenesPath());std::filesystem::create_directories(project.scriptsPath());std::filesystem::create_directories(project.assetsPath()/"Animations");std::filesystem::create_directories(project.assetsPath()/"Textures");
        const unsigned char bmp[]={0x42,0x4d,58,0,0,0,0,0,0,0,54,0,0,0,40,0,0,0,1,0,0,0,1,0,0,0,1,0,24,0,0,0,0,0,4,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,255,0};
        for(int i=0;i<4;++i) {const auto path=project.assetsPath()/"Textures"/("frame"+std::to_string(i)+".bmp");std::vector<unsigned char> bytes(std::begin(bmp),std::end(bmp));bytes[54]=i==1?255:40;bytes[55]=i==2?255:40;bytes[56]=i==3?255:160;std::ofstream out(path,std::ios::binary);out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());}
        Assets::AssetScanner scanner(project.assetsPath(),assets);static_cast<void>(scanner.scan());
        for(int i=0;i<4;++i)textures.push_back(assets.find(std::filesystem::path("Textures")/("frame"+std::to_string(i)+".bmp"))->id);
        for(const auto* name:{"Idle","Run","Jump","Hurt"}) {Animation::Clip clip;clip.name=name;clip.loop=clip.name=="Idle"||clip.name=="Run";
            for(int i=0;i<4;++i)clip.frames.push_back({textures[i],0.125});
            clip.markers={{0,"entered",clip.name},{0.125,"footstep","left"},{0.375,"footstep","right"}};data.clips.push_back(std::move(clip));}
        std::ofstream(project.assetsPath()/"Animations/Hero.arcflipbook")<<Assets::serializeFlipbook(data);
        std::ofstream(project.scriptsPath()/"Hero.lua")<<R"lua(local states={'Idle','Run','Jump','Hurt'}
return {
 on_create=function(self) self.clock=0;self.state=1;assert(Animation.play('Idle',true)) end,
 fixed_update=function(self,dt)
   self.clock=self.clock+dt
   if self.clock>=0.75 then self.clock=self.clock-0.75;self.state=self.state%4+1;assert(Animation.play(states[self.state],true)) end
   if Input.was_key_pressed('Space') then assert(Animation.play('Jump',true)) end
   if Input.was_key_pressed('H') then assert(Animation.play('Hurt',true)) end
 end,
 on_animation_event=function(self,event)
   -- Audio/VFX consumers may react here; gameplay hit checks remain explicit.
   if event.name=='entered' then print('animation:'..event.payload) end
 end
})lua";
        Scene::Scene scene("Flipbook A1");const auto camera=scene.createEntity("Camera");scene.addComponent<Scene::CameraComponent>(camera).primary=true;
        static_cast<void>(scanner.scan());animation=assets.find(std::filesystem::path("Animations/Hero.arcflipbook"))->id;script=assets.find(std::filesystem::path("Scripts/Hero.lua"))->id;
        for(int i=0;i<2;++i) {auto e=scene.createEntity(i?"Independent copy":"Hero");scene.getComponent<Scene::TransformComponent>(e).translation.x=i?1.5F:-1.5F;scene.addComponent<Scene::SpriteComponent>(e).textureAsset=textures[0];auto& c=scene.addComponent<Scene::AnimatorComponent>(e);c.animationAsset=animation;c.speed=i?0.5F:1;scene.addComponent<Scene::ScriptComponent>(e).scriptAsset=script;}
        std::string error;REQUIRE(Scene::SceneSerializer::save(scene,project.scenesPath()/"Main.arcscene",&error));
        static_cast<void>(scanner.scan());startup=assets.find(std::filesystem::path("Scenes/Main.arcscene"))->id;
        auto d=project.definition();d.startupScene=startup;REQUIRE(Project::ProjectSerializer::saveAtomic(d,project.projectFile(),&error));
        Assets::AssetImportQueue queue(project.assetsPath(),project.cachePath(),project.sessionId());
        for(auto id:assets.assetIds())queue.enqueue(*assets.find(id));queue.waitIdle();for(auto& result:queue.drainCompleted()){INFO((result.diagnostics.empty()?std::string{}:result.diagnostics.front().message));REQUIRE(result.succeeded);REQUIRE(queue.commit(result,assets));}
        REQUIRE(Assets::AssetDatabaseSerializer::saveAtomic(assets,project.assetDatabasePath(),&error));
    }
};
}
TEST_CASE("A1 timeline samples boundaries and independent speed pause transitions", "[animation-a1]") {
    A1Fixture f;auto asset=std::make_shared<const Arc::Animation::Flipbook>(f.data);Arc::Animation::FlipbookPlayer a,b;REQUIRE(a.bind(asset));REQUIRE(b.bind(asset));
    CHECK(a.sample().frame==0);REQUIRE(a.advance(0.125));CHECK(a.sample().frame==1);CHECK(b.sample().frame==0);
    REQUIRE(b.setSpeed(2));REQUIRE(b.advance(.125));CHECK(b.sample().frame==2);b.setPaused(true);REQUIRE(b.advance(1));CHECK(b.sample().frame==2);
    REQUIRE(a.play("Jump"));REQUIRE(a.advance(1));CHECK(a.sample().finished);CHECK(a.sample().frame==3);CHECK_FALSE(a.play("missing"));
    REQUIRE(a.play("Idle"));REQUIRE(a.advance(.5));CHECK(a.sample().frame==0);REQUIRE(a.seek(.375));CHECK(a.sample().frame==3);CHECK(a.events().empty());
    const auto old=a.sample().time;CHECK_FALSE(a.advance(std::numeric_limits<double>::quiet_NaN()));CHECK(a.sample().time==old);CHECK_FALSE(a.setSpeed(-1));
}
TEST_CASE("A1 marker traversal is ordered bounded and suppresses pause seek duplicates", "[animation-a1]") {
    A1Fixture f;Arc::Animation::FlipbookPlayer p;REQUIRE(p.bind(std::make_shared<const Arc::Animation::Flipbook>(f.data)));
    REQUIRE(p.advance(.5));REQUIRE(p.events().size()==4);CHECK(p.events()[0].name=="entered");CHECK(p.events()[1].payload=="left");CHECK(p.events().back().cycle==1);
    REQUIRE(p.advance(0));CHECK(p.events().empty());REQUIRE(p.advance(.125,0));CHECK(p.events().empty());
    REQUIRE(p.seek(.125));CHECK(p.events().empty());REQUIRE(p.advance(.125));CHECK(p.events().empty());
    REQUIRE(p.play("Run",true));REQUIRE(p.advance(100));CHECK(p.events().size()==256);CHECK(p.droppedEvents()==345);
}
TEST_CASE("A1 decimal frame boundaries agree across fixed step partitions", "[animation-a1]") {
    auto asset=std::make_shared<Arc::Animation::Flipbook>();const auto texture=Arc::Core::Uuid::generate();
    asset->clips.push_back({"Decimal",true,{{texture,.1},{texture,.2},{texture,.1}},{{0,"start",""},{.3,"step",""}}});
    Arc::Animation::FlipbookPlayer a,b;REQUIRE(a.bind(asset));REQUIRE(b.bind(asset));
    REQUIRE(a.advance(.1));REQUIRE(a.advance(.2));REQUIRE(b.advance(.3));CHECK(a.sample().frame==2);CHECK(b.sample().frame==2);
    REQUIRE(a.events().size()==1);CHECK(a.events().front().name=="step");REQUIRE(b.events().size()==2);
    REQUIRE(a.advance(.1));REQUIRE(b.advance(.1));CHECK(a.sample().frame==0);CHECK(b.sample().frame==0);REQUIRE(a.events().size()==1);REQUIRE(b.events().size()==1);
    Arc::Animation::FlipbookPlayer cycles;REQUIRE(cycles.bind(asset));REQUIRE(cycles.advance(10));
    std::uint64_t expected=0;for(const auto& event:cycles.events())if(event.name=="start")CHECK(event.cycle==expected++);
    CHECK(expected==26);CHECK(cycles.sample().frame==0);
    auto once=std::make_shared<Arc::Animation::Flipbook>();once->clips.push_back({"Once",false,{{texture,.1},{texture,.2}}, {}});
    Arc::Animation::FlipbookPlayer terminal;REQUIRE(terminal.bind(once));REQUIRE(terminal.advance(.3));CHECK(terminal.sample().finished);
}
TEST_CASE("A1 resource codec rejects malformed limits and importer records frame dependencies", "[animation-a1]") {
    A1Fixture f;std::string error;const auto text=Arc::Assets::serializeFlipbook(f.data);auto restored=Arc::Assets::parseFlipbook(text,error);REQUIRE(restored);CHECK(restored->clips.size()==4);
    auto j=nlohmann::json::parse(text);j["version"]=2;CHECK_FALSE(Arc::Assets::parseFlipbook(j.dump(),error));
    j=nlohmann::json::parse(text);j["clips"][0]["frames"][0]["duration"]=0;CHECK_FALSE(Arc::Assets::parseFlipbook(j.dump(),error));
    j=nlohmann::json::parse(text);j["clips"][0]["markers"][1]["time"]=-1;CHECK_FALSE(Arc::Assets::parseFlipbook(j.dump(),error));
    const auto* record=f.assets.find(f.animation);REQUIRE(record);CHECK(record->type==Arc::Assets::AssetType::Flipbook);CHECK(record->dependencies.size()==4);
    auto provider=Arc::Assets::flipbookProvider(f.project.assetsPath(),f.assets);auto a=provider(f.animation,error),b=provider(f.animation,error);REQUIRE(a);CHECK(a==b);
    REQUIRE(f.assets.setImportStatus(f.animation,Arc::Assets::AssetImportStatus::NotImported));
    auto raw=Arc::Assets::flipbookProvider(f.project.assetsPath(),f.assets);REQUIRE(raw(f.animation,error));
    Arc::Assets::AssetRegistry other;auto isolated=Arc::Assets::flipbookProvider(f.project.assetsPath(),other);CHECK_FALSE(isolated(f.animation,error));
}
TEST_CASE("A1 Animator preserves scene prefab reflection and history without runtime cursor", "[animation-a1]") {
    using namespace Arc;A1Fixture f;Editor::EditorServices s;auto e=s.editScene().createEntity();s.editScene().addComponent<Scene::SpriteComponent>(e);
    REQUIRE(s.executeCommand(std::make_unique<Editor::AddComponentCommand>(e,"Animator")));
    REQUIRE(s.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(e,"Animator","animation",f.animation)));
    REQUIRE(s.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(e,"Animator","speed",2.0F)));REQUIRE(s.undo());CHECK(s.editScene().getComponent<Scene::AnimatorComponent>(e).speed==1);REQUIRE(s.redo());
    const auto text=Scene::SceneSerializer::serialize(s.editScene());CHECK(text.starts_with("ARC_SCENE " + std::to_string(Scene::SceneSerializer::currentVersion) + "\n"));auto loaded=Scene::SceneSerializer::deserialize(text);REQUIRE(loaded);CHECK(loaded.scene->getComponent<Scene::AnimatorComponent>(e).animationAsset==f.animation);
    std::string error;auto prefab=Scene::Prefab::capture(s.editScene(),e,error);REQUIRE(prefab);Scene::Scene target;auto clone=prefab->instantiate(target,{0,0},error);REQUIRE(clone);CHECK(target.getComponent<Scene::AnimatorComponent>(*clone).speed==2);
    auto legacy=text;legacy.replace(0,12,"ARC_SCENE 14");const auto start=legacy.find("Animator "),end=legacy.find('\n',start);legacy.erase(start,end-start+1);
    const auto skeletonLine=legacy.find("Skeleton 0\n");REQUIRE(skeletonLine!=std::string::npos);
    legacy.erase(skeletonLine,std::string_view("Skeleton 0\n").size());REQUIRE(Scene::SceneSerializer::deserialize(legacy));
}
TEST_CASE("A1 native animation system samples runtime only and prunes removed instances", "[animation-a1]") {
    using namespace Arc;A1Fixture f;Scene::Scene edit;auto e=edit.createEntity();edit.addComponent<Scene::SpriteComponent>(e).textureAsset=f.textures[3];edit.addComponent<Scene::AnimatorComponent>(e).animationAsset=f.animation;Scene::Scene runtime=edit;
    Animation::AnimatorSystem system(runtime,Assets::flipbookProvider(f.project.assetsPath(),f.assets));auto events=system.advance(.125);CHECK(runtime.getComponent<Scene::SpriteComponent>(e).textureAsset==f.textures[1]);CHECK(edit.getComponent<Scene::SpriteComponent>(e).textureAsset==f.textures[3]);REQUIRE_FALSE(events.empty());CHECK(system.current(events.front()));
    REQUIRE(system.play(e,"Hurt"));CHECK_FALSE(system.current(events.front()));REQUIRE(runtime.removeComponent<Scene::AnimatorComponent>(e));static_cast<void>(system.advance(.1));CHECK(system.instanceCount()==0);CHECK(runtime.getComponent<Scene::SpriteComponent>(e).textureAsset==f.textures[3]);
}
TEST_CASE("A1 Lua controls and event callbacks run on fixed steps with pause scaling", "[animation-a1]") {
    using namespace Arc;A1Fixture f;Scene::Scene scene;auto e=scene.createEntity();scene.addComponent<Scene::SpriteComponent>(e);scene.addComponent<Scene::AnimatorComponent>(e).animationAsset=f.animation;auto id=Core::Uuid::generate();scene.addComponent<Scene::ScriptComponent>(e).scriptAsset=id;
    Scripting::ScriptEngineConfig config;config.animations=Assets::flipbookProvider(f.project.assetsPath(),f.assets);bool gamePaused=false;config.gamePaused=[&]{return gamePaused;};std::size_t events=0;config.animationEvent=[&](Core::Uuid,const Animation::Event&){++events;};
    Scripting::ScriptEngine engine(scene,[&](Core::Uuid source,Scripting::ScriptSource& out,std::string&){out={source,"A1.lua",R"lua(return {on_create=function(self)
      assert(Animation.sample().state=='Idle');assert(Animation.set_paused(true));assert(Animation.seek(.125));assert(Animation.sample().frame==1)
      assert(not Animation.set_speed(-1));assert(Animation.set_time_scale(0));assert(Animation.set_paused(false))
      assert(Animation.play('Run',true));assert(Animation.set_speed(2));assert(Animation.set_time_scale(.5))
    end,on_animation_event=function(self,event) print('marker:'..event.name) end})lua"};return true;},nullptr,nullptr,config);
    REQUIRE(engine.start());engine.fixedUpdate(.125);CHECK(scene.getComponent<Scene::SpriteComponent>(e).textureAsset==f.textures[1]);CHECK(events==2);
    engine.update(.5);CHECK(events==2);gamePaused=true;engine.fixedUpdate(.125);CHECK(events==2);gamePaused=false;
    scene.getComponent<Scene::AnimatorComponent>(e).paused=true;engine.fixedUpdate(.125);CHECK(events==2);engine.stop();CHECK_FALSE(engine.running());
    REQUIRE(engine.start());engine.fixedUpdate(.125);CHECK(events==4);CHECK(scene.getComponent<Scene::SpriteComponent>(e).textureAsset==f.textures[1]);engine.stop();
}
TEST_CASE("A1 asset edit preview command protects source changes and supports undo redo", "[animation-a1]") {
    using namespace Arc;A1Fixture f;Editor::EditorServices s;REQUIRE(s.configureProjectScripting(f.project,f.assets));
    auto asset=std::make_shared<const Animation::Flipbook>(f.data);auto sample=Editor::previewFlipbook(asset,1,.25);REQUIRE(sample);CHECK(sample->frame==2);
    const auto path=f.project.assetsPath()/"Animations/Hero.arcflipbook";const auto hash=Assets::AssetCache::hashFile(path);REQUIRE(hash);auto changed=f.data;changed.clips[0].frames[0].duration=.25;auto status=std::make_shared<std::string>();
    auto stale=std::make_unique<Editor::EditFlipbookCommand>(f.project,f.assets,f.animation,s.documentId(),s.documentGeneration(),*hash,changed,status);
    REQUIRE(s.newScene());CHECK_FALSE(s.executeCommand(std::move(stale)));CHECK(Assets::AssetCache::hashFile(path)==hash);
    REQUIRE(s.executeCommand(std::make_unique<Editor::EditFlipbookCommand>(f.project,f.assets,f.animation,s.documentId(),s.documentGeneration(),*hash,changed,status)));CHECK(status->empty());REQUIRE(s.undo());CHECK(Assets::AssetCache::hashFile(path)==hash);REQUIRE(s.redo());
    std::ofstream(path)<<"external edit";CHECK_FALSE(s.undo());CHECK_FALSE(status->empty());
}
TEST_CASE("A1 project sample runs four states preserves edit scene and publishes fixture", "[animation-a1]") {
    using namespace Arc;A1Fixture f;auto loaded=Scene::SceneSerializer::load(f.project.scenesPath()/"Main.arcscene");REQUIRE(loaded);auto authored=Scene::SceneSerializer::serialize(*loaded.scene);Scene::Scene runtime=*loaded.scene;
    Scripting::ProjectScriptRuntime player(runtime,f.project,f.assets);REQUIRE(player.start());for(int i=0;i<240;++i){player.fixedUpdate(1.0/60);player.update(1.0/60);}CHECK(player.running());
    std::set<std::string> states;for(const auto& d:player.diagnostics())if(d.kind==Scripting::ScriptDiagnosticKind::Output)states.insert(d.message);
    CHECK(states.contains("animation:Idle"));CHECK(states.contains("animation:Run"));CHECK(states.contains("animation:Jump"));CHECK(states.contains("animation:Hurt"));
    player.close();CHECK(Scene::SceneSerializer::serialize(*loaded.scene)==authored);
    if(const char* receipt=std::getenv("ARC_FLIPBOOK_RECEIPT"))std::ofstream(receipt)<<nlohmann::json{{"project",f.project.projectFile().generic_string()},{"startupScene",f.startup.toString()},{"animation",f.animation.toString()}}.dump(2);
}
