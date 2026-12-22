#include <Arc/Renderer/GizmoOverlay.h>
#include <Arc/Renderer/OverlayPass.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Gizmo9ATests {
using namespace Arc;
inline Scene::GizmoGeometryOptions options() {Scene::GizmoGeometryOptions o;o.orthographicHeight=10.F;return o;}
inline std::vector<Scene::GizmoTriangle> part(std::span<const Scene::GizmoTriangle> geometry,Scene::GizmoPart part) {
    std::vector<Scene::GizmoTriangle> result;for(const auto& t:geometry)if(t.part==part)result.push_back(t);return result;
}
inline void valid(std::span<const Scene::GizmoTriangle> geometry) {
    REQUIRE_FALSE(geometry.empty());CHECK(geometry.size()<2500);
    for(const auto& t:geometry) {
        REQUIRE(Scene::GizmoGeometryDetail::finite(t.a));REQUIRE(Scene::GizmoGeometryDetail::finite(t.b));REQUIRE(Scene::GizmoGeometryDetail::finite(t.c));
        CHECK(glm::length(glm::cross(t.b-t.a,t.c-t.a))>0);CHECK(t.opacity>0);CHECK(t.opacity<=1);
    }
}
}

TEST_CASE("9A part values view defaults and legacy active fallback remain compatible", "[gizmo9a][renderer][transform-tools]") {
    using namespace Arc;using Scene::GizmoPart;
    CHECK(static_cast<int>(GizmoPart::AxisX)==0);CHECK(static_cast<int>(GizmoPart::AxisY)==1);CHECK(static_cast<int>(GizmoPart::AxisZ)==2);
    CHECK(Scene::gizmoPartAxes(GizmoPart::PlaneXY)==std::array<int,2>{0,1});CHECK(Scene::gizmoPartAxes(GizmoPart::PlaneYZ)==std::array<int,2>{1,2});CHECK(Scene::gizmoPartAxes(GizmoPart::PlaneXZ)==std::array<int,2>{0,2});
    Rendering::EditorSceneView view;CHECK(view.gizmoHoveredPart==-1);CHECK(view.gizmoActivePart==-1);CHECK_FALSE(view.gizmoDragStartDir);CHECK_FALSE(view.gizmoDragAngleRad);CHECK(view.overlayTriangles.empty());
    CHECK(Rendering::effectiveGizmoActivePart(view)==GizmoPart::None);view.gizmoAxis=2;CHECK(Rendering::effectiveGizmoActivePart(view)==GizmoPart::AxisZ);
    view.gizmoActivePart=3;CHECK(Rendering::effectiveGizmoActivePart(view)==GizmoPart::PlaneXY);view.gizmoActivePart=77;CHECK(Rendering::effectiveGizmoActivePart(view)==GizmoPart::None);
    Rendering::OverlayTriangle triangle;CHECK(triangle.a==glm::vec3(0));CHECK(triangle.color==glm::vec4(1));
}

TEST_CASE("9A Move and Scale share solid axes plane handles and centre with double sided picking", "[gizmo9a][renderer][transform-tools]") {
    using namespace Arc;using Scene::GizmoPart;
    for(int tool:{0,2}) {
        const auto mesh=Scene::buildTransformGizmoGeometry(glm::mat4(1),{4,5,6},tool,Gizmo9ATests::options());Gizmo9ATests::valid(mesh);
        for(int part=0;part<=6;++part)CHECK_FALSE(Gizmo9ATests::part(mesh,static_cast<GizmoPart>(part)).empty());
        const float length=1.2F;
        for(auto plane:{GizmoPart::PlaneXY,GizmoPart::PlaneYZ,GizmoPart::PlaneXZ}) {
            const auto axes=Scene::gizmoPartAxes(plane);glm::vec3 point(0),normal(0);point[axes[0]]=point[axes[1]]=length*(tool==0?.33F:.275F);normal[3-axes[0]-axes[1]]=1;
            for(float side:{-1.F,1.F})CHECK(Scene::pickGizmoGeometry(mesh,point+normal*10.F*side,-normal*side).part==plane);
        }
        CHECK(Scene::pickGizmoGeometry(mesh,{0,0,10},{0,0,-4}).part==GizmoPart::Center);
        for(int axis=0;axis<3;++axis) {
            glm::vec3 target(0),ray(0);target[axis]=length*.95F;ray[(axis+1)%3]=1;
            CHECK(Scene::pickGizmoGeometry(mesh,target+ray*10.F,-ray).part==static_cast<GizmoPart>(axis));
        }
        CHECK(Scene::pickGizmoGeometry(mesh,{10,10,10},{0,0,-1}).part==GizmoPart::None);
        CHECK(Scene::pickGizmoGeometry(mesh,{0,0,0},{0,0,0}).part==GizmoPart::None);
    }
}

