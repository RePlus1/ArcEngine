#include <Arc/Physics/PhysicsAttachment.h>
#include <Arc/Project/ProjectSaveStore.h>

namespace {
struct CompoundFixture {
    Scene::Scene scene;
    Scene::Entity root,group,left,right;
    bool spatial;
    explicit CompoundFixture(bool jolt):spatial(jolt) {
        root=scene.createEntity("Body");group=scene.createEntity("Model group");
        left=scene.createEntity("Left collision");right=scene.createEntity("Right collision");
        REQUIRE(scene.setParent(group,root));REQUIRE(scene.setParent(left,group));REQUIRE(scene.setParent(right,group));
        scene.getComponent<Scene::TransformComponent>(left).translation={-2,0,0};
        scene.getComponent<Scene::TransformComponent>(right).translation={2,0,0};
        if(jolt) {
            scene.addComponent<Scene::RigidBody3DComponent>(root).bodyType=0;
            scene.addComponent<Scene::Collider3DComponent>(left);
            scene.addComponent<Scene::Collider3DComponent>(right);
        }else {
            scene.addComponent<Scene::RigidBody2DComponent>(root).bodyType=0;
            scene.addComponent<Scene::BoxCollider2DComponent>(left);
            scene.addComponent<Scene::BoxCollider2DComponent>(right);
        }
    }
    Backend backend()const{return spatial?Backend::Jolt:Backend::Box2D;}
};
}

TEST_CASE("Compound hierarchy resolves child queries and previews in both worlds", "[compound-collision]") {
    for(bool jolt:{false,true}) {
        INFO("Jolt="<<jolt);CompoundFixture f(jolt);std::string error;
        f.scene.getComponent<Scene::TransformComponent>(f.root).translation={10,3,0};
        f.scene.getComponent<Scene::TransformComponent>(f.root).scale={2,2,2};
        auto& group=f.scene.getComponent<Scene::TransformComponent>(f.group);group.setRotation2D(glm::radians(90.0F));
        group.scale={0.5F,0.5F,0.5F};
        auto attachment=Physics::resolveColliderAttachment(f.scene,f.right,f.backend(),error);
        REQUIRE(attachment);CHECK(attachment->body==f.root);
        Physics::ScenePhysics physics(f.scene);REQUIRE(physics.start(error));CHECK(physics.bodyCount(f.backend())==1);
        auto hits=physics.raycastFor(f.root,{10,8,0},{0,-12,0});
        REQUIRE(hits.size()==2);CHECK(hits[0].entity==f.root.id);CHECK(hits[0].collider==f.right.id);
        CHECK(hits[1].collider==f.left.id);CHECK(hits[0].session==physics.session());
        CHECK(std::abs(hits[0].position.y-5.5F)<0.02F);
        auto overlaps=physics.overlapPoint(f.backend(),{10,5,0});REQUIRE(overlaps.size()==1);CHECK(overlaps.front().collider==f.right.id);
        Physics::QueryFilter filter;filter.ignore=f.right.id;
        hits=physics.raycast(f.backend(),{10,8,0},{0,-12,0},filter);REQUIRE(hits.size()==1);CHECK(hits[0].collider==f.left.id);
        filter.ignore=f.root.id;CHECK(physics.raycast(f.backend(),{10,8,0},{0,-12,0},filter).empty());
        CHECK_FALSE(physics.debugLines().empty());physics.stop();
        if(jolt){Physics::PhysicsWorld3D preview(f.scene);REQUIRE(preview.prepare(error));CHECK_FALSE(preview.debugLines().empty());CHECK(preview.bodyCount()==0);}
    }
}

