#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>

namespace ModelCollisionCenteringTests {
using namespace Arc;
inline std::pair<glm::vec3,glm::vec3> bounds(const std::vector<glm::vec3>& vertices)
{
    glm::vec3 low(std::numeric_limits<float>::max()),high(-std::numeric_limits<float>::max());
    for(auto p:vertices){low=glm::min(low,p);high=glm::max(high,p);}return {low,high};
}
inline std::vector<glm::vec3> sourceVertices()
{
    std::vector<glm::vec3> vertices;
    for(int i=0;i<8;++i)vertices.push_back(glm::vec3(0,2,0)+glm::vec3(.5F,1,.25F)*glm::vec3(i&1?1:-1,i&2?1:-1,i&4?1:-1));
    return vertices;
}
}

TEST_CASE("Generated model collisions centre local geometry and rotate about their mapped centre", "[model-collision-centering][model-collision][imp02][imp09]")
{
    using namespace Arc;using namespace ModelCollisionCenteringTests;
    for(auto shape:{Editor::ModelCollisionShape::BoundingBox,Editor::ModelCollisionShape::ConvexHull,Editor::ModelCollisionShape::StaticMesh})for(bool parented:{false,true}) {
        CAPTURE(shape,parented);ModelCollisionFixture f(glm::vec3(0,2,0));auto& scene=f.services.editScene();
        if(parented) {
            const auto parent=scene.createEntity("Scaled rotated visual parent");auto& t=scene.getComponent<Scene::TransformComponent>(parent);
            t.translation={7,3,-4};t.scale={2,2,2};t.rotation=glm::angleAxis(.3F,glm::vec3(0,1,0));REQUIRE(scene.setParent(f.entity,parent));
            auto& child=scene.getComponent<Scene::TransformComponent>(f.entity);child.translation={1,2,0};child.scale={1.5F,1.5F,1.5F};child.setRotation2D(-.2F);
        }
        const auto originalTransform=scene.getComponent<Scene::TransformComponent>(f.entity);
        auto& old=scene.addComponent<Scene::Collider3DComponent>(f.entity);old.offset={-3,5,2};old.rotation={20,35,-70};old.friction=.8F;old.restitution=.4F;old.density=2;old.trigger=true;old.category=4;old.mask=17;
        const auto original=old;const auto before=Scene::SceneSerializer::serialize(scene);
        const auto preview=f.preview(shape);INFO(preview.message);REQUIRE(preview);REQUIRE(preview.geometry);
        CHECK(Scene::SceneSerializer::serialize(scene)==before);
        CHECK(preview.collider.offset==glm::vec3(0,2,0));CHECK(preview.collider.rotation==glm::vec3(0));
        CHECK(preview.collider.friction==original.friction);CHECK(preview.collider.restitution==original.restitution);CHECK(preview.collider.density==original.density);
        CHECK(preview.collider.trigger==original.trigger);CHECK(preview.collider.category==original.category);CHECK(preview.collider.mask==original.mask);
        const auto input=sourceVertices();REQUIRE(preview.geometry->vertices.size()==input.size());
        for(auto p:preview.geometry->vertices)CHECK(std::ranges::any_of(input,[&](auto source){return glm::length(p-source)<1e-5F;}));
        REQUIRE(f.apply(preview));std::string error;auto local=preview.collider.points;
        if(shape==Editor::ModelCollisionShape::StaticMesh) {
            const auto resource=Assets::loadCollisionMesh(f.project.assetsPath()/preview.resourceRelativePath,error);INFO(error);REQUIRE(resource);local=resource->vertices;
        }
        REQUIRE(local.size()==8);const auto [low,high]=bounds(local);
        CHECK(low==glm::vec3(-.5F,-1,-.25F));CHECK(high==glm::vec3(.5F,1,.25F));
        for(auto p:local)CHECK(std::ranges::any_of(local,[&](auto opposite){return opposite==-p;}));
        Physics::ScenePhysics physics(scene,Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets));REQUIRE(physics.start(error));
        const auto world=scene.worldTransform(f.entity);const auto centre=glm::vec3(world*glm::vec4(0,2,0,1));
        const auto verify=[&](glm::quat q) {
            std::vector<glm::vec3> expected,actual;
            for(auto p:input)expected.push_back(glm::vec3(world*glm::vec4(glm::vec3(0,2,0)+q*(p-glm::vec3(0,2,0)),1)));
            const auto lines=physics.debugLines();REQUIRE_FALSE(lines.empty());for(const auto& line:lines){actual.push_back(line.from);actual.push_back(line.to);}
            const auto [expectedLow,expectedHigh]=bounds(expected);const auto [actualLow,actualHigh]=bounds(actual);
            CHECK(glm::length(expectedLow-actualLow)<.015F);CHECK(glm::length(expectedHigh-actualHigh)<.015F);
            CHECK(glm::length((actualLow+actualHigh)*.5F-centre)<.015F);
            const auto normal=glm::normalize(glm::mat3(world)*(q*glm::vec3(0,1,0)));
            const auto hits=physics.raycast(Scene::PhysicsBackend::Jolt,centre+normal*20.0F,-normal*40.0F);REQUIRE(hits.size()==1);
            CHECK(hits.front().collider==f.entity.id);
            const auto expectedHit=glm::vec3(world*glm::vec4(glm::vec3(0,2,0)+q*glm::vec3(0,1,0),1));
            CHECK(glm::length(hits.front().position-expectedHit)<.02F);
        };
        verify(glm::quat(1,0,0,0));
        REQUIRE(f.services.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(f.entity,"Collider3D","rotation",glm::vec3(0,0,90))));
        REQUIRE(physics.step(1.0/60,error));verify(glm::angleAxis(glm::radians(90.0F),glm::vec3(0,0,1)));
        CHECK(scene.getComponent<Scene::Collider3DComponent>(f.entity).offset==glm::vec3(0,2,0));
        const auto after=scene.getComponent<Scene::TransformComponent>(f.entity);
        CHECK(after.translation==originalTransform.translation);CHECK(after.rotation==originalTransform.rotation);CHECK(after.scale==originalTransform.scale);CHECK(after.parent==originalTransform.parent);
        REQUIRE(f.services.undo());CHECK(scene.getComponent<Scene::Collider3DComponent>(f.entity).rotation==glm::vec3(0));
        REQUIRE(f.services.undo());CHECK(scene.getComponent<Scene::Collider3DComponent>(f.entity)==original);CHECK(Scene::SceneSerializer::serialize(scene)==before);
        REQUIRE(f.services.redo());CHECK(scene.getComponent<Scene::Collider3DComponent>(f.entity)==preview.collider);
    }
}

