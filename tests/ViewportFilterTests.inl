#include <Arc/Editor/ViewportPreferences.h>
#include <Arc/Physics/PhysicsWorld2D.h>
#include <Arc/Renderer/RenderSnapshot.h>

namespace
{
std::filesystem::path newViewportSettings()
{
    auto path=std::filesystem::temp_directory_path()/("be026-"+Arc::Core::Uuid::generate().toString())/"Settings";
    std::filesystem::create_directories(path);
    return path;
}
}

TEST_CASE("BE026 migrates project preferences and keeps scene and project UUID scopes isolated", "[be026]")
{
    using namespace Arc;
    using H=Scene::ViewportHelper;
    const auto settings=newViewportSettings();
    Editor::ViewportPreferences prefs(settings,false);
    for(auto helper:{H::CameraIcon,H::CameraFrustum,H::LightIcon,H::LightRange}) CHECK_FALSE(prefs.enabled(helper));
    CHECK_FALSE(prefs.enabled(H::Origin));
    CHECK(prefs.enabled(H::TransformGizmo));
    prefs.setEnabled(H::CameraFrustum,true);
    Scene::Scene scene;
    const auto id=Core::Uuid::generate();
    const auto actor=scene.createEntity("actor");
    const auto initial=Scene::SceneSerializer::serialize(scene);
    prefs.set(id,scene,std::array{actor},Editor::ViewportScope::Self,Editor::ViewportField::Visible,false);
    REQUIRE(prefs.save());
    Editor::ViewportPreferences loaded(settings,true);
    CHECK_FALSE(loaded.enabled(H::CameraIcon));
    CHECK(loaded.enabled(H::CameraFrustum));
    CHECK_FALSE(loaded.resolve(id,scene)->visible(actor.id));
    CHECK(loaded.resolve(Core::Uuid::generate(),scene)->visible(actor.id));
    CHECK(loaded.resolve({},scene)->visible(actor.id));
    CHECK_THROWS(loaded.set({},scene,std::array{actor},Editor::ViewportScope::Self,Editor::ViewportField::Helpers,false));
    Editor::ViewportPreferences other(newViewportSettings());
    CHECK(other.enabled(H::CameraIcon));
    CHECK(other.resolve(id,scene)->visible(actor.id));
    CHECK(Scene::SceneSerializer::serialize(scene)==initial);
    loaded.resetScene(id);
    REQUIRE(loaded.save());
    CHECK(Editor::ViewportPreferences(settings).resolve(id,scene)->visible(actor.id));
    CHECK_FALSE(loaded.enabled(H::CameraIcon));
    const auto file=settings/"EditorViewport.json";
    REQUIRE(Core::writeTextFileAtomic(file,"{broken"));
    CHECK_THROWS(Editor::ViewportPreferences{settings});
    CHECK(std::filesystem::file_size(file)==7);
}

TEST_CASE("BE026 hierarchy limits preserve child overrides across move delete and undo", "[be026]")
{
    using namespace Arc;
    using F=Editor::ViewportField;
    using S=Editor::ViewportScope;
    Scene::Scene input;
    const auto parent=input.createEntity("parent"),child=input.createEntity("child"),tip=input.createEntity("tip");
    REQUIRE(input.setParent(child,parent));
    REQUIRE(input.setParent(tip,child));
    Editor::EditorServices services(input);
    auto& scene=services.editScene();
    const auto id=Core::Uuid::generate();
    Editor::ViewportPreferences prefs(newViewportSettings());
    prefs.set(id,scene,std::array{child,tip},S::Self,F::Pickable,false);
    prefs.set(id,scene,std::array{parent},S::Self,F::Visible,false);
    CHECK(prefs.resolve(id,scene)->visible(child.id));
    prefs.set(id,scene,std::array{parent},S::Subtree,F::Visible,false);
    const auto hidden=prefs.resolve(id,scene);
    CHECK_FALSE(hidden->state(child.id).inherited.visible);
    CHECK(hidden->state(child.id).self.visible);
    CHECK_FALSE(hidden->visible(tip.id));
    CHECK_FALSE(hidden->show(tip.id,Scene::ViewportHelper::TransformGizmo));
    REQUIRE(scene.setParent(child,std::nullopt));
    CHECK(prefs.resolve(id,scene)->visible(tip.id));
    CHECK_FALSE(hidden->visible(tip.id));
    REQUIRE(scene.setParent(child,parent));
    CHECK_FALSE(prefs.resolve(id,scene)->visible(tip.id));
    prefs.set(id,scene,std::array{parent},S::Subtree,F::Visible,true);
    CHECK(prefs.resolve(id,scene)->visible(child.id));
    CHECK_FALSE(prefs.resolve(id,scene)->pickable(child.id));
    REQUIRE(services.executeCommand(std::make_unique<Editor::DeleteEntityCommand>(child)));
    REQUIRE_FALSE(services.editScene().isAlive(child));
    CHECK_THROWS(prefs.set(id,services.editScene(),std::array{parent,child},S::Self,F::Visible,true));
    CHECK_FALSE(prefs.resolve(id,services.editScene())->visible(parent.id));
    REQUIRE(services.undo());
    REQUIRE(services.editScene().isAlive(tip));
    const auto restored=prefs.resolve(id,services.editScene());
    CHECK_FALSE(restored->pickable(tip.id));
    CHECK(restored->show(tip.id,Scene::ViewportHelper::TransformGizmo));
    CHECK_FALSE(restored->hit(tip.id,Scene::ViewportHelper::TransformGizmo));
}