TEST_CASE("Compound moving bodies carry children and identify contacting leaves", "[compound-collision]") {
    for(bool jolt:{false,true}) {
        INFO("Jolt="<<jolt);CompoundFixture f(jolt);std::string error;
        f.scene.getComponent<Scene::TransformComponent>(f.root).translation={0,4,0};
        const auto before=f.scene.getComponent<Scene::TransformComponent>(f.left).translation;
        const auto floor=jolt?box3D(f.scene,{0,-1,0},false):box2D(f.scene,{0,-1,0},false);
        if(jolt){auto& b=f.scene.getComponent<Scene::RigidBody3DComponent>(f.root);b.bodyType=2;b.fixedRotation=true;
            f.scene.getComponent<Scene::Collider3DComponent>(floor).size={12,1,12};}
        else {auto& b=f.scene.getComponent<Scene::RigidBody2DComponent>(f.root);b.bodyType=2;b.fixedRotation=true;b.gravityScale=1;
            f.scene.getComponent<Scene::BoxCollider2DComponent>(floor).size={12,1};}
        Physics::ScenePhysics physics(f.scene);REQUIRE(physics.start(error));
        bool left=false,right=false;
        for(int i=0;i<180;++i){REQUIRE(physics.step(dt,error));for(const auto& e:physics.events())if(e.began){
            const auto child=e.first.id==f.root.id?e.firstCollider:e.secondCollider;
            if(e.first.id==f.root.id||e.second.id==f.root.id){left|=child==f.left.id;right|=child==f.right.id;}
        }}
        CHECK(left);CHECK(right);CHECK(std::abs(f.scene.getComponent<Scene::TransformComponent>(f.root).translation.y)<0.08F);
        CHECK(f.scene.getComponent<Scene::TransformComponent>(f.left).translation==before);
        CHECK(physics.bodyCount(f.backend())==2);physics.stop();
    }
    CHECK(Physics::PhysicsWorld3D::activeResources().worlds==0);CHECK(Physics::PhysicsWorld3D::activeResources().workers==0);
}

TEST_CASE("Compound safe-boundary edits reparent remove and reject invalid candidates", "[compound-collision]") {
    for(bool jolt:{false,true}) {
        CompoundFixture f(jolt);std::string error;
        const auto second=f.scene.createEntity("Second body");
        f.scene.getComponent<Scene::TransformComponent>(second).translation={10,0,0};
        if(jolt){f.scene.addComponent<Scene::RigidBody3DComponent>(second).bodyType=0;f.scene.addComponent<Scene::Collider3DComponent>(second);}
        else {f.scene.addComponent<Scene::RigidBody2DComponent>(second).bodyType=0;f.scene.addComponent<Scene::BoxCollider2DComponent>(second);}
        Physics::ScenePhysics physics(f.scene);REQUIRE(physics.start(error));
        REQUIRE(physics.defer([&](Scene::Scene& scene,std::string&){return scene.setParent(f.right,second);}));
        REQUIRE(physics.step(dt,error));auto hits=physics.raycast(f.backend(),{12,3,0},{0,-6,0});
        REQUIRE(hits.size()==1);CHECK(hits[0].entity==second.id);CHECK(hits[0].collider==f.right.id);
        REQUIRE(physics.defer([&](Scene::Scene& scene,std::string&){scene.getComponent<Scene::TransformComponent>(f.group).scale={0,1,1};return true;}));
        CHECK_FALSE(physics.step(dt,error));CHECK_FALSE(error.empty());
        hits=physics.raycast(f.backend(),{12,3,0},{0,-6,0});REQUIRE(hits.size()==1);CHECK(hits[0].collider==f.right.id);
        CHECK(f.scene.getComponent<Scene::TransformComponent>(f.group).scale==glm::vec3(1));
        REQUIRE(physics.defer([&](Scene::Scene& scene,std::string&){return scene.destroyEntity(f.right);}));
        REQUIRE(physics.step(dt,error));CHECK(physics.raycast(f.backend(),{12,3,0},{0,-6,0}).empty());
        physics.stop();
    }
}

