#include <set>

namespace NativeModelCollisionTests {
using namespace Arc;
inline constexpr std::array shapes{Editor::ModelCollisionShape::NativeBox,Editor::ModelCollisionShape::Sphere,Editor::ModelCollisionShape::Capsule};
inline std::set<std::filesystem::path> files(const std::filesystem::path& root) {
    std::set<std::filesystem::path> result;
    for(const auto& entry:std::filesystem::recursive_directory_iterator(root))result.insert(entry.path().lexically_relative(root));
    return result;
}
inline std::string registry(const Assets::AssetRegistry& assets) {
    std::string text;REQUIRE(Assets::AssetDatabaseSerializer::serialize(assets,text));return text;
}
inline glm::vec3 halfSize(const Scene::Collider3DComponent& collider) {
    if(collider.shape==0)return collider.size*.5F;
    return glm::vec3(collider.radius)+(collider.shape==2?glm::abs(Scene::colliderLocalRotation(collider)*glm::vec3(0,1,0))*collider.halfHeight:glm::vec3(0));
}
inline void geometry(const Editor::ModelCollisionPreview& preview) {
    REQUIRE(preview.geometry);const auto& mesh=*preview.geometry;
    REQUIRE_FALSE(mesh.vertices.empty());CHECK(mesh.vertices.size()<=162);CHECK(mesh.indices.size()%3==0);
    const auto half=halfSize(preview.collider);const auto centre=preview.collider.offset;
    const auto [low,high]=ModelCollisionCenteringTests::bounds(mesh.vertices);
    CHECK(glm::length(low-(centre-half))<2e-5F);CHECK(glm::length(high-(centre+half))<2e-5F);
    std::map<std::pair<std::uint32_t,std::uint32_t>,int> edges;
    for(std::size_t i=0;i<mesh.indices.size();i+=3) {
        for(int j=0;j<3;++j)REQUIRE(mesh.indices[i+j]<mesh.vertices.size());
        const auto a=mesh.vertices[mesh.indices[i]],b=mesh.vertices[mesh.indices[i+1]],c=mesh.vertices[mesh.indices[i+2]];
        CHECK(Physics::finiteVector(a));CHECK(Physics::finiteVector(b));CHECK(Physics::finiteVector(c));
        const auto normal=glm::cross(b-a,c-a);CHECK(glm::length(normal)>0);
        auto radial=(a+b+c)/3.F-centre;
        if(preview.collider.shape==2) {
            const auto axis=Scene::colliderLocalRotation(preview.collider)*glm::vec3(0,1,0);
            radial-=axis*std::clamp(glm::dot(radial,axis),-preview.collider.halfHeight,preview.collider.halfHeight);
        }
        CHECK(glm::dot(normal,radial)>0); // Outward winding, including both unique poles.
        for(int j=0;j<3;++j) {
            const auto u=mesh.indices[i+j],v=mesh.indices[i+(j+1)%3];++edges[{std::min(u,v),std::max(u,v)}];
        }
    }
    for(const auto& [edge,count]:edges)CHECK(count==2); // Watertight preview, no seam or pole degenerates.
    CHECK(preview.collider.points.empty());CHECK_FALSE(preview.collider.meshAsset.isValid());
    CHECK(preview.resourceRelativePath.empty());CHECK(preview.resourceBytes==0);
}
inline void rays(Physics::ScenePhysics& physics,Scene::Entity entity,glm::vec3 centre,glm::vec3 half) {
    for(int axis=0;axis<3;++axis)for(float sign:{-1.F,1.F}) {
        glm::vec3 normal(0);normal[axis]=sign;const auto origin=centre+normal*(half[axis]+5);
        const auto hits=physics.raycast(Scene::PhysicsBackend::Jolt,origin,-normal*(2*half[axis]+10));
        REQUIRE(hits.size()==1);CHECK(hits.front().collider==entity.id);
        CHECK(glm::length(hits.front().position-(centre+normal*half[axis]))<.003F);
    }
}
}