TEST_CASE("BE026 shared logical icons pierce locked helpers and select each mixed entity once", "[be026]")
{
    using namespace Arc;
    using H=Scene::ViewportHelper;
    using F=Editor::ViewportField;
    Scene::Scene scene;
    const auto floor=scene.createEntity("floor"),rear=scene.createEntity("rear");
    scene.addComponent<Scene::CameraComponent>(floor);
    scene.addComponent<Scene::LightComponent>(floor).type=1;
    scene.addComponent<Scene::CameraComponent>(rear);
    scene.getComponent<Scene::TransformComponent>(floor).translation.z=1;
    Editor::ViewportPreferences prefs(newViewportSettings());
    const auto id=Core::Uuid::generate();
    prefs.set(id,scene,std::array{floor},Editor::ViewportScope::Self,F::Pickable,false);
    for(float dpi:{1.F,1.5F,2.F}) for(int projection:{0,1}) {
        Scene::CameraComponent camera;
        camera.projectionMode=projection;
        camera.nearPlane=.1F;
        camera.farPlane=50;
        const Scene::ViewportMetrics viewport{800*dpi,600*dpi,dpi};
        auto world=glm::mat4(1);
        world[3].z=5;
        const auto matrices=Scene::cameraMatrices(camera,world,viewport,false);
        prefs.setEnabled(H::LightIcon,true);
        const auto locked=prefs.resolve(id,scene);
        auto icons=Scene::editorEntityIcons(scene,matrices,viewport,{},32,true,locked.get());
        REQUIRE(icons.size()==3);
        const glm::vec4 box{350,250,100,100};
        CHECK(Scene::editorIconsInRect(icons,box)==std::vector{rear});
        prefs.setEnabled(H::LightIcon,false);
        const auto filtered=prefs.resolve(id,scene);
        icons=Scene::editorEntityIcons(scene,matrices,viewport,{},32,true,filtered.get());
        REQUIRE(icons.size()==2);
        CHECK(icons.front().rect==icons.back().rect);
        CHECK(Scene::pickEditorEntityIcon(icons,{400,300})==rear);
        CHECK_FALSE(Scene::pickEditorEntityIcon(icons,{417,300}));
        CHECK(filtered->show(floor.id,H::LightRange));
        CHECK_FALSE(filtered->hit(floor.id,H::LightRange));
        CHECK_FALSE(filtered->show(floor.id,H::LightIcon));
    }
    prefs.setEnabled(H::LightIcon,true);
    prefs.set(id,scene,std::array{floor},Editor::ViewportScope::Self,F::Pickable,true);
    prefs.setEnabled(H::Origin,true);
    const auto empty=scene.createEntity("origin");
    auto world=glm::mat4(1);
    world[3].z=5;
    const Scene::ViewportMetrics viewport{800,600,1};
    Scene::CameraComponent lens;
    lens.farPlane=50;
    const auto camera=Scene::cameraMatrices(lens,world,viewport,false);
    auto icons=Scene::editorEntityIcons(scene,camera,viewport,{},32,true,prefs.resolve(id,scene).get());
    CHECK(Scene::editorIconsInRect(icons,{350,250,100,100}).size()==3);
    prefs.setEnabled(H::CameraIcon,false);
    prefs.setEnabled(H::LightIcon,false);
    icons=Scene::editorEntityIcons(scene,camera,viewport,{},32,true,prefs.resolve(id,scene).get());
    REQUIRE(icons.size()==1);
    CHECK(icons.front().kind==Scene::EntityIconKind::Origin);
    CHECK(Scene::pickEditorEntityIcon(icons,{400,300})==empty);
    prefs.setEnabled(H::Origin,false);
    CHECK(Scene::editorEntityIcons(scene,camera,viewport,{},32,true,prefs.resolve(id,scene).get()).empty());
    for (int type:{0,1,2}) {
        Scene::LightComponent light;
        light.type=type;
        CHECK_FALSE(Scene::editorLightRange(light,world).empty());
    }
}