TEST_CASE("Compound contract rejects physics boundaries and unsupported combinations", "[compound-collision]") {
    for(bool jolt:{false,true}) {
        for(int invalid=0;invalid<5;++invalid){
            INFO("Jolt="<<jolt<<" invalid="<<invalid);CompoundFixture f(jolt);std::string error;
            if(invalid==0) {if(jolt)f.scene.addComponent<Scene::RigidBody3DComponent>(f.group);else f.scene.addComponent<Scene::RigidBody2DComponent>(f.group);}
            if(invalid==1) {if(jolt)f.scene.addComponent<Scene::RigidBody2DComponent>(f.group);else f.scene.addComponent<Scene::RigidBody3DComponent>(f.group);}
            if(invalid==2) f.scene.getComponent<Scene::TransformComponent>(f.group).parent=f.left.id;
            if(invalid==3) f.scene.getComponent<Scene::TransformComponent>(f.group).scale={0,0,0};
            if(invalid==4) {if(jolt)f.scene.getComponent<Scene::Collider3DComponent>(f.left).trigger=true;
                else f.scene.getComponent<Scene::TransformComponent>(f.group).rotation=glm::angleAxis(.5F,glm::vec3(1,0,0));}
            CHECK_FALSE(Physics::ScenePhysics::preflight(f.scene,error));CHECK_FALSE(error.empty());
        }
    }
    CompoundFixture f(true);std::string error;
    f.scene.getComponent<Scene::RigidBody3DComponent>(f.root).bodyType=2;
    auto& c=f.scene.getComponent<Scene::Collider3DComponent>(f.left);c.shape=4;c.meshAsset=Core::Uuid::generate();
    CHECK_FALSE(Physics::ScenePhysics::preflight(f.scene,error));CHECK(error.find("static")!=std::string::npos);
}

TEST_CASE("Compound Box2D preserves per-child filters sensors offsets and scaled hierarchy", "[compound-collision]") {
    CompoundFixture f(false);std::string error;
    auto& left=f.scene.getComponent<Scene::BoxCollider2DComponent>(f.left);left.trigger=true;left.category=2;left.offset={0,.25F};
    auto& right=f.scene.getComponent<Scene::BoxCollider2DComponent>(f.right);right.category=4;
    f.scene.getComponent<Scene::TransformComponent>(f.root).scale={2,1,1};
    f.scene.getComponent<Scene::TransformComponent>(f.group).setRotation2D(.2F);
    Physics::ScenePhysics physics(f.scene);REQUIRE(physics.start(error));
    Physics::QueryFilter filter;filter.mask=2;
    auto hits=physics.raycast(f.backend(),{-10,0,0},{20,0,0},filter);REQUIRE(hits.size()==1);CHECK(hits[0].collider==f.left.id);
    filter.includeSensors=false;CHECK(physics.raycast(f.backend(),{-10,0,0},{20,0,0},filter).empty());
    filter.mask=4;hits=physics.raycast(f.backend(),{-10,0,0},{20,0,0},filter);REQUIRE(hits.size()==1);CHECK(hits[0].collider==f.right.id);
}

TEST_CASE("Compound hierarchy roundtrips Prefab and supports command undo redo and project-free copies", "[compound-collision]") {
    for(bool jolt:{false,true}) {
        CompoundFixture f(jolt);std::string error;Editor::EditorServices editor(f.scene);
        REQUIRE(editor.executeCommand(std::make_unique<Editor::ReparentEntityCommand>(f.right,f.root)));
        REQUIRE(editor.undo());CHECK(editor.editScene().getComponent<Scene::TransformComponent>(f.right).parent==f.group.id);
        REQUIRE(editor.redo());CHECK(editor.editScene().getComponent<Scene::TransformComponent>(f.right).parent==f.root.id);
        auto prefab=Scene::Prefab::capture(editor.editScene(),f.root,error);REQUIRE(prefab);
        prefab=Scene::PrefabSerializer::deserialize(Scene::PrefabSerializer::serialize(*prefab),error);REQUIRE(prefab);
        auto text=Scene::SceneSerializer::serialize(editor.editScene());auto loaded=Scene::SceneSerializer::deserialize(text);REQUIRE(loaded);
        Scene::Scene other;auto instance=prefab->instantiateSpatial(other,{20,0,0},error);REQUIRE(instance);
        Physics::ScenePhysics original(editor.editScene()),reopened(*loaded.scene),isolated(other);
        REQUIRE(original.start(error));REQUIRE(reopened.start(error));REQUIRE(isolated.start(error));
        CHECK(original.bodyCount(f.backend())==1);CHECK(reopened.bodyCount(f.backend())==1);CHECK(isolated.bodyCount(f.backend())==1);
        CHECK(original.session()!=isolated.session());auto hits=isolated.raycast(f.backend(),{22,3,0},{0,-6,0});
        REQUIRE(hits.size()==1);CHECK(hits[0].entity==instance->id);CHECK(hits[0].collider!=f.right.id);
        original.stop();reopened.stop();CHECK(isolated.running());
    }
}