TEST_CASE("9A Move plane fill uses 24 to 42 percent and Scale uses 45 degree bands", "[gizmo9a][renderer][transform-tools]") {
    using namespace Arc;
    for(int tool:{0,2}) {
        const auto mesh=Scene::buildTransformGizmoGeometry(glm::mat4(1),{3,4,5},tool,Gizmo9ATests::options());
        auto plane=Gizmo9ATests::part(mesh,Scene::GizmoPart::PlaneXY);REQUIRE_FALSE(plane.empty());
        if(tool==0) {
            int fill=0;for(const auto& t:plane)if(t.opacity==.28F){++fill;for(auto p:{t.a,t.b,t.c}){CHECK(p.z==0);CHECK(p.x>=1.2F*.24F-1e-6F);CHECK(p.x<=1.2F*.42F+1e-6F);CHECK(p.y>=1.2F*.24F-1e-6F);CHECK(p.y<=1.2F*.42F+1e-6F);}}CHECK(fill==2);
        } else {
            for(const auto& t:plane)for(auto p:{t.a,t.b,t.c}){CHECK(p.z==0);CHECK(std::abs(p.x+p.y-1.2F*.55F)<1.2F*.03F);}
        }
    }
}

TEST_CASE("9A rotation quarters face all camera octants with local mirrored transforms", "[gizmo9a][renderer][transform-tools]") {
    using namespace Arc;
    const auto world=glm::translate(glm::mat4(1),{2,3,4})*glm::mat4_cast(glm::angleAxis(.63F,glm::normalize(glm::vec3(1,2,3))))*glm::scale(glm::mat4(1),{2,-3,4});
    const glm::vec3 origin(world[3]);
    for(int x:{-1,1})for(int y:{-1,1})for(int z:{-1,1}) {
        const auto eye=origin+glm::vec3(x*5,y*6,z*7);auto options=Gizmo9ATests::options();options.local=true;
        const auto mesh=Scene::buildTransformGizmoGeometry(world,eye,1,options);Gizmo9ATests::valid(mesh);CHECK(mesh.size()==144);
        for(int axis=0;axis<3;++axis) {
            const auto ring=Gizmo9ATests::part(mesh,static_cast<Scene::GizmoPart>(axis));REQUIRE(ring.size()==48);
            const auto normal=Scene::gizmoDirection(world,axis,1,true);
            auto u=Scene::gizmoDirection(world,(axis+1)%3,1,true);u=glm::normalize(u-normal*glm::dot(normal,u));auto v=glm::normalize(glm::cross(normal,u));
            if(glm::dot(eye-origin,u)<0)u=-u;if(glm::dot(eye-origin,v)<0)v=-v;
            for(const auto& t:ring)for(auto p:{t.a,t.b,t.c}){p-=origin;CHECK(std::abs(glm::dot(p,normal))<2e-6F);CHECK(glm::dot(p,u)>-2e-6F);CHECK(glm::dot(p,v)>-2e-6F);}
            const auto& t=ring[20];const auto point=(t.a+t.b+t.c)/3.F;
            CHECK(Scene::pickGizmoGeometry(mesh,point+normal*.2F,-normal).part==static_cast<Scene::GizmoPart>(axis));
        }
    }
}

