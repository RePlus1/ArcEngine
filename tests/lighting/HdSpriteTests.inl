#include <Arc/Renderer/RenderSnapshot.h>
#include <glm/ext/matrix_transform.hpp>

TEST_CASE("HD sprites preserve old drawing policy and reject malformed axes", "[hd2d]")
{
    using namespace Arc::Scene;
    Arc::Scene::Scene scene;
    const auto entity=scene.createEntity();
    auto& s=scene.addComponent<SpriteComponent>(entity);
    for (bool face:{false,true}) {
        s.billboard=face;
        auto old=SceneSerializer::serialize(scene);
        old.replace(0,12,"ARC_SCENE 26");
        auto restored=SceneSerializer::deserialize(old);
        REQUIRE(restored);
        const auto& r=restored.scene->getComponent<SpriteComponent>(entity);
        CHECK(r.billboard==face);
        CHECK_FALSE(r.castShadows);
        CHECK(r.receiveShadows);
        CHECK(r.billboardLock==0);
    }
    s.castShadows=true;
    s.receiveShadows=false;
    s.billboardLock=2;
    s.billboardAxis={1,2,3};
    s.uvRect={0,0,.5F,1};
    auto data=SceneSerializer::serialize(scene);
    auto copy=SceneSerializer::deserialize(data);
    REQUIRE(copy);
    CHECK(SceneSerializer::serialize(*copy.scene)==data);
    auto pos=data.find("sprite3D ");
    REQUIRE(pos!=std::string::npos);
    for(auto bad:{"sprite3D 2 0 2 1 2 3","sprite3D 1 0 3 1 2 3","sprite3D 1 0 2 0 0 0",
                  "sprite3D 1 0 2 0 0 0.00001","sprite3D 0 2 0 1 0 0"}) {
        auto broken=data;
        broken.replace(pos,data.find('\n',pos)-pos,bad);
        CHECK_FALSE(SceneSerializer::deserialize(broken));
    }
}

TEST_CASE("Two viewport sprite poses share picking and preserve transforms", "[hd2d]")
{
    using namespace Arc::Scene;
    Arc::Scene::Scene scene;
    const auto entity=scene.createEntity();
    auto& s=scene.addComponent<SpriteComponent>(entity);
    s.size={2,1};
    s.depthMode=1;
    s.billboard=true;
    scene.getComponent<TransformComponent>(entity).scale={-1,1,1};
    const auto original=scene.worldTransform(entity);
    const ViewportMetrics viewport{1280,720,1};
    for (int mode:{0,1,2}) {
        s.billboardLock=mode;
        s.billboardAxis={1,3,0};
        Arc::Rendering::RenderSnapshot snapshot;
        snapshot.capture(scene,entity.id);
        for(int projection:{0,1}) for(auto eye:{glm::vec3(0,1,5),glm::vec3(5,1,0)}) {
            CameraComponent lens;
            lens.projectionMode=projection;
            lens.nearPlane=.1F; lens.farPlane=50;
            const auto camera=cameraMatrices(lens,glm::inverse(glm::lookAtRH(eye,glm::vec3(0),glm::vec3(0,1,0))),viewport,false);
            std::vector<Arc::Rendering::PreparedSprite> prepared;
            Arc::Rendering::prepareSprites(snapshot,camera.view,camera.projection*camera.view,false,prepared);
            REQUIRE(prepared.size()==1);
            const auto m=prepared.front().model;
            CHECK(glm::determinant(m)<0);
            if(mode) CHECK(glm::length(glm::vec3(m[1])-glm::normalize(mode==1?glm::vec3(0,1,0):s.billboardAxis))<1e-5F);
            for(float u:{.45F,.56F}) {
                auto pt=worldToScreen(camera,viewport,glm::vec3(m*glm::vec4(u,0,0,1)));
                REQUIRE(pt);
                CHECK((raycastSprites(scene,camera,viewport,{pt->x,pt->y})==entity)==(u<.5F));
            }
            CHECK(scene.worldTransform(entity)==original);
        }
    }
    s.billboardLock=1;
    const auto pole=spriteModel(s,original,glm::lookAtRH(glm::vec3(0,4,0),glm::vec3(0),glm::vec3(0,0,1)));
    CHECK(std::abs(glm::determinant(pole)+2)<1.e-5F);
}
