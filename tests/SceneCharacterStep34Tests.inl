#include <Arc/Scripting/ProjectScriptRuntime.h>

TEST_CASE("Planar characters solve oblique contacts without depth drift", "[physics][character34]")
{
    Scene::Scene scene;terrain(scene);auto e=character(scene,{0,0.93F,3});
    auto& c=scene.getComponent<Scene::CharacterControllerComponent>(e);c.mode=1;c.planeOrigin={0,0,3};
    SECTION("XY plane") {}
    SECTION("YZ plane") {c.planeOrigin={3,0,0};c.planeNormal={1,0,0};c.planeAxis={0,0,-1};scene.getComponent<Scene::TransformComponent>(e).translation={3,0.93F,0};}
    const auto initial=position(scene,e),axis=c.planeAxis;
    auto wall=terrain(scene,initial+axis*3.0F,{0.4F,6,12});
    scene.getComponent<Scene::TransformComponent>(wall).rotation=glm::angleAxis(glm::radians(45.0F),glm::vec3(0,1,0));
    auto visual=scene.createEntity("Attached sprite");scene.addComponent<Scene::SpriteComponent>(visual);
    REQUIRE(scene.setParent(visual,e));scene.getComponent<Scene::TransformComponent>(visual).translation={0.4F,0.4F,0};
    const auto visualRotation=glm::angleAxis(0.3F,glm::vec3(0,1,0));scene.getComponent<Scene::TransformComponent>(e).rotation=visualRotation;
    Physics::ScenePhysics world(scene);std::string error;REQUIRE(world.start(error));
    REQUIRE(world.moveCharacterPlanar(e,{1,0},false,error));
    for(int i=0;i<3600;++i) {
        INFO(error);REQUIRE(world.step(dt,error));
        REQUIRE(std::abs(glm::dot(position(scene,e)-c.planeOrigin,c.planeNormal))<1e-5F);
        REQUIRE(std::abs(glm::dot(world.characterState(e).velocity,c.planeNormal))<1e-5F);
    }
    const auto distance=glm::dot(position(scene,e)-initial,axis);REQUIRE(distance>1);REQUIRE(distance<3);
    REQUIRE(world.characterState(e).ground==Physics::CharacterGroundState::Grounded);
    REQUIRE(glm::distance(glm::vec3(scene.worldTransform(visual)[3]),position(scene,e)+visualRotation*glm::vec3(0.4F,0.4F,0))<1e-4F);
    REQUIRE_FALSE(scene.getComponent<Scene::SpriteComponent>(visual).billboard);
    REQUIRE_FALSE(world.teleportCharacter(e,position(scene,e)+c.planeNormal,error));
    REQUIRE(world.teleportCharacter(e,initial,error));simulate(world,1);
    REQUIRE(std::abs(glm::dot(position(scene,e)-c.planeOrigin,c.planeNormal))<1e-5F);
}

TEST_CASE("Planar penetration recovery and platform depth velocity remain constrained", "[physics][character34]")
{
    Scene::Scene scene;auto floor=terrain(scene,{0,-0.5F,2});
    auto& body=scene.addComponent<Scene::RigidBody3DComponent>(floor);body.bodyType=1;body.linearVelocity={0.5F,0,0.1F};
    auto e=character(scene,{0,0.7F,2});auto& c=scene.getComponent<Scene::CharacterControllerComponent>(e);c.mode=1;c.planeOrigin.z=2;
    Physics::ScenePhysics world(scene);std::string error;REQUIRE(world.start(error));simulate(world,600);
    REQUIRE(std::abs(position(scene,e).z-2)<1e-5F);REQUIRE(position(scene,e).y>0.89F);
    REQUIRE(position(scene,e).x>4.7F);REQUIRE(position(scene,e).x<5.2F);REQUIRE(world.characterState(e).groundVelocity.z==0);
    const auto before=position(scene,e);scene.getComponent<Scene::TransformComponent>(e).translation.z=3;
    REQUIRE_FALSE(world.step(dt,error));REQUIRE(position(scene,e).x==before.x);
}

TEST_CASE("Character plane configuration persists migrates and rejects unsupported bases", "[physics][character34]")
{
    Scene::Scene scene;auto e=character(scene,{2,3,4});auto& c=scene.getComponent<Scene::CharacterControllerComponent>(e);
    const auto* contract=Scene::ComponentRegistry::builtin("CharacterController");REQUIRE(contract->version==3);
    REQUIRE(contract->findField("planeNormal")->write(&c,glm::vec3(1,0,0)));REQUIRE(c.planeAxis==glm::vec3(0,0,-1));
    REQUIRE_FALSE(contract->findField("planeNormal")->write(&c,glm::vec3(0,1,0)));
    REQUIRE_FALSE(contract->findField("planeAxis")->write(&c,glm::vec3(0.5F,0,0.5F)));
    c.mode=1;c.planeOrigin={2,0,0};
    auto loaded=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));REQUIRE(loaded);
    REQUIRE(loaded.scene->getComponent<Scene::CharacterControllerComponent>(e)==c);
    Physics::PhysicsWorld3D preview(scene);std::string error;REQUIRE(preview.prepare(error));REQUIRE(preview.debugLines().size()>90);
    auto old=nlohmann::json::parse(contract->serialize(&c));old["version"]=1;
    for(auto key:{"mode","planeOrigin","planeNormal","planeAxis"})old.erase(key);
    Scene::CharacterControllerComponent migrated;REQUIRE(contract->deserialize(&migrated,old.dump()));REQUIRE(migrated.mode==0);
    Editor::EditorServices editor;auto target=editor.editScene().createEntity();
    REQUIRE(editor.executeCommand(std::make_unique<Editor::AddComponentCommand>(target,"CharacterController")));
    REQUIRE_FALSE(editor.executeCommand(std::make_unique<Editor::AddComponentCommand>(target,"RigidBody3D")));
    REQUIRE(editor.undo());REQUIRE_FALSE(editor.editScene().hasComponent<Scene::CharacterControllerComponent>(target));REQUIRE(editor.redo());
    REQUIRE_FALSE(editor.physicsDebugLines().empty());
}

