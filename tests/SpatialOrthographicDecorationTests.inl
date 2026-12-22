#include <Arc/Scene/TransformGizmo.h>
#include <glm/ext/matrix_transform.hpp>

namespace SpatialOrthographicTests {
inline glm::mat4 topView(float distance) {
    return glm::inverse(glm::lookAt(glm::vec3(0,distance,0),glm::vec3(0),glm::vec3(0,0,-1)));
}
}

TEST_CASE("Spatial orthographic ground grid covers zoomed views without perspective depth limits", "[editor-grid][spatial-orthographic][renderer]") {
    using namespace Arc;Scene::CameraComponent camera;camera.projectionMode=0;camera.nearPlane=.05F;camera.farPlane=2000;
    const auto pose=SpatialOrthographicTests::topView(20);
    for(float height:{.01F,1.0F,20.0F,1000.0F,20000.0F})for(float aspect:{.5F,1.0F,3.0F}) {
        CAPTURE(height,aspect);camera.orthographicHeight=height;
        const auto grid=Rendering::buildEditorGroundGrid(pose,camera,720,aspect);REQUIRE_FALSE(grid.vertices.empty());
        CHECK(grid.vertices.size()<6000);CHECK(grid.indices.size()<9000);CHECK(std::isfinite(grid.spacing));CHECK(grid.spacing>0);
        glm::vec2 low(std::numeric_limits<float>::max()),high(-std::numeric_limits<float>::max());
        for(const auto& vertex:grid.vertices){REQUIRE(Physics::finiteVector(vertex.position));CHECK(vertex.position.y==0);low=glm::min(low,glm::vec2(vertex.position.x,vertex.position.z));high=glm::max(high,glm::vec2(vertex.position.x,vertex.position.z));}
        CHECK(low.x<=-height*aspect*.5F);CHECK(high.x>=height*aspect*.5F);CHECK(low.y<=-height*.5F);CHECK(high.y>=height*.5F);
        for(auto index:grid.indices)REQUIRE(index<grid.vertices.size());
    }
}

