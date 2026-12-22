namespace
{
Scene::Entity character(Scene::Scene& scene, glm::vec3 position={0,2,0})
{
    auto e=scene.createEntity("Character");
    scene.getComponent<Scene::TransformComponent>(e).translation=position;
    scene.addComponent<Scene::CharacterControllerComponent>(e);
    return e;
}
Scene::Entity terrain(Scene::Scene& scene,glm::vec3 position={0,-0.5F,0},glm::vec3 size={40,1,40})
{
    auto e=box3D(scene,position,false);scene.getComponent<Scene::Collider3DComponent>(e).size=size;return e;
}
void simulate(Physics::ScenePhysics& physics,int frames=60)
{
    std::string error;
    for(int i=0;i<frames;++i){INFO(error);REQUIRE(physics.step(dt,error));}
}
glm::vec3 position(Scene::Scene& scene,Scene::Entity e)
{return scene.getComponent<Scene::TransformComponent>(e).translation;}
}

TEST_CASE("Character walks stops jumps falls and lands", "[physics][character]")
{
    Scene::Scene scene;terrain(scene);auto e=character(scene);Physics::ScenePhysics physics(scene);std::string error;
    REQUIRE(physics.start(error));simulate(physics);
    REQUIRE(physics.characterState(e).ground==Physics::CharacterGroundState::Grounded);
    REQUIRE(position(scene,e).y>0.89F);REQUIRE(position(scene,e).y<0.96F);
    REQUIRE(physics.moveCharacter(e,{1,0,0},false,error));simulate(physics);
    REQUIRE(position(scene,e).x>3.5F);REQUIRE(position(scene,e).x<4.1F);
    REQUIRE(physics.moveCharacter(e,{},false,error));simulate(physics,30);
    const auto stopped=position(scene,e);simulate(physics,30);REQUIRE(glm::distance(stopped,position(scene,e))<0.01F);
    REQUIRE(physics.moveCharacter(e,{},true,error));simulate(physics,1);REQUIRE(physics.characterState(e).jumped);
    REQUIRE_FALSE(physics.characterState(e).ground==Physics::CharacterGroundState::Grounded);
    simulate(physics,20);REQUIRE(position(scene,e).y>1.7F);
    REQUIRE(physics.moveCharacter(e,{},true,error));simulate(physics,1);REQUIRE_FALSE(physics.characterState(e).jumped);
    bool landed=false;for(int i=0;i<100;++i){simulate(physics,1);landed|=physics.characterState(e).landed;}
    REQUIRE(landed);REQUIRE(physics.characterState(e).ground==Physics::CharacterGroundState::Grounded);
}

TEST_CASE("Character capsule ownership validation and component persistence", "[physics][character]")
{
    Scene::Scene scene;auto e=character(scene);std::string error;
    auto& c=scene.getComponent<Scene::CharacterControllerComponent>(e);c.speed=7;c.airControl=0.1F;
    const auto* contract=Scene::ComponentRegistry::builtin("CharacterController");REQUIRE(contract);
    REQUIRE_FALSE(contract->findField("radius")->write(&c,-1.0F));REQUIRE(c.radius==0.3F);
    const auto text=Scene::SceneSerializer::serialize(scene);auto loaded=Scene::SceneSerializer::deserialize(text);REQUIRE(loaded);
    REQUIRE(loaded.scene->getComponent<Scene::CharacterControllerComponent>(e)==c);
    auto copy=scene;copy.getComponent<Scene::CharacterControllerComponent>(e).speed=3;REQUIRE(c.speed==7);
    auto prefab=Scene::Prefab::capture(scene,e,error);REQUIRE(prefab);
    auto restored=Scene::PrefabSerializer::deserialize(Scene::PrefabSerializer::serialize(*prefab),error);REQUIRE(restored);
    Scene::Scene target;auto spawned=restored->instantiateSpatial(target,{},error);REQUIRE(spawned);
    REQUIRE(target.getComponent<Scene::CharacterControllerComponent>(*spawned)==c);
    SECTION("Conflicting Jolt body") {scene.addComponent<Scene::RigidBody3DComponent>(e);REQUIRE_FALSE(Physics::ScenePhysics::preflight(scene,error));}
    SECTION("Conflicting Box2D body") {scene.addComponent<Scene::RigidBody2DComponent>(e);REQUIRE_FALSE(Physics::ScenePhysics::preflight(scene,error));}
    SECTION("Invalid scale") {scene.getComponent<Scene::TransformComponent>(e).scale={2,2,2};REQUIRE_FALSE(Physics::ScenePhysics::preflight(scene,error));}
    SECTION("Invalid tuning") {c.stepHeight=std::numeric_limits<float>::quiet_NaN();REQUIRE_FALSE(Physics::ScenePhysics::preflight(scene,error));}
}

