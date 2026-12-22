#include <Arc/Renderer/EditorPicking.h>
#include <chrono>
#include <iostream>

TEST_CASE("BE038 selected origins share drawing but never acquire disabled hit areas","[be038]")
{
    using namespace Arc;
    using H=Scene::ViewportHelper;
    Scene::Scene scene;
    const auto a=scene.createEntity("empty"),b=scene.createEntity("empty");
    const auto settings=newViewportSettings();
    const auto id=Core::Uuid::generate();
    Editor::ViewportPreferences prefs(settings);
    CHECK_FALSE(prefs.enabled(H::Origin));
    prefs.setEnabled(H::TransformGizmo,false);
    const auto before=Scene::SceneSerializer::serialize(scene);
    for(bool enabled:{true,false}) {
        prefs.setEnabled(H::Origin,enabled);
        REQUIRE(prefs.save());
        Editor::ViewportPreferences restored(settings);
        REQUIRE(restored.enabled(H::Origin)==enabled);
        auto f=restored.resolve(id,scene);
        for(float ratio:{1.F,1.5F,2.F}) {
            const Scene::ViewportMetrics viewport{800*ratio,600*ratio,ratio};
            const auto camera=Scene::cameraMatrices({},glm::mat4(1),viewport,false);
            const glm::vec4 color(.6F,.2F,.4F,1);
            auto icons=Scene::editorEntityIcons(scene,camera,viewport,{},32,true,f.get());
            CHECK(icons.size()==(enabled?2:0));
            icons=Scene::editorEntityIcons(scene,camera,viewport,a.id,32,true,f.get(),std::array{a.id,b.id},{},color);
            REQUIRE(icons.size()==2);
            CHECK(icons.front().rect==glm::vec4(394,294,12,12));
            CHECK(icons.front().tint==color);
            CHECK(Scene::pickEditorEntityIcon(icons,{400,300}).has_value()==enabled);
            CHECK_FALSE(Scene::pickEditorEntityIcon(icons,{405,305}));
            CHECK(Scene::editorIconsInRect(icons,{396,296,8,8}).size()==(enabled?2:0));
            Scene::mergeEditorOrigins(icons);
            REQUIRE(icons.size()==1);
            CHECK(icons.front().selected);
        }
    }
    CHECK(Scene::SceneSerializer::serialize(scene)==before);
}

