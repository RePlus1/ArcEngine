// Included by the lifecycle translation unit; no additional build tree or target.
namespace
{
using namespace Arc;
std::vector<glm::vec3> hullPoints()
{
    std::vector<glm::vec3> points;for(int i=0;i<8;++i)points.push_back({i&1?.5F:-.5F,i&2?.5F:-.5F,i&4?.5F:-.5F});return points;
}
std::shared_ptr<Physics::TriangleMesh> meshFloor()
{
    auto mesh=std::make_shared<Physics::TriangleMesh>();mesh->id=Core::Uuid::generate();
    mesh->vertices={{-10,0,-10},{10,0,-10},{10,0,10},{-10,0,10}};mesh->indices={0,2,1,0,3,2};return mesh;
}
Physics::MeshProvider meshSource(std::shared_ptr<const Physics::TriangleMesh> mesh)
{
    return [mesh](Core::Uuid id,std::string& error)->std::shared_ptr<const Physics::TriangleMesh>{
        if(id!=mesh->id){error="Unknown collision UUID";return {};}error.clear();return mesh;};
}
}

TEST_CASE("Jolt box sphere capsule and convex bodies land on their shapes", "[physics23]")
{
    for(int shape=0;shape<4;++shape){
        INFO("shape="<<shape);Scene::Scene scene;const auto e=box3D(scene,{0,2,0});
        auto& c=scene.getComponent<Scene::Collider3DComponent>(e);c.shape=shape;if(shape==3)c.points=hullPoints();
        scene.getComponent<Scene::RigidBody3DComponent>(e).fixedRotation=true;
        const auto floor=box3D(scene,{0,-1,0},false);scene.getComponent<Scene::Collider3DComponent>(floor).size={10,1,10};
        Physics::ScenePhysics world(scene);std::string error;REQUIRE(world.start(error));
        for(int i=0;i<180;++i)REQUIRE(world.step(dt,error));
        const auto p=scene.getComponent<Scene::TransformComponent>(e).translation;
        REQUIRE(p.y>-.08F);REQUIRE(p.y<.55F);
        REQUIRE_FALSE(world.debugLines().empty());
    }
}

TEST_CASE("Jolt static and kinematic motion preserve their declared behavior", "[physics23]")
{
    Scene::Scene scene;const auto e=box3D(scene),fixed=box3D(scene,{5,0,0});
    auto& b=scene.getComponent<Scene::RigidBody3DComponent>(e);b.bodyType=1;b.linearVelocity={1,0,0};
    auto& f=scene.getComponent<Scene::RigidBody3DComponent>(fixed);f.bodyType=0;f.linearVelocity={4,0,0};
    Physics::ScenePhysics world(scene);std::string error;REQUIRE(world.start(error));for(int i=0;i<60;++i)REQUIRE(world.step(dt,error));
    REQUIRE(std::abs(scene.getComponent<Scene::TransformComponent>(e).translation.x-1)<.001F);
    REQUIRE(scene.getComponent<Scene::TransformComponent>(e).translation.y==0);
    REQUIRE(scene.getComponent<Scene::TransformComponent>(fixed).translation.x==5);
}

TEST_CASE("Jolt sensors report enter exit and masks suppress physical interaction", "[physics23]")
{
    for(bool sensor:{true,false}){
        Scene::Scene scene;const auto e=box3D(scene,{0,2,0});const auto floor=box3D(scene,{},false);
        auto& c=scene.getComponent<Scene::Collider3DComponent>(floor);c.size={10,1,10};c.trigger=sensor;
        if(!sensor)c.mask=0;
        Physics::ScenePhysics world(scene);std::string error;REQUIRE(world.start(error));int enter=0,exit=0;
        for(int i=0;i<120;++i){REQUIRE(world.step(dt,error));for(const auto& event:world.events()){
            REQUIRE(event.trigger);if(event.began)++enter;else ++exit;}}
        REQUIRE(scene.getComponent<Scene::TransformComponent>(e).translation.y < -10);
        REQUIRE(enter==(sensor?1:0));REQUIRE(exit==(sensor?1:0));
    }
}

