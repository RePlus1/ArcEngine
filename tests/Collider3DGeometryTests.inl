// Shared lifecycle translation unit keeps verification in the existing build graph.
#include <Arc/Scene/ComponentRegistry.h>
#include <Arc/Editor/SceneCommands.h>
#include <nlohmann/json.hpp>

TEST_CASE("IMP02 collider offsets roundtrip migrate validate and undo through reflection", "[imp02][collider-properties]")
{
    using namespace Arc;const auto* descriptor=Scene::ComponentRegistry::builtin("Collider3D");REQUIRE(descriptor);
    const auto* field=descriptor->findField("offset");REQUIRE(field);
    Scene::Collider3DComponent collider;collider.offset={1,2,-3};
    Scene::Collider3DComponent restored;REQUIRE(descriptor->deserialize(&restored,descriptor->serialize(&collider)));
    CHECK(restored==collider);
    for(int version:{1,2,3}) {
        auto data=nlohmann::json::parse(descriptor->serialize(&collider));data["version"]=version;data.erase("offset");
        restored.offset={9,9,9};REQUIRE(descriptor->deserialize(&restored,data.dump()));CHECK(restored.offset==glm::vec3(0));
    }
    for(auto invalid:{glm::vec3(std::numeric_limits<float>::quiet_NaN()),glm::vec3(std::numeric_limits<float>::infinity()),glm::vec3(10001)}) {
        const auto before=collider;CHECK_FALSE(field->write(&collider,invalid));CHECK(collider==before);
    }
    auto malformed=nlohmann::json::parse(descriptor->serialize(&collider));malformed["offset"]={1,2};
    CHECK_FALSE(descriptor->deserialize(&collider,malformed.dump()));
    Editor::EditorServices editor;const auto entity=editor.editScene().createEntity("Offset collider");
    editor.editScene().addComponent<Scene::Collider3DComponent>(entity);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(entity,"Collider3D","offset",glm::vec3(0,1.5F,0))));
    auto loaded=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(editor.editScene()));REQUIRE(loaded);
    CHECK(loaded.scene->getComponent<Scene::Collider3DComponent>(entity).offset==glm::vec3(0,1.5F,0));
    REQUIRE(editor.undo());CHECK(editor.editScene().getComponent<Scene::Collider3DComponent>(entity).offset==glm::vec3(0));
    REQUIRE(editor.redo());CHECK(editor.editScene().getComponent<Scene::Collider3DComponent>(entity).offset==glm::vec3(0,1.5F,0));
}

TEST_CASE("IMP02 all Jolt shapes apply local offsets through scaled rotated compound ancestors", "[imp02][compound-collision]")
{
    using namespace Arc;
    for(bool owned:{false,true})for(int shape=0;shape<5;++shape) {
        CAPTURE(owned,shape);Scene::Scene scene;const auto root=scene.createEntity("Root"),group=scene.createEntity("Group"),leaf=scene.createEntity("Collider");
        auto& rootTransform=scene.getComponent<Scene::TransformComponent>(root);rootTransform.translation={10,4,-3};rootTransform.scale={2,2,2};
        rootTransform.rotation=glm::angleAxis(.4F,glm::vec3(0,1,0));
        auto& groupTransform=scene.getComponent<Scene::TransformComponent>(group);groupTransform.translation={1,0,0};groupTransform.scale={.5F,.5F,.5F};groupTransform.setRotation2D(.35F);
        REQUIRE(scene.setParent(group,root));REQUIRE(scene.setParent(leaf,group));
        auto& transform=scene.getComponent<Scene::TransformComponent>(leaf);transform.translation={0,1,0};transform.scale={1.5F,1.5F,1.5F};const auto original=transform;
        if(owned)scene.addComponent<Scene::RigidBody3DComponent>(root).bodyType=0;
        auto& collider=scene.addComponent<Scene::Collider3DComponent>(leaf);collider.shape=shape;collider.offset={2,3,1};
        auto mesh=meshFloor();if(shape==3)collider.points=hullPoints();if(shape==4)collider.meshAsset=mesh->id;
        Physics::ScenePhysics physics(scene,meshSource(mesh));std::string error;REQUIRE(physics.start(error));
        const auto verify=[&]() {
            const auto centre=glm::vec3(scene.worldTransform(leaf)*glm::vec4(scene.getComponent<Scene::Collider3DComponent>(leaf).offset,1));
            const auto hits=physics.raycast(Backend::Jolt,centre+glm::vec3(0,10,0),{0,-20,0});REQUIRE(hits.size()==1);
            CHECK(hits.front().collider==leaf.id);CHECK(hits.front().entity==(owned?root.id:leaf.id));
            glm::vec3 low(std::numeric_limits<float>::max()),high(-std::numeric_limits<float>::max());
            const auto lines=physics.debugLines();REQUIRE_FALSE(lines.empty());
            for(const auto& line:lines)for(auto p:{line.from,line.to}){low=glm::min(low,p);high=glm::max(high,p);}
            CHECK(glm::length((low+high)*.5F-centre)<.015F);
        };
        verify();
        REQUIRE(physics.defer([&](Scene::Scene& candidate,std::string&){candidate.getComponent<Scene::Collider3DComponent>(leaf).offset={-3,1,2};return true;}));
        REQUIRE(physics.step(dt,error));verify();
        const auto after=scene.getComponent<Scene::TransformComponent>(leaf);CHECK(after.translation==original.translation);CHECK(after.rotation==original.rotation);CHECK(after.scale==original.scale);
    }
}

