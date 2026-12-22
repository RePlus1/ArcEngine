#include <Arc/Physics/PhysicsWorld2D.h>
#include <Arc/Editor/Collider2DProperties.h>
#include <Arc/Editor/SceneCommands.h>
#include <glm/gtc/matrix_transform.hpp>

namespace PlatformCollisionShapesTests {
using namespace Arc;
inline std::pair<glm::vec3,glm::vec3> bounds(const std::vector<Physics::DebugLine>& lines,glm::vec4 color=Physics::colliderDebugColor) {
    glm::vec3 low(std::numeric_limits<float>::max()),high(-std::numeric_limits<float>::max());bool found=false;
    for(const auto& line:lines)if(line.color==color)for(auto p:{line.from,line.to}){found=true;low=glm::min(low,p);high=glm::max(high,p);}REQUIRE(found);return {low,high};
}
inline void ray2D(Physics::PhysicsWorld2D& physics,Scene::Entity owner,Scene::Entity collider,glm::vec2 centre,glm::vec2 half) {
    for(int axis=0;axis<2;++axis)for(float sign:{-1.F,1.F}) {
        glm::vec2 normal(0);normal[axis]=sign;
        const auto hits=physics.raycast(centre+normal*(half[axis]+2),-normal*(2*half[axis]+4));REQUIRE(hits.size()==1);
        CHECK(hits.front().entity==owner.id);CHECK(hits.front().collider==collider.id);CHECK(glm::distance(glm::vec2(hits.front().position),centre+normal*half[axis])<.003F);
    }
}
}

TEST_CASE("Platform shapes migrate legacy data preserve component IDs and validate undoable fields", "[platform-shapes][physics][serialization]") {
    using namespace Arc;const auto* contract=Scene::ComponentRegistry::builtin("CharacterController");REQUIRE(contract);CHECK(contract->version==3);
    Scene::CharacterControllerComponent character;character.offset={1,2,3};character.shape=1;character.size={.8F,2,.7F};
    for(int version:{1,2,3}) {
        auto data=nlohmann::json::parse(contract->serialize(&character));data["version"]=version;data.erase("offset");data.erase("shape");data.erase("size");
        Scene::CharacterControllerComponent decoded;REQUIRE(contract->deserialize(&decoded,data.dump()));CHECK(decoded.offset==glm::vec3(0));CHECK(decoded.shape==0);CHECK(decoded.size==glm::vec3(.6F,1.8F,.6F));
    }
    for(const auto& invalid:std::vector<nlohmann::json>{true,-1,2,"1"}){auto data=nlohmann::json::parse(contract->serialize(&character));data["shape"]=invalid;const auto before=character;CHECK_FALSE(contract->deserialize(&character,data.dump()));CHECK(character==before);}
    for(float invalid:{10001.F,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){auto c=character;c.offset.x=invalid;CHECK_FALSE(Scene::validCharacterController(c));CHECK_FALSE(contract->findField("offset")->write(&character,glm::vec3(invalid,0,0)));}
    Editor::EditorServices editor;auto e=editor.editScene().createEntity("Character");editor.editScene().addComponent<Scene::CharacterControllerComponent>(e);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(e,"CharacterController","offset",glm::vec3(1,2,3))));REQUIRE(editor.undo());CHECK(editor.editScene().getComponent<Scene::CharacterControllerComponent>(e).offset==glm::vec3(0));REQUIRE(editor.redo());
    auto b=editor.editScene().createEntity("Legacy ID remains BoxCollider2D");editor.editScene().addComponent<Scene::BoxCollider2DComponent>(b);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(b,"BoxCollider2D","shape",2)));REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(b,"BoxCollider2D","radius",.25F)));
    const auto text=Scene::SceneSerializer::serialize(editor.editScene());const auto loaded=Scene::SceneSerializer::deserialize(text);INFO(loaded.message);REQUIRE(loaded);CHECK(loaded.scene->getComponent<Scene::BoxCollider2DComponent>(b)==editor.editScene().getComponent<Scene::BoxCollider2DComponent>(b));
    std::string error;const auto prefab=Scene::Prefab::capture(editor.editScene(),e,error);REQUIRE(prefab);Scene::Scene spawned;const auto instance=prefab->instantiate(spawned,{},error);REQUIRE(instance);CHECK(spawned.getComponent<Scene::CharacterControllerComponent>(*instance).offset==glm::vec3(1,2,3));
    Scene::Scene legacy;const auto old=legacy.createEntity();legacy.addComponent<Scene::BoxCollider2DComponent>(old);auto oldText=Scene::SceneSerializer::serialize(legacy);oldText.replace(0,oldText.find('\n'),"ARC_SCENE 17");const auto migrated=Scene::SceneSerializer::deserialize(oldText);REQUIRE(migrated);CHECK(migrated.scene->getComponent<Scene::BoxCollider2DComponent>(old)==Scene::BoxCollider2DComponent{});
    for(int shape=0;shape<3;++shape){Scene::BoxCollider2DComponent c;c.shape=shape;CHECK(Editor::collider2DPropertyApplies(c,"size")== (shape==0));CHECK(Editor::collider2DPropertyApplies(c,"radius")== (shape!=0));CHECK(Editor::collider2DPropertyApplies(c,"halfHeight")== (shape==2));CHECK(Editor::collider2DPropertyApplies(c,"offset"));}
    CHECK(Editor::characterControllerPropertyApplies(character,"size"));CHECK_FALSE(Editor::characterControllerPropertyApplies(character,"radius"));
}