TEST_CASE("BE028 triangle holes mirrored scaling reimport and BE038 ancestor ordering","[be028][be038]")
{
    using namespace Arc;
    using namespace Rendering;
    Scene::Scene scene;
    const auto root=scene.createEntity("root"),parent=scene.createEntity("group");
    const auto front=scene.createEntity("same"),rear=scene.createEntity("same");
    REQUIRE(scene.setParent(parent,root));
    REQUIRE(scene.setParent(front,parent));
    Assets::ModelMesh mesh;
    mesh.id=Core::Uuid::generate();
    for(auto e:{front,rear}) scene.addComponent<Scene::MeshRendererComponent>(e).meshAsset=mesh.id;
    mesh.vertices={{{-1,-1,0}},{{1,-1,0}},{{0,1,0}}};
    mesh.indices={0,1,2,2,1,0};
    mesh.submeshes={{0,6}};
    mesh.bounds={{-1,-1,0},{1,1,0}};
    const auto full=EditorMeshGeometry::create(mesh);
    REQUIRE(full);
    mesh.vertices[2].position={-1,-.5F,0};
    auto hole=EditorMeshGeometry::create(mesh);
    REQUIRE(hole);
    const auto world=glm::scale(glm::mat4(1),glm::vec3(-2,.75F,3));
    MeshBoundsSnapshot a{{},mesh.id,mesh.bounds,world,*transformedMeshBounds(mesh.bounds,world),hole};
    auto b=a;
    b.geometry=full;
    b.meshToWorld[3].z=-.5F;
    b.worldBounds=*transformedMeshBounds(mesh.bounds,b.meshToWorld);
    MeshLookup lookup=[&](Core::Uuid id){return id==front.id?a:b;};
    Editor::ViewportPreferences prefs(newViewportSettings());
    const auto id=Core::Uuid::generate();
    auto filter=prefs.resolve(id,scene);
    Scene::ViewportMetrics vp{1200,900,1.5F};
    Scene::CameraComponent lens;
    auto camera=Scene::cameraMatrices(lens,glm::mat4(1),vp,false);
    const auto query=[&](bool menu){
        auto icons=Scene::editorEntityIcons(scene,camera,vp,{},32,true,filter.get());
        return editorPickCandidates(scene,camera,vp,{400,300},filter.get(),icons,lookup,menu);
    };
    CHECK(query(false)==std::vector{rear});
    hole.reset();
    CHECK(a.geometry.expired());
    CHECK(query(false)==std::vector{rear});
    a.geometry=full;
    a.skippedPrimitives={0};
    CHECK(query(false)==std::vector{rear});
    a.skippedPrimitives.clear();
    for(bool perspective:{false,true}) {
        lens.projectionMode=perspective?1:0;
        lens.nearPlane=perspective?.1F:-1.F;
        lens.farPlane=50;
        camera=Scene::cameraMatrices(lens,glm::translate(glm::mat4(1),glm::vec3(0,0,5)),vp,false);
        CHECK(query(false)==std::vector{front,rear});
        CHECK(query(true)==std::vector{front,parent,root,rear});
    }
    auto preview=editorPreviewBounds(scene,root,filter.get(),lookup);
    REQUIRE(preview);
    CHECK(preview->minimum==glm::vec3(-2,-.75F,0));
    prefs.setEnabled(Scene::ViewportHelper::Origin,true);
    filter=prefs.resolve(id,scene);
    CHECK(query(true)==std::vector{front,parent,root,rear});
    CHECK(query(false).front()==front);
    prefs.setEnabled(Scene::ViewportHelper::Origin,false);
    for(auto field:{Editor::ViewportField::Visible,Editor::ViewportField::Pickable}) {
        prefs.set(id,scene,std::array{parent},Editor::ViewportScope::Subtree,field,false);
        filter=prefs.resolve(id,scene);
        CHECK(query(true)==std::vector{rear});
        CHECK_FALSE(editorPreviewBounds(scene,root,filter.get(),lookup));
        prefs.resetScene(id);
    }
    filter=prefs.resolve(id,scene);
    scene.addComponent<Scene::CameraComponent>(rear);
    CHECK(query(false)==std::vector{rear,front});
    mesh.indices[0]=99;
    CHECK_FALSE(EditorMeshGeometry::create(mesh));
}

TEST_CASE("BE028 ordered query cost over a 512 by 512 grid","[be028]")
{
    using namespace Arc;
    using namespace Rendering;
    Scene::Scene scene;
    auto entity=scene.createEntity("grid");
    Assets::ModelMesh mesh;
    mesh.id=Core::Uuid::generate();
    scene.addComponent<Scene::MeshRendererComponent>(entity).meshAsset=mesh.id;
    constexpr unsigned n=512;
    for(unsigned y=0;y<=n;++y) for(unsigned x=0;x<=n;++x) {
        mesh.vertices.push_back({{float(x)-256,float(y)-256,0}});
        const unsigned i=y*(n+1)+x;
        if(x<n && y<n) mesh.indices.insert(mesh.indices.end(),{i,i+1,i+n+1,i+1,i+n+2,i+n+1});
    }
    mesh.submeshes={{0,static_cast<unsigned>(mesh.indices.size())}};
    mesh.bounds={{-256,-256,0},{256,256,0}};
    using Clock=std::chrono::steady_clock;
    const auto start=Clock::now();
    auto cache=EditorMeshGeometry::create(mesh);
    const auto built=Clock::now();
    REQUIRE(cache);
    MeshBoundsSnapshot snapshot{{},mesh.id,mesh.bounds,glm::mat4(1),mesh.bounds,cache};
    const Scene::ViewportMetrics vp{800,600,1};
    const auto camera=Scene::cameraMatrices({},glm::mat4(1),vp,false);
    std::vector<double> times;
    for(int i=0;i<101;++i) {
        const auto t=Clock::now();
        auto hits=editorPickCandidates(scene,camera,vp,{200.F+4*i,300},nullptr,{},[&](Core::Uuid){return snapshot;},false);
        times.push_back(std::chrono::duration<double,std::micro>(Clock::now()-t).count());
        REQUIRE(hits==std::vector{entity});
    }
    std::sort(times.begin(),times.end());
    std::cout<<"BE028 triangles="<<mesh.indices.size()/3<<" build_ms="
        <<std::chrono::duration<double,std::milli>(built-start).count()
        <<" median_us="<<times[50]<<" p95_us="<<times[95]<<'\n';
}