TEST_CASE("Model collision centring follows affine source mapping before resetting the component pose", "[model-collision-centering][model-collision]")
{
    using namespace Arc;using namespace ModelCollisionCenteringTests;
    for(auto shape:{Editor::ModelCollisionShape::BoundingBox,Editor::ModelCollisionShape::ConvexHull,Editor::ModelCollisionShape::StaticMesh}) {
        ModelCollisionFixture f(glm::vec3(0,2,0));Editor::ModelCollisionRequest request;request.entity=f.entity;request.shape=shape;
        request.sourceToCollider=glm::translate(glm::mat4(1),glm::vec3(3,4,5))*glm::rotate(glm::mat4(1),glm::radians(90.0F),glm::vec3(0,0,1))*glm::scale(glm::mat4(1),glm::vec3(-2,.5F,1));
        const auto preview=Editor::previewModelCollision(Editor::captureModelCollisionContext(f.services,f.project,f.assets),request);INFO(preview.message);REQUIRE(preview);
        CHECK(glm::length(preview.collider.offset-glm::vec3(2,4,5))<1e-5F);CHECK(preview.collider.rotation==glm::vec3(0));
        std::vector<glm::vec3> expected;for(auto p:sourceVertices())expected.push_back(glm::vec3(request.sourceToCollider*glm::vec4(p,1)));
        REQUIRE(preview.geometry);for(auto p:preview.geometry->vertices)CHECK(std::ranges::any_of(expected,[&](auto source){return glm::length(p-source)<1e-5F;}));
        REQUIRE(f.apply(preview));std::string error;Physics::ScenePhysics physics(f.services.editScene(),Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets));REQUIRE(physics.start(error));
        const auto hits=physics.raycast(Scene::PhysicsBackend::Jolt,{2,10,5},{0,-15,0});REQUIRE(hits.size()==1);CHECK(glm::length(hits.front().position-glm::vec3(2,5,5))<.02F);
    }
}

