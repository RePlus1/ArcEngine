// Included by ScenePhysicsLifecycleTests: reuse the existing target and D-drive fixtures.
TEST_CASE("IMP09 rotation uses XYZ degrees and keeps full-turn editor values stable", "[imp09][collider-properties]")
{
    Scene::Collider3DComponent collider;CHECK(Scene::colliderLocalRotation(collider)==glm::quat(1,0,0,0));
    collider.rotation={90,90,0};
    CHECK(glm::length(Scene::colliderLocalRotation(collider)*glm::vec3(0,1,0)-glm::vec3(1,0,0))<1e-5F);
    collider.rotation={0,0,90};
    CHECK(glm::length(Scene::colliderLocalRotation(collider)*glm::vec3(1,0,0)-glm::vec3(0,1,0))<1e-5F);
    collider.rotation={360000,-720000,1080000};const auto original=collider.rotation;
    CHECK(Scene::colliderLocalRotation(collider)==glm::quat(1,0,0,0));CHECK(collider.rotation==original);
}

TEST_CASE("IMP09 rotation migrates validates persists scene Prefab and reflection undo", "[imp09][collider-properties][serialization]")
{
    const auto* descriptor=Scene::ComponentRegistry::builtin("Collider3D");REQUIRE(descriptor);CHECK(descriptor->version==4);
    const auto* field=descriptor->findField("rotation");REQUIRE(field);CHECK(std::get<glm::vec3>(field->defaultValue)==glm::vec3(0));
    Scene::Collider3DComponent collider;collider.offset={1,2,3};collider.rotation={23,35,-47};
    Scene::Collider3DComponent restored;REQUIRE(descriptor->deserialize(&restored,descriptor->serialize(&collider)));CHECK(restored==collider);
    for(int version:{1,2,3,4}) {
        auto data=nlohmann::json::parse(descriptor->serialize(&collider));data["version"]=version;data.erase("rotation");
        restored.rotation={9,8,7};REQUIRE(descriptor->deserialize(&restored,data.dump()));CHECK(restored.rotation==glm::vec3(0));
    }
    for(float invalid:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity()}) {
        const auto before=collider;CHECK_FALSE(field->write(&collider,glm::vec3(invalid,0,0)));CHECK(collider==before);
        auto candidate=collider;candidate.rotation.z=invalid;CHECK_FALSE(Scene::validCollider3D(candidate));
    }
    for(const auto& invalid:std::vector<nlohmann::json>{nlohmann::json::array({1,2}),nlohmann::json::array({true,0,0}),nlohmann::json::array({"90",0,0}),nullptr}) {
        auto data=nlohmann::json::parse(descriptor->serialize(&collider));data["rotation"]=invalid;
        const auto before=collider;CHECK_FALSE(descriptor->deserialize(&collider,data.dump()));CHECK(collider==before);
    }
    auto future=nlohmann::json::parse(descriptor->serialize(&collider));future["version"]=5;
    CHECK_FALSE(descriptor->deserialize(&collider,future.dump()));
    Editor::EditorServices editor;auto& scene=editor.editScene();const auto entity=scene.createEntity("Rotated collider");
    scene.addComponent<Scene::Collider3DComponent>(entity)=collider;
    const auto before=Scene::SceneSerializer::serialize(scene);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(entity,"Collider3D","rotation",glm::vec3(0,0,90))));
    CHECK(scene.getComponent<Scene::TransformComponent>(entity).rotation==glm::quat(1,0,0,0));
    REQUIRE(editor.undo());CHECK(Scene::SceneSerializer::serialize(scene)==before);REQUIRE(editor.redo());
    const auto root=std::filesystem::temp_directory_path()/("imp09-persistence-"+Core::Uuid::generate().toString());
    std::filesystem::create_directories(root);std::string error;
    REQUIRE(editor.saveSceneAs(root/"Collider.arcscene",&error));Editor::EditorServices reopened;
    REQUIRE(reopened.openScene(root/"Collider.arcscene",&error));
    CHECK(reopened.editScene().getComponent<Scene::Collider3DComponent>(entity).rotation==glm::vec3(0,0,90));
    const auto prefab=Scene::Prefab::capture(scene,entity,error);REQUIRE(prefab);
    REQUIRE(Scene::PrefabSerializer::save(*prefab,root/"Collider.arcprefab",error));
    const auto loaded=Scene::PrefabSerializer::load(root/"Collider.arcprefab",error);REQUIRE(loaded);
    Scene::Scene target;const auto instance=loaded->instantiateSpatial(target,{5,0,0},error);REQUIRE(instance);
    CHECK(target.getComponent<Scene::Collider3DComponent>(*instance)==scene.getComponent<Scene::Collider3DComponent>(entity));
}