TEST_CASE("9A active rotation expands full ring ticks signed fan and pointers", "[gizmo9a][renderer][transform-tools]") {
    using namespace Arc;using Scene::GizmoPart;
    for(int axis=0;axis<3;++axis)for(float angle:{-8.F,-1.57F,0.F,1.57F,8.F}) {
        auto options=Gizmo9ATests::options();options.activePart=static_cast<GizmoPart>(axis);options.dragStartDir=glm::vec3(0);(*options.dragStartDir)[(axis+1)%3]=1;options.dragAngleRad=angle;
        const auto mesh=Scene::buildTransformGizmoGeometry(glm::mat4(1),{3,4,5},1,options);Gizmo9ATests::valid(mesh);
        auto ring=Gizmo9ATests::part(mesh,options.activePart);CHECK(ring.size()>=244);
        glm::vec3 low(100),high(-100);int fan=0,pointers=0;
        for(const auto& t:ring) {
            for(auto p:{t.a,t.b,t.c}){CHECK(std::abs(p[axis])<1e-5F);low=glm::min(low,p);high=glm::max(high,p);}
            if(t.opacity==.32F)++fan;if(t.colorAxis==-2&&t.opacity==1)++pointers;
        }
        CHECK(low[(axis+1)%3]<-1);CHECK(high[(axis+1)%3]>1);CHECK(pointers==4);
        if(angle!=0)CHECK(fan>0);else CHECK(fan==0);
        for(int other=0;other<3;++other)if(other!=axis)CHECK(Gizmo9ATests::part(mesh,static_cast<GizmoPart>(other)).size()==48);
    }
}