TEST_CASE("IMP04 native fits preserve enum values centre material state and one command undo redo without resources", "[imp04][model-collision]") {
    using namespace Arc;using namespace NativeModelCollisionTests;
    CHECK(static_cast<int>(Editor::ModelCollisionShape::BoundingBox)==0);CHECK(static_cast<int>(Editor::ModelCollisionShape::ConvexHull)==1);CHECK(static_cast<int>(Editor::ModelCollisionShape::StaticMesh)==2);
    CHECK(static_cast<int>(Editor::ModelCollisionShape::NativeBox)==3);CHECK(static_cast<int>(Editor::ModelCollisionShape::Sphere)==4);CHECK(static_cast<int>(Editor::ModelCollisionShape::Capsule)==5);
    for(auto shape:shapes)for(bool parented:{false,true}) {
        CAPTURE(shape,parented);ModelCollisionFixture f(glm::vec3(0,2,0));auto& scene=f.services.editScene();
        if(parented) {
            const auto parent=scene.createEntity("Uniformly scaled parent");auto& p=scene.getComponent<Scene::TransformComponent>(parent);p.translation={5,1,-4};p.scale=glm::vec3(2);
            REQUIRE(scene.setParent(f.entity,parent));auto& t=scene.getComponent<Scene::TransformComponent>(f.entity);t.translation={1,3,2};t.scale=glm::vec3(1.5F);
        }
        auto& previous=scene.addComponent<Scene::Collider3DComponent>(f.entity);previous.offset={-3,5,2};previous.rotation={10,20,-70};previous.shape=3;
        previous.points=ModelCollisionCenteringTests::sourceVertices();previous.meshAsset=Core::Uuid::generate();previous.friction=.8F;previous.restitution=.4F;previous.density=2;previous.trigger=true;previous.category=4;previous.mask=17;
        const auto original=previous;const auto before=Scene::SceneSerializer::serialize(scene),beforeRegistry=registry(f.assets);
        const auto beforeFiles=files(f.root);const auto preview=f.preview(shape);INFO(preview.message);REQUIRE(preview);geometry(preview);
        CHECK(preview.inputVertices==8);CHECK(preview.inputTriangles==12);CHECK(preview.collider.shape==static_cast<int>(shape)-3);
        CHECK(preview.collider.offset==glm::vec3(0,2,0));CHECK(preview.collider.rotation==glm::vec3(0));
        if(shape==Editor::ModelCollisionShape::NativeBox){CHECK(preview.collider.size==glm::vec3(1,2,.5F));CHECK(preview.message.find("size")!=std::string::npos);}
        else if(shape==Editor::ModelCollisionShape::Sphere){CHECK(std::abs(preview.collider.radius-std::sqrt(1.3125F))<1e-6F);CHECK(preview.message.find("radius")!=std::string::npos);}
        else{CHECK(std::abs(preview.collider.radius-std::sqrt(.3125F))<1e-6F);CHECK(std::abs(preview.collider.halfHeight-(1-std::sqrt(.3125F)))<1e-6F);CHECK(preview.message.find("half-height")!=std::string::npos);}
        CHECK(preview.collider.friction==original.friction);CHECK(preview.collider.restitution==original.restitution);CHECK(preview.collider.density==original.density);
        CHECK(preview.collider.trigger==original.trigger);CHECK(preview.collider.category==original.category);CHECK(preview.collider.mask==original.mask);
        CHECK(Scene::SceneSerializer::serialize(scene)==before);CHECK(files(f.root)==beforeFiles);REQUIRE(f.apply(preview));
        CHECK(f.services.commandHistory().undoCount()==1);CHECK(scene.getComponent<Scene::Collider3DComponent>(f.entity)==preview.collider);
        std::string error;Physics::ScenePhysics physics(scene);INFO(error);REQUIRE(physics.start(error));
        const auto world=scene.worldTransform(f.entity);const auto centre=glm::vec3(world*glm::vec4(preview.collider.offset,1));
        const float scale=parented?3.F:1.F;const auto half=halfSize(preview.collider)*scale;rays(physics,f.entity,centre,half);
        std::vector<glm::vec3> actual;for(const auto& line:physics.debugLines()){actual.push_back(line.from);actual.push_back(line.to);}REQUIRE_FALSE(actual.empty());
        const auto [low,high]=ModelCollisionCenteringTests::bounds(actual);CHECK(glm::length(low-(centre-half))<.003F);CHECK(glm::length(high-(centre+half))<.003F);physics.stop();
        REQUIRE(f.services.undo());CHECK(Scene::SceneSerializer::serialize(scene)==before);CHECK(scene.getComponent<Scene::Collider3DComponent>(f.entity)==original);
        REQUIRE(f.services.redo());CHECK(scene.getComponent<Scene::Collider3DComponent>(f.entity)==preview.collider);CHECK(f.services.commandHistory().undoCount()==1);
        const auto reopened=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));REQUIRE(reopened);CHECK(reopened.scene->getComponent<Scene::Collider3DComponent>(f.entity)==preview.collider);
        CHECK(registry(f.assets)==beforeRegistry);CHECK(files(f.root)==beforeFiles);CHECK_FALSE(std::filesystem::exists(f.project.assetsPath()/"Collisions"));
    }
}