TEST_CASE("Compound edits rebuild geometry and emit independent leaf exits", "[compound-collision]") {
    for(bool jolt:{false,true}) {
        INFO("Jolt="<<jolt);CompoundFixture f(jolt);std::string error;
        const auto visitor=jolt?box3D(f.scene,{-2,0,0}):box2D(f.scene,{-2,0,0});
        if(jolt)f.scene.getComponent<Scene::RigidBody3DComponent>(visitor).gravityScale=0;
        Physics::ScenePhysics physics(f.scene);REQUIRE(physics.start(error));REQUIRE(physics.step(dt,error));
        bool began=false;for(const auto& e:physics.events())began|=e.began&&(e.firstCollider==f.left.id||e.secondCollider==f.left.id);
        CHECK(began);
        REQUIRE(physics.defer([&](Scene::Scene& scene,std::string&){
            scene.getComponent<Scene::TransformComponent>(f.left).translation.x=-6;
            if(jolt)scene.getComponent<Scene::Collider3DComponent>(f.right).size={2,2,2};
            else scene.getComponent<Scene::BoxCollider2DComponent>(f.right).size={2,2};return true;
        }));
        REQUIRE(physics.step(dt,error));bool ended=false;for(const auto& e:physics.events())ended|=!e.began&&(e.firstCollider==f.left.id||e.secondCollider==f.left.id);
        CHECK(ended);auto hits=physics.raycast(f.backend(),{2,4,0},{0,-8,0});REQUIRE(hits.size()==1);CHECK(hits[0].collider==f.right.id);
        CHECK(std::abs(hits[0].position.y-1)<0.02F);
        REQUIRE(physics.defer([&](Scene::Scene& scene,std::string&){
            const auto child=scene.createEntity("New collider");if(!scene.setParent(child,f.group))return false;
            scene.getComponent<Scene::TransformComponent>(child).translation.x=6;
            if(jolt)scene.addComponent<Scene::Collider3DComponent>(child);else scene.addComponent<Scene::BoxCollider2DComponent>(child);return true;
        }));
        REQUIRE(physics.step(dt,error));hits=physics.raycast(f.backend(),{6,4,0},{0,-8,0});REQUIRE(hits.size()==1);CHECK(hits[0].entity==f.root.id);
        CHECK(physics.bodyCount(f.backend())==2);
    }
}

