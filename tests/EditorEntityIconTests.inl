#include <Arc/Scene/EditorEntityIcons.h>
#include "../src/ArcRenderer/EntityIconAtlas.h"

TEST_CASE("IMP13 component icons coexist with meshes and share DPI stable nearest picking", "[imp13][spatial]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto near=scene.createEntity("Arbitrary name"),far=scene.createEntity("Camera is only a name");
    scene.addComponent<Scene::CameraComponent>(near).primary=true;
    scene.addComponent<Scene::MeshRendererComponent>(near).meshAsset=Assets::builtinPrimitiveId(Assets::BuiltinPrimitive::Cube);
    scene.addComponent<Scene::LightComponent>(far);
    scene.getComponent<Scene::TransformComponent>(far).translation.z=-2;
    Scene::CameraComponent camera;camera.projectionMode=1;camera.nearPlane=.1F;camera.farPlane=100;
    const auto world=glm::translate(glm::mat4(1),glm::vec3(0,0,8));
    for(bool perspective:{false,true})for(float ratio:{1.F,1.5F,2.F}) {
        camera.projectionMode=perspective?1:0;camera.nearPlane=perspective?.1F:-100;
        Scene::ViewportMetrics metrics{800*ratio,600*ratio,ratio};
        const auto matrices=Scene::cameraMatrices(camera,world,metrics,false);
        auto icons=Scene::editorEntityIcons(scene,matrices,metrics,near.id);
        REQUIRE(icons.size()==2);
        CHECK(icons.back().entity==near);
        CHECK(icons.back().selected);CHECK(icons.back().primary);
        CHECK(icons.back().rect.z==32);CHECK(icons.back().rect.w==32);
        CHECK(Scene::pickEditorEntityIcon(icons,{400,300})==near);
        CHECK(Scene::pickEditorEntityIcon(icons,{384.1F,284.1F})==near);
        CHECK(Scene::pickEditorEntityIcon(icons,{415.9F,315.9F})==near);
        CHECK_FALSE(Scene::pickEditorEntityIcon(icons,{416.1F,300}));
        CHECK_FALSE(Scene::pickEditorEntityIcon(icons,{0,0}));
        CHECK(Scene::editorEntityIcons(scene,matrices,metrics,{},32,false).empty());
        CHECK(scene.hasComponent<Scene::MeshRendererComponent>(near));
        const auto both=scene.addComponent<Scene::LightComponent>(near);
        icons=Scene::editorEntityIcons(scene,matrices,metrics,near.id);
        REQUIRE(icons.size()==3);
        std::vector<Scene::EntityIcon> selected;
        for(const auto& icon:icons)if(icon.entity==near)selected.push_back(icon);
        REQUIRE(selected.size()==2);CHECK(selected[0].rect.x!=selected[1].rect.x);
        for(const auto& icon:selected)CHECK(Scene::pickEditorEntityIcon(selected,{icon.rect.x+16,icon.rect.y+16})==near);
        REQUIRE(scene.removeComponent<Scene::LightComponent>(near));
    }
    scene.addComponent<Scene::LightComponent>(near).type=2;
    scene.getComponent<Scene::LightComponent>(far).type=1;
    const auto matrices=Scene::cameraMatrices(camera,world,{800,600,1},false);
    auto icons=Scene::editorEntityIcons(scene,matrices,{800,600,1});
    bool point=false,spot=false;
    for(const auto& icon:icons){point|=icon.kind==Scene::EntityIconKind::PointLight;spot|=icon.kind==Scene::EntityIconKind::SpotLight;}
    CHECK(point);CHECK(spot);
    scene.getComponent<Scene::TransformComponent>(far).translation.z=10;
    camera.projectionMode=1;camera.nearPlane=.1F;
    CHECK(Scene::editorEntityIcons(scene,Scene::cameraMatrices(camera,world,{800,600,1},false),{800,600,1}).size()==2);
}

TEST_CASE("IMP13 five icon variants share exact logical hit rectangles across atlas tiers", "[imp13][renderer]")
{
    using namespace Arc;
    using namespace Rendering::EntityIconAtlas;
    Scene::Scene scene;
    const auto entity = scene.createEntity();
    Scene::CameraComponent camera;
    for (int column = 0; column < 5; ++column) {
        if (column < 2) scene.addComponent<Scene::CameraComponent>(entity).primary = column == 1;
        else {
            auto& light = scene.addComponent<Scene::LightComponent>(entity);
            light.type = column - 2;
            light.enabled = false;
        }
        for (float dpi : {1.F, 1.5F, 2.F, 3.F, 5.F}) {
            const Scene::ViewportMetrics metrics{800*dpi, 600*dpi, dpi};
            const auto matrices = Scene::cameraMatrices(camera, glm::mat4(1), metrics, false);
            for (bool selected : {false, true}) {
                const auto icons = Scene::editorEntityIcons(scene, matrices, metrics, selected ? entity.id : Core::Uuid{});
                REQUIRE(icons.size() == 1);
                const auto& icon = icons.front();
                CHECK(icon.enabled == (column < 2));
                CHECK(icon.rect == glm::vec4(384,284,32,32));
                CHECK(Scene::pickEditorEntityIcon(icons,{400,300}) == entity);
                CHECK(Scene::pickEditorEntityIcon(icons,{415.9F,315.9F}) == entity);
                CHECK_FALSE(Scene::pickEditorEntityIcon(icons,{400,316.1F}));
                const auto size = sourceSize(icon.rect.z * dpi);
                REQUIRE(size == (dpi == 1 ? 32U : dpi <= 2 ? 64U : dpi == 3 ? 128U : 256U));
                const float stride = float(size+2);
                const auto pixels = uv(icon,size) * stride * glm::vec4(5,2,5,2);
                const glm::vec2 start(column*stride+1, selected ? stride+1 : 1);
                CHECK(glm::length(pixels-glm::vec4(start,start+float(size))) < 0.001F);
            }
        }
        if (column < 2) REQUIRE(scene.removeComponent<Scene::CameraComponent>(entity));
        else REQUIRE(scene.removeComponent<Scene::LightComponent>(entity));
    }
}