TEST_CASE("IMP09 all shapes compose collider rotation with offset and compound ancestor poses", "[imp09][compound-collision]")
{
    for(bool owned:{false,true})for(int shape=0;shape<5;++shape) {
        CAPTURE(owned,shape);auto mesh=meshFloor();Scene::Collider3DComponent geometry;geometry.shape=shape;geometry.size={2,4,6};
        geometry.radius=.5F;geometry.halfHeight=1;
        if(shape==3){geometry.points=hullPoints();for(auto& p:geometry.points)p=p*glm::vec3(2,4,6)+glm::vec3(.25F,.5F,-.75F);}
        if(shape==4)geometry.meshAsset=mesh->id;
        Scene::Scene source;const auto sourceEntity=source.createEntity();source.addComponent<Scene::Collider3DComponent>(sourceEntity)=geometry;
        Physics::PhysicsWorld3D reference(source,{0,-9.81F,0},meshSource(mesh));std::string error;REQUIRE(reference.prepare(error));
        const auto originalLines=reference.debugLines();REQUIRE_FALSE(originalLines.empty());
        glm::vec3 localLow(std::numeric_limits<float>::max()),localHigh(-std::numeric_limits<float>::max());
        for(const auto& line:originalLines)for(auto p:{line.from,line.to}){localLow=glm::min(localLow,p);localHigh=glm::max(localHigh,p);}
        const auto localCentre=(localLow+localHigh)*.5F;
        Scene::Scene scene;const auto root=scene.createEntity("Root"),group=scene.createEntity("Group"),leaf=scene.createEntity("Rotated collider");
        scene.getComponent<Scene::TransformComponent>(root).translation={10,4,-3};scene.getComponent<Scene::TransformComponent>(root).scale={2,2,2};
        scene.getComponent<Scene::TransformComponent>(root).rotation=glm::angleAxis(.4F,glm::vec3(0,1,0));
        REQUIRE(scene.setParent(group,root));REQUIRE(scene.setParent(leaf,group));
        auto& groupTransform=scene.getComponent<Scene::TransformComponent>(group);groupTransform.translation={1,0,0};groupTransform.scale={.5F,.5F,.5F};groupTransform.setRotation2D(.35F);
        auto& leafTransform=scene.getComponent<Scene::TransformComponent>(leaf);leafTransform.translation={0,1,0};leafTransform.scale={1.5F,1.5F,1.5F};const auto originalTransform=leafTransform;
        if(owned)scene.addComponent<Scene::RigidBody3DComponent>(root).bodyType=0;
        geometry.offset={2,3,1};geometry.rotation={20,-35,65};scene.addComponent<Scene::Collider3DComponent>(leaf)=geometry;
        Physics::ScenePhysics physics(scene,meshSource(mesh));REQUIRE(physics.start(error));
        const auto verify=[&]() {
            const auto& collider=scene.getComponent<Scene::Collider3DComponent>(leaf);const auto q=Scene::colliderLocalRotation(collider);const auto world=scene.worldTransform(leaf);
            const auto transform=[&](glm::vec3 p){return glm::vec3(world*glm::vec4(collider.offset+q*p,1));};
            const auto centre=transform(localCentre),normal=glm::normalize(glm::mat3(world)*(q*glm::vec3(0,1,0)));
            const auto hits=physics.raycast(Backend::Jolt,centre+normal*30.0F,-normal*60.0F);REQUIRE(hits.size()==1);
            CHECK(hits.front().collider==leaf.id);CHECK(hits.front().entity==(owned?root.id:leaf.id));
            glm::vec3 expectedLow(std::numeric_limits<float>::max()),expectedHigh(-std::numeric_limits<float>::max()),actualLow=expectedLow,actualHigh=expectedHigh;
            for(const auto& line:originalLines)for(auto p:{line.from,line.to}){const auto v=transform(p);expectedLow=glm::min(expectedLow,v);expectedHigh=glm::max(expectedHigh,v);}
            const auto lines=physics.debugLines();REQUIRE_FALSE(lines.empty());
            for(const auto& line:lines)for(auto p:{line.from,line.to}){actualLow=glm::min(actualLow,p);actualHigh=glm::max(actualHigh,p);}
            CHECK(glm::length(actualLow-expectedLow)<.015F);CHECK(glm::length(actualHigh-expectedHigh)<.015F);
        };
        verify();REQUIRE(physics.defer([&](Scene::Scene& candidate,std::string&){candidate.getComponent<Scene::Collider3DComponent>(leaf).rotation={70,10,-25};return true;}));
        REQUIRE(physics.step(dt,error));verify();
        const auto after=scene.getComponent<Scene::TransformComponent>(leaf);CHECK(after.translation==originalTransform.translation);CHECK(after.rotation==originalTransform.rotation);CHECK(after.scale==originalTransform.scale);
        CHECK(scene.getComponent<Scene::Collider3DComponent>(leaf).offset==geometry.offset);
    }
}