TEST_CASE("Platform Box2D native Box Circle Capsule offset rotation scale and debug colours agree with queries", "[platform-shapes][physics]") {
    using namespace Arc;using namespace PlatformCollisionShapesTests;
    for(int shape=0;shape<3;++shape)for(bool trigger:{false,true}) {
        Scene::Scene scene;const auto e=scene.createEntity();auto& t=scene.getComponent<Scene::TransformComponent>(e);t.translation={3,4,7};t.scale={2,2,1};t.setRotation2D(glm::radians(90.F));
        auto& c=scene.addComponent<Scene::BoxCollider2DComponent>(e);c.shape=shape;c.size={1,2};c.offset={.75F,-.5F};c.radius=.25F;c.halfHeight=.6F;c.trigger=trigger;
        Physics::PhysicsWorld2D physics(scene,{0,0});std::string error;INFO(error);REQUIRE(physics.start(error));
        const glm::vec2 centre(4,5.5F),half=shape==0?glm::vec2(2,1):shape==1?glm::vec2(.5F):glm::vec2(1.7F,.5F);ray2D(physics,e,e,centre,half);
        const auto lines=physics.debugLines();CHECK(lines.size()==(shape==0?4:shape==1?32:34));const auto [low,high]=bounds(lines,trigger?Physics::triggerDebugColor:Physics::colliderDebugColor);
        CHECK(glm::distance(glm::vec2(low),centre-half)<.003F);CHECK(glm::distance(glm::vec2(high),centre+half)<.003F);CHECK(low.z==7);CHECK(high.z==7);
        CHECK(physics.overlapPoint(centre).size()==1);Physics::QueryFilter filter;filter.includeSensors=false;CHECK(physics.overlapPoint(centre,filter).empty()==trigger);
        if(shape!=0){c.radius=.4F;REQUIRE(physics.step(dt,error));CHECK(physics.raycast(centre+glm::vec2(0,3),{0,-6}).front().position.y>6.29F);}
    }
}

