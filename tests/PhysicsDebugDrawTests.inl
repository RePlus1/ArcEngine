#include <Arc/Renderer/PhysicsDebugDraw.h>

TEST_CASE("IMP03 collider lines keep pixel width across perspective depth zoom and viewport sizes", "[imp03][renderer]")
{
    using namespace Arc;
    for(bool homogeneous:{false,true})for(int projection:{0,1})for(unsigned height:{360u,1440u}) {
        Scene::CameraComponent camera;camera.projectionMode=projection;camera.nearPlane=.1F;camera.farPlane=1000;camera.orthographicHeight=20;
        const unsigned width=height*16/9;
        const auto matrices=Scene::cameraMatrices(camera,glm::mat4(1),{float(width),float(height),1},homogeneous);
        const auto vp=matrices.projection*matrices.view,ivp=glm::inverse(vp);
        for(float distance:{1.0F,10.0F,100.0F}) {
            CAPTURE(homogeneous,projection,height,distance);
            Physics::DebugLine line{{-.5F,0,-distance},{.5F,.3F,-distance*2},{.2F,1,.4F,1},Scene::PhysicsBackend::Jolt};
            const auto quad=Rendering::buildPhysicsDebugQuad(line,vp,ivp,width,height,homogeneous);REQUIRE(quad);
            const auto screen=[&](glm::vec3 p){const auto clip=vp*glm::vec4(p,1);return glm::vec2(clip)/clip.w*glm::vec2(width,height)*.5F;};
            CHECK(std::abs(glm::length(screen(quad->corners[3])-screen(quad->corners[0]))-1.5F)<.002F);
            CHECK(std::abs(glm::length(screen(quad->corners[2])-screen(quad->corners[1]))-1.5F)<.002F);
        }
    }
}

TEST_CASE("IMP03 debug lines clip at camera planes and reject invalid or invisible geometry", "[imp03][renderer]")
{
    using namespace Arc;Scene::CameraComponent camera;camera.projectionMode=1;camera.nearPlane=.1F;camera.farPlane=100;
    for(bool homogeneous:{false,true}) {
        const auto matrices=Scene::cameraMatrices(camera,glm::mat4(1),{1280,720,1},homogeneous);
        const auto vp=matrices.projection*matrices.view,ivp=glm::inverse(vp);
        Physics::DebugLine line{{-1,0,1},{1,0,-5},{1,1,1,1},Scene::PhysicsBackend::Jolt};
        const auto clipped=Rendering::buildPhysicsDebugQuad(line,vp,ivp,1280,720,homogeneous);REQUIRE(clipped);
        for(auto p:clipped->corners){CHECK(Physics::finiteVector(p));CHECK(-p.z>=camera.nearPlane-1e-5F);}
        line.from={-1,0,1};line.to={1,0,2};CHECK_FALSE(Rendering::buildPhysicsDebugQuad(line,vp,ivp,1280,720,homogeneous));
        line.from={-1,0,-200};line.to={1,0,-300};CHECK_FALSE(Rendering::buildPhysicsDebugQuad(line,vp,ivp,1280,720,homogeneous));
        line.from={0,0,-1};line.to=line.from;CHECK_FALSE(Rendering::buildPhysicsDebugQuad(line,vp,ivp,1280,720,homogeneous));
        line.to={1,0,-1};CHECK_FALSE(Rendering::buildPhysicsDebugQuad(line,vp,ivp,1280,0,homogeneous));
        line.from.x=std::numeric_limits<float>::quiet_NaN();CHECK_FALSE(Rendering::buildPhysicsDebugQuad(line,vp,ivp,1280,720,homogeneous));
    }
    const Physics::DebugLine line{{0,0,0},{1,0,0},{.2F,1,.4F,.7F},Scene::PhysicsBackend::Jolt};
    const auto style=Rendering::physicsDebugStyle(line);CHECK(style.xray);CHECK(style.visible.a==1);CHECK(style.occluded.a==.25F);
    CHECK(glm::length(glm::vec3(style.occluded))<glm::length(glm::vec3(style.visible)));
    auto planar=line;planar.backend=Scene::PhysicsBackend::Box2D;const auto overlay=Rendering::physicsDebugStyle(planar);
    CHECK_FALSE(overlay.xray);CHECK(overlay.visible==planar.color);
}