TEST_CASE("IMP09 horizontal capsule has horizontal hits and dynamic floor contact without child entities", "[imp09][physics23]")
{
    Scene::Scene scene;const auto entity=box3D(scene,{0,3,0});auto& collider=scene.getComponent<Scene::Collider3DComponent>(entity);
    collider.shape=2;collider.radius=.25F;collider.halfHeight=1.5F;collider.offset={0,1,0};collider.rotation={0,0,90};
    scene.getComponent<Scene::RigidBody3DComponent>(entity).fixedRotation=true;
    const auto floor=box3D(scene,{0,-.5F,0},false);scene.getComponent<Scene::Collider3DComponent>(floor).size={20,1,20};
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));
    const auto hits=physics.raycast(Backend::Jolt,{1.2F,8,0},{0,-5,0});REQUIRE(hits.size()==1);CHECK(hits.front().collider==entity.id);
    CHECK(std::abs(hits.front().position.y-4.25F)<.02F);
    for(int frame=0;frame<180;++frame)REQUIRE(physics.step(dt,error));
    CHECK(std::abs(scene.getComponent<Scene::TransformComponent>(entity).translation.y+.75F)<.05F);
    CHECK(scene.entityCount()==2);
}

TEST_CASE("IMP09 conversion rejects independent rotation loss while Jolt constraints preserve it", "[imp09][physics45]")
{
    Editor::EditorServices editor;auto& scene=editor.editScene();const auto entity=box3D(scene);
    auto& collider=scene.getComponent<Scene::Collider3DComponent>(entity);collider.rotation={0,0,45};collider.offset={2,3,0};
    const auto before=Scene::SceneSerializer::serialize(scene);
    const auto preview=Editor::previewPhysicsConversion(editor,{entity},Editor::PhysicsBodyMode::Box2D);CHECK_FALSE(preview.supported);CHECK(preview.description.find("rotation")!=std::string::npos);
    CHECK_FALSE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{entity},Editor::PhysicsBodyMode::Box2D)));
    CHECK(Scene::SceneSerializer::serialize(scene)==before);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{entity},Editor::PhysicsBodyMode::JoltPlanar)));
    CHECK(scene.getComponent<Scene::Collider3DComponent>(entity).rotation==glm::vec3(0,0,45));
    REQUIRE(editor.undo());CHECK(Scene::SceneSerializer::serialize(scene)==before);
    scene.getComponent<Scene::Collider3DComponent>(entity).rotation={360,0,0};
    REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{entity},Editor::PhysicsBodyMode::Box2D)));
    CHECK(scene.getComponent<Scene::BoxCollider2DComponent>(entity).offset==glm::vec2(2,3));
    REQUIRE(editor.undo());CHECK(scene.getComponent<Scene::Collider3DComponent>(entity).rotation==glm::vec3(360,0,0));
}