TEST_CASE("Jolt CCD stops a fast body at a thin static wall", "[physics23]")
{
    Scene::Scene scene;const auto e=box3D(scene,{0,4,0});
    auto& b=scene.getComponent<Scene::RigidBody3DComponent>(e);b.gravityScale=0;b.linearVelocity={0,-900,0};b.continuous=true;
    auto& c=scene.getComponent<Scene::Collider3DComponent>(e);c.shape=1;c.radius=.25F;
    const auto floor=box3D(scene,{},false);scene.getComponent<Scene::Collider3DComponent>(floor).size={10,.02F,10};
    Physics::ScenePhysics world(scene);std::string error;REQUIRE(world.start(error));REQUIRE(world.step(dt,error));
    REQUIRE(scene.getComponent<Scene::TransformComponent>(e).translation.y>0);
}

TEST_CASE("Planar Jolt bodies interact with static mesh terrain without depth drift", "[physics23]")
{
    Scene::Scene scene;auto mesh=meshFloor();
    const auto floor=box3D(scene,{},false);auto& c=scene.getComponent<Scene::Collider3DComponent>(floor);c.shape=4;c.meshAsset=mesh->id;
    const auto e=box3D(scene,{0,3,2});auto& b=scene.getComponent<Scene::RigidBody3DComponent>(e);
    b.planar=true;b.planeDepth=2;b.linearVelocity={.5F,0,0};
    scene.getComponent<Scene::Collider3DComponent>(e).friction=0;
    const auto wall=box3D(scene,{3,1,2},false);scene.getComponent<Scene::Collider3DComponent>(wall).size={1,4,4};
    Physics::ScenePhysics world(scene,meshSource(mesh));std::string error;REQUIRE(world.start(error));bool contact=false;
    for(int i=0;i<3600;++i){REQUIRE(world.step(dt,error));contact|=!world.events().empty();}
    const auto& t=scene.getComponent<Scene::TransformComponent>(e);
    REQUIRE(contact);REQUIRE(std::abs(t.translation.z-2)<1e-6F);REQUIRE(t.planar());REQUIRE(t.translation.y>0.4F);
    REQUIRE(t.translation.x>1.8F);REQUIRE(t.translation.x<2.1F);REQUIRE(world.velocity(e).z==0);
    auto hits=world.raycast(Scene::PhysicsBackend::Jolt,{0,5,2},{0,-10,0});
    REQUIRE(std::ranges::any_of(hits,[&](const auto& h){return h.entity==floor.id;}));
    REQUIRE_FALSE(world.debugLines().empty());
    REQUIRE_FALSE(world.setVelocity(e,{1,0,1},true,error));
}

TEST_CASE("Invalid collision cooks reject both worlds before advancing", "[physics23]")
{
    Scene::Scene scene;const auto planar=box2D(scene),e=box3D(scene,{4,0,0});
    auto& c=scene.getComponent<Scene::Collider3DComponent>(e);c.shape=3;c.points={{0,0,0},{1,0,0},{0,1,0},{1,1,0}};
    Physics::ScenePhysics world(scene);std::string error;REQUIRE_FALSE(world.start(error));
    c.points=hullPoints();REQUIRE(world.start(error));
    c.points={{0,0,0},{1,0,0},{0,1,0},{1,1,0}};REQUIRE_FALSE(world.step(dt,error));
    REQUIRE(scene.getComponent<Scene::TransformComponent>(planar).translation.y==0);
    world.stop();c.shape=4;auto mesh=meshFloor();c.meshAsset=mesh->id;
    Physics::ScenePhysics concave(scene,meshSource(mesh));REQUIRE_FALSE(concave.start(error));
    scene.getComponent<Scene::RigidBody3DComponent>(e).bodyType=0;mesh->indices[0]=999;
    REQUIRE_FALSE(concave.start(error));mesh->indices[0]=0;REQUIRE(concave.start(error));
}