TEST_CASE("Character terrain stair limits wall sliding and low ceilings", "[physics][character]")
{
    Scene::Scene scene;terrain(scene);auto e=character(scene,{0,0.93F,0});
    bool stair=false, ceiling=false;
    SECTION("Stair within height") {terrain(scene,{2,0.1F,0},{2,0.2F,5});stair=true;}
    SECTION("Obstacle above height") {terrain(scene,{2,0.4F,0},{2,0.8F,5});}
    SECTION("Low ceiling") {terrain(scene,{0,2.3F,0},{10,0.2F,10});ceiling=true;}
    SECTION("Wall slide") {terrain(scene,{2,1,0},{1,3,20});}
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));simulate(physics,15);
    if(ceiling){REQUIRE(physics.moveCharacter(e,{},true,error));float peak=0;for(int i=0;i<90;++i){simulate(physics,1);peak=std::max(peak,position(scene,e).y);}REQUIRE(peak<1.34F);}
    else {REQUIRE(physics.moveCharacter(e,{1,0,0.4F},false,error));simulate(physics,60);
        INFO(position(scene,e).x);INFO(position(scene,e).y);
        if(stair){REQUIRE(position(scene,e).x>3);}
        else {REQUIRE(position(scene,e).x<1.3F);REQUIRE(position(scene,e).z>1);}}
}

TEST_CASE("Character slope limits and ground edge", "[physics][character]")
{
    Scene::Scene scene;auto e=character(scene,{0,3,0});float degrees=25;bool edge=false;
    SECTION("Walkable slope") {}
    SECTION("Steep slope") {degrees=65;}
    SECTION("Edge falls") {edge=true;}
    auto floor=terrain(scene,{0,-0.5F,0},edge?glm::vec3(2,1,4):glm::vec3(20,1,10));
    if(!edge)scene.getComponent<Scene::TransformComponent>(floor).rotation=glm::angleAxis(glm::radians(degrees),glm::vec3(0,0,1));
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));simulate(physics,60);
    if(edge){REQUIRE(physics.moveCharacter(e,{1,0,0},false,error));simulate(physics,60);REQUIRE(position(scene,e).y<0);}
    else if(degrees<45){REQUIRE(physics.characterState(e).ground==Physics::CharacterGroundState::Grounded);
        auto before=position(scene,e);REQUIRE(physics.moveCharacter(e,{1,0,0},false,error));simulate(physics,30);REQUIRE(position(scene,e).x>before.x+0.5F);REQUIRE(position(scene,e).y>before.y+0.2F);}
    else {REQUIRE_FALSE(physics.characterState(e).ground==Physics::CharacterGroundState::Grounded);
        const auto before=position(scene,e);REQUIRE(physics.moveCharacter(e,{1,0,0},false,error));simulate(physics,30);
        REQUIRE(position(scene,e).y<before.y+0.1F);}
}

TEST_CASE("Character queries sensors filtering and world isolation", "[physics][character]")
{
    Scene::Scene scene;terrain(scene);auto e=character(scene,{0,0.93F,0});auto sensor=terrain(scene,{1,1,0},{0.5F,3,4});
    scene.getComponent<Scene::Collider3DComponent>(sensor).trigger=true;
    auto b=box2D(scene,{2,1,0},false);scene.getComponent<Scene::BoxCollider2DComponent>(b).size={1,4};
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));simulate(physics,5);
    const auto hits=physics.raycast(Backend::Jolt,{-1,1,0},{3,0,0});REQUIRE(std::ranges::any_of(hits,[&](const auto& h){return h.entity==e.id;}));
    const auto points=physics.overlapPoint(Backend::Jolt,position(scene,e));REQUIRE(std::ranges::any_of(points,[&](const auto& h){return h.entity==e.id;}));
    Physics::QueryFilter ignore;ignore.ignore=e.id;const auto ignored=physics.raycast(Backend::Jolt,{-1,1,0},{3,0,0},ignore);REQUIRE_FALSE(std::ranges::any_of(ignored,[&](const auto& h){return h.entity==e.id;}));
    REQUIRE(physics.moveCharacter(e,{0,1,0},false,error));
    REQUIRE(physics.moveCharacter(e,{1,0,0},false,error));bool began=false,ended=false;
    for(int i=0;i<90;++i){simulate(physics,1);for(const auto& event:physics.events())if(event.trigger&&(event.first==sensor||event.second==sensor)){began|=event.began;ended|=!event.began;REQUIRE(event.backend==Backend::Jolt);}}
    REQUIRE(position(scene,e).x>5);REQUIRE(began);REQUIRE(ended);
}