TEST_CASE("BE026 hidden and locked front surfaces leave game rendering and scene data intact", "[be026]")
{
    using namespace Arc;
    using F=Editor::ViewportField;
    using H=Scene::ViewportHelper;
    const auto id=Core::Uuid::generate();
    Scene::Scene scene;
    const auto floor=scene.createEntity("floor"),rear=scene.createEntity("rear");
    scene.addComponent<Scene::SpriteComponent>(rear).depthMode=1;
    scene.addComponent<Scene::SpriteComponent>(floor).depthMode=1;
    scene.addComponent<Scene::MeshRendererComponent>(floor).meshAsset=Assets::builtinPrimitiveId(Assets::BuiltinPrimitive::Cube);
    scene.addComponent<Scene::LightComponent>(floor);
    scene.getComponent<Scene::TransformComponent>(floor).translation.z=1;
    const auto camera=scene.createEntity("camera");
    scene.addComponent<Scene::CameraComponent>(camera).primary=true;
    scene.getComponent<Scene::TransformComponent>(camera).translation.z=5;
    const auto initial=Scene::SceneSerializer::serialize(scene);
    Editor::ViewportPreferences prefs(newViewportSettings());
    const Scene::ViewportMetrics metrics{800,600,1};
    const auto pick=[&](const Scene::ViewportFilter* filter) {
        for(int projection:{0,1}) {
            Scene::CameraComponent lens;
            lens.nearPlane=.1F;
            lens.farPlane=50;
            lens.projectionMode=projection;
            auto view=Scene::cameraMatrices(lens,scene.worldTransform(camera),metrics,false);
            CHECK(Scene::raycastSprites(scene,view,metrics,{400,300},filter)==
                (filter && !filter->pickable(floor.id)?rear:floor));
        }
    };
    pick(nullptr);
    const auto change=[&](F field, bool value) {
        prefs.set(id,scene,std::array{floor},Editor::ViewportScope::Self,field,value);
        return prefs.resolve(id,scene);
    };
    Rendering::RenderSnapshot snapshot;
    const auto locked=change(F::Pickable,false);
    pick(locked.get());
    snapshot.capture(scene,floor.id,{},{},{},false,locked.get());
    CHECK(snapshot.sprites.size()==2);
    CHECK(snapshot.meshes.size()==1);
    CHECK(snapshot.selection.has_value());
    CHECK(snapshot.lighting.count==1);
    change(F::Pickable,true);
    auto muted=change(F::Helpers,false);
    pick(muted.get());
    for(auto h:{H::SpriteBorder,H::MeshBounds,H::LightIcon,H::Collider,H::Skeleton,H::Guides,H::TransformGizmo}) {
        CHECK_FALSE(muted->show(floor.id,h));
        CHECK_FALSE(muted->hit(floor.id,h));
    }
    snapshot.capture(scene,floor.id,{},{},{},false,muted.get());
    CHECK_FALSE(snapshot.selection);
    CHECK(snapshot.sprites.size()==2);
    change(F::Helpers,true);
    auto hidden=change(F::Visible,false);
    pick(hidden.get());
    snapshot.capture(scene,floor.id,{},{},{},false,hidden.get());
    REQUIRE(snapshot.sprites.size()==1);
    CHECK(snapshot.sprites.front().entity==rear.id);
    CHECK(snapshot.meshes.empty());
    CHECK(snapshot.lighting.count==0);
    CHECK_FALSE(snapshot.selection);
    snapshot.capture(scene,{},{},{},{},true);
    REQUIRE(snapshot.camera);
    CHECK(snapshot.sprites.size()==2);
    CHECK(snapshot.meshes.size()==1);
    CHECK(snapshot.lighting.count==1);
    CHECK(Scene::SceneSerializer::serialize(scene)==initial);
}