TEST_CASE("Character intent buffers before a lazy Jolt world and a new native character", "[physics][character34]")
{
    Scene::Scene scene;Physics::ScenePhysics world(scene);std::string error;REQUIRE(world.start(error));
    auto a=character(scene);REQUIRE(world.moveCharacter(a,{1,1,1},false,error));REQUIRE(world.jumpCharacter(a,error));
    REQUIRE(world.characterState(a).mode==0);simulate(world,30);REQUIRE(position(scene,a).x>0.2F);REQUIRE(position(scene,a).z>0.2F);
    auto b=character(scene,{10,2,0});REQUIRE(world.moveCharacter(b,{-1,0,0},false,error));simulate(world,30);REQUIRE(position(scene,b).x<9.5F);
    REQUIRE(world.moveCharacter(a,{},false,error));simulate(world,60);const auto p=position(scene,a);simulate(world,1);REQUIRE(std::abs(position(scene,a).x-p.x)<0.01F);
}

TEST_CASE("Character Lua intent state and action contact callbacks follow runtime lifecycle", "[physics][character34][scripting]")
{
    const auto root=std::filesystem::temp_directory_path()/("character34-lua-"+Core::Uuid::generate().toString());
    Project::ProjectDefinition definition;definition.projectId=Core::Uuid::generate();definition.name="Character Lua";
    Project::ProjectContext project(definition,root/"Character.arcproj");std::filesystem::create_directories(project.scriptsPath());
    const auto asset=Core::Uuid::generate();Assets::AssetRegistry assets;
    REQUIRE(assets.registerAsset(asset,Assets::AssetType::Script,"Scripts/Character.lua"));
    std::ofstream(project.scriptsPath()/"Character.lua")<<R"lua(
return {
 on_create=function(self)
  self.t=0;self.jumped=false;self.contacts=0
  assert(Entity.has_component("CharacterController"))
  assert(Character.state().mode=="planar")
  assert(not pcall(function() Character.move(Vec3(0/0,0,0)) end))
  assert(not pcall(function() Character.teleport(Vec3(0,1,99)) end))
 end,
 fixed_update=function(self,dt)
  self.t=self.t+dt
  Character.move_planar(self.t<1.5 and 1 or 0,0)
  if self.t>0.25 and not self.jumped and Character.state().grounded then
   Character.jump();self.jumped=true
  end
 end,
 on_character_state=function(self,s)
  assert(s.mode=="planar" and s.backend=="Jolt" and #s.session==36)
  assert(math.abs(s.velocity.z)<0.00001)
  if self.t>2 and not self.done then assert(self.jumped and self.contacts>0);self.done=true;print("character34 done") end
 end,
 on_character_jump=function(self,s) assert(s.jumped);print("character34 jumped") end,
 on_character_land=function(self,s) assert(s.landed and s.grounded);print("character34 landed") end,
 on_trigger_enter=function(self,other,source)
  assert(source.backend=="Jolt");self.contacts=self.contacts+1;Character.move_planar(1,0)
 end,
 on_destroy=function(self) print("character34 destroyed") end
}
)lua";
    Scene::Scene scene;terrain(scene);auto e=character(scene,{0,0.93F,2});auto& c=scene.getComponent<Scene::CharacterControllerComponent>(e);c.mode=1;c.planeOrigin.z=2;
    scene.addComponent<Scene::ScriptComponent>(e).scriptAsset=asset;
    auto sensor=terrain(scene,{2,1.5F,2},{0.8F,4,4});scene.getComponent<Scene::Collider3DComponent>(sensor).trigger=true;
    Scripting::ProjectScriptRuntime runtime(scene,project,assets);REQUIRE(runtime.start());
    std::ostringstream trajectory;
    for(int i=0;i<150;++i){runtime.fixedUpdate(dt);REQUIRE(runtime.running());if(i%15==0)trajectory<<i<<":"<<position(scene,e).x<<","<<position(scene,e).y<<"; ";}
    INFO(trajectory.str());
    bool done=false,jumped=false,landed=false;
    for(const auto& d:runtime.diagnostics()) {
        INFO(d.message);REQUIRE(d.severity!=Scripting::ScriptDiagnosticSeverity::Error);
        done|=d.message=="character34 done";jumped|=d.message=="character34 jumped";landed|=d.message=="character34 landed";
    }
    REQUIRE(done);REQUIRE(jumped);REQUIRE(landed);REQUIRE(position(scene,e).x>4);
    REQUIRE(runtime.physicsDebugLines().size()>90);runtime.close();REQUIRE_FALSE(runtime.running());
}