TEST_CASE("Characters collide and respect mutual masks", "[physics][character]")
{
    Scene::Scene scene;terrain(scene);auto a=character(scene,{0,0.93F,0}),b=character(scene,{2,0.93F,0});bool filtered=false;
    SECTION("Solid characters") {}
    SECTION("Masked characters") {scene.getComponent<Scene::CharacterControllerComponent>(b).category=2;scene.getComponent<Scene::CharacterControllerComponent>(a).mask=1;filtered=true;}
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));simulate(physics,10);
    REQUIRE(physics.moveCharacter(a,{1,0,0},false,error));simulate(physics,60);
    if(filtered)REQUIRE(position(scene,a).x>3);else REQUIRE(position(scene,a).x<1.5F);
}

TEST_CASE("Character platform velocity is added once and teleport drops support", "[physics][character]")
{
    Scene::Scene scene;auto floor=terrain(scene,{0,-0.5F,0},{10,1,10});
    auto& body=scene.addComponent<Scene::RigidBody3DComponent>(floor);body.bodyType=1;body.linearVelocity={1,0,0};
    auto e=character(scene,{0,0.93F,0});Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));simulate(physics,120);
    INFO(position(scene,e).x);REQUIRE(position(scene,e).x>1.7F);REQUIRE(position(scene,e).x<2.3F);
    REQUIRE(physics.characterState(e).groundEntity==floor.id);
    scene.getComponent<Scene::TransformComponent>(floor).translation.x+=50;simulate(physics,10);
    REQUIRE(position(scene,e).x<3);REQUIRE_FALSE(physics.characterState(e).ground==Physics::CharacterGroundState::Grounded);
}

TEST_CASE("Character teleport penetration recovery lazy spawn and Stop", "[physics][character]")
{
    Scene::Scene scene;terrain(scene);Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));
    auto e=character(scene,{0,0.7F,0});simulate(physics,40);REQUIRE(position(scene,e).y>0.89F);
    REQUIRE(physics.moveCharacter(e,{1,0,0},false,error));simulate(physics,30);
    scene.getComponent<Scene::TransformComponent>(e).translation={5,0.7F,0};REQUIRE(physics.moveCharacter(e,{},false,error));simulate(physics,40);
    REQUIRE(position(scene,e).y>0.89F);REQUIRE(std::abs(position(scene,e).x-5)<0.05F);
    REQUIRE_FALSE(physics.step(0,error));REQUIRE_FALSE(physics.step(0.2,error));
    const auto paused=position(scene,e);REQUIRE_FALSE(physics.step(std::numeric_limits<double>::quiet_NaN(),error));REQUIRE(position(scene,e)==paused);simulate(physics,1);
    REQUIRE(scene.destroyEntity(e));simulate(physics,1);REQUIRE_THROWS(physics.characterState(e));
    physics.stop();REQUIRE_FALSE(physics.moveCharacter(e,{},false,error));REQUIRE(Physics::PhysicsWorld3D::activeResources().worlds==0);
}

TEST_CASE("Character air control tuning and zero push force", "[physics][character]")
{
    Scene::Scene scene;terrain(scene);auto e=character(scene,{0,0.93F,0});
    bool airborne=false;
    SECTION("Zero air control retains horizontal speed") {airborne=true;scene.getComponent<Scene::CharacterControllerComponent>(e).airControl=0;}
    SECTION("Zero push force blocks at dynamic body") {auto b=box3D(scene,{1.5F,0.5F,0});scene.getComponent<Scene::RigidBody3DComponent>(b).fixedRotation=true;
        scene.getComponent<Scene::CharacterControllerComponent>(e).maxPushForce=0;}
    SECTION("Positive push force moves a dynamic body") {auto b=box3D(scene,{1.5F,0.5F,0});scene.getComponent<Scene::RigidBody3DComponent>(b).fixedRotation=true;}
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));simulate(physics,10);
    REQUIRE(physics.moveCharacter(e,{},airborne,error));simulate(physics,5);
    REQUIRE(physics.moveCharacter(e,{1,0,0},false,error));simulate(physics,20);
    if(airborne)REQUIRE(std::abs(position(scene,e).x)<0.01F);
    else {simulate(physics,60);if(scene.getComponent<Scene::CharacterControllerComponent>(e).maxPushForce==0)REQUIRE(position(scene,e).x<0.8F);else REQUIRE(position(scene,e).x>2);}
}

