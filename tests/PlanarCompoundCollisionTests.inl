TEST_CASE("Planar command supports empty local and compound Jolt bodies with exact history", "[planar-compound][compound-collision]")
{
    for(int layout=0;layout<3;++layout) {
        INFO("layout="<<layout);CompoundFixture f(true);
        f.scene.getComponent<Scene::TransformComponent>(f.root).translation={0,4,7};
        f.scene.getComponent<Scene::TransformComponent>(f.group).translation.z=.6F;
        if(layout==0){REQUIRE(f.scene.destroyEntity(f.left));REQUIRE(f.scene.destroyEntity(f.right));}
        if(layout==2)f.scene.addComponent<Scene::Collider3DComponent>(f.root);
        Editor::EditorServices editor(f.scene);const auto before=Scene::SceneSerializer::serialize(editor.editScene());
        REQUIRE(Editor::previewPhysicsConversion(editor,{f.root},Editor::PhysicsBodyMode::JoltPlanar).supported);
        CHECK(Scene::SceneSerializer::serialize(editor.editScene())==before);
        REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{f.root},Editor::PhysicsBodyMode::JoltPlanar)));
        auto& scene=editor.editScene();const auto& body=scene.getComponent<Scene::RigidBody3DComponent>(f.root);
        CHECK(body.planar);CHECK(body.planeDepth==7);CHECK(scene.hasComponent<Scene::Collider3DComponent>(f.root)==(layout==2));
        const auto after=Scene::SceneSerializer::serialize(scene);
        REQUIRE(editor.undo());CHECK(Scene::SceneSerializer::serialize(scene)==before);
        REQUIRE(editor.redo());CHECK(Scene::SceneSerializer::serialize(scene)==after);
        REQUIRE(editor.beginTransaction("Change compound plane depth"));
        auto transform=scene.getComponent<Scene::TransformComponent>(f.root);auto next=transform;next.translation.z=9;
        REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(f.root,"RigidBody3D","planeDepth",9.0F)));
        REQUIRE(editor.executeCommand(std::make_unique<Editor::SetTransformCommand>(f.root,transform,next)));
        REQUIRE(editor.commitTransaction());std::string error;CHECK(Physics::ScenePhysics::preflight(scene,error));
        if(layout!=0)CHECK(scene.getComponent<Scene::TransformComponent>(f.right).translation==glm::vec3(2,0,0));
        REQUIRE(editor.undo());CHECK(Scene::SceneSerializer::serialize(scene)==after);
        REQUIRE(editor.enterPlayMode());CHECK_FALSE(Editor::previewPhysicsConversion(editor,{f.root},Editor::PhysicsBodyMode::Jolt3D).supported);REQUIRE(editor.stopPlayMode());
        REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{f.root},Editor::PhysicsBodyMode::Jolt3D)));
        CHECK_FALSE(scene.getComponent<Scene::RigidBody3DComponent>(f.root).planar);
    }
}

TEST_CASE("Planar conversion rejects incompatible compound and empty inputs atomically", "[planar-compound][compound-collision]")
{
    for(int invalid=0;invalid<6;++invalid) {
        INFO("invalid="<<invalid);CompoundFixture f(true);
        const auto other=f.scene.createEntity("Empty peer");f.scene.addComponent<Scene::RigidBody3DComponent>(other);
        auto& body=f.scene.getComponent<Scene::RigidBody3DComponent>(f.root);
        body.bodyType=2;
        if(invalid==0)body.linearVelocity.z=1;
        if(invalid==1)body.angularVelocity.x=1;
        if(invalid==2)f.scene.getComponent<Scene::TransformComponent>(f.root).rotation=glm::angleAxis(.2F,glm::vec3(1,0,0));
        if(invalid==3)f.scene.getComponent<Scene::TransformComponent>(f.group).scale={1,2,1};
        if(invalid==4){auto& c=f.scene.getComponent<Scene::Collider3DComponent>(f.left);c.shape=4;c.meshAsset=Core::Uuid::generate();}
        if(invalid==5){REQUIRE(f.scene.destroyEntity(f.left));REQUIRE(f.scene.destroyEntity(f.right));body.linearVelocity.z=1;}
        Editor::EditorServices editor(f.scene);const auto before=Scene::SceneSerializer::serialize(editor.editScene());
        CHECK_FALSE(Editor::previewPhysicsConversion(editor,{other,f.root},Editor::PhysicsBodyMode::JoltPlanar).supported);
        CHECK_FALSE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{other,f.root},Editor::PhysicsBodyMode::JoltPlanar)));
        CHECK(Scene::SceneSerializer::serialize(editor.editScene())==before);CHECK(editor.commandHistory().undoCount()==0);
    }
}