TEST_CASE("Compound allows empty owners rejects excessive leaves and detects root backend conversion", "[compound-collision]") {
    for(bool jolt:{false,true}) {
        CompoundFixture f(jolt);std::string error;
        auto empty=f.scene;REQUIRE(empty.destroyEntity(f.left));REQUIRE(empty.destroyEntity(f.right));
        CHECK(Physics::ScenePhysics::preflight(empty,error));
        auto orphan=f.scene;
        if(jolt)REQUIRE(orphan.removeComponent<Scene::RigidBody3DComponent>(f.root));else REQUIRE(orphan.removeComponent<Scene::RigidBody2DComponent>(f.root));
        CHECK(Physics::ScenePhysics::preflight(orphan,error));
        auto oversized=f.scene;
        for(int i=0;i<255;++i){auto child=oversized.createEntity();REQUIRE(oversized.setParent(child,f.group));
            if(jolt)oversized.addComponent<Scene::Collider3DComponent>(child);else oversized.addComponent<Scene::BoxCollider2DComponent>(child);}
        CHECK_FALSE(Physics::ScenePhysics::preflight(oversized,error));CHECK(error.find("256")!=std::string::npos);
        Physics::ScenePhysics physics(f.scene);REQUIRE(physics.start(error));
        REQUIRE(physics.defer([&](Scene::Scene& scene,std::string&){
            if(!scene.destroyEntity(f.left)||!scene.destroyEntity(f.right))return false;
            if(jolt){if(!scene.removeComponent<Scene::RigidBody3DComponent>(f.root))return false;scene.addComponent<Scene::BoxCollider2DComponent>(f.root);}
            else {if(!scene.removeComponent<Scene::RigidBody2DComponent>(f.root))return false;scene.addComponent<Scene::Collider3DComponent>(f.root);}return true;
        }));
        CHECK_FALSE(physics.step(dt,error));CHECK(error.find("backend cannot change")!=std::string::npos);
        CHECK(physics.bodyCount(f.backend())==1);CHECK(f.scene.isAlive(f.left));
    }
}

TEST_CASE("Rigid bodies without colliders move without hits and accept later child attachment", "[compound-collision]") {
    for(bool jolt:{false,true})for(int type:{0,1,2}) {
        INFO("Jolt="<<jolt<<" type="<<type);Scene::Scene scene;const auto root=scene.createEntity("Empty body");std::string error;
        scene.getComponent<Scene::TransformComponent>(root).translation={0,4,0};
        if(jolt){auto& b=scene.addComponent<Scene::RigidBody3DComponent>(root);b.bodyType=type;b.linearVelocity={1,0,0};}
        else {auto& b=scene.addComponent<Scene::RigidBody2DComponent>(root);b.bodyType=type;b.linearVelocity={1,0};b.gravityScale=1;}
        const auto backend=jolt?Backend::Jolt:Backend::Box2D;
        Physics::ScenePhysics world(scene);REQUIRE(world.start(error));CHECK(world.bodyCount(backend)==1);
        CHECK(world.raycastFor(root,{0,6,0},{0,-8,0}).empty());CHECK(world.overlapPoint(backend,{0,4,0}).empty());CHECK(world.debugLines().empty());
        for(int i=0;i<30;++i){REQUIRE(world.step(dt,error));CHECK(world.events().empty());}
        const auto position=scene.getComponent<Scene::TransformComponent>(root).translation;
        if(type==0)CHECK(position==glm::vec3(0,4,0));else CHECK(position.x>0.4F);
        if(type==2)CHECK(position.y<3.0F);else CHECK(position.y==4);
        Scene::Entity child;
        REQUIRE(world.defer([&](Scene::Scene& candidate,std::string&){
            child=candidate.createEntity("Later collider");if(!candidate.setParent(child,root))return false;
            if(jolt)candidate.addComponent<Scene::Collider3DComponent>(child);else candidate.addComponent<Scene::BoxCollider2DComponent>(child);return true;
        }));
        REQUIRE(world.step(dt,error));const auto current=scene.getComponent<Scene::TransformComponent>(root).translation;
        auto hits=world.raycastFor(root,current+glm::vec3(0,3,0),{0,-6,0});REQUIRE(hits.size()==1);CHECK(hits[0].collider==child.id);CHECK(hits[0].entity==root.id);
        REQUIRE(world.defer([&](Scene::Scene& candidate,std::string&){return candidate.destroyEntity(child);}));
        REQUIRE(world.step(dt,error));CHECK(world.bodyCount(backend)==1);CHECK(world.debugLines().empty());CHECK(world.events().empty());
        const auto roundtrip=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));REQUIRE(roundtrip);
        Editor::EditorServices editor(*roundtrip.scene);REQUIRE(editor.enterPlayMode());REQUIRE(editor.stopPlayMode());
    }
}