TEST_CASE("BE026 collider visibility follows the leaf without filtering unrelated guide lines", "[be026]")
{
    using namespace Arc;
    Scene::Scene scene;
    auto a=scene.createEntity("a"), b=scene.createEntity("b");
    scene.addComponent<Scene::BoxCollider2DComponent>(a);
    scene.addComponent<Scene::BoxCollider2DComponent>(b);
    auto lines=Physics::PhysicsWorld2D(scene).debugLines();
    REQUIRE(lines.size()==8);
    lines.push_back({{0,0,0},{1,0,0},{1,1,1,1}});
    Editor::ViewportPreferences prefs(newViewportSettings());
    const auto id=Core::Uuid::generate();
    prefs.set(id,scene,std::array{a},Editor::ViewportScope::Self,Editor::ViewportField::Helpers,false);
    Rendering::RenderSnapshot snapshot;
    snapshot.capture(scene,{}, {},lines,{},false,prefs.resolve(id,scene).get());
    CHECK(snapshot.physicsLines.size()==5);
    for (const auto& line:snapshot.physicsLines) CHECK(line.colliderOwner!=a.id);
    prefs.setEnabled(Scene::ViewportHelper::Collider,false);
    snapshot.capture(scene,{}, {},lines,{},false,prefs.resolve(id,scene).get());
    CHECK(snapshot.physicsLines.size()==1);
    snapshot.capture(scene,{}, {},lines);
    CHECK(snapshot.physicsLines.size()==9);
}

#include <Arc/Project/ProjectService.h>

TEST_CASE("BE026 generate the viewport hierarchy and hidden ground control", "[.be026-fixture]")
{
    using namespace Arc;
    const auto* output=std::getenv("ARC_VIEWPORT_FIXTURE");
    REQUIRE(output);
    const auto root=std::filesystem::path(output);
    REQUIRE_FALSE(std::filesystem::exists(root));
    Project::ProjectService project;
    std::string error;
    REQUIRE(project.create(root/"Viewport.arcproj","Viewport controls",&error));
    const auto& context=*project.context();
    Scene::Scene scene("Viewport");
    const auto make=[&](unsigned n, const char* name,glm::vec3 p) {
        auto e=scene.createEntityWithId({0xbe26000000004000ULL,0x8000000000000000ULL+n},name);
        scene.getComponent<Scene::TransformComponent>(e).translation=p;
        return e;
    };
    const auto block=[&](Scene::Entity e,glm::vec3 size,glm::vec3 tint){
        scene.getComponent<Scene::TransformComponent>(e).scale=size;
        auto& mesh=scene.addComponent<Scene::MeshRendererComponent>(e);
        mesh.meshAsset=Assets::builtinPrimitiveId(Assets::BuiltinPrimitive::Cube);
        Core::SurfaceMaterial surface;
        surface.baseColor={tint,1};
        mesh.overrides[0]={Scene::MaterialOverrides::All,surface};
    };
    const auto view=make(1,"View",{0,0,8});
    auto& lens=scene.addComponent<Scene::CameraComponent>(view);
    lens.primary=true;
    lens.nearPlane=.1F;
    lens.farPlane=50;
    lens.orthographicHeight=7;
    const auto parent=make(2,"Parent",{-3,0,0});
    const auto child=make(3,"Child",{1,0,0});
    const auto tip=make(4,"Grandchild",{0,1,0});
    const auto sibling=make(5,"Sibling",{1,-1,0});
    REQUIRE(scene.setParent(child,parent));
    REQUIRE(scene.setParent(tip,child));
    REQUIRE(scene.setParent(sibling,parent));
    for (auto e:{child,tip,sibling}) scene.addComponent<Scene::SpriteComponent>(e).size={.6F,.6F};
    const auto ground=make(6,"Ground",{0,0,1});
    const auto rear=make(7,"Behind",{0,0,-1});
    block(ground,{2,2,.2F},{.16F,.36F,.7F});
    block(rear,{1,1,.4F},{.8F,.22F,.12F});
    const auto mixed=make(8,"Mixed",{2,1,0});
    block(mixed,{.6F,.6F,.6F},{.42F,.6F,.26F});
    scene.addComponent<Scene::CameraComponent>(mixed).primary=false;
    auto& light=scene.addComponent<Scene::LightComponent>(mixed);
    light.type=1;
    light.range=1;
    light.enabled=false;
    make(9,"Empty",{2,-1,0});
    const auto body=make(10,"Collider",{3,0,0});
    scene.addComponent<Scene::BoxCollider2DComponent>(body);
    const auto text=Scene::SceneSerializer::serialize(scene);
    const auto assets=context.assetsPath();
    for(const auto* file:{"Viewport.arcscene","Other.arcscene"})
        REQUIRE(Core::writeTextFileAtomic(assets/"Scenes"/file,text,&error));
    Assets::AssetRegistry registry;
    Assets::AssetScanner scanner(assets,registry);
    REQUIRE(scanner.scan().succeeded());
    auto definition=context.definition();
    auto* asset=registry.find("Scenes/Viewport.arcscene");
    REQUIRE(asset);
    definition.startupScene=asset->id;
    REQUIRE(Project::ProjectSerializer::saveAtomic(definition,context.projectFile(),&error));
    Editor::ViewportPreferences prefs(context.settingsPath());
    prefs.set(asset->id,scene,std::array{ground},Editor::ViewportScope::Self,Editor::ViewportField::Visible,false);
    prefs.set(asset->id,scene,std::array{parent},Editor::ViewportScope::Subtree,Editor::ViewportField::Pickable,false);
    prefs.setEnabled(Scene::ViewportHelper::LightIcon,false);
    REQUIRE(prefs.save(&error));
    Rendering::RenderSnapshot frame;
    frame.capture(scene,{}, {},{},{},false,prefs.resolve(asset->id,scene).get());
    CHECK(frame.meshes.size()==2);
    frame.capture(scene,{}, {},{},{},true);
    CHECK(frame.meshes.size()==3);
    CHECK(Scene::SceneSerializer::serialize(scene)==text);
}