TEST_CASE("Platform Box2D compound round children preserve owner identity and reject nonrepresentable maps atomically", "[platform-shapes][physics][compound-collision]") {
    using namespace Arc;using namespace PlatformCollisionShapesTests;
    for(int shape:{1,2})for(float sign:{-1.F,1.F}) {
        Scene::Scene scene;const auto owner=scene.createEntity(),child=scene.createEntity();scene.addComponent<Scene::RigidBody2DComponent>(owner).bodyType=0;
        auto& root=scene.getComponent<Scene::TransformComponent>(owner);root.translation={2,3,0};root.scale={2*sign,2,1};
        REQUIRE(scene.setParent(child,owner));auto& t=scene.getComponent<Scene::TransformComponent>(child);t.translation={1,0,0};t.setRotation2D(glm::radians(90.F));
        auto& c=scene.addComponent<Scene::BoxCollider2DComponent>(child);c.shape=shape;c.radius=.25F;c.halfHeight=.6F;c.offset={.5F,.25F};
        Physics::PhysicsWorld2D physics(scene,{0,0});std::string error;REQUIRE(physics.start(error));const auto [low,high]=bounds(physics.debugLines());const auto centre=glm::vec2((low+high)*.5F),half=glm::vec2((high-low)*.5F);ray2D(physics,owner,child,centre,half);
        t.scale={1,2,1};CHECK_FALSE(physics.prepare(error));CHECK(error.find("scale")!=std::string::npos);ray2D(physics,owner,child,centre,half);t.scale={1,1,1};REQUIRE(physics.step(dt,error));
    }
}

TEST_CASE("Platform native Box2D shapes fall collide emit events and support zero height capsules", "[platform-shapes][physics]") {
    using namespace Arc;
    for(int shape=0;shape<3;++shape)for(bool trigger:{false,true}) {
        Scene::Scene scene;const auto floor=box2D(scene,{0,-.5F,0},false);scene.getComponent<Scene::BoxCollider2DComponent>(floor).size={20,1};const auto e=box2D(scene,{0,4,0});auto& c=scene.getComponent<Scene::BoxCollider2DComponent>(e);c.shape=shape;c.radius=.25F;c.halfHeight=.6F;c.offset={.2F,-.3F};c.trigger=trigger;
        Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));bool began=false;
        for(int frame=0;frame<120;++frame){REQUIRE(physics.step(dt,error));for(const auto& event:physics.events())began|=event.began&&event.trigger==trigger;}
        CHECK(began);const auto y=scene.getComponent<Scene::TransformComponent>(e).translation.y;
        if(trigger)CHECK(y<-5);else CHECK(std::abs(y-((shape==0?.5F:shape==1?.25F:.85F)+.3F))<.04F);
    }
    Scene::Scene scene;const auto e=box2D(scene,{},false);auto& c=scene.getComponent<Scene::BoxCollider2DComponent>(e);c.shape=2;c.halfHeight=0;Physics::PhysicsWorld2D physics(scene);std::string error;REQUIRE(physics.start(error));CHECK(physics.debugLines().size()==32);
}

TEST_CASE("Platform upright character Capsule and Box offsets match preview queries and skin without rotating visual transforms", "[platform-shapes][physics][character]") {
    using namespace Arc;using namespace PlatformCollisionShapesTests;
    for(int shape:{0,1}) {
        Scene::Scene scene;const auto e=character(scene,{3,4,5});scene.getComponent<Scene::TransformComponent>(e).setRotation2D(.7F);auto& c=scene.getComponent<Scene::CharacterControllerComponent>(e);c.shape=shape;c.offset={.75F,.8F,-.4F};c.gravityScale=0;
        Physics::PhysicsWorld3D preview(scene);std::string error;REQUIRE(preview.prepare(error));const auto [low,high]=bounds(preview.debugLines());
        const auto centre=glm::vec3(3,4,5)+c.offset+glm::vec3(0,Physics::characterPadding,0),half=shape==0?glm::vec3(c.radius,c.radius+c.halfHeight,c.radius):c.size*.5F;
        CHECK(glm::distance(low,centre-half)<.003F);CHECK(glm::distance(high,centre+half)<.003F);
        Physics::ScenePhysics physics(scene);INFO(error);REQUIRE(physics.start(error));const auto [runningLow,runningHigh]=bounds(physics.debugLines());CHECK(glm::distance(low,runningLow)<.003F);CHECK(glm::distance(high,runningHigh)<.003F);
        for(int axis=0;axis<3;++axis)for(float sign:{-1.F,1.F}){glm::vec3 normal(0);normal[axis]=sign;const auto hits=physics.raycast(Backend::Jolt,centre+normal*(half[axis]+2),-normal*(2*half[axis]+4));REQUIRE(hits.size()==1);CHECK(hits.front().entity==e.id);CHECK(glm::distance(hits.front().position,centre+normal*half[axis])<.003F);}
        CHECK(physics.overlapPoint(Backend::Jolt,centre).size()==1);CHECK(physics.overlapPoint(Backend::Jolt,{3,4,5}).empty());
    }
}

