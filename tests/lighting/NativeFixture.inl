#include "TextureFixture.h"
#include "LinearFixture.h"
#include <Arc/Assets/BuiltinPrimitives.h>
#include <Arc/Assets/EnvironmentImage.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetImporter.h>
#include <Arc/Assets/Material.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Renderer/LightingFrame.h>

TEST_CASE("Prepare L1 L2 real static skinned sprite and material lighting scenes", "[.lighting-native]")
{
    const auto* receiptFile=std::getenv("ARC_LIGHTING_RECEIPT");REQUIRE(receiptFile);
    const auto root=std::filesystem::temp_directory_path()/("arc-lighting-native-"+Core::Uuid::generate().toString());
    Project::ProjectService project;std::string error;REQUIRE(project.create(root/"Source/Game.arcproj","Lighting acceptance",&error));
    const auto assets=project.context()->assetsPath();
    for(const auto ext:{"hdr","exr"}) {
        const auto path=assets/"Textures"/(std::string("linear.")+ext);
        const auto data=std::string_view(ext)=="hdr"?Tests::linearHdr():Tests::linearExr();
        write(path,data);
        Assets::EnvironmentImage image;
        REQUIRE(Assets::loadEnvironmentImage(path,image,error));
        REQUIRE(image.width==8);
        REQUIRE(image.height==4);
        REQUIRE(image.rgba[0]==4.F);
        REQUIRE(image.rgba[1]==2.F);
        REQUIRE(image.rgba[2]==.5F);
        const auto importers=Assets::AssetImporterRegistry::createDefaults();
        auto importer=importers.find("TextureImporter",1,Assets::AssetType::Texture);
        REQUIRE(importer);
        Assets::AssetMetadata meta;
        meta.type=Assets::AssetType::Texture;
        meta.id=Core::Uuid::generate();
        REQUIRE(importer->import({path,meta,assets}).succeeded);
        Assets::AssetCache cache(project.context()->cachePath());
        std::filesystem::path cached;
        REQUIRE(cache.storeAtomic(path,meta.id,Assets::AssetCache::hashText(data),cached,&error));
        REQUIRE(Assets::AssetCache::hashFile(cache.libraryRoot()/cached)==Assets::AssetCache::hashFile(path));
        auto broken=root/(std::string("short.")+ext);
        write(broken,data.substr(0,data.size()-1));
        CHECK_FALSE(Assets::loadEnvironmentImage(broken,image,error));
    }
    for(const auto& [name,bytes]:Tests::lightingTextureBytes())write(assets/"Textures"/(name+".png"),bytes);
    const std::vector<std::string> names{"white","flat","side","ao","emissive","metal","transparent"};
    const std::vector<std::array<int,4>> colors{{255,255,255,255},{128,128,255,255},{255,128,128,255},{64,64,64,255},
        {128,64,255,255},{255,64,255,255},{255,255,255,0}};
    Tests::SkeletalFixture rig(assets/"Models/Panel");
    auto& primitive=rig.document["meshes"][0]["primitives"][0];
    const auto normalAccessor=primitive["attributes"]["NORMAL"].get<unsigned>();
    const auto normalView=rig.document["accessors"][normalAccessor]["bufferView"].get<unsigned>();
    const auto offset=rig.document["bufferViews"][normalView]["byteOffset"].get<std::size_t>();
    const std::array<float,3> authoredNormal{.6F,0,.8F};
    for(std::size_t i=0;i<4;++i)std::memcpy(rig.bytes.data()+offset+i*12,authoredNormal.data(),12);
    const std::array<float,8> uv{0,1,1,1,0,0,1,0};
    primitive["attributes"]["TEXCOORD_0"]=rig.accessor(uv.data(),sizeof(uv),"VEC2",5126,4);
    // Separate primitive slots share the same imported material and UVs.
    const std::uint16_t first[]={0,1,2}, second[]={2,1,3};
    primitive["indices"]=rig.accessor(first,sizeof(first),"SCALAR",5123,3);
    auto secondPrimitive=primitive;
    secondPrimitive["indices"]=rig.accessor(second,sizeof(second),"SCALAR",5123,3);
    rig.document["meshes"][0]["primitives"].push_back(secondPrimitive);
    rig.document["images"]=Json::array();rig.document["textures"]=Json::array();
    for(std::size_t i=0;i<names.size();++i) {
        rig.document["images"].push_back({{"uri","../../Textures/"+names[i]+".png"}});
        rig.document["textures"].push_back({{"source",i}});
    }
    auto& imported=rig.document["materials"][0];
    imported["pbrMetallicRoughness"]={{"baseColorFactor",{.4,.25,.15,1}},{"metallicFactor",.2},{"roughnessFactor",.6},{"metallicRoughnessTexture",{{"index",5}}}};
    imported["normalTexture"]={{"index",1}};imported["occlusionTexture"]={{"index",3},{"strength",.7}};
    imported["emissiveTexture"]={{"index",4}};imported["emissiveFactor"]={.05,.03,.01};rig.write();
    auto model=Assets::importModel(rig.root/"rig.gltf",assets,rig.metadata,error);INFO(error);REQUIRE(model);
    REQUIRE(model->skinnedMeshes.size()==1);rig.metadata.importSettings=model->settings;
    REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(rig.metadata,Assets::AssetMetadataSerializer::metaPathFor(rig.root/"rig.gltf")));
    Core::SurfaceMaterial shared;shared.mode=2;shared.baseColor={.4F,.25F,.15F,1};shared.metallic=.2F;shared.roughness=.6F;
    write(assets/"Shared.arcmaterial",Core::serializeSurfaceMaterial(shared));
    write(assets/"Scripts/Ambient.lua",R"(return {on_create=function()
        local env=Scene.environment
        assert(env.is_enabled() and env.get_ambient_intensity()==2)
        assert(env.set_ambient_color(0.06,0.06,0.06))
        assert(env.set_ambient_intensity(0.5))
    end})");
    write(assets/"Scripts/Walk.lua",R"(return {
        on_create=function(self) self.t=0 end,
        update=function(self,dt)
            local x=(Input.is_key_down("D") and 1 or 0)-(Input.is_key_down("A") and 1 or 0)
            local z=(Input.is_key_down("S") and 1 or 0)-(Input.is_key_down("W") and 1 or 0)
            if x~=0 or z~=0 then
                local p=Transform.get_world_position()
                self.t=self.t+dt
                Transform.set_world_position(Vec3(p.x+x*dt*2,math.abs(math.sin(self.t*9))*.12,p.z+z*dt*2))
            end
        end
    })");
    Assets::AssetRegistry registry;REQUIRE(Assets::AssetScanner(assets,registry).scan().succeeded());
    const auto sharedId=registry.find(std::filesystem::path("Shared.arcmaterial"))->id;
    Json pixels=Json::object();std::map<std::string,Core::Uuid> textures;
    for(std::size_t i=0;i<names.size();++i) {
        const auto* record=registry.find(std::filesystem::path("Textures")/(names[i]+".png"));REQUIRE(record);
        textures[names[i]]=record->id;pixels[record->id.toString()]=colors[i];
        REQUIRE(i<model->images.size());pixels[model->images[i].id.toString()]=colors[i];
    }
    Json cases=Json::array();
    for(const auto* name:{"unlit","lambert","pbr","toon","point","spot","spot-away","normal-map","ao","emissive",
        "metal-map","sprite-lit","sprite-unlit","skinned","scaled","alpha-cutout","eight-lights","imported","sprite-builtin","legacy","legacy-sprite","instances",
        "display-lit","skinned-display","sprite-display","display-unlit","display-exposure",
        "shadow-static","shadow-skinned","shadow-cutout","shadow-blend","shadow-distance","shadow-perspective",
        "sky","sky-rotated","sky-translated","linear-hdr","linear-exr",
        "ibl-hdr","ibl-exr","ibl-zero","ibl-mirror","ibl-rough","ibl-rotate","ibl-sync","ibl-unlit"}) {
        const std::string kind(name);Scene::Scene scene("Lighting acceptance "+kind);
        auto camera=scene.createEntity("Camera");auto settings=Scene::CameraComponent{};settings.primary=true;settings.orthographicHeight=4;
        const bool shadow=kind.starts_with("shadow-");
        if(kind=="shadow-perspective" || kind=="sky-rotated") {
            settings.projectionMode=1;
            settings.verticalFovRadians=2*std::atan(.5F);
        }
        settings.nearPlane=.1F;settings.farPlane=100;settings.clearColor={.02F,.03F,.04F,1};
        scene.addComponent<Scene::CameraComponent>(camera,settings);scene.getComponent<Scene::TransformComponent>(camera).translation={0,0,4};
        auto target=scene.createEntity("Surface sample");auto surface=shared;
        const bool sprite=kind.starts_with("sprite")||kind=="legacy-sprite";
        if(sprite) {auto& s=scene.addComponent<Scene::SpriteComponent>(target);s.size={1,1.5F};s.depthMode=1;if(kind=="legacy-sprite")s.tint=shared.baseColor;}
        else {
            auto& mesh=scene.addComponent<Scene::MeshRendererComponent>(target);
            mesh.meshAsset=kind.starts_with("skinned")?model->skinnedMeshes[0].id:model->meshes[0].id;
            if(kind.starts_with("skinned")) {
                mesh.skeletonOwner=target.id;
                scene.addComponent<Scene::SkeletonComponent>(target,Scene::SkeletonComponent{model->id,{model->skeletons[0].id}});
            }
        }
        if(kind=="display-unlit"||kind=="unlit"||kind=="sprite-unlit"||kind=="legacy-sprite")surface.mode=0;
        if(kind=="sprite-builtin")surface=Core::SurfaceMaterial{};
        if(kind=="lambert"||kind=="point"||kind=="spot"||kind=="spot-away"||kind=="normal-map"||kind=="sprite-lit"||kind=="scaled"||kind=="eight-lights")surface.mode=1;
        const bool ibl=kind.starts_with("ibl-");
        const bool mirror=kind=="ibl-mirror"||kind=="ibl-rough"||kind=="ibl-rotate"||kind=="ibl-sync";
        if(shadow || ibl) surface.mode=1;
        if(kind=="ibl-unlit") surface.mode=0;
        if(mirror) {
            surface.mode=2;
            surface.metallic=1;
            surface.roughness=kind=="ibl-rough"?1.F:.045F;
        }
        if(kind=="toon")surface.mode=3;
        if(kind=="normal-map")surface.normalTexture=textures.at("side");
        if(kind=="ao")surface.occlusionTexture=textures.at("ao");
        if(kind=="emissive"){surface.emissive={2,.5F,.1F};surface.emissiveTexture=textures.at("emissive");}
        if(kind=="metal-map"){surface.metallic=1;surface.metallicRoughnessTexture=textures.at("metal");}
        if(kind=="alpha-cutout"){surface.mode=1;surface.alphaMode=1;surface.baseTexture=textures.at("transparent");}
        if(kind=="scaled")scene.getComponent<Scene::TransformComponent>(target).scale={2,.75F,.5F};
        if(kind=="instances")scene.getComponent<Scene::TransformComponent>(target).translation={-1,0,0};
        if(kind!="imported"&&kind!="legacy"&&kind!="legacy-sprite") {
            Scene::MaterialBinding binding{sharedId,{}};
            if(kind=="sprite-builtin")binding.materialAsset=Assets::builtinPrimitiveMaterialId();
            else if(kind!="pbr"&&kind!="instances")binding.parameters={Scene::MaterialOverrides::All,surface};
            if(sprite)scene.getComponent<Scene::SpriteComponent>(target).material=binding;
            else {
                auto& mesh=scene.getComponent<Scene::MeshRendererComponent>(target);
                REQUIRE(mesh.setBinding(0,binding));
                REQUIRE(mesh.setBinding(1,binding));
            }
        } else if(kind!="legacy-sprite"){surface=Assets::modelSurface(model->materials[0]);if(kind=="legacy")surface.mode=0;}
        auto world=scene.worldTransform(target);auto bounds=model->meshes[0].bounds;
        if(kind.starts_with("skinned")) {
            Animation::SkinningPalette palette;
            REQUIRE(Animation::skinningPalette(model->skeletons[0],model->skinnedMeshes[0],Animation::referencePose(model->skeletons[0]),palette,error));
            world*=palette.meshDelta;bounds=palette.bounds;
        }
        auto center=sprite?glm::vec3(0):glm::vec3(world*glm::vec4((bounds.minimum+bounds.maximum)*.5F,1));
        const auto normal=sprite?glm::vec3(0,0,1):glm::normalize(glm::transpose(glm::inverse(glm::mat3(world)))*model->meshes[0].vertices[0].normal);
        Json probes=Json::array();
        if(kind=="instances") {
            const auto& geometry=model->meshes[0];
            REQUIRE(geometry.submeshes.size()==2);
            const auto centroid=[&](std::size_t index) {
                glm::vec3 sum{0};
                for(std::size_t k=0;k<3;++k)sum+=geometry.vertices[geometry.indices[index*3+k]].position;
                return glm::vec3(world*glm::vec4(sum/3.0F,1));
            };
            center=centroid(0);
            const auto sample=centroid(1);
            auto blue=shared;blue.baseColor={.1F,.2F,.9F,1};
            Scene::MaterialBinding secondSlot{sharedId,{}};
            secondSlot.parameters.mask=Scene::MaterialOverrides::BaseColor;
            secondSlot.parameters.values.baseColor=blue.baseColor;
            REQUIRE(scene.getComponent<Scene::MeshRendererComponent>(target).setBinding(1,secondSlot));
            probes.push_back({{"name","second-slot-color-only"},{"point",{sample.x,sample.y,sample.z}},
                {"normal",{normal.x,normal.y,normal.z}},{"sprite",false},{"surface",Json::parse(Core::serializeSurfaceMaterial(blue))}});
            const auto other=scene.createEntity("Independent skinned material override");
            scene.getComponent<Scene::TransformComponent>(other).translation={1,0,0};
            scene.addComponent<Scene::MeshRendererComponent>(other,Scene::MeshRendererComponent{model->skinnedMeshes[0].id,{},true,other.id});
            scene.addComponent<Scene::SkeletonComponent>(other,Scene::SkeletonComponent{model->id,{model->skeletons[0].id}});
            auto alternate=shared;alternate.baseColor={.15F,.6F,.3F,1};alternate.roughness=.9F;alternate.metallic=.1F;
            using Fields=Scene::MaterialOverrides;
            Scene::MaterialBinding local{sharedId,{Fields::BaseColor|Fields::Roughness|Fields::Metallic,alternate}};
            REQUIRE(scene.getComponent<Scene::MeshRendererComponent>(other).setBinding(0,local));
            REQUIRE(scene.getComponent<Scene::MeshRendererComponent>(other).setBinding(1,local));
            Animation::SkinningPalette palette;
            REQUIRE(Animation::skinningPalette(model->skeletons[0],model->skinnedMeshes[0],Animation::referencePose(model->skeletons[0]),palette,error));
            const auto otherWorld=scene.worldTransform(other)*palette.meshDelta;
            const auto point=glm::vec3(otherWorld*glm::vec4((palette.bounds.minimum+palette.bounds.maximum)*.5F,1));
            const auto otherNormal=glm::normalize(glm::transpose(glm::inverse(glm::mat3(otherWorld)))*model->meshes[0].vertices[0].normal);
            probes.push_back({{"name","skinned-override"},{"point",{point.x,point.y,point.z}},{"normal",{otherNormal.x,otherNormal.y,otherNormal.z}},
                {"sprite",false},{"surface",Json::parse(Core::serializeSurfaceMaterial(alternate))}});
        }
        auto ambient=glm::vec3(.03F);
        if(kind=="ao")ambient={.5F,.5F,.5F};if(kind=="emissive")ambient={0,0,0};
        if(kind=="instances") {
            // A missing script or failed setter leaves a visibly different ambient contribution.
            REQUIRE(scene.setEnvironmentSettings({{1,0,0},2.0F,true}));
            const auto* script=registry.find(std::filesystem::path("Scripts/Ambient.lua"));
            REQUIRE(script);
            scene.addComponent<Scene::ScriptComponent>(camera).scriptAsset=script->id;
        } else if(!kind.starts_with("legacy"))REQUIRE(scene.setEnvironmentSettings({ambient*.5F,2.0F,true}));
        if(!ibl&&kind!="ao"&&kind!="emissive"&&!kind.starts_with("legacy"))for(int i=0;i<(kind=="eight-lights"?8:1);++i) {
            auto entity=scene.createEntity("Light");auto light=Scene::LightComponent{};
            if(kind=="point")light.type=1;if(kind.starts_with("spot"))light.type=2;light.range=4;
            if(kind=="eight-lights")light.intensity=.125F;
            scene.addComponent<Scene::LightComponent>(entity,light);
            scene.getComponent<Scene::TransformComponent>(entity).translation=center+glm::vec3(0,0,2);
            if(shadow)scene.getComponent<Scene::TransformComponent>(entity).rotation=glm::angleAxis(glm::radians(45.F),glm::vec3(0,1,0));
            if(kind=="spot-away")scene.getComponent<Scene::TransformComponent>(entity).rotation=glm::angleAxis(glm::radians(90.0F),glm::vec3(0,1,0));
        }
        if(kind.find("display")!=std::string::npos) {
            auto env=scene.environmentSettings();
            env.display={true,{.25F,.5F,.75F},2,kind=="display-exposure"?Scene::ToneMapping::None:Scene::ToneMapping::Reinhard};
            REQUIRE(scene.setEnvironmentSettings(env));
            probes.push_back({{"name","background"},{"point",{0,1.8F,0}},{"background",{.25,.5,.75}}});
        }
        if(shadow) {
            auto env=scene.environmentSettings();
            env.shadows={true,kind=="shadow-distance"?2.F:8.F,1.F};
            REQUIRE(scene.setEnvironmentSettings(env));
            const auto caster=scene.createEntity("Offset caster");
            const bool skin=kind=="shadow-skinned";
            auto& mesh=scene.addComponent<Scene::MeshRendererComponent>(caster);
            mesh.meshAsset=skin?model->skinnedMeshes[0].id:model->meshes[0].id;
            if(skin) {
                mesh.skeletonOwner=caster.id;
                scene.addComponent<Scene::SkeletonComponent>(caster,Scene::SkeletonComponent{model->id,{model->skeletons[0].id}});
            }
            auto blocker=shared;
            if(kind=="shadow-blend")blocker.alphaMode=2;
            if(kind=="shadow-cutout"){blocker.alphaMode=1;blocker.baseTexture=textures.at("transparent");}
            Scene::MaterialBinding binding{sharedId,{Scene::MaterialOverrides::All,blocker}};
            REQUIRE(mesh.setBinding(0,binding));
            REQUIRE(mesh.setBinding(1,binding));
            auto& transform=scene.getComponent<Scene::TransformComponent>(caster);
            transform.translation=center+glm::vec3(1.F-(skin?.25F:0.F),0,1);
            transform.scale.y=.5F;
            probes.push_back({{"name","outside-shadow"},{"point",{center.x,.60F,center.z}},{"occluded",false}});
        }
        if(ibl) {
            const auto* record=registry.find(std::filesystem::path("Textures")/(mirror?"panorama.png":
                kind=="ibl-exr"?"linear.exr":"linear.hdr"));
            REQUIRE(record);
            auto env=scene.environmentSettings();
            env.ambientColor={20,0,0}; // Detect double-counting even at zero IBL intensity.
            env.sky.rotationDegrees=kind=="ibl-sync"?-90.F:90.F;
            env.ibl.syncSkyRotation=kind=="ibl-sync";
            env.ibl.rotationDegrees=kind=="ibl-rotate"?-90.F:0.F;
            env.ibl.intensity=kind=="ibl-zero"?0.F:mirror?1.F:.5F;
            if(kind=="ibl-hdr") {
                env.sky.texture=record->id;
                env.setSource(Scene::EnvironmentSource::Sky);
            } else {
                env.ibl.texture=record->id;
                env.setSource(Scene::EnvironmentSource::Texture);
            }
            REQUIRE(scene.setEnvironmentSettings(env));
            ambient={0,0,0};
            probes.push_back({{"name","independent-background"},{"point",{0,1.75F,0}},
                {"background",{.02,.03,.04}}});
        }
        if(kind.starts_with("linear-")) {
            const auto* record=registry.find(std::filesystem::path("Textures")/("linear."+kind.substr(7)));
            REQUIRE(record);
            auto env=scene.environmentSettings();
            env.sky={record->id,true,0};
            REQUIRE(scene.setEnvironmentSettings(env));
            probes.push_back({{"name","linear-sky"},{"point",{0,1.75F,0}},{"background",{231./255,213./255,156./255}}});
        }
        if(kind.starts_with("sky") || kind=="instances") {
            const auto* panorama=registry.find(std::filesystem::path("Textures/panorama.png"));
            REQUIRE(panorama);
            auto env=scene.environmentSettings();
            env.sky={panorama->id,true,kind=="sky-rotated"?90.F:0.F};
            env.display.overrideBackground=true;
            env.display.backgroundColor={1,0,1};
            REQUIRE(scene.setEnvironmentSettings(env));
            if(kind=="sky-translated") {
                const glm::vec3 shift{10,0,0};
                scene.getComponent<Scene::TransformComponent>(camera).translation+=shift;
                scene.getComponent<Scene::TransformComponent>(target).translation+=shift;
            }
            probes.push_back({{"name","sky"},{"point",{0,1.75F,0}},
                {"background",kind=="sky-rotated"?Json::array({0,0,1}):Json::array({0,1,0})}});
        }
        const auto frame=Rendering::captureLighting(scene,error);REQUIRE(frame);
        const auto path=assets/"Scenes"/(kind+".arcscene");std::filesystem::create_directories(path.parent_path());
        REQUIRE(Scene::SceneSerializer::save(scene,path,&error));
        Json lights=Json::array();for(std::size_t i=0;i<frame->count;++i) {const auto& l=frame->lights[i];
            lights.push_back({{"position",{l.position.x,l.position.y,l.position.z}},{"direction",{l.direction.x,l.direction.y,l.direction.z}},
                {"color",{l.color.x,l.color.y,l.color.z}},{"intensity",l.intensity},{"range",l.range},{"type",l.type},{"innerCos",l.innerCos},{"outerCos",l.outerCos}});}
        cases.push_back({{"name",kind},{"path",path.generic_string()},{"sprite",sprite},{"point",{center.x,center.y,center.z}},
            {"normal",{normal.x,normal.y,normal.z}},{"surface",Json::parse(Core::serializeSurfaceMaterial(surface))},
            {"ambient",{ambient.x,ambient.y,ambient.z}},{"lights",lights},{"probes",probes},
            {"occluded",kind=="shadow-static"||kind=="shadow-skinned"||kind=="shadow-perspective"},
            {"ev",frame->display.exposureEV},{"reinhard",frame->display.toneMapping==Scene::ToneMapping::Reinhard}});
    }
    REQUIRE(Assets::AssetScanner(assets,registry).scan().succeeded());
    for(auto& item:cases) item["sceneId"]=registry.find(std::filesystem::path("Scenes")/(item.at("name").get<std::string>()+".arcscene"))->id.toString();
    Json sampleB=Json::object();
    {
        Scene::Scene level("Courtyard");
        using Shape=Assets::BuiltinPrimitive;
        auto block=[&](const char* name,Shape shape,glm::vec3 pos,glm::vec3 scale,glm::vec3 color,int mode=1) {
            auto e=level.createEntity(name);
            auto& mesh=level.addComponent<Scene::MeshRendererComponent>(e);
            mesh.meshAsset=Assets::builtinPrimitiveId(shape);
            Core::SurfaceMaterial material;
            material.baseColor=glm::vec4(color,1);
            material.mode=mode;
            material.metallic=mode==2?.85F:0.F;
            material.roughness=.28F;
            mesh.overrides[0]={Scene::MaterialOverrides::All,material};
            auto& t=level.getComponent<Scene::TransformComponent>(e);
            t.translation=pos;
            t.scale=scale;
            return e;
        };
        auto camera=level.createEntity("Camera");
        auto& lens=level.addComponent<Scene::CameraComponent>(camera);
        lens.primary=true; lens.projectionMode=1; lens.nearPlane=.1F; lens.farPlane=60;
        auto& cam=level.getComponent<Scene::TransformComponent>(camera);
        cam.translation={0,2.5F,6}; cam.rotation=glm::angleAxis(-.25F,glm::vec3(1,0,0));
        auto sun=level.createEntity("Sun");
        level.addComponent<Scene::LightComponent>(sun).intensity=2;
        level.getComponent<Scene::TransformComponent>(sun).rotation=glm::quat(glm::vec3(-.8F,-.7F,0));
        block("Ground",Shape::Cube,{0,-.1F,0},{18,.2F,16},{.23F,.42F,.29F});
        const glm::vec3 stone{.58F,.48F,.34F};
        for (int side:{-1,1}) {
            block("Pillar",Shape::Cube,{side*2.F,1.6F,-3},{.7F,3.2F,.7F},stone);
            block("Foot",Shape::Cube,{side*2.F,.25F,-3},{1,.5F,1},stone);
            block("Rubble",Shape::Cube,{side*3.F,.25F,-1},{.7F,.5F,.55F},stone);
        }
        block("Lintel",Shape::Cube,{0,3.3F,-3},{5,.45F,.9F},stone);
        block("Relic",Shape::Sphere,{1.6F,.55F,.35F},{1,1,1},{.92F,.56F,.18F},2);
        auto actor=level.createEntity("Walker");
        auto* walk=registry.find(std::filesystem::path("Scripts/Walk.lua"));
        REQUIRE(walk);
        level.addComponent<Scene::ScriptComponent>(actor).scriptAsset=walk->id;
        auto part=[&](const char* name,glm::vec3 pos,glm::vec3 scale,glm::vec3 color) {
            auto e=block(name,Shape::Cube,pos,scale,color,3);
            REQUIRE(level.setParent(e,actor));
        };
        part("Coat",{0,.85F,0},{.72F,.85F,.48F},{.12F,.38F,.75F});
        part("Head",{0,1.57F,0},{.7F,.62F,.62F},stone);
        for (int sign:{-1,1}) {
            part("Boot",{sign*.2F,.21F,0},{.29F,.42F,.42F},{.09F,.07F,.06F});
            part("Arm",{sign*.48F,.86F,0},{.19F,.75F,.29F},stone);
            part("Eye",{sign*.16F,1.62F,.32F},{.08F,.12F,.03F},{.02F,.02F,.02F});
        }
        auto env=level.environmentSettings();
        env.shadows={true,16,1};
        env.display.toneMapping=Scene::ToneMapping::Reinhard;
        env.ibl.texture=registry.find(std::filesystem::path("Textures/linear.exr"))->id;
        env.ibl.intensity=.28F;
        for (const auto name:{"courtyard-off","courtyard-on"}) {
            env.setSource(std::string_view(name)=="courtyard-on"?Scene::EnvironmentSource::Texture:Scene::EnvironmentSource::None);
            REQUIRE(level.setEnvironmentSettings(env));
            REQUIRE(Scene::SceneSerializer::save(level,assets/"Scenes"/(std::string(name)+".arcscene"),&error));
        }
        REQUIRE(Assets::AssetScanner(assets,registry).scan().succeeded());
        for (const auto name:{"courtyard-off","courtyard-on"})
            sampleB[name]=registry.find(std::filesystem::path("Scenes")/(std::string(name)+".arcscene"))->id.toString();
    }
    auto definition=project.context()->definition();definition.startupScene=*Core::Uuid::parse(cases[0]["sceneId"].get<std::string>());
    REQUIRE(Project::ProjectSerializer::saveAtomic(definition,project.context()->projectFile(),&error));
    const Json receipt={{"project",project.context()->projectFile().generic_string()},{"root",root.generic_string()},
        {"sampleB",sampleB},{"cases",cases},{"pixels",pixels},{"orthographicHeight",4},{"clear",{.02,.03,.04}}};
    REQUIRE(Core::writeNewTextFileAtomic(Core::pathFromUtf8(receiptFile),receipt.dump(2),&error));
}