TEST_CASE("BE026 Jolt leaf ownership and play snapshots ignore editor restrictions", "[be026]")
{
    using namespace Arc;
    Scene::Scene scene;
    auto root=scene.createEntity("body"), leaf=scene.createEntity("collider");
    REQUIRE(scene.setParent(leaf,root));
    scene.addComponent<Scene::RigidBody3DComponent>(root).bodyType=0;
    scene.addComponent<Scene::Collider3DComponent>(leaf);
    scene.addComponent<Scene::SpriteComponent>(leaf);
    Editor::ViewportPreferences prefs(newViewportSettings());
    const auto id=Core::Uuid::generate();
    prefs.set(id,scene,std::array{leaf},Editor::ViewportScope::Self,Editor::ViewportField::Visible,false);
    auto filter=prefs.resolve(id,scene);
    Rendering::RenderSnapshot frame;
    {
        Physics::PhysicsWorld3D preview(scene);
        std::string error;
        REQUIRE(preview.prepare(error));
        const auto lines=preview.debugLines();
        REQUIRE_FALSE(lines.empty());
        for(const auto& line:lines) CHECK(line.colliderOwner==leaf.id);
        frame.capture(scene,leaf.id,{},lines,{},false,filter.get());
        CHECK(frame.physicsLines.empty());
        CHECK(frame.sprites.empty());
    }
    Editor::EditorServices editor(scene);
    const auto before=Scene::SceneSerializer::serialize(editor.editScene());
    REQUIRE(editor.enterPlayMode());
    REQUIRE(editor.runtimeScene());
    frame.capture(*editor.runtimeScene());
    CHECK(frame.sprites.size()==1);
    REQUIRE(editor.pausePlayMode());
    frame.capture(*editor.runtimeScene());
    CHECK(frame.sprites.size()==1);
    REQUIRE(editor.stopPlayMode());
    CHECK_FALSE(editor.commandHistory().canUndo());
    CHECK(Scene::SceneSerializer::serialize(editor.editScene())==before);
    CHECK_FALSE(prefs.resolve(id,editor.editScene())->visible(leaf.id));
}
