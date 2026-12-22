TEST_CASE("Compound hierarchy exports and simulates both worlds without editor dependencies", "[compound-collision][export]")
{
    ExportFixture f;std::string error;Scene::Scene scene("Compound sample");
    std::vector<Scene::Entity> roots,children;
    for(bool jolt:{false,true}) {
        const float x=jolt?5.0F:-5.0F;
        const auto root=scene.createEntity(jolt?"Jolt body":"Box2D body"),group=scene.createEntity("Model group");
        scene.getComponent<Scene::TransformComponent>(root).translation={x,4,0};REQUIRE(scene.setParent(group,root));roots.push_back(root);
        if(jolt){auto& b=scene.addComponent<Scene::RigidBody3DComponent>(root);b.fixedRotation=true;b.planar=true;b.planeDepth=0;}
        else {auto& b=scene.addComponent<Scene::RigidBody2DComponent>(root);b.fixedRotation=true;b.gravityScale=1;}
        for(float offset:{-1.0F,1.0F}) {
            const auto child=scene.createEntity("Child collider");REQUIRE(scene.setParent(child,group));
            scene.getComponent<Scene::TransformComponent>(child).translation.x=offset;children.push_back(child);
            if(jolt)scene.addComponent<Scene::Collider3DComponent>(child);
            else {scene.addComponent<Scene::BoxCollider2DComponent>(child);scene.addComponent<Scene::SpriteComponent>(child);}
        }
        const auto floorGroup=scene.createEntity("Static floor group");scene.getComponent<Scene::TransformComponent>(floorGroup).translation={x,-1,0};
        const auto floor=scene.createEntity("Unowned static floor collider");REQUIRE(scene.setParent(floor,floorGroup));
        if(jolt)scene.addComponent<Scene::Collider3DComponent>(floor).size={8,1,8};
        else scene.addComponent<Scene::BoxCollider2DComponent>(floor).size={8,1};
    }
    const auto camera=scene.createEntity("Camera");scene.addComponent<Scene::CameraComponent>(camera).primary=true;
    std::vector<Scene::Entity> emptyBodies;
    for(bool jolt:{false,true}) {
        const auto empty=scene.createEntity("Body without collision");emptyBodies.push_back(empty);
        scene.getComponent<Scene::TransformComponent>(empty).translation={jolt?15.0F:-15.0F,4,0};
        if(jolt){auto& b=scene.addComponent<Scene::RigidBody3DComponent>(empty);b.planar=true;b.planeDepth=0;}
        else scene.addComponent<Scene::RigidBody2DComponent>(empty).gravityScale=1;
    }
    Assets::AssetRegistry registry;const auto path=f.project.context()->scenesPath()/"Compound.arcscene";
    std::filesystem::create_directories(path.parent_path());REQUIRE(Scene::SceneSerializer::save(scene,path,&error));
    REQUIRE(Assets::AssetScanner(f.project.context()->assetsPath(),registry).scan().succeeded());
    const auto startup=registry.find(std::filesystem::path("Scenes/Compound.arcscene"))->id;
    auto options=f.options();options.startupScene=startup;const auto output=f.root/"CompoundGame";Export::WindowsExportPlan plan;
    REQUIRE(Export::planWindowsExport(*f.project.context(),options,output,plan,error));
    REQUIRE(Export::writeWindowsExport(plan,error));REQUIRE(Export::validateWindowsPackage(output,error));
    auto loaded=Scene::SceneSerializer::load(output/"project/Assets/Scenes/Compound.arcscene");REQUIRE(loaded);
    Physics::ScenePhysics physics(*loaded.scene);REQUIRE(physics.start(error));
    CHECK(physics.bodyCount(Scene::PhysicsBackend::Box2D)==3);CHECK(physics.bodyCount(Scene::PhysicsBackend::Jolt)==3);
    bool boxContact=false,joltContact=false;
    for(int i=0;i<180;++i){REQUIRE(physics.step(1.0/60,error));
        CHECK(loaded.scene->getComponent<Scene::TransformComponent>(roots[1]).translation.z==0);
        CHECK(loaded.scene->getComponent<Scene::TransformComponent>(emptyBodies[1]).translation.z==0);
        for(const auto& event:physics.events())if(event.began){
        CHECK(event.firstCollider.isValid());CHECK(event.secondCollider.isValid());
        boxContact|=event.backend==Scene::PhysicsBackend::Box2D;joltContact|=event.backend==Scene::PhysicsBackend::Jolt;
    }}
    CHECK(boxContact);CHECK(joltContact);
    for(auto root:roots)CHECK(std::abs(loaded.scene->getComponent<Scene::TransformComponent>(root).translation.y)<.08F);
    for(auto child:children)CHECK(loaded.scene->getComponent<Scene::TransformComponent>(child).translation.y==0);
    for(auto empty:emptyBodies)CHECK(loaded.scene->getComponent<Scene::TransformComponent>(empty).translation.y<0);
    physics.stop();
    if(const char* receipt=std::getenv("ARC_COMPOUND_COLLISION_RECEIPT"))write(std::filesystem::path(receipt),
        Json{{"project",f.project.context()->projectFile().generic_string()},{"startupScene",startup.toString()},
            {"sourceScene",path.generic_string()},{"exportedSimulationSteps",180},{"boxContact",boxContact},{"joltContact",joltContact}}.dump(2));
}
