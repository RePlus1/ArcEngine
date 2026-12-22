#include <Arc/Renderer/EditorGrid.h>
#include <glm/ext/matrix_transform.hpp>

namespace EditorGridTests {
inline Arc::Scene::CameraComponent camera() {
    Arc::Scene::CameraComponent c;c.projectionMode=1;c.nearPlane=.05F;c.farPlane=2000;return c;
}
inline glm::mat4 pose(glm::vec3 eye={8,6,8}) {
    return glm::inverse(glm::lookAt(eye,glm::vec3{0},glm::vec3{0,1,0}));
}
}

TEST_CASE("Editor ground grid stays on XZ has world axes and bounded finite geometry", "[editor-grid]") {
    const auto world=EditorGridTests::pose();
    const auto grid=Arc::Rendering::buildEditorGroundGrid(world,EditorGridTests::camera(),720);
    REQUIRE_FALSE(grid.vertices.empty());REQUIRE_FALSE(grid.indices.empty());
    CHECK(grid.spacing==1);CHECK(grid.vertices.size()<6000);CHECK(grid.indices.size()<9000);
    bool red=false,blue=false,faded=false;
    for(const auto& v:grid.vertices) {
        REQUIRE(v.position.y==0);
        REQUIRE(std::isfinite(v.position.x));REQUIRE(std::isfinite(v.position.z));
        REQUIRE(v.color.a>=0);REQUIRE(v.color.a<=1);
        red|=v.color.r>v.color.b*2;blue|=v.color.b>v.color.r*2;faded|=v.color.a<.02F;
    }
    for(auto i:grid.indices)REQUIRE(i<grid.vertices.size());
    CHECK(red);CHECK(blue);CHECK(faded);
    CHECK(world==EditorGridTests::pose());
}

TEST_CASE("Editor ground grid adapts at distance without unbounded allocation", "[editor-grid]") {
    auto camera=EditorGridTests::camera();camera.farPlane=1e8F;
    float previous=0;
    for(const float height:{.1F,6.0F,80.0F,800.0F,8000.0F,1e6F}) {
        CAPTURE(height);
        const auto grid=Arc::Rendering::buildEditorGroundGrid(EditorGridTests::pose({-height,height,-height}),camera,1080);
        REQUIRE_FALSE(grid.vertices.empty());CHECK(grid.spacing>=previous);previous=grid.spacing;
        CHECK(grid.vertices.size()<6000);CHECK(grid.indices.size()<9000);
        for(const auto& v:grid.vertices)REQUIRE(std::isfinite(v.position.x+v.position.z));
    }
    const auto regular=Arc::Rendering::buildEditorGroundGrid(EditorGridTests::pose(),camera,720);
    const auto highDpi=Arc::Rendering::buildEditorGroundGrid(EditorGridTests::pose(),camera,1440);
    REQUIRE(regular.vertices.size()==highDpi.vertices.size());
    bool thinner=false;
    for(std::size_t i=0;i<regular.vertices.size();i+=4) {
        const auto a=glm::distance(regular.vertices[i].position,regular.vertices[i+3].position);
        const auto b=glm::distance(highDpi.vertices[i].position,highDpi.vertices[i+3].position);
        REQUIRE(b<=a+1e-5F);thinner|=b<a*.75F;
    }
    CHECK(thinner);
}

TEST_CASE("Editor ground grid rejects invalid inputs and accepts orthographic views", "[editor-grid]") {
    auto camera=EditorGridTests::camera();auto pose=EditorGridTests::pose();
    CHECK(Arc::Rendering::buildEditorGroundGrid(pose,camera,0).vertices.empty());
    camera.projectionMode=0;CHECK_FALSE(Arc::Rendering::buildEditorGroundGrid(pose,camera,720).vertices.empty());
    camera=EditorGridTests::camera();camera.farPlane=0;CHECK(Arc::Rendering::buildEditorGroundGrid(pose,camera,720).vertices.empty());
    camera=EditorGridTests::camera();pose[3].x=std::numeric_limits<float>::infinity();
    CHECK(Arc::Rendering::buildEditorGroundGrid(pose,camera,720).vertices.empty());
    pose=EditorGridTests::pose();pose[2]=glm::vec4(0);
    CHECK(Arc::Rendering::buildEditorGroundGrid(pose,camera,720).vertices.empty());
}