TEST_CASE("Compound save compatibility detects ownership changes without rejecting visual regrouping", "[compound-collision]") {
    for(bool jolt:{false,true}) {
        CompoundFixture f(jolt);std::string error;Project::ProjectDefinition definition;definition.projectId=Core::Uuid::generate();definition.name="Compound saves";
        const auto directory=std::filesystem::temp_directory_path()/("compound-save-"+Core::Uuid::generate().toString());
        Project::ProjectContext project(definition,directory/"Game.arcproj");Project::ProjectSaveStore saves(project);
        const Project::SaveValues values{{"stage",std::int64_t(3)}};Project::SaveValues loaded;
        REQUIRE(saves.save("slot",values,error,Physics::ScenePhysics::saveContract(f.scene)));
        REQUIRE(f.scene.setParent(f.right,f.root));
        CHECK(saves.load("slot",loaded,error,Physics::ScenePhysics::saveContract(f.scene)));CHECK(loaded==values);
        REQUIRE(f.scene.setParent(f.right,{}));loaded={{"sentinel",true}};
        CHECK_FALSE(saves.load("slot",loaded,error,Physics::ScenePhysics::saveContract(f.scene)));
        CHECK((loaded==Project::SaveValues{{"sentinel",true}}));
    }
}

TEST_CASE("Collider commands never add rigid bodies at roots or under visual parents", "[compound-collision][collider-ownership]") {
    for(bool jolt:{false,true})for(bool parented:{false,true}) {
        Editor::EditorServices editor;auto& scene=editor.editScene();const auto entity=scene.createEntity("Static collider");
        if(parented){const auto parent=scene.createEntity("Visual parent");REQUIRE(scene.setParent(entity,parent));}
        const auto before=Scene::SceneSerializer::serialize(scene);
        REQUIRE(editor.executeCommand(std::make_unique<Editor::AddComponentCommand>(entity,jolt?"Collider3D":"BoxCollider2D")));
        CHECK_FALSE(scene.hasComponent<Scene::RigidBody3DComponent>(entity));CHECK_FALSE(scene.hasComponent<Scene::RigidBody2DComponent>(entity));
        const auto after=Scene::SceneSerializer::serialize(scene);
        REQUIRE(editor.undo());CHECK(Scene::SceneSerializer::serialize(scene)==before);
        REQUIRE(editor.redo());CHECK(Scene::SceneSerializer::serialize(scene)==after);
        REQUIRE(editor.enterPlayMode());REQUIRE(editor.stopPlayMode());
    }
}