TEST_CASE("Spatial orthographic grid width and coverage depend on zoom rather than camera distance or FOV", "[editor-grid][spatial-orthographic][renderer]") {
    using namespace Arc;Scene::CameraComponent camera;camera.projectionMode=0;camera.nearPlane=.05F;camera.farPlane=2000;camera.orthographicHeight=20;
    const auto first=Rendering::buildEditorGroundGrid(SpatialOrthographicTests::topView(10),camera,720,16.0F/9);
    camera.verticalFovRadians=2.0F;
    const auto second=Rendering::buildEditorGroundGrid(SpatialOrthographicTests::topView(200),camera,720,16.0F/9);
    REQUIRE_FALSE(first.vertices.empty());REQUIRE(first.vertices.size()==second.vertices.size());CHECK(first.indices==second.indices);CHECK(first.spacing==second.spacing);
    for(std::size_t i=0;i<first.vertices.size();++i){CHECK(first.vertices[i].position==second.vertices[i].position);CHECK(first.vertices[i].color==second.vertices[i].color);}
    const auto highDpi=Rendering::buildEditorGroundGrid(SpatialOrthographicTests::topView(200),camera,1440,16.0F/9);
    REQUIRE(highDpi.vertices.size()==second.vertices.size());
    for(std::size_t i=0;i<second.vertices.size();i+=4) {
        const float width=glm::distance(second.vertices[i].position,second.vertices[i+3].position),narrow=glm::distance(highDpi.vertices[i].position,highDpi.vertices[i+3].position);
        CHECK(std::abs(width-2*narrow)<1e-5F);
    }
    for(float invalid:{0.0F,-1.0F,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
        CHECK(Rendering::buildEditorGroundGrid(SpatialOrthographicTests::topView(10),camera,720,invalid).vertices.empty());
}

TEST_CASE("Spatial orthographic ground grid stays finite near the horizon", "[editor-grid][spatial-orthographic][renderer]") {
    using namespace Arc;Scene::CameraComponent camera;camera.projectionMode=0;camera.nearPlane=.05F;camera.farPlane=2000;camera.orthographicHeight=40;
    for(float elevation:{0.0F,.00001F,.01F,1.0F,10.0F}) {
        const auto pose=glm::inverse(glm::lookAt(glm::vec3(0,elevation,10),glm::vec3(0,elevation,0),glm::vec3(0,1,0)));
        const auto grid=Rendering::buildEditorGroundGrid(pose,camera,720,2);
        REQUIRE_FALSE(grid.vertices.empty());CHECK(grid.vertices.size()<6000);CHECK(grid.indices.size()<9000);
        for(const auto& vertex:grid.vertices)REQUIRE(Physics::finiteVector(vertex.position));
    }
}

TEST_CASE("Spatial orthographic Gizmos retain pixel size across zoom distance tools and entity scale", "[spatial-orthographic][gizmo][renderer]") {
    using namespace Arc;
    for(float height:{.01F,1.0F,20.0F,10000.0F})for(float distance:{1.0F,20.0F,1000.0F})for(int tool:{0,1,2}) {
        CAPTURE(height,distance,tool);Scene::CameraComponent camera;camera.projectionMode=0;camera.orthographicHeight=height;camera.nearPlane=.05F;camera.farPlane=2000;
        const glm::vec3 eye(0,0,distance);const auto pose=glm::translate(glm::mat4(1),eye);
        const auto matrices=Scene::cameraMatrices(camera,pose,{1280,720,1},false);
        const auto screen=[&](glm::vec3 p){const auto clip=matrices.projection*matrices.view*glm::vec4(p,1);return glm::vec2(clip)/clip.w*glm::vec2(1280,720)*.5F;};
        for(float scale:{.001F,1.0F,1000.0F}) {
            const auto world=glm::scale(glm::mat4(1),glm::vec3(scale));
            const auto drawn=Scene::transformGizmoSegments(world,eye,tool,true,height);
            REQUIRE_FALSE(drawn.empty());
            float minX=std::numeric_limits<float>::max(),maxX=-std::numeric_limits<float>::max();
            for(std::size_t i=0;i<drawn.size();++i) {
                const auto& segment=drawn[i];REQUIRE(Physics::finiteVector(segment.from));REQUIRE(Physics::finiteVector(segment.to));CHECK(segment.thickness>0);
                for(auto p:{segment.from,segment.to}){const float x=screen(p).x;minX=std::min(minX,x);maxX=std::max(maxX,x);}
            }
            const float expected=720*.12F*(tool==1?1.7F:tool==2?1.04F:1.1F);
            CHECK(std::abs((maxX-minX)-expected)<.02F);
        }
    }
}

TEST_CASE("Spatial Gizmo perspective callers remain compatible and invalid orthographic sizes produce no geometry", "[spatial-orthographic][gizmo][renderer]") {
    using namespace Arc;
    for(float distance:{.01F,1.0F,100.0F,10000.0F}) {
        const glm::vec3 origin(0),eye(0,0,distance);
        CHECK(Scene::gizmoLength(origin,eye)==std::clamp(distance*.12F,.2F,100.0F));
        const auto legacy=Scene::transformGizmoSegments(glm::mat4(1),eye,0);
        const auto explicitPerspective=Scene::transformGizmoSegments(glm::mat4(1),eye,0,{},std::nullopt);
        REQUIRE(legacy.size()==explicitPerspective.size());
        for(std::size_t i=0;i<legacy.size();++i){CHECK(legacy[i].from==explicitPerspective[i].from);CHECK(legacy[i].to==explicitPerspective[i].to);CHECK(legacy[i].thickness==explicitPerspective[i].thickness);}
    }
    for(float height:{0.0F,-1.0F,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
        CHECK(Scene::transformGizmoSegments(glm::mat4(1),{0,0,10},0,{},height).empty());
}