TEST_CASE("IMP02 foot-origin capsule settles on the floor without a child entity", "[imp02][physics23]")
{
    using namespace Arc;Scene::Scene scene;const auto character=box3D(scene,{0,3,0});
    auto& collider=scene.getComponent<Scene::Collider3DComponent>(character);collider.shape=2;collider.radius=.5F;collider.halfHeight=1;collider.offset={0,1.5F,0};
    scene.getComponent<Scene::RigidBody3DComponent>(character).fixedRotation=true;
    const auto floor=box3D(scene,{0,-.5F,0},false);scene.getComponent<Scene::Collider3DComponent>(floor).size={20,1,20};
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));
    for(int frame=0;frame<180;++frame)REQUIRE(physics.step(dt,error));
    CHECK(std::abs(scene.getComponent<Scene::TransformComponent>(character).translation.y)<.05F);
    CHECK(scene.entityCount()==2);
}

TEST_CASE("IMP02 backend conversion preserves XY offsets and rejects Z offset loss", "[imp02][physics45]")
{
    using namespace Arc;Editor::EditorServices editor;auto& scene=editor.editScene();const auto entity=box2D(scene,{},false);
    scene.getComponent<Scene::BoxCollider2DComponent>(entity).offset={2,-3};const auto before=Scene::SceneSerializer::serialize(scene);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{entity},Editor::PhysicsBodyMode::Jolt3D)));
    CHECK(scene.getComponent<Scene::Collider3DComponent>(entity).offset==glm::vec3(2,-3,0));
    REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector{entity},Editor::PhysicsBodyMode::Box2D)));
    CHECK(Scene::SceneSerializer::serialize(scene)==before);
    REQUIRE(editor.undo());scene.getComponent<Scene::Collider3DComponent>(entity).offset.z=1;
    const auto invalid=Scene::SceneSerializer::serialize(scene);
    CHECK_FALSE(Editor::previewPhysicsConversion(editor,{entity},Editor::PhysicsBodyMode::Box2D).supported);
    CHECK(Scene::SceneSerializer::serialize(scene)==invalid);
}

TEST_CASE("Non-box collision geometry ignores dormant box size during scaled preflight", "[collider-properties]")
{
    for(int shape=1;shape<=4;++shape) {
        INFO("shape="<<shape);Scene::Scene scene;const auto entity=scene.createEntity("Geometry source");
        scene.getComponent<Scene::TransformComponent>(entity).scale={2,2,2};
        auto& c=scene.addComponent<Scene::Collider3DComponent>(entity);c.shape=shape;if(shape==3)c.points=hullPoints();
        auto mesh=meshFloor();if(shape==4)c.meshAsset=mesh->id;
        Physics::ScenePhysics physics(scene,meshSource(mesh));std::string error;REQUIRE(physics.start(error));
        auto before=physics.raycast(Backend::Jolt,{0,5,0},{0,-10,0});REQUIRE(before.size()==1);
        REQUIRE(physics.defer([&](Scene::Scene& candidate,std::string&){candidate.getComponent<Scene::Collider3DComponent>(entity).size={10000,10000,10000};return true;}));
        REQUIRE(physics.step(dt,error));auto after=physics.raycast(Backend::Jolt,{0,5,0},{0,-10,0});REQUIRE(after.size()==1);
        CHECK(std::abs(before.front().fraction-after.front().fraction)<1e-6F);
        CHECK(glm::length(before.front().position-after.front().position)<1e-6F);
        auto reopened=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));REQUIRE(reopened);
        CHECK(Physics::ScenePhysics::preflight(*reopened.scene,error,meshSource(mesh)));
    }
    Scene::Scene scene;const auto entity=scene.createEntity("Small transformed hull");
    scene.getComponent<Scene::TransformComponent>(entity).scale={.001F,.001F,.001F};
    auto& c=scene.addComponent<Scene::Collider3DComponent>(entity);c.shape=3;c.points=hullPoints();for(auto& p:c.points)p*=20;
    std::string error;CHECK(Physics::ScenePhysics::preflight(scene,error));
}

TEST_CASE("Active collision dimensions and dormant data validity remain guarded", "[collider-properties]")
{
    for(int shape=0;shape<5;++shape) {
        Scene::Scene scene;const auto entity=scene.createEntity("Invalid active geometry");
        scene.getComponent<Scene::TransformComponent>(entity).scale={2,2,2};
        auto& c=scene.addComponent<Scene::Collider3DComponent>(entity);c.shape=shape;
        auto mesh=meshFloor();
        if(shape==0)c.size={10000,10000,10000};
        if(shape==1)c.radius=4999;
        if(shape==2)c.halfHeight=4999;
        if(shape==3){c.points=hullPoints();for(auto& p:c.points)p*=12000;}
        if(shape==4){c.meshAsset=mesh->id;for(auto& p:mesh->vertices)p*=60000;}
        std::string error;CHECK_FALSE(Physics::ScenePhysics::preflight(scene,error,meshSource(mesh)));CHECK_FALSE(error.empty());
    }
    Scene::Collider3DComponent invalid;invalid.shape=3;invalid.points=hullPoints();invalid.size.x=std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(Scene::validCollider3D(invalid)); // Hidden fields remain safe persisted data.
}