TEST_CASE("IMP13 camera frusta retain near far extents and parent transforms", "[imp13][spatial]")
{
    using namespace Arc;
    Scene::CameraComponent camera;camera.projectionMode=1;camera.nearPlane=1;camera.farPlane=10;camera.verticalFovRadians=glm::radians(90.F);
    const auto world=glm::translate(glm::mat4(1),glm::vec3(2,3,4));
    auto lines=Scene::editorCameraFrustum(camera,world,2);
    REQUIRE(lines.size()==12);
    CHECK(glm::length(lines[0].a-glm::vec3(0,2,3))<1e-4F);
    CHECK(glm::length(lines[4].a-glm::vec3(-18,-7,-6))<1e-4F);
    camera.projectionMode=0;camera.orthographicHeight=4;
    lines=Scene::editorCameraFrustum(camera,world,2,false);
    REQUIRE(lines.size()==4);CHECK(lines[0].a==glm::vec3(-2,1,4));
    CHECK(Scene::editorCameraFrustum(camera,world,0).empty());
}

TEST_CASE("IMP13 signed orthographic planes and perspective connectors follow the selected camera parent", "[imp13][spatial]")
{
    using namespace Arc;
    Scene::Scene scene;
    const auto parent = scene.createEntity(), child = scene.createEntity();
    REQUIRE(scene.setParent(child,parent));
    auto& camera = scene.addComponent<Scene::CameraComponent>(child);
    camera.orthographicHeight = 10;
    camera.nearPlane = -1;
    camera.farPlane = 1;
    const auto lines = [&] { return Scene::editorCameraFrustum(camera,scene.worldTransform(child),1.F); };
    const auto original = lines();
    REQUIRE(original.size() == 12);
    CHECK(original[0].a == glm::vec3(-5,-5,1));
    CHECK(original[4].a == glm::vec3(-5,-5,-1));
    scene.getComponent<Scene::TransformComponent>(parent).rotation = glm::angleAxis(glm::radians(180.F),glm::vec3(0,1,0));
    const auto reversed = lines();
    REQUIRE(reversed.size() == 12);
    for (unsigned i=0; i<4; ++i) {
        CHECK(std::abs(reversed[i].a.z+1) < 1e-5F);
        CHECK(std::abs(reversed[i+4].a.z-1) < 1e-5F);
        const auto& connector = reversed[i+8];
        CHECK(std::any_of(reversed.begin(), reversed.begin()+4, [&](const auto& edge) {
            return edge.a == connector.a;
        }));
        CHECK(glm::length(connector.b - connector.a - glm::vec3(0,0,2)) < 1e-5F);
    }
    camera.projectionMode = 1;
    camera.nearPlane = 1;
    camera.farPlane = 6;
    const auto perspective = lines();
    REQUIRE(perspective.size() == 12);
    for (unsigned i=8; i<12; ++i) {
        CHECK(std::abs(perspective[i].a.z-1) < 1e-5F);
        CHECK(glm::length(perspective[i].b - perspective[i].a*6.F) < 1e-5F);
    }
}

TEST_CASE("IMP13 icon placement follows hierarchy without requiring a mesh and rejects invalid views", "[imp13][spatial]")
{
    using namespace Arc;
    Scene::Scene scene;const auto parent=scene.createEntity("Mesh only"),child=scene.createEntity("Unrelated name");
    scene.addComponent<Scene::MeshRendererComponent>(parent);
    scene.addComponent<Scene::CameraComponent>(child);
    REQUIRE(scene.setParent(child,parent));
    scene.getComponent<Scene::TransformComponent>(parent).translation={1,2,0};
    scene.getComponent<Scene::TransformComponent>(child).translation={1,0,0};
    Scene::CameraComponent view;view.nearPlane=-100;view.farPlane=100;
    const Scene::ViewportMetrics metrics{800,600,1};
    const auto matrices=Scene::cameraMatrices(view,glm::mat4(1),metrics,false);
    const auto icons=Scene::editorEntityIcons(scene,matrices,metrics);
    REQUIRE(icons.size()==1);CHECK(icons[0].entity==child);
    const auto screen=Scene::worldToScreen(matrices,metrics,{2,2,0});REQUIRE(screen);
    CHECK(glm::length(glm::vec2(icons[0].rect)+glm::vec2(16)-glm::vec2(*screen))<1e-4F);
    CHECK(Scene::editorEntityIcons(scene,matrices,{0,600,1}).empty());
    CHECK(Scene::editorEntityIcons(scene,matrices,metrics,{},-1).empty());
    REQUIRE(scene.removeComponent<Scene::CameraComponent>(child));
    CHECK(Scene::editorEntityIcons(scene,matrices,metrics).empty());
}