TEST_CASE("IMP04 native thin flat and collapsed fits respect thickness floors and remain physical", "[imp04][model-collision]") {
    using namespace Arc;using namespace NativeModelCollisionTests;
    for(auto half:std::array{glm::vec3(.5F,0,.25F),glm::vec3(0),glm::vec3(.0001F,.0001F,.0001F)}) {
        ModelCollisionFixture f(glm::vec3(0,2,0),half);const auto beforeFiles=files(f.root);
        for(auto shape:shapes)for(float thickness:{.01F,2.F}) {
            CAPTURE(shape,thickness,half.x,half.y,half.z);Editor::ModelCollisionRequest request;request.entity=f.entity;request.shape=shape;request.minimumBoxThickness=thickness;
            const auto preview=Editor::previewModelCollision(Editor::captureModelCollisionContext(f.services,f.project,f.assets),request);INFO(preview.message);REQUIRE(preview);geometry(preview);
            if(shape==Editor::ModelCollisionShape::NativeBox)CHECK(glm::length(preview.collider.size-glm::max(2.F*half,glm::vec3(thickness)))<1e-6F);
            else {
                const int axis=half.x>half.y&&half.x>=half.z?0:half.z>half.y&&half.z>half.x?2:1;
                const float radial=axis==0?std::hypot(half.y,half.z):axis==2?std::hypot(half.x,half.y):std::hypot(half.x,half.z);
                const float expected=std::max(shape==Editor::ModelCollisionShape::Sphere?glm::length(half):radial,std::max(thickness*.5F,.01F));
                CHECK(std::abs(preview.collider.radius-expected)<1e-6F);
                if(shape==Editor::ModelCollisionShape::Capsule)CHECK(std::abs(preview.collider.halfHeight-std::max(half[axis]-expected,.01F))<1e-6F);
            }
            REQUIRE(f.apply(preview));std::string error;Physics::ScenePhysics physics(f.services.editScene());REQUIRE(physics.start(error));rays(physics,f.entity,preview.collider.offset,halfSize(preview.collider));physics.stop();
            REQUIRE(f.services.undo());CHECK_FALSE(f.services.editScene().hasComponent<Scene::Collider3DComponent>(f.entity));CHECK(files(f.root)==beforeFiles);
        }
    }
}

TEST_CASE("IMP04 native fits use mapped vertices and selected submeshes", "[imp04][model-collision]") {
    using namespace Arc;using namespace NativeModelCollisionTests;
    ModelCollisionFixture f;
    for(auto shape:shapes)for(int submesh:{-1,0,1}) {
        const auto preview=f.preview(shape,submesh);INFO(preview.message);REQUIRE(preview);geometry(preview);
        CHECK(preview.collider.offset==glm::vec3(submesh==-1?4.F:submesh==0?2.F:6.F,1,-1));
        const glm::vec3 half(submesh==-1?3.F:1.F,1,1);
        if(shape==Editor::ModelCollisionShape::NativeBox)CHECK(preview.collider.size==half*2.F);
        else if(shape==Editor::ModelCollisionShape::Sphere)CHECK(std::abs(preview.collider.radius-glm::length(half))<1e-6F);
        else {
            CHECK(std::abs(preview.collider.radius-std::sqrt(2.F))<1e-6F);
            CHECK(std::abs(preview.collider.halfHeight-(submesh==-1?3-std::sqrt(2.F):.01F))<1e-6F);
            CHECK(preview.collider.rotation==(submesh==-1?glm::vec3(0,0,90):glm::vec3(0)));
        }
    }
    ModelCollisionFixture mapped(glm::vec3(0,2,0));
    for(auto shape:shapes) {
        Editor::ModelCollisionRequest request;request.entity=mapped.entity;request.shape=shape;
        request.sourceToCollider=glm::translate(glm::mat4(1),glm::vec3(3,4,5))*glm::rotate(glm::mat4(1),glm::radians(90.F),glm::vec3(0,0,1))*glm::scale(glm::mat4(1),glm::vec3(-2,2,3));
        const auto preview=Editor::previewModelCollision(Editor::captureModelCollisionContext(mapped.services,mapped.project,mapped.assets),request);INFO(preview.message);REQUIRE(preview);geometry(preview);
        CHECK(glm::length(preview.collider.offset-glm::vec3(-1,4,5))<1e-6F);
        CHECK(preview.collider.rotation==(shape==Editor::ModelCollisionShape::Capsule?glm::vec3(0,0,90):glm::vec3(0)));
        if(shape==Editor::ModelCollisionShape::NativeBox)CHECK(glm::length(preview.collider.size-glm::vec3(4,2,1.5F))<2e-6F);
        else if(shape==Editor::ModelCollisionShape::Sphere)CHECK(std::abs(preview.collider.radius-std::sqrt(5.5625F))<1e-6F);
        else{CHECK(std::abs(preview.collider.radius-1.25F)<1e-6F);CHECK(std::abs(preview.collider.halfHeight-.75F)<1e-6F);}
    }
}