TEST_CASE("Platform offset Capsule and Box characters ground walk jump and preserve the anchor plane", "[platform-shapes][physics][character]") {
    using namespace Arc;
    for(int shape:{0,1}) {
        Scene::Scene scene;terrain(scene);const auto e=character(scene,{0,4,2});auto& c=scene.getComponent<Scene::CharacterControllerComponent>(e);c.shape=shape;c.offset={.4F,.5F,.25F};c.mode=1;c.planeOrigin.z=2;
        Physics::ScenePhysics physics(scene);std::string error;INFO(error);REQUIRE(physics.start(error));simulate(physics,120);CHECK(physics.characterState(e).ground==Physics::CharacterGroundState::Grounded);CHECK(std::abs(position(scene,e).y-.42F)<.08F);
        REQUIRE(physics.moveCharacterPlanar(e,{1,0},false,error));simulate(physics,30);CHECK(position(scene,e).x>1);CHECK(std::abs(position(scene,e).z-2)<1e-4F);
        REQUIRE(physics.jumpCharacter(e,error));simulate(physics,1);CHECK(physics.characterState(e).jumped);simulate(physics,90);CHECK(physics.characterState(e).ground==Physics::CharacterGroundState::Grounded);CHECK(std::abs(position(scene,e).z-2)<1e-4F);
    }
}

TEST_CASE("Platform Box character remains grounded on the flat part of a platform edge", "[platform-shapes][physics][character]") {
    Scene::Scene scene;terrain(scene,{0,-.5F,0},{2,1,4});const auto e=character(scene,{1.15F,2,0});scene.getComponent<Scene::CharacterControllerComponent>(e).shape=1;
    Physics::ScenePhysics physics(scene);std::string error;REQUIRE(physics.start(error));simulate(physics,180);CHECK(physics.characterState(e).ground==Physics::CharacterGroundState::Grounded);CHECK(std::abs(position(scene,e).x-1.15F)<.02F);CHECK(std::abs(position(scene,e).y-.92F)<.05F);
}

TEST_CASE("Platform round shapes convert both backends preserve geometry parameters and undo", "[platform-shapes][physics][physics45]") {
    using namespace Arc;
    for(int shape:{0,1,2})for(bool body:{false,true}) {
        Editor::EditorServices editor;const auto e=editor.editScene().createEntity();auto& c=editor.editScene().addComponent<Scene::BoxCollider2DComponent>(e);c.shape=shape;c.radius=.4F;c.halfHeight=.7F;c.offset={.2F,.3F};
        if(body)editor.editScene().addComponent<Scene::RigidBody2DComponent>(e);
        const auto target=body?Editor::PhysicsBodyMode::JoltPlanar:Editor::PhysicsBodyMode::Jolt3D;
        const auto before=Scene::SceneSerializer::serialize(editor.editScene());const auto preview=Editor::previewPhysicsConversion(editor,{e},target);INFO(preview.description);REQUIRE(preview.supported);
        REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector<Scene::Entity>{e},target)));const auto& converted=editor.editScene().getComponent<Scene::Collider3DComponent>(e);CHECK(converted.shape==shape);CHECK(converted.radius==.4F);CHECK(converted.halfHeight==.7F);CHECK(converted.offset==glm::vec3(.2F,.3F,0));
        REQUIRE(editor.undo());CHECK(Scene::SceneSerializer::serialize(editor.editScene())==before);REQUIRE(editor.redo());REQUIRE(Editor::previewPhysicsConversion(editor,{e},Editor::PhysicsBodyMode::Box2D).supported);
        REQUIRE(editor.executeCommand(std::make_unique<Editor::ConvertPhysicsCommand>(std::vector<Scene::Entity>{e},Editor::PhysicsBodyMode::Box2D)));CHECK(editor.editScene().getComponent<Scene::BoxCollider2DComponent>(e).shape==shape);
    }
}