TEST_CASE("Unowned child colliders are static in world space without changing local transforms", "[compound-collision]") {
    for(bool jolt:{false,true}) {
        INFO("Jolt="<<jolt);CompoundFixture f(jolt);std::string error;
        if(jolt)REQUIRE(f.scene.removeComponent<Scene::RigidBody3DComponent>(f.root));else REQUIRE(f.scene.removeComponent<Scene::RigidBody2DComponent>(f.root));
        f.scene.getComponent<Scene::TransformComponent>(f.root).translation={10,3,0};
        f.scene.getComponent<Scene::TransformComponent>(f.root).scale={2,2,2};
        auto& group=f.scene.getComponent<Scene::TransformComponent>(f.group);group.scale={.5F,.5F,.5F};group.setRotation2D(glm::radians(90.0F));
        auto attached=Physics::resolveColliderAttachment(f.scene,f.right,f.backend(),error);REQUIRE(attached);CHECK(attached->implicitStatic);CHECK(attached->body==f.right);
        const auto before=Scene::SceneSerializer::serialize(f.scene);
        Physics::ScenePhysics physics(f.scene);REQUIRE(physics.start(error));CHECK(physics.bodyCount(f.backend())==2);
        for(int i=0;i<5;++i)REQUIRE(physics.step(dt,error));
        CHECK(Scene::SceneSerializer::serialize(f.scene)==before);
        auto hits=physics.raycast(f.backend(),{10,8,0},{0,-12,0});REQUIRE(hits.size()==2);
        CHECK(hits[0].entity==f.right.id);CHECK(hits[0].collider==f.right.id);CHECK(std::abs(hits[0].position.y-5.5F)<.02F);
        CHECK_FALSE(physics.debugLines().empty());
        REQUIRE(physics.defer([&](Scene::Scene& candidate,std::string&){candidate.getComponent<Scene::TransformComponent>(f.root).translation.x=15;return true;}));
        REQUIRE(physics.step(dt,error));CHECK(physics.raycast(f.backend(),{10,8,0},{0,-12,0}).empty());
        hits=physics.raycast(f.backend(),{15,8,0},{0,-12,0});REQUIRE(hits.size()==2);CHECK(hits.front().collider==f.right.id);
        CHECK(f.scene.getComponent<Scene::TransformComponent>(f.right).translation==glm::vec3(2,0,0));
        REQUIRE(physics.defer([&](Scene::Scene& candidate,std::string&){
            if(jolt)candidate.addComponent<Scene::RigidBody3DComponent>(f.root).bodyType=0;
            else candidate.addComponent<Scene::RigidBody2DComponent>(f.root).bodyType=0;return true;
        }));
        REQUIRE(physics.step(dt,error));CHECK(physics.bodyCount(f.backend())==1);
        hits=physics.raycast(f.backend(),{15,8,0},{0,-12,0});REQUIRE(hits.size()==2);CHECK(hits.front().entity==f.root.id);
        REQUIRE(physics.defer([&](Scene::Scene& candidate,std::string&){
            return jolt?candidate.removeComponent<Scene::RigidBody3DComponent>(f.root):candidate.removeComponent<Scene::RigidBody2DComponent>(f.root);
        }));
        REQUIRE(physics.step(dt,error));CHECK(physics.bodyCount(f.backend())==2);
        hits=physics.raycast(f.backend(),{15,8,0},{0,-12,0});REQUIRE(hits.size()==2);CHECK(hits.front().entity==f.right.id);
        auto prefab=Scene::Prefab::capture(f.scene,f.root,error);REQUIRE(prefab);
        auto reopened=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(f.scene));REQUIRE(reopened);
        CHECK(Physics::ScenePhysics::preflight(*reopened.scene,error));
    }
}

TEST_CASE("Box2D unowned child keeps offset under nonuniform scaled and rotated parents", "[compound-collision]") {
    CompoundFixture f(false);std::string error;REQUIRE(f.scene.removeComponent<Scene::RigidBody2DComponent>(f.root));
    auto& root=f.scene.getComponent<Scene::TransformComponent>(f.root);root.translation={10,8,7};root.scale={2,1,1};root.setRotation2D(.2F);
    auto& group=f.scene.getComponent<Scene::TransformComponent>(f.group);group.setRotation2D(.5F);
    auto& child=f.scene.getComponent<Scene::TransformComponent>(f.right);child.setRotation2D(-.3F);child.scale={.7F,1.2F,1};
    auto& c=f.scene.getComponent<Scene::BoxCollider2DComponent>(f.right);c.offset={.2F,.3F};
    const auto centre=glm::vec3(f.scene.worldTransform(f.right)*glm::vec4(c.offset,0,1));
    const auto before=Scene::SceneSerializer::serialize(f.scene);Physics::ScenePhysics physics(f.scene);REQUIRE(physics.start(error));
    auto hits=physics.overlapPoint(f.backend(),{centre.x,centre.y,0});REQUIRE(hits.size()==1);CHECK(hits.front().entity==f.right.id);
    REQUIRE(physics.step(dt,error));CHECK(Scene::SceneSerializer::serialize(f.scene)==before);
}