TEST_CASE("IMP04 capsules follow the longest mapped axis and retain deterministic ties with physical preview agreement", "[imp04][model-collision][imp09]") {
    using namespace Arc;using namespace NativeModelCollisionTests;
    struct Case {glm::vec3 half,rotation;float radius,halfHeight;const char* axis;};
    const float narrow=std::sqrt(.08F),wide=std::hypot(2.F,.2F);
    const std::array cases{
        Case{{2,.2F,.2F},{0,0,90},narrow,2-narrow,"X"},
        Case{{.2F,.2F,2},{90,0,0},narrow,2-narrow,"Z"},
        Case{{.2F,2,.2F},{0,0,0},narrow,2-narrow,"Y"},
        Case{{2,.2F,2},{0,0,90},wide,.01F,"X"},
        Case{{2,2,.2F},{0,0,0},wide,.01F,"Y"},
        Case{{.2F,2,2},{0,0,0},wide,.01F,"Y"},
        Case{{1,1,1},{0,0,0},std::sqrt(2.F),.01F,"Y"}};
    for(const auto& c:cases) {
        CAPTURE(c.axis,c.half.x,c.half.y,c.half.z);
        const glm::vec3 centre(3,2,-4);ModelCollisionFixture f(centre,c.half);auto& scene=f.services.editScene();
        auto& previous=scene.addComponent<Scene::Collider3DComponent>(f.entity);previous.offset={-1,4,3};previous.rotation={13,27,41};
        const auto original=previous;const auto before=Scene::SceneSerializer::serialize(scene);const auto beforeFiles=files(f.root);
        const auto preview=f.preview(Editor::ModelCollisionShape::Capsule);INFO(preview.message);REQUIRE(preview);geometry(preview);
        CHECK(preview.collider.shape==2);CHECK(preview.collider.offset==centre);CHECK(preview.collider.rotation==c.rotation);
        CHECK(std::abs(preview.collider.radius-c.radius)<1e-6F);CHECK(std::abs(preview.collider.halfHeight-c.halfHeight)<1e-6F);
        CHECK(preview.message.find(std::string(c.axis)+" axis")!=std::string::npos);
        if(c.half==glm::vec3(2,.2F,.2F)||c.half==glm::vec3(.2F,.2F,2)){CHECK(preview.collider.radius>.2F);CHECK(preview.collider.radius<.29F);}
        CHECK(Scene::SceneSerializer::serialize(scene)==before);REQUIRE(f.apply(preview));CHECK(f.services.commandHistory().undoCount()==1);
        std::string error;Physics::ScenePhysics physics(scene);REQUIRE(physics.start(error));
        const auto [low,high]=ModelCollisionCenteringTests::bounds(preview.geometry->vertices);rays(physics,f.entity,centre,(high-low)*.5F);
        std::vector<glm::vec3> physical;for(const auto& line:physics.debugLines()){physical.push_back(line.from);physical.push_back(line.to);}REQUIRE_FALSE(physical.empty());
        const auto [actualLow,actualHigh]=ModelCollisionCenteringTests::bounds(physical);CHECK(glm::length(actualLow-low)<.003F);CHECK(glm::length(actualHigh-high)<.003F);
        // Check actual curved-surface hits at preview vertices, not just AABB extrema.
        const auto axis=Scene::colliderLocalRotation(preview.collider)*glm::vec3(0,1,0);
        for(std::size_t i=1;i<preview.geometry->vertices.size();i+=23) {
            const auto point=preview.geometry->vertices[i];const auto relative=point-centre;
            const auto normal=glm::normalize(relative-axis*std::clamp(glm::dot(relative,axis),-c.halfHeight,c.halfHeight));
            const auto hits=physics.raycast(Scene::PhysicsBackend::Jolt,point+normal*3.F,-normal*6.F);REQUIRE(hits.size()==1);
            CHECK(hits.front().collider==f.entity.id);CHECK(glm::length(hits.front().position-point)<.003F);
        }
        physics.stop();REQUIRE(f.services.undo());CHECK(scene.getComponent<Scene::Collider3DComponent>(f.entity)==original);CHECK(Scene::SceneSerializer::serialize(scene)==before);
        REQUIRE(f.services.redo());CHECK(scene.getComponent<Scene::Collider3DComponent>(f.entity)==preview.collider);
        const auto reopened=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));REQUIRE(reopened);CHECK(reopened.scene->getComponent<Scene::Collider3DComponent>(f.entity)==preview.collider);
        CHECK(files(f.root)==beforeFiles);
    }
}

