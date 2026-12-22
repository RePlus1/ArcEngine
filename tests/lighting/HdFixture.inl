#include <glm/gtc/quaternion.hpp>

TEST_CASE("Create the two-view HD sprite project", "[.hd-fixture]")
{
    const auto* folder=std::getenv("ARC_HD_FIXTURE");
    REQUIRE(folder);
    const auto root=Core::pathFromUtf8(folder);
    REQUIRE(std::filesystem::is_regular_file(root/"hero.png"));
    REQUIRE_FALSE(std::filesystem::exists(root/"Source"));
    Project::ProjectService project;
    std::string error;
    REQUIRE(project.create(root/"Source/HD.arcproj","Lantern Court",&error));
    const auto a=project.context()->assetsPath();
    write(a/"hero.png",read(root/"hero.png"));
    write(a/"Scripts/Walk.lua",R"(return {
 on_create=function(self) self.t=0 end,
 update=function(self,dt)
    self.t=self.t+dt
    local p=Transform.get_local_position()
    p.x=2.7*math.sin(self.t*1.6)
    p.y=1+math.abs(math.sin(self.t*6))*.12
    Transform.set_local_position(p)
 end
})");
    write(a/"Scripts/Pan.lua",R"(return {
 on_create=function(self) self.t=0 end,
 update=function(self,dt)
    self.t=self.t+dt
    local p=Transform.get_local_position()
    p.x=.9*math.sin(self.t*1.6)
    Transform.set_local_position(p)
 end
})");
    Assets::AssetRegistry registry;
    Assets::AssetScanner scanner(a,registry);
    REQUIRE(scanner.scan().succeeded());
    const auto id=[&](const std::filesystem::path& file){
        auto* r=registry.find(file);
        REQUIRE(r);
        return r->id;
    };
    const auto atlas=id("hero.png");
    write(a/"Walk.arcflipbook",Assets::serializeFlipbook({{
        {"Walk",true,{{atlas,.22,{0,0,.5F,1}},{atlas,.22,{.5F,0,1,1}}},{}}}}));
    REQUIRE(scanner.scan().succeeded());
    Json scenes=Json::object();
    for(std::string name:{"legacy","off","fixed","frame2","negative","rotated","receive","ignore",
                          "flip","offB","fixedB","billboard","billboardB","lockY","custom","oblique","side","sideOrtho"}) {
        Scene::Scene scene(name);
        const bool sample=name=="oblique"||name.starts_with("side");
        const bool back=name.ends_with("B");
        const bool side=name.starts_with("side");
        auto env=scene.environmentSettings();
        env.shadows={true,12,1};
        env.enabled=true;
        env.ambientColor={.17F,.19F,.23F};
        REQUIRE(scene.setEnvironmentSettings(env));
        const auto camera=scene.createEntity("View");
        if(side) scene.addComponent<Scene::ScriptComponent>(camera).scriptAsset=id("Scripts/Pan.lua");
        auto& lens=scene.addComponent<Scene::CameraComponent>(camera);
        lens.primary=true;
        lens.nearPlane=.1F;
        lens.farPlane=60;
        lens.orthographicHeight=5;
        lens.projectionMode=back||name=="oblique"||name=="side";
        auto& ct=scene.getComponent<Scene::TransformComponent>(camera);
        ct.translation=side?glm::vec3(0,1,6):back?glm::vec3(4,3,4):glm::vec3(0,4,6);
        ct.rotation=glm::quatLookAtRH(glm::normalize(glm::vec3(0,1,0)-ct.translation),glm::vec3(0,1,0));
        const auto sun=scene.createEntity("Key");
        scene.addComponent<Scene::LightComponent>(sun).intensity=4;
        scene.getComponent<Scene::TransformComponent>(sun).rotation=glm::quatLookAtRH(
            glm::normalize(glm::vec3(1,-1,-.65F)),glm::vec3(0,1,0));
        auto block=[&](const char* label,glm::vec3 pos,glm::vec3 scale,glm::vec3 color){
            auto e=scene.createEntity(label);
            auto& m=scene.addComponent<Scene::MeshRendererComponent>(e);
            m.meshAsset=Assets::builtinPrimitiveId(Assets::BuiltinPrimitive::Cube);
            Core::SurfaceMaterial surface;
            surface.mode=1;
            surface.baseColor=glm::vec4(color,1);
            m.overrides[0]={Scene::MaterialOverrides::All,surface};
            auto& t=scene.getComponent<Scene::TransformComponent>(e);
            t.translation=pos;
            t.scale=scale;
        };
        block("Courtyard",{0,-.1F,0},{20,.2F,18},{.42F,.54F,.53F});
        const auto actor=scene.createEntity("Lantern keeper");
        auto& t=scene.getComponent<Scene::TransformComponent>(actor);
        t.translation.y=1;
        if(name=="negative") t.scale.x=-1;
        if(name=="flip") t.scale.y=-1;
        if(name=="rotated") t.rotation=glm::angleAxis(.6F,glm::vec3(0,1,0));
        auto& s=scene.addComponent<Scene::SpriteComponent>(actor);
        s.size={2,2};
        s.depthMode=1;
        s.alphaMode=1;
        s.textureAsset=atlas;
        s.uvRect=name=="frame2"?glm::vec4(.5F,0,1,1):glm::vec4(0,0,.5F,1);
        s.castShadows=name!="legacy" && name!="off" && name!="offB";
        s.receiveShadows=name!="ignore";
        s.billboard=name.starts_with("billboard")||name=="lockY"||name=="custom"||sample;
        s.billboardLock=name=="custom"?2:(name=="lockY"||sample?1:0);
        if(name=="custom") s.billboardAxis={.4F,1,0};
        s.material.parameters.mask=Scene::MaterialOverrides::All;
        s.material.parameters.values.mode=1;
        s.material.parameters.values.alphaMode=1;
        if(sample) {
            scene.addComponent<Scene::AnimatorComponent>(actor).animationAsset=id("Walk.arcflipbook");
            scene.addComponent<Scene::ScriptComponent>(actor).scriptAsset=id("Scripts/Walk.lua");
            for(int i=-3;i<=3;++i) {
                block("Distant arcade",{i*2.F,1.55F,-4},{.5F,3.1F,.55F},{.26F,.34F,.48F});
                block("Eaves",{i*2.F,3.2F,-4},{2,.4F,1},{.14F,.18F,.33F});
            }
            block("Near pillar",{1.6F,1.4F,1.1F},{.6F,2.8F,.7F},{.6F,.26F,.15F});
            block("Capital",{1.6F,2.8F,1.1F},{1,.3F,1},{.91F,.61F,.26F});
        }
        if(name=="receive"||name=="ignore")
            block("Occluder",{-1,2,.65F},{.6F,.5F,.5F},{.9F,.6F,.1F});
        auto serialized=Scene::SceneSerializer::serialize(scene);
        if(name=="legacy") serialized.replace(0,12,"ARC_SCENE 26");
        write(a/"Scenes"/(name+".arcscene"),serialized);
    }
    REQUIRE(scanner.scan().succeeded());
    for(auto& r:registry.records()) if(r.type==Assets::AssetType::Scene)
        scenes[r.relativePath.stem().string()]=r.id.toString();
    auto definition=project.context()->definition();
    definition.startupScene=id("Scenes/oblique.arcscene");
    REQUIRE(Project::ProjectSerializer::saveAtomic(definition,project.context()->projectFile(),&error));
    write(root/"scenes.json",scenes.dump(2));
}