TEST_CASE("Planar compound retains child geometry depth and contacts under oblique impacts", "[planar-compound][compound-collision]")
{
    CompoundFixture f(true);std::string error;
    auto& root=f.scene.getComponent<Scene::TransformComponent>(f.root);root.translation={0,4,7};root.scale={1.25F,1.25F,1.25F};root.setRotation2D(.1F);
    auto& body=f.scene.getComponent<Scene::RigidBody3DComponent>(f.root);body.bodyType=2;body.planar=true;body.planeDepth=7;
    auto& group=f.scene.getComponent<Scene::TransformComponent>(f.group);group.translation.z=.6F;group.rotation=glm::angleAxis(.3F,glm::vec3(1,0,0));
    const auto groupRotation=group.rotation;
    f.scene.getComponent<Scene::TransformComponent>(f.left).translation={-1.2F,0,.4F};
    f.scene.getComponent<Scene::TransformComponent>(f.right).translation={1.2F,0,-.25F};
    f.scene.getComponent<Scene::Collider3DComponent>(f.right).shape=1;
    const auto left=f.scene.getComponent<Scene::TransformComponent>(f.left),right=f.scene.getComponent<Scene::TransformComponent>(f.right);
    const auto floor=box3D(f.scene,{0,-1,7},false);f.scene.getComponent<Scene::Collider3DComponent>(floor).size={40,1,40};
    f.scene.getComponent<Scene::TransformComponent>(floor).rotation=glm::angleAxis(.17F,glm::vec3(1,0,0));
    Physics::ScenePhysics physics(f.scene);REQUIRE(physics.start(error));bool contact=false;
    for(int i=0;i<720;++i) {
        INFO("step="<<i);REQUIRE(physics.step(dt,error));
        const auto& t=f.scene.getComponent<Scene::TransformComponent>(f.root);const auto& b=f.scene.getComponent<Scene::RigidBody3DComponent>(f.root);
        REQUIRE(std::abs(t.translation.z-7)<1e-4F);REQUIRE(t.planar());CHECK(b.linearVelocity.z==0);CHECK(b.angularVelocity.x==0);CHECK(b.angularVelocity.y==0);
        for(const auto& event:physics.events())if(event.began&&(event.first.id==f.root.id||event.second.id==f.root.id)) {
            const auto leaf=event.first.id==f.root.id?event.firstCollider:event.secondCollider;
            CHECK((leaf==f.left.id||leaf==f.right.id));contact=true;
        }
    }
    CHECK(contact);CHECK(f.scene.getComponent<Scene::TransformComponent>(f.root).translation.y<2);
    CHECK(f.scene.getComponent<Scene::TransformComponent>(f.left).translation==left.translation);
    CHECK(f.scene.getComponent<Scene::TransformComponent>(f.right).translation==right.translation);
    CHECK(f.scene.getComponent<Scene::TransformComponent>(f.group).rotation==groupRotation);
    const auto centre=glm::vec3(f.scene.worldTransform(f.right)*glm::vec4(0,0,0,1));
    auto hits=physics.overlapPoint(Backend::Jolt,centre);REQUIRE_FALSE(hits.empty());
    CHECK(std::ranges::any_of(hits,[&](const auto& hit){return hit.entity==f.root.id&&hit.collider==f.right.id;}));
    REQUIRE(physics.defer([&](Scene::Scene& scene,std::string&){scene.getComponent<Scene::TransformComponent>(f.right).translation.z+=.4F;return true;}));
    REQUIRE(physics.step(dt,error));CHECK(std::abs(f.scene.getComponent<Scene::TransformComponent>(f.root).translation.z-7)<1e-4F);
    REQUIRE(physics.defer([&](Scene::Scene& scene,std::string&){auto& b=scene.getComponent<Scene::RigidBody3DComponent>(f.root);b.planar=false;b.linearVelocity.z=1;return true;}));
    REQUIRE(physics.step(dt,error));CHECK(f.scene.getComponent<Scene::TransformComponent>(f.root).translation.z>7.001F);
}