TEST_CASE("IMP04 native fits validate thickness component bounds and physics without side effects", "[imp04][model-collision]") {
    using namespace Arc;using namespace NativeModelCollisionTests;ModelCollisionFixture f(glm::vec3(0,2,0));
    const auto context=Editor::captureModelCollisionContext(f.services,f.project,f.assets);const auto before=Scene::SceneSerializer::serialize(f.services.editScene());const auto beforeFiles=files(f.root);
    for(auto shape:shapes) {
        for(float invalid:{0.F,-1.F,.009F,10001.F,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
            Editor::ModelCollisionRequest request;request.entity=f.entity;request.shape=shape;request.minimumBoxThickness=invalid;
            const auto preview=Editor::previewModelCollision(context,request);CHECK_FALSE(preview);CHECK(preview.error==Editor::ModelCollisionError::InvalidGeometry);CHECK(preview.message.find("thickness")!=std::string::npos);
            CHECK(preview.resourceRelativePath.empty());CHECK(preview.resourceBytes==0);
        }
        Editor::ModelCollisionRequest request;request.entity=f.entity;request.shape=shape;request.minimumBoxThickness=10000;
        const auto boundary=Editor::previewModelCollision(context,request);INFO(boundary.message);REQUIRE(boundary);
        request.minimumBoxThickness=.02F;request.sourceToCollider=glm::scale(glm::mat4(1),glm::vec3(20000))*glm::translate(glm::mat4(1),glm::vec3(0,-2,0));
        const auto oversized=Editor::previewModelCollision(context,request);CHECK_FALSE(oversized);CHECK(oversized.error==Editor::ModelCollisionError::InvalidGeometry);
    }
    CHECK(Scene::SceneSerializer::serialize(f.services.editScene())==before);CHECK(files(f.root)==beforeFiles);
    f.services.editScene().getComponent<Scene::TransformComponent>(f.entity).scale={1,2,1};const auto invalidContext=Editor::captureModelCollisionContext(f.services,f.project,f.assets);
    for(auto shape:shapes){Editor::ModelCollisionRequest request;request.entity=f.entity;request.shape=shape;const auto preview=Editor::previewModelCollision(invalidContext,request);CHECK_FALSE(preview);CHECK(preview.error==Editor::ModelCollisionError::UnsupportedPhysics);CHECK_FALSE(preview.message.empty());}
    CHECK(files(f.root)==beforeFiles);
}

TEST_CASE("IMP04 native generation supports dynamic bodies and refuses stale execute atomically", "[imp04][model-collision]") {
    using namespace Arc;using namespace NativeModelCollisionTests;
    for(auto shape:shapes) {
        ModelCollisionFixture f(glm::vec3(0,2,0));f.services.editScene().addComponent<Scene::RigidBody3DComponent>(f.entity).bodyType=2;
        const auto preview=f.preview(shape);INFO(preview.message);REQUIRE(preview);const auto beforeFiles=files(f.root);
        REQUIRE(f.apply(preview));REQUIRE(f.services.undo());CHECK_FALSE(f.services.editScene().hasComponent<Scene::Collider3DComponent>(f.entity));REQUIRE(f.services.redo());REQUIRE(f.services.undo());
        const auto stale=f.preview(shape);REQUIRE(stale);f.services.editScene().getComponent<Scene::TransformComponent>(f.entity).translation.x=2;
        CHECK_FALSE(f.apply(stale));REQUIRE(f.lastStatus);CHECK(f.lastStatus->error==Editor::ModelCollisionError::Stale);CHECK_FALSE(f.services.editScene().hasComponent<Scene::Collider3DComponent>(f.entity));CHECK(files(f.root)==beforeFiles);
    }
}