TEST_CASE("9A orthographic solid geometry is scale and distance independent and rejects invalid input", "[gizmo9a][renderer][transform-tools]") {
    using namespace Arc;auto options=Gizmo9ATests::options();options.towardCamera=glm::vec3(0,0,1);
    for(int tool:{0,1,2}) {
        const auto reference=Scene::buildTransformGizmoGeometry(glm::mat4(1),{0,0,1},tool,options);
        for(float scale:{.001F,1.F,1000.F}) {
            const auto mesh=Scene::buildTransformGizmoGeometry(glm::scale(glm::mat4(1),glm::vec3(scale)),{0,0,1000},tool,options);
            REQUIRE(mesh.size()==reference.size());for(std::size_t i=0;i<mesh.size();++i){CHECK(glm::distance(mesh[i].a,reference[i].a)<1e-6F);CHECK(glm::distance(mesh[i].b,reference[i].b)<1e-6F);CHECK(glm::distance(mesh[i].c,reference[i].c)<1e-6F);}
        }
    }
    for(float invalid:{0.F,-1.F,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){options.orthographicHeight=invalid;CHECK(Scene::buildTransformGizmoGeometry(glm::mat4(1),{3,4,5},0,options).empty());}
    CHECK(Scene::buildTransformGizmoGeometry(glm::mat4(1),{3,4,5},9).empty());
    auto bad=glm::mat4(1);bad[1].x=std::numeric_limits<float>::quiet_NaN();CHECK(Scene::buildTransformGizmoGeometry(bad,{3,4,5},0).empty());
}

TEST_CASE("9A 2D Move uses flat sharp arrows and the same XY plane picking", "[gizmo9a][renderer][transform-tools]") {
    using namespace Arc;using Scene::GizmoPart;const glm::vec3 origin(2,3,4);
    const auto mesh=Scene::buildMoveGizmo2DGeometry(origin,2);Gizmo9ATests::valid(mesh);
    for(const auto& t:mesh){CHECK(t.part!=GizmoPart::AxisZ);CHECK(t.part!=GizmoPart::PlaneYZ);CHECK(t.part!=GizmoPart::PlaneXZ);for(auto p:{t.a,t.b,t.c})CHECK(p.z==origin.z);}
    for(auto [point,part]:std::array<std::pair<glm::vec3,GizmoPart>,4>{{{{1.9F,0,10},GizmoPart::AxisX},{{0,1.9F,10},GizmoPart::AxisY},{{.66F,.66F,10},GizmoPart::PlaneXY},{{0,0,10},GizmoPart::Center}}})
        CHECK(Scene::pickGizmoGeometry(mesh,origin+point,{0,0,-1}).part==part);
    CHECK(Scene::buildMoveGizmo2DGeometry(origin,0).empty());
}

TEST_CASE("9A overlay palette linked plane highlighting dimming lighting and upload remain deterministic", "[gizmo9a][renderer][overlay-triangle]") {
    using namespace Arc;using Scene::GizmoPart;
    Scene::GizmoTriangle t{{0,0,0},{1,0,0},{0,1,0},GizmoPart::AxisX,0,1,false};
    CHECK(Rendering::gizmoPartColor(t,GizmoPart::None,GizmoPart::None)==glm::vec4(229/255.F,57/255.F,53/255.F,1));
    const auto yellow=glm::vec4(1,213/255.F,79/255.F,1);
    CHECK(Rendering::gizmoPartColor(t,GizmoPart::PlaneXY,GizmoPart::None)==yellow);
    CHECK(Rendering::gizmoPartColor(t,GizmoPart::None,GizmoPart::PlaneXZ)==yellow);
    CHECK(Rendering::gizmoPartColor(t,GizmoPart::AxisX,GizmoPart::AxisY).a==.35F);
    t.shaded=true;const auto lit=Rendering::gizmoPartColor(t,GizmoPart::None,GizmoPart::None);CHECK(lit.r<=229/255.F);CHECK(lit.r>=229/255.F*.72F);
    t.shaded=false;t.part=GizmoPart::PlaneXY;t.opacity=.28F;CHECK(Rendering::gizmoPartColor(t,GizmoPart::None,GizmoPart::None).a==.28F);
    const std::array<Rendering::OverlayTriangle,2> triangles{{{{0,0,1},{1,0,1},{0,1,1},{1,.5F,0,.5F}},{{0,0,2},{0,1,2},{1,0,2},{0,1,0,1}}}};
    const auto vertices=Rendering::buildOverlayTriangleVertices(triangles);REQUIRE(vertices.size()==6);
    CHECK(vertices[0].color==0x800080ffU);CHECK(vertices[3].color==0xff00ff00U);CHECK(vertices[0].z==1);CHECK(vertices[3].z==2); // Both windings retained.
    for(const auto& v:vertices){CHECK(v.u==0);CHECK(v.v==0);}
    auto invalid=triangles[0];invalid.a.x=std::numeric_limits<float>::quiet_NaN();CHECK(Rendering::buildOverlayTriangleVertices(std::span(&invalid,1)).empty());
    invalid=triangles[0];invalid.color.a=0;CHECK(Rendering::buildOverlayTriangleVertices(std::span(&invalid,1)).empty());
    invalid=triangles[0];invalid.b=invalid.a;CHECK(Rendering::buildOverlayTriangleVertices(std::span(&invalid,1)).empty());
    std::vector<Rendering::OverlayTriangle> large(Rendering::maximumOverlayTrianglesPerBatch+1,triangles[0]);CHECK(Rendering::buildOverlayTriangleVertices(large).size()==large.size()*3);
    const auto geometry=Scene::buildTransformGizmoGeometry(glm::mat4(1),{0,0,10},0,Gizmo9ATests::options());
    const auto overlay=Rendering::buildGizmoOverlayTriangles(geometry,GizmoPart::None,GizmoPart::None,glm::mat4(1));
    REQUIRE(overlay.size()==geometry.size());CHECK(Rendering::buildOverlayTriangleVertices(overlay).size()==overlay.size()*3);
    CHECK(glm::length(overlay.back().a)<=1.2F*.075F+1e-5F); // Centre is drawn above a foreshortened axis.
    CHECK((Rendering::overlayTriangleRenderState&BGFX_STATE_WRITE_Z)==0);
    CHECK((Rendering::overlayTriangleRenderState&BGFX_STATE_DEPTH_TEST_MASK)==0);
    CHECK((Rendering::overlayTriangleRenderState&BGFX_STATE_CULL_MASK)==0);
    CHECK((Rendering::overlayTriangleRenderState&BGFX_STATE_BLEND_MASK)==BGFX_STATE_BLEND_ALPHA);
    CHECK((Rendering::overlayTriangleRenderState&BGFX_STATE_MSAA)!=0);
}