TEST_CASE("Planar empty bodies simulate and retain constraints when geometry is added or removed", "[planar-compound][compound-collision]")
{
    for(int type:{0,1,2})for(bool fixed:{false,true}) {
        INFO("type="<<type<<" fixed="<<fixed);Scene::Scene scene;const auto root=scene.createEntity("Empty planar body");
        scene.getComponent<Scene::TransformComponent>(root).translation={0,5,4};
        auto& b=scene.addComponent<Scene::RigidBody3DComponent>(root);b.bodyType=type;b.planar=true;b.planeDepth=4;b.fixedRotation=fixed;b.linearVelocity={1,0,0};
        if(!fixed)b.angularVelocity.z=.3F;
        Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));
        for(int i=0;i<120;++i){REQUIRE(physics.step(dt,error));CHECK(scene.getComponent<Scene::TransformComponent>(root).translation.z==4);CHECK(physics.events().empty());}
        const auto position=scene.getComponent<Scene::TransformComponent>(root).translation;
        if(type!=0)CHECK(position.x>1.9F);if(type==2)CHECK(position.y<0);
        CHECK(physics.debugLines().empty());CHECK(physics.raycastFor(root,position+glm::vec3(0,3,0),{0,-6,0}).empty());
        Scene::Entity child;REQUIRE(physics.defer([&](Scene::Scene& candidate,std::string&){child=candidate.createEntity("Later planar geometry");if(!candidate.setParent(child,root))return false;candidate.addComponent<Scene::Collider3DComponent>(child);return true;}));
        REQUIRE(physics.step(dt,error));CHECK(physics.bodyCount(Backend::Jolt)==1);CHECK_FALSE(physics.debugLines().empty());
        CHECK(std::abs(scene.getComponent<Scene::TransformComponent>(root).translation.z-4)<1e-4F);
        REQUIRE(physics.defer([&](Scene::Scene& candidate,std::string&){return candidate.destroyEntity(child);}));
        REQUIRE(physics.step(dt,error));CHECK(physics.bodyCount(Backend::Jolt)==1);CHECK(physics.debugLines().empty());
    }
    CHECK(Physics::PhysicsWorld3D::activeResources().worlds==0);CHECK(Physics::PhysicsWorld3D::activeResources().workers==0);
}

TEST_CASE("Planar compound and empty configuration roundtrip independently through Scene and Prefab", "[planar-compound][compound-collision]")
{
    for(bool empty:{false,true}) {
        CompoundFixture f(true);std::string error;
        if(empty){REQUIRE(f.scene.destroyEntity(f.left));REQUIRE(f.scene.destroyEntity(f.right));}
        f.scene.getComponent<Scene::TransformComponent>(f.root).translation.z=6;
        auto& b=f.scene.getComponent<Scene::RigidBody3DComponent>(f.root);b.planar=true;b.planeDepth=6;b.bodyType=2;
        auto loaded=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(f.scene));REQUIRE(loaded);
        auto captured=Scene::Prefab::capture(f.scene,f.root,error);REQUIRE(captured);
        auto prefab=Scene::PrefabSerializer::deserialize(Scene::PrefabSerializer::serialize(*captured),error);REQUIRE(prefab);
        Scene::Scene isolated;auto copy=prefab->instantiateSpatial(isolated,{20,0,6},error);REQUIRE(copy);
        Physics::ScenePhysics original(*loaded.scene),other(isolated);REQUIRE(original.start(error));REQUIRE(other.start(error));
        REQUIRE(original.step(dt,error));REQUIRE(other.step(dt,error));CHECK(original.session()!=other.session());
        CHECK(loaded.scene->getComponent<Scene::TransformComponent>(f.root).translation.z==6);
        CHECK(isolated.getComponent<Scene::TransformComponent>(*copy).translation.z==6);
        original.stop();CHECK(other.running());
    }
}
