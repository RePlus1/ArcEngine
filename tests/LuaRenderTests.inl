#include <Arc/Assets/BuiltinPrimitives.h>
#include <Arc/Core/Path.h>
#include <Arc/Project/ProjectSerializer.h>
#include <fstream>

TEST_CASE("Lua render proxies isolate slots, project assets and scene generations", "[lua-contract][lighting][scene-settings]")
{
    using namespace Arc;
    using Mesh = Scene::MeshRendererComponent;
    const auto root = std::filesystem::temp_directory_path() / ("lua-render-" + Core::Uuid::generate().toString());
    Project::ProjectService project;
    std::string error;
    REQUIRE(project.create(root / "Game.arcproj", "Lua render", &error));
    const auto assets = project.context()->assetsPath();
    const auto texture = Tests::lightingTextureBytes().at("panorama");
    REQUIRE(Core::writeNewTextFileAtomic(assets / "Sky.png", texture, &error));
    Core::SurfaceMaterial shared;
    shared.mode = 2;
    shared.metallic = .25F;
    const auto original = Core::serializeSurfaceMaterial(shared);
    REQUIRE(Core::writeNewTextFileAtomic(assets / "Shared.arcmaterial", original, &error));
    shared.metallic = .75F;
    REQUIRE(Core::writeNewTextFileAtomic(assets / "Other.arcmaterial", Core::serializeSurfaceMaterial(shared), &error));
    Scene::Scene next("After");
    next.addComponent<Scene::CameraComponent>(next.createEntity()).primary = true;
    REQUIRE(Scene::SceneSerializer::save(next, assets / "Scenes/After.arcscene", &error));
    REQUIRE(Core::writeNewTextFileAtomic(assets / "Scripts/Render.lua", R"lua(
return {
 on_create=function(self)
    local light=Entity.get_component(Entity.id,"Light")
    local m=Entity.get_component(Entity.id,"MeshRenderer")
    local b=Entity.get_component(params.peer,"MeshRenderer")
    assert(m and b and light and m.slot_count()==1 and Entity.has_component("Light"))
    local meshId=Entity.field("read",Entity.id,"MeshRenderer","mesh")
    assert(not pcall(Entity.field,"write",Entity.id,"MeshRenderer","mesh",params.tex))
    assert(not pcall(Entity.field,"write",Entity.id,"Sprite","texture",params.other))
    assert(Entity.field("read",Entity.id,"MeshRenderer","mesh")==meshId)
    assert(Entity.field("read",Entity.id,"Sprite","texture")==params.tex)
    assert(Entity.field("write",Entity.id,"Sprite","texture",params.tex))
    assert(light.set_type(2) and light.set_angles(10,40) and not light.set_angles(50,40))
    assert(light.get_angles().inner==10 and light.get_angles().outer==40)
    assert(light.set_intensity(12) and not light.set_intensity(0/0) and light.get_intensity()==12)
    assert(light.set_enabled(false) and not light.get_enabled() and light.set_enabled(true))
    assert(light.set_color({r=1,g=.5,b=0}) and not light.set_color({r=2,g=.1,b=0}))
    assert(light.get_color().g==.5 and light.set_range(8) and not light.set_range(-1))
    assert(m.is_enabled() and m.set_enabled(false) and not m.is_enabled())
    assert(not m.set_enabled(1) and m.set_enabled(true))
    assert(m.get_material(1)==b.get_material(1))
    local v,localValue=m.get_parameter(1,"metallic")
    assert(v==.25 and not localValue)
    for k,x in pairs({mode=3,base_color={r=.3,g=.4,b=.5,a=1},emissive={r=3,g=0,b=0},
        roughness=.25,normal_scale=2,occlusion=.5,toon_bands=4,alpha_mode=1,alpha_cutoff=.25,
        double_sided=true,metallic=.5,base_texture=params.tex,normal_texture=params.tex,
        metallic_roughness_texture=params.tex,occlusion_texture=params.tex,emissive_texture=params.tex}) do
        assert(m.set_parameter(1,k,x),k)
        local y,over=m.get_parameter(1,k)
        assert(over,k)
        if type(x)=="table" then
            for channel,value in pairs(x) do assert(math.abs(value-y[channel]) < 1e-6,k) end
        else assert(x==y,k) end
        assert(m.reset_parameter(1,k))
        local _,still=m.get_parameter(1,k)
        assert(not still)
    end
    assert(m.set_parameter(1,"metallic",.5) and b.get_parameter(1,"metallic")==.25)
    assert(m.set_material(1,params.other) and m.get_parameter(1,"metallic")==.5)
    assert(m.reset_parameter(1,"metallic") and m.get_parameter(1,"metallic")==.75)
    assert(m.set_parameter(1,"base_texture",params.tex))
    for _,i in ipairs({0,-1,1.5,2,1025,"1",1/0}) do
        assert(not m.set_material(i,"") and not m.set_parameter(i,"mode",3) and not m.reset_parameter(i,"base_texture"))
    end
    assert(not m.set_material(1,params.tex) and not m.set_material(1,"bad"))
    assert(not m.set_parameter(1,"base_texture",params.other) and not m.set_parameter(1,"unknown",1))
    assert(not m.set_parameter(1,"roughness",0) and not m.set_parameter(1,"mode",1.5))
    assert(m.get_material(1)==params.other and m.get_parameter(1,"base_texture")==params.tex)
    assert(m.set_parameter(1,"base_texture",""))
    local cleared,over=m.get_parameter(1,"base_texture")
    assert(cleared=="" and over and m.reset_parameter(1,"base_texture"))
    assert(m.set_parameter(1,"normal_texture",params.tex))
    local sprite=Entity.get_component(Entity.id,"Sprite")
    assert(sprite.slot_count()==1 and sprite.get_parameter(1,"alpha_mode")==2)
    assert(sprite.get_parameter(1,"double_sided") and not sprite.set_material(2,params.other))
    assert(sprite.set_material(1,params.other) and sprite.set_parameter(1,"metallic",.125))
    assert(sprite.get_parameter(1,"metallic")==.125 and m.get_parameter(1,"metallic")==.75)
    assert(sprite.reset_parameter(1,"metallic") and sprite.set_material(1,""))
    assert(sprite.get_parameter(1,"alpha_mode")==2 and sprite.get_material(1)=="")
    local env=Scene.environment
    assert(env.get_ibl_texture()==params.tex and env.set_ibl_texture==nil and env.set_skybox_texture==nil)
    assert(not pcall(function() env.set_ibl_texture(params.other) end))
    assert(env.get_ibl_texture()==params.tex and env.get_skybox_texture()==params.tex)
    assert(env.set_source("sky") and env.set_source("solid") and env.set_source("none"))
    assert(env.set_source("texture") and env.set_ibl_sync(false))
    self.frame=0
 end,
 update=function(self)
    self.frame=self.frame+1
    local env=Scene.environment
    assert(env.set_ibl_intensity(self.frame+2) and env.set_ibl_rotation(-self.frame))
    assert(not env.set_ibl_rotation(361) and not env.set_ibl_intensity(-1))
    if self.frame==3 then print("BE008 render and IBL passed "..params.peer) end
    if self.frame==4 then assert(Scene.load(params.after)) end
 end
}
)lua", &error));
    Assets::AssetRegistry registry;
    REQUIRE(Assets::AssetScanner(assets, registry).scan().succeeded());
    auto id = [&](const char* path) {
        const auto* record = registry.find(std::filesystem::path(path));
        REQUIRE(record);
        return record->id;
    };
    Editor::EditorServices services;
    REQUIRE(services.configureProjectScripting(*project.context(), registry));
    auto& edit = services.editScene();
    edit.addComponent<Scene::CameraComponent>(edit.createEntity()).primary = true;
    auto env = edit.environmentSettings();
    env.ibl.texture = env.sky.texture = id("Sky.png");
    REQUIRE(edit.setEnvironmentSettings(env));
    auto a = edit.createEntity("Target"), b = edit.createEntity("Peer");
    for (auto e : {a,b}) {
        auto& mesh = edit.addComponent<Mesh>(e);
        mesh.meshAsset = Assets::builtinPrimitiveId(Assets::BuiltinPrimitive::Cube);
        mesh.materials = {id("Shared.arcmaterial")};
    }
    auto& spare = edit.addComponent<Mesh>(edit.createEntity("Palette"));
    spare.meshAsset = Assets::builtinPrimitiveId(Assets::BuiltinPrimitive::Sphere);
    spare.materials = {id("Other.arcmaterial")};
    edit.addComponent<Scene::LightComponent>(a);
    edit.addComponent<Scene::SpriteComponent>(a).textureAsset = env.ibl.texture;
    auto& script = edit.addComponent<Scene::ScriptComponent>(a);
    script.scriptAsset = id("Scripts/Render.lua");
    script.parameters["peer"] = b.id.toString();
    script.parameters["tex"] = env.ibl.texture.toString();
    script.parameters["other"] = id("Other.arcmaterial").toString();
    script.parameters["after"] = id("Scenes/After.arcscene").toString();
    const auto before = Scene::SceneSerializer::serialize(edit);
    if (const char* receipt = std::getenv("ARC_LUA_CONTRACT_PROJECT")) {
        REQUIRE(Scene::SceneSerializer::save(edit, assets / "Scenes/Render.arcscene", &error));
        REQUIRE(Assets::AssetScanner(assets, registry).scan().succeeded());
        auto definition = project.context()->definition();
        definition.startupScene = id("Scenes/Render.arcscene");
        REQUIRE(Project::ProjectSerializer::saveAtomic(definition, project.context()->projectFile(), &error));
        REQUIRE(Core::writeNewTextFileAtomic(Core::pathFromUtf8(receipt),
            project.context()->projectFile().generic_string()+"\n"+b.id.toString(), &error));
    }
    const auto history = services.commandHistory().undoCount();
    for (int pass=0; pass<2; ++pass) {
        REQUIRE(services.enterPlayMode());
        const auto* live = services.runtimeScene();
        REQUIRE(live);
        for (const auto& diagnostic : services.scriptDiagnostics()) {
            INFO(diagnostic.message);
            REQUIRE(diagnostic.severity != Scripting::ScriptDiagnosticSeverity::Error);
        }
        CHECK(live->getComponent<Scene::LightComponent>(a).intensity == 12);
        CHECK(live->getComponent<Scene::SpriteComponent>(a).material.empty());
        CHECK(live->getComponent<Scene::SpriteComponent>(a).textureAsset == env.ibl.texture);
        CHECK(live->getComponent<Mesh>(a).binding(0).materialAsset == id("Other.arcmaterial"));
        CHECK(live->getComponent<Mesh>(a).binding(0).parameters.mask == Scene::MaterialOverrides::NormalTexture);
        CHECK(live->getComponent<Mesh>(b).binding(0) == edit.getComponent<Mesh>(b).binding(0));
        for (int frame=1; frame<=2; ++frame) {
            REQUIRE(services.tickRuntime(1.0/60));
            CHECK(live->environmentSettings().ibl.intensity == frame+2);
            CHECK(live->environmentSettings().ibl.rotationDegrees == -frame);
        }
        REQUIRE(services.pausePlayMode());
        CHECK_FALSE(services.tickRuntime(.5));
        CHECK(live->environmentSettings().ibl.intensity == 4);
        REQUIRE(services.stepPlayMode());
        CHECK(live->environmentSettings().ibl.intensity == 5);
        CHECK(live->environmentSettings().ibl.rotationDegrees == -3);
        CHECK_FALSE(live->environmentSettings().ibl.syncSkyRotation);
        CHECK(live->environmentSettings().source() == Scene::EnvironmentSource::Texture);
        if (pass) {
            REQUIRE(services.stepPlayMode());
            REQUIRE(services.runtimeScene()->name() == "After");
            CHECK(services.runtimeScene()->environmentSettings() == next.environmentSettings());
            CHECK_FALSE(services.runtimeScene()->isAlive(a));
        }
        REQUIRE(services.stopPlayMode());
        CHECK(Scene::SceneSerializer::serialize(edit) == before);
        CHECK(services.commandHistory().undoCount() == history);
        for (auto file : {"Shared.arcmaterial","Sky.png","Other.arcmaterial"}) {
            std::ifstream stream(assets / file, std::ios::binary);
            const std::string content(std::istreambuf_iterator<char>{stream}, {});
            CHECK(content == (file == std::string_view("Sky.png") ? texture :
                file == std::string_view("Shared.arcmaterial") ? original : Core::serializeSurfaceMaterial(shared)));
        }
    }
}