TEST_CASE("Static collider ancestry does not couple separate physics worlds", "[compound-collision]") {
    for(bool joltParent:{false,true}) {
        Scene::Scene scene;std::string error;const auto parent=scene.createEntity("Static parent"),child=scene.createEntity("Static child");
        REQUIRE(scene.setParent(child,parent));scene.getComponent<Scene::TransformComponent>(parent).translation={4,2,0};
        scene.getComponent<Scene::TransformComponent>(child).translation={2,0,0};
        if(joltParent){scene.addComponent<Scene::Collider3DComponent>(parent);scene.addComponent<Scene::BoxCollider2DComponent>(child);}
        else {scene.addComponent<Scene::BoxCollider2DComponent>(parent);scene.addComponent<Scene::Collider3DComponent>(child);}
        Physics::ScenePhysics physics(scene);REQUIRE(physics.start(error));
        CHECK(physics.bodyCount(Backend::Jolt)==1);CHECK(physics.bodyCount(Backend::Box2D)==1);
        auto hits=physics.raycast(joltParent?Backend::Box2D:Backend::Jolt,{6,6,0},{0,-8,0});REQUIRE(hits.size()==1);
        CHECK(hits.front().entity==child.id);CHECK(hits.front().collider==child.id);
        const auto before=Scene::SceneSerializer::serialize(scene);REQUIRE(physics.step(dt,error));CHECK(physics.events().empty());
        CHECK(Scene::SceneSerializer::serialize(scene)==before);
    }
}

TEST_CASE("Compound Jolt supports mixed convex shapes and single offset child and static mesh", "[compound-collision]") {
    for(int shape=0;shape<5;++shape) {
        CompoundFixture f(true);std::string error;
        REQUIRE(f.scene.destroyEntity(f.left));
        auto& c=f.scene.getComponent<Scene::Collider3DComponent>(f.right);c.shape=shape;
        if(shape==3)c.points=hullPoints();
        auto mesh=meshFloor();if(shape==4)c.meshAsset=mesh->id;
        f.scene.getComponent<Scene::TransformComponent>(f.group).translation={0,1,0};
        Physics::ScenePhysics physics(f.scene,meshSource(mesh));REQUIRE(physics.start(error));
        auto hits=physics.raycast(f.backend(),{2,5,0},{0,-10,0});REQUIRE(hits.size()==1);
        CHECK(hits[0].entity==f.root.id);CHECK(hits[0].collider==f.right.id);
        CHECK_FALSE(physics.debugLines().empty());
    }
    CompoundFixture f(true);std::string error;
    auto& sphere=f.scene.getComponent<Scene::Collider3DComponent>(f.left);sphere.shape=1;
    auto& hull=f.scene.getComponent<Scene::Collider3DComponent>(f.right);hull.shape=3;hull.points=hullPoints();
    f.scene.addComponent<Scene::Collider3DComponent>(f.root);Physics::ScenePhysics physics(f.scene);REQUIRE(physics.start(error));
    auto hits=physics.raycast(f.backend(),{-5,0,0},{10,0,0});REQUIRE(hits.size()==3);
}

TEST_CASE("Compound child component commands avoid independent bodies and preserve save attachment contracts", "[compound-collision]") {
    for(bool jolt:{false,true}) {
        CompoundFixture f(jolt);std::string error;Editor::EditorServices editor(f.scene);
        const auto kind=jolt?"Collider3D":"BoxCollider2D";
        REQUIRE(editor.executeCommand(std::make_unique<Editor::RemoveComponentCommand>(f.left,kind)));
        REQUIRE(editor.executeCommand(std::make_unique<Editor::AddComponentCommand>(f.left,kind)));
        CHECK_FALSE(editor.editScene().hasComponent<Scene::RigidBody3DComponent>(f.left));
        CHECK_FALSE(editor.editScene().hasComponent<Scene::RigidBody2DComponent>(f.left));
        CHECK(Physics::ScenePhysics::preflight(editor.editScene(),error));
        const auto contract=Physics::ScenePhysics::saveContract(editor.editScene());
        REQUIRE(editor.undo());REQUIRE(editor.redo());CHECK(Physics::ScenePhysics::saveContract(editor.editScene())==contract);
        REQUIRE(editor.executeCommand(std::make_unique<Editor::ReparentEntityCommand>(f.right,std::nullopt)));
        CHECK(Physics::ScenePhysics::saveContract(editor.editScene())!=contract);
        REQUIRE(editor.undo());CHECK(Physics::ScenePhysics::saveContract(editor.editScene())==contract);
    }
}