TEST_CASE("Character fixed steps produce consistent travel", "[physics][character]")
{
    float distances[3]{};int index=0;
    for(int hz:{30,60,120}) {
        Scene::Scene scene;terrain(scene);auto e=character(scene,{0,0.93F,0});Physics::ScenePhysics physics(scene);std::string error;
        REQUIRE(physics.start(error));for(int i=0;i<hz;++i)REQUIRE(physics.step(1.0/hz,error));
        REQUIRE(physics.moveCharacter(e,{1,0,0},false,error));for(int i=0;i<hz*2;++i)REQUIRE(physics.step(1.0/hz,error));
        distances[index++]=position(scene,e).x;
    }
    REQUIRE(std::abs(distances[0]-distances[1])<0.1F);REQUIRE(std::abs(distances[1]-distances[2])<0.1F);
}

TEST_CASE("Character mesh terrain supports landing beneath an overhang", "[physics][character]")
{
    Scene::Scene scene;auto floor=terrain(scene,{},glm::vec3(1));
    auto mesh=std::make_shared<Physics::TriangleMesh>();mesh->id=Core::Uuid::generate();
    mesh->vertices={{-5,0,-5},{-5,0,5},{5,0,5},{5,0,-5},{-5,3,-5},{-5,3,5},{5,3,5},{5,3,-5}};
    mesh->indices={0,1,2,0,2,3,4,6,5,4,7,6};
    auto& collider=scene.getComponent<Scene::Collider3DComponent>(floor);collider.shape=4;collider.meshAsset=mesh->id;
    auto e=character(scene,{0,1.3F,0});std::string error;
    Physics::ScenePhysics physics(scene,[mesh](Core::Uuid,std::string&){return mesh;});REQUIRE(physics.start(error));simulate(physics,60);
    REQUIRE(physics.characterState(e).groundEntity==floor.id);REQUIRE(position(scene,e).y>0.89F);
    REQUIRE(physics.moveCharacter(e,{},true,error));float peak=0;
    for(int i=0;i<90;++i){simulate(physics,1);peak=std::max(peak,position(scene,e).y);}
    REQUIRE(peak<2.15F);REQUIRE(physics.characterState(e).ground==Physics::CharacterGroundState::Grounded);
}

TEST_CASE("Character Editor pause single step Stop and project isolation", "[physics][character]")
{
    Editor::EditorServices editor;auto e=character(editor.editScene(),{0,5,0});
    Project::ProjectDefinition definition;definition.projectId=Core::Uuid::generate();definition.name="Character lifecycle";
    Project::ProjectContext project(definition,std::filesystem::path(ARC_TEST_SOURCE_DIR)/"tests/fixtures/ScriptProject/EditorLifecycle.arcproj");
    Assets::AssetRegistry assets;REQUIRE(editor.configureProjectScripting(project,assets));
    REQUIRE(editor.enterPlayMode());REQUIRE(editor.tickRuntime(dt));REQUIRE(editor.pausePlayMode());
    const auto before=editor.runtimeScene()->getComponent<Scene::TransformComponent>(e).translation;
    REQUIRE_FALSE(editor.tickRuntime(dt));REQUIRE(editor.runtimeScene()->getComponent<Scene::TransformComponent>(e).translation==before);
    REQUIRE(editor.stepPlayMode());REQUIRE(editor.runtimeScene()->getComponent<Scene::TransformComponent>(e).translation.y<before.y);
    REQUIRE(editor.stopPlayMode());REQUIRE(position(editor.editScene(),e).y==5);
    Scene::Scene first,second;auto a=first.createEntityWithId(e.id,"Same ID A"),b=second.createEntityWithId(e.id,"Same ID B");
    first.addComponent<Scene::CharacterControllerComponent>(a);second.addComponent<Scene::CharacterControllerComponent>(b);
    Physics::ScenePhysics pa(first),pb(second);std::string error;REQUIRE(pa.start(error));REQUIRE(pb.start(error));
    REQUIRE(pa.moveCharacter(a,{1,0,0},false,error));simulate(pa,60);simulate(pb,60);
    REQUIRE(position(first,a).x>1);REQUIRE(position(second,b).x==0);REQUIRE(pa.session()!=pb.session());
}