TEST_CASE("Physics queries remain exact filtered and isolated by backend", "[physics23]")
{
    Scene::Scene scene;const auto a=box2D(scene,{},false),b=box3D(scene,{},false);
    const auto sensor=box3D(scene,{2,0,0},false);scene.getComponent<Scene::Collider3DComponent>(sensor).trigger=true;
    scene.getComponent<Scene::Collider3DComponent>(sensor).category=2;
    Physics::ScenePhysics world(scene);std::string error;REQUIRE(world.start(error));
    auto two=world.raycast(Scene::PhysicsBackend::Box2D,{-3,0,0},{6,0,0});REQUIRE(two.size()==1);REQUIRE(two[0].entity==a.id);
    auto three=world.raycast(Scene::PhysicsBackend::Jolt,{-3,0,0},{6,0,0});REQUIRE(three.size()==2);
    REQUIRE(three[0].entity==b.id);REQUIRE(three[1].entity==sensor.id);REQUIRE(three[0].session==world.session());
    Physics::QueryFilter f;f.includeSensors=false;REQUIRE(world.raycast(Scene::PhysicsBackend::Jolt,{-3,0,0},{6,0,0},f).size()==1);
    f.includeSensors=true;f.mask=2;auto filtered=world.raycast(Scene::PhysicsBackend::Jolt,{-3,0,0},{6,0,0},f);
    REQUIRE(filtered.size()==1);REQUIRE(filtered[0].entity==sensor.id);
    REQUIRE(world.overlapPoint(Scene::PhysicsBackend::Box2D,{}).front().entity==a.id);
    REQUIRE(world.overlapPoint(Scene::PhysicsBackend::Jolt,{}).front().entity==b.id);
    REQUIRE(world.raycastFor({b.id},{-3,0,0},{6,0,0}).front().entity==b.id);
    REQUIRE_THROWS(world.raycast(Scene::PhysicsBackend::Box2D,{0,0,1},{1,0,0}));
    REQUIRE_THROWS(world.overlapPoint(Scene::PhysicsBackend::Jolt,{std::numeric_limits<float>::quiet_NaN(),0,0}));
    f.ignore=b.id;f.mask=1;REQUIRE(world.overlapPoint(Scene::PhysicsBackend::Jolt,{},f).empty());
    for(auto backend:{Scene::PhysicsBackend::Box2D,Scene::PhysicsBackend::Jolt}) {
        const auto inside=world.raycast(backend,{0,0,0},{1,0,0});REQUIRE_FALSE(inside.empty());
        REQUIRE(inside.front().fraction==0);REQUIRE(Physics::finiteVector(inside.front().normal));
    }
    scene.getComponent<Scene::BoxCollider2DComponent>(a).mask=0;REQUIRE(world.step(dt,error));
    REQUIRE(world.raycast(Scene::PhysicsBackend::Box2D,{-3,0,0},{6,0,0}).size()==1);
}

TEST_CASE("C2 shape fields commands snapshots Prefabs and filter formats roundtrip", "[physics23][editor]")
{
    Editor::EditorServices editor;auto& scene=editor.editScene();const auto e=scene.createEntity("C2 physics");
    REQUIRE(editor.executeCommand(std::make_unique<Editor::AddComponentCommand>(e,"RigidBody3D")));
    REQUIRE(editor.executeCommand(std::make_unique<Editor::AddComponentCommand>(e,"Collider3D")));
    const auto points=hullPoints();
    REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(e,"Collider3D","points",points)));
    REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(e,"Collider3D","shape",3)));
    REQUIRE_FALSE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(e,"Collider3D","points",std::vector<glm::vec3>{})));
    REQUIRE(scene.getComponent<Scene::Collider3DComponent>(e).points==points);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::RemoveComponentCommand>(e,"Collider3D")));REQUIRE(editor.undo());
    REQUIRE(scene.getComponent<Scene::Collider3DComponent>(e).shape==3);REQUIRE(editor.redo());REQUIRE(editor.undo());
    scene.getComponent<Scene::RigidBody3DComponent>(e).planar=true;
    auto two=box2D(scene,{},false);auto& box=scene.getComponent<Scene::BoxCollider2DComponent>(two);box.category=4;box.mask=8;
    const auto text=Scene::SceneSerializer::serialize(scene);auto loaded=Scene::SceneSerializer::deserialize(text);REQUIRE(loaded);
    REQUIRE(loaded.scene->getComponent<Scene::Collider3DComponent>(e).points==points);
    REQUIRE(loaded.scene->getComponent<Scene::RigidBody3DComponent>(e).planar);
    REQUIRE(loaded.scene->getComponent<Scene::BoxCollider2DComponent>(two).mask==8);
    std::string error;auto prefab=Scene::Prefab::capture(scene,e,error);REQUIRE(prefab);
    auto restored=Scene::PrefabSerializer::deserialize(Scene::PrefabSerializer::serialize(*prefab),error);REQUIRE(restored);
    REQUIRE(restored->scene.getComponent<Scene::Collider3DComponent>(e).points==points);
}