TEST_CASE("Model collision centres enforce offset limits without writing files or changing the scene", "[model-collision-centering][model-collision]")
{
    using namespace Arc;ModelCollisionFixture f(glm::vec3(0,2,0));const auto before=Scene::SceneSerializer::serialize(f.services.editScene());
    const auto context=Editor::captureModelCollisionContext(f.services,f.project,f.assets);
    for(auto shape:{Editor::ModelCollisionShape::BoundingBox,Editor::ModelCollisionShape::ConvexHull,Editor::ModelCollisionShape::StaticMesh})for(int axis=0;axis<3;++axis)for(float sign:{-1.0F,1.0F}) {
        CAPTURE(shape,axis,sign);Editor::ModelCollisionRequest request;request.entity=f.entity;request.shape=shape;
        request.sourceToCollider[3][axis]=sign*10001-(axis==1?2.0F:0.0F);
        const auto rejected=Editor::previewModelCollision(context,request);CHECK_FALSE(rejected);CHECK(rejected.error==Editor::ModelCollisionError::InvalidGeometry);
        CHECK(rejected.message.find("offset")!=std::string::npos);CHECK(rejected.message.find("10000")!=std::string::npos);
        request.sourceToCollider[3][axis]=sign*10000-(axis==1?2.0F:0.0F);
        const auto boundary=Editor::previewModelCollision(context,request);INFO(boundary.message);REQUIRE(boundary);CHECK(boundary.collider.offset[axis]==sign*10000);
    }
    CHECK(Scene::SceneSerializer::serialize(f.services.editScene())==before);CHECK_FALSE(std::filesystem::exists(f.project.assetsPath()/"Collisions"));
}

TEST_CASE("Static mesh centring remains consistent when zero-area triangles are discarded", "[model-collision-centering][model-collision]")
{
    using namespace Arc;using namespace ModelCollisionCenteringTests;ModelCollisionFixture f(glm::vec3(0,2,0));
    {
        std::fstream buffer(f.project.assetsPath()/"cubes.bin",std::ios::in|std::ios::out|std::ios::binary);REQUIRE(buffer.good());
        const std::array<std::uint32_t,3> degenerate{0,0,0};buffer.seekp(8*12);buffer.write(reinterpret_cast<const char*>(degenerate.data()),sizeof(degenerate));REQUIRE(buffer.good());
    }
    Assets::AssetImportQueue queue(f.project.assetsPath(),f.project.cachePath());queue.enqueue(*f.assets.find(f.model));queue.waitIdle();auto completed=queue.drainCompleted();REQUIRE(completed.size()==1);REQUIRE(completed.front().succeeded);REQUIRE(queue.commit(completed.front(),f.assets));
    const auto preview=f.preview(Editor::ModelCollisionShape::StaticMesh);INFO(preview.message);REQUIRE(preview);CHECK(preview.discardedTriangles==1);
    CHECK(preview.collider.offset==glm::vec3(0,2,0));CHECK(preview.geometry->indices.size()==33);REQUIRE(f.apply(preview));
    std::string error;const auto resource=Assets::loadCollisionMesh(f.project.assetsPath()/preview.resourceRelativePath,error);REQUIRE(resource);
    const auto [low,high]=bounds(resource->vertices);CHECK(low==-high);CHECK(resource->indices.size()==33);
    for(std::size_t i=0;i<resource->vertices.size();++i)CHECK(preview.geometry->vertices[i]==resource->vertices[i]+glm::vec3(0,2,0));
}
