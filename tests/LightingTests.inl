#include <Arc/Core/SurfaceMaterial.h>
#include "lighting/TextureFixture.h"
#include "lighting/IblPrefilterTests.inl"
#include <Arc/Assets/Material.h>
#include <Arc/Renderer/RenderSnapshot.h>
#include <Arc/Editor/LightingEditing.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Scene/Prefab.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Assets/AssetImporter.h>
#include <Arc/Project/ProjectService.h>
#include <nlohmann/json.hpp>

TEST_CASE("L1 L2 material schema rejects invalid values duplicates unknown fields and future versions", "[lighting]")
{
    using namespace Arc;
    Core::SurfaceMaterial value;value.mode=2;value.metallic=.8F;value.normalTexture=Core::Uuid::generate();
    const auto text=Core::serializeSurfaceMaterial(value);std::string error;
    REQUIRE(Core::parseSurfaceMaterial(text,error)==value);
    auto json=nlohmann::json::parse(text);
    for(const auto& field:{"mode","toonBands","alphaMode"}) {
        auto bad=json;bad[field]=1.5;CHECK_FALSE(Core::parseSurfaceMaterial(bad.dump(),error));
    }
    for(const auto& [field,badValue]:std::vector<std::pair<std::string,double>>{{"roughness",0},{"metallic",1.1},{"normalScale",5},{"occlusion",-1}}) {
        auto bad=json;bad[field]=badValue;CHECK_FALSE(Core::parseSurfaceMaterial(bad.dump(),error));CHECK_FALSE(error.empty());
    }
    auto bad=json;bad["version"]=2;CHECK_FALSE(Core::parseSurfaceMaterial(bad.dump(),error));
    bad=json;bad["version"]=1.0;CHECK_FALSE(Core::parseSurfaceMaterial(bad.dump(),error));
    bad=json;bad["unknown"]=0;CHECK_FALSE(Core::parseSurfaceMaterial(bad.dump(),error));
    CHECK_FALSE(Core::parseSurfaceMaterial("{\"mode\":2,"+text.substr(1),error));
    value.emissive.x=std::numeric_limits<float>::infinity();CHECK_FALSE(Core::validSurfaceMaterial(value));
}

TEST_CASE("L1 L2 native component contracts validate writes and restore atomically", "[lighting]")
{
    using namespace Arc;
    Scene::Scene scene;const auto entity=scene.createEntity();
    for(const auto* id:{"Light"}) {
        const auto* contract=Scene::ComponentRegistry::builtin(id);REQUIRE(contract);
        REQUIRE(Editor::ReflectionRegistry::findComponent(id));REQUIRE(contract->add(scene,entity));
        const auto text=contract->serialize(contract->read(scene,entity));
        const auto snapshot=contract->capture(contract->read(scene,entity));
        auto bad=nlohmann::json::parse(text);bad["version"]=999;
        CHECK_FALSE(contract->deserialize(contract->write(scene,entity),bad.dump()));
        CHECK(contract->serialize(contract->read(scene,entity))==text);
        REQUIRE(contract->restore(contract->write(scene,entity),snapshot));
    }
    const auto* light=Scene::ComponentRegistry::builtin("Light");
    CHECK_FALSE(light->findField("intensity")->write(light->write(scene,entity),-1.0F));
    CHECK_FALSE(light->findField("type")->write(light->write(scene,entity),7));
    CHECK(scene.getComponent<Scene::LightComponent>(entity).intensity==1);
    CHECK_FALSE(Scene::ComponentRegistry::builtin("MaterialInstance"));
    CHECK_FALSE(Editor::ReflectionRegistry::findComponent("MaterialInstance"));
}

TEST_CASE("L1 L2 scene prefab copies deletion undo and legacy migration retain lighting identity", "[lighting]")
{
    using namespace Arc;
    Editor::EditorServices services;auto& scene=services.editScene();const auto root=scene.createEntity("Light and material");
    scene.addComponent<Scene::LightComponent>(root).type=2;
    REQUIRE(scene.setEnvironmentSettings({{.2F,.3F,.4F},2.0F,true}));
    auto& binding=scene.addComponent<Scene::SpriteComponent>(root).material;
    binding.parameters.mask=Scene::MaterialOverrides::Mode|Scene::MaterialOverrides::BaseTexture;
    auto& material=binding.parameters.values;material.mode=3;material.baseTexture=Core::Uuid::generate();
    const auto before=Scene::SceneSerializer::serialize(scene);const auto loaded=Scene::SceneSerializer::deserialize(before);REQUIRE(loaded);
    CHECK(Scene::SceneSerializer::serialize(*loaded.scene)==before);
    CHECK(loaded.scene->getComponent<Scene::SpriteComponent>(root).material==binding);
    std::string error;const auto prefab=Scene::Prefab::capture(scene,root,error);REQUIRE(prefab);
    Scene::Scene target;const auto copy=prefab->instantiateSpatial(target,{2,0,0},error);REQUIRE(copy);
    CHECK(target.environmentSettings()==Scene::EnvironmentSettings{});
    CHECK(target.getComponent<Scene::SpriteComponent>(*copy).material.parameters.values.baseTexture==material.baseTexture);
    REQUIRE(services.executeCommand(std::make_unique<Editor::DeleteEntityCommand>(root)));
    REQUIRE(services.undo());CHECK(Scene::SceneSerializer::serialize(scene)==before);
    Scene::Scene old;auto oldEntity=old.createEntity();old.addComponent<Scene::SpriteComponent>(oldEntity);
    auto oldText=Scene::SceneSerializer::serialize(old);oldText.replace(0,std::string("ARC_SCENE 21").size(),"ARC_SCENE 20");
    const auto migrated=Scene::SceneSerializer::deserialize(oldText);REQUIRE(migrated);
    CHECK(migrated.scene->getComponent<Scene::SpriteComponent>(oldEntity).material.empty());
    CHECK_FALSE(migrated.scene->hasComponent<Scene::LightComponent>(oldEntity));
}

TEST_CASE("L1 scene light snapshots follow hierarchy sort UUIDs and enforce finite bounded input", "[lighting]")
{
    using namespace Arc;
    Scene::Scene scene;auto parent=scene.createEntity();scene.getComponent<Scene::TransformComponent>(parent).translation={2,3,4};
    auto light=scene.createEntity();REQUIRE(scene.setParent(light,parent));
    scene.addComponent<Scene::LightComponent>(light).type=1;
    auto& transform=scene.getComponent<Scene::TransformComponent>(light);transform.translation={1,0,0};
    std::string error;auto frame=Rendering::captureLighting(scene,error);REQUIRE(frame);
    CHECK(frame->count==1);CHECK(frame->lights[0].position==glm::vec3(3,3,4));
    Rendering::RenderSnapshot snapshot;snapshot.capture(scene);scene.getComponent<Scene::LightComponent>(light).intensity=2;
    CHECK(snapshot.lighting.lights[0].intensity==1);
    for(int i=1;i<8;++i)scene.addComponent<Scene::LightComponent>(scene.createEntity());
    frame=Rendering::captureLighting(scene,error);REQUIRE(frame);REQUIRE(frame->count==8);
    for(std::size_t i=1;i<frame->count;++i)CHECK(frame->lights[i-1].entity<frame->lights[i].entity);
    auto extra=scene.createEntity();scene.addComponent<Scene::LightComponent>(extra);
    CHECK_FALSE(Rendering::captureLighting(scene,error));CHECK(error.starts_with("LIGHTING_BUDGET_EXCEEDED"));
    scene.getComponent<Scene::LightComponent>(extra).enabled=false;REQUIRE(Rendering::captureLighting(scene,error));
    scene.getComponent<Scene::LightComponent>(light).type=0;scene.getComponent<Scene::TransformComponent>(light).scale={0,0,0};
    CHECK_FALSE(Rendering::captureLighting(scene,error));
}

TEST_CASE("Light edits preserve explicit and legacy values across type changes and prefab reload", "[lighting][imp23]")
{
    using namespace Arc;
    using Light = Scene::LightComponent;
    using SetLight = Editor::SetLightingComponentCommand<Light>;
    Editor::EditorServices services;
    auto& scene = services.editScene();
    const auto entity = scene.createEntity("Lamp");
    const auto* contract = Scene::ComponentRegistry::builtin("Light");
    REQUIRE(contract);
    REQUIRE(contract->add(scene, entity));
    const auto legacy = scene.getComponent<Light>(entity);
    CHECK(legacy.type == 0);
    CHECK(legacy.intensity == 1.0F);
    CHECK(legacy.range == 10.0F);
    auto missing = nlohmann::json::parse(contract->serialize(&legacy));
    missing.erase("range");
    CHECK_FALSE(contract->deserialize(contract->write(scene, entity), missing.dump()));
    CHECK(scene.getComponent<Light>(entity) == legacy);

    Light edited{1, {0.2F, 0.6F, 0.9F}, 3.75F, 7.25F, 11.5F, 41.5F, false};
    REQUIRE(services.executeCommand(std::make_unique<SetLight>(entity, edited)));
    for (const int type : {2, 0, 1}) {
        const auto before = edited;
        edited.type = type;
        REQUIRE(services.executeCommand(std::make_unique<SetLight>(entity, edited)));
        REQUIRE(services.undo());
        CHECK(scene.getComponent<Light>(entity) == before);
        REQUIRE(services.redo());
        CHECK(scene.getComponent<Light>(entity) == edited);
        const auto loaded = Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));
        REQUIRE(loaded);
        CHECK(loaded.scene->getComponent<Light>(entity) == edited);
        std::string error;
        const auto prefab = Scene::Prefab::capture(scene, entity, error);
        REQUIRE(prefab);
        const auto restored = Scene::PrefabSerializer::deserialize(Scene::PrefabSerializer::serialize(*prefab), error);
        REQUIRE(restored);
        Scene::Scene target;
        const auto copy = restored->instantiateSpatial(target, {0, 0, 0}, error);
        REQUIRE(copy);
        CHECK(target.getComponent<Light>(*copy) == edited);
    }
}

TEST_CASE("Local light attenuation stays smooth at the cutoff and both cone boundaries", "[lighting][imp23]")
{
    using namespace Arc::Rendering;
    DirectLight light;
    light.type = 1;
    light.intensity = 7.5F;
    light.range = 13.0F;
    const auto at = [&](float distance, float angle) {
        const auto a = glm::radians(angle);
        return directLightAttenuation(light, {distance * std::sin(a), 0, -distance * std::cos(a)});
    };
    CHECK(at(12.9F, 0) > at(12.99F, 0));
    CHECK(at(12.99F, 0) < 0.000001F);
    CHECK(at(13, 0) == 0);
    CHECK(at(14, 0) == 0);
    light.type = 2;
    light.innerCos = std::cos(glm::radians(20.0F));
    light.outerCos = std::cos(glm::radians(30.0F));
    CHECK(std::abs(at(4, 19.99F) - at(4, 20.01F)) < 0.00001F);
    CHECK(at(4, 21) > at(4, 25));
    CHECK(at(4, 25) > at(4, 29));
    CHECK(at(4, 29.99F) < 0.00001F);
    CHECK(at(4, 30.01F) == 0);
}

TEST_CASE("L1 point and spot attenuation honor range cone and directional invariance", "[lighting]")
{
    using namespace Arc::Rendering;
    DirectLight light;light.type=1;light.range=10;light.intensity=2;
    const auto nearAttenuation=directLightAttenuation(light,{0,0,-1}),farAttenuation=directLightAttenuation(light,{0,0,-2});
    CHECK(nearAttenuation>farAttenuation);CHECK(directLightAttenuation(light,{0,0,-10})==0);
    light.type=2;light.innerCos=std::cos(glm::radians(20.0F));light.outerCos=std::cos(glm::radians(30.0F));
    CHECK(directLightAttenuation(light,{0,0,-1})==nearAttenuation);CHECK(directLightAttenuation(light,{1,0,0})==0);
    light.type=0;CHECK(directLightAttenuation(light,{0,0,-100000})==2);
}

TEST_CASE("L1 L2 lighting commands reject whole invalid batches and preserve undo state", "[lighting]")
{
    using namespace Arc;
    Editor::EditorServices services;std::vector<Scene::Entity> lights;
    for(int i=0;i<8;++i) {
        auto entity=services.editScene().createEntity();lights.push_back(entity);
        REQUIRE(services.executeCommand(std::make_unique<Editor::SetLightingComponentCommand<Scene::LightComponent>>(entity,Scene::LightComponent{})));
    }
    auto extra=services.editScene().createEntity();const auto before=Scene::SceneSerializer::serialize(services.editScene());
    auto message=std::make_shared<std::string>();
    CHECK_FALSE(services.executeCommand(std::make_unique<Editor::SetLightingComponentCommand<Scene::LightComponent>>(extra,Scene::LightComponent{},message)));
    CHECK(message->starts_with("LIGHTING_BUDGET_EXCEEDED"));CHECK(Scene::SceneSerializer::serialize(services.editScene())==before);
    REQUIRE(services.undo());CHECK_FALSE(services.editScene().hasComponent<Scene::LightComponent>(lights.back()));
    services.editScene().addComponent<Scene::LightComponent>(extra);
    const auto beforeRedo=Scene::SceneSerializer::serialize(services.editScene());
    CHECK_FALSE(services.redo());CHECK(Scene::SceneSerializer::serialize(services.editScene())==beforeRedo);
    REQUIRE(services.editScene().removeComponent<Scene::LightComponent>(extra));
    REQUIRE(services.redo());CHECK(Scene::SceneSerializer::serialize(services.editScene())==before);
    services.editScene().addComponent<Scene::LightComponent>(extra);std::string error;
    CHECK_FALSE(services.enterPlayMode());CHECK(services.isEditing());
}

TEST_CASE("L2 reusable materials preserve source identity undo external conflict and project scope", "[lighting]")
{
    using namespace Arc;
    const auto root=std::filesystem::temp_directory_path()/("arc-lighting-material-"+Core::Uuid::generate().toString());
    Project::ProjectService project;std::string error;REQUIRE(project.create(root/"Game.arcproj","Material isolation",&error));
    const auto* context=project.context();const auto path=context->assetsPath()/"Shared.arcmaterial";
    Core::SurfaceMaterial surface;surface.mode=2;surface.metallic=.5F;
    REQUIRE(Core::writeNewTextFileAtomic(path,Core::serializeSurfaceMaterial(surface),&error));
    Assets::AssetRegistry registry;REQUIRE(Assets::AssetScanner(context->assetsPath(),registry).scan().succeeded());
    const auto* record=registry.find(std::filesystem::path("Shared.arcmaterial"));REQUIRE(record);const auto id=record->id;
    const auto importers=Assets::AssetImporterRegistry::createDefaults();const auto* importer=importers.find("MaterialImporter",1,Assets::AssetType::Material);REQUIRE(importer);
    const auto meta=Assets::AssetMetadataSerializer::load(Assets::AssetMetadataSerializer::metaPathFor(path));REQUIRE(meta);
    REQUIRE(importer->import({path,*meta.metadata,context->assetsPath()}).succeeded);
    Editor::EditorServices services;REQUIRE(services.configureProjectScripting(*context,registry));
    const auto entity=services.editScene().createEntity();
    services.editScene().addComponent<Scene::SpriteComponent>(entity);
    REQUIRE(services.executeCommand(std::make_unique<Editor::SetMaterialBindingCommand>(
        entity,Editor::MaterialTarget::Sprite,0,Scene::MaterialBinding{id,{}})));
    auto resources=Assets::resolveSceneMaterials(services.editScene(),context->assetsPath(),registry,error);REQUIRE(resources);CHECK(resources->materials.at(id)==surface);
    Assets::AssetRegistry other;CHECK_FALSE(Assets::resolveSceneMaterials(services.editScene(),context->assetsPath(),other,error));
    auto changed=surface;changed.roughness=.9F;const auto hash=Assets::AssetCache::hashFile(path);REQUIRE(hash);
    auto failure=std::make_shared<std::string>();
    REQUIRE(services.executeCommand(std::make_unique<Editor::EditMaterialCommand>(*context,registry,id,services.documentId(),services.documentGeneration(),*hash,changed,failure)));
    CHECK(Assets::loadMaterial(path,error)==changed);REQUIRE(services.undo());CHECK(Assets::loadMaterial(path,error)==surface);
    REQUIRE(services.redo());CHECK(Assets::loadMaterial(path,error)==changed);
    REQUIRE(Core::writeTextFileAtomic(path,Core::serializeSurfaceMaterial(surface),&error));
    CHECK_FALSE(services.undo());CHECK(*failure=="MATERIAL_SOURCE_CHANGED");CHECK(Assets::loadMaterial(path,error)==surface);
    auto stale=Editor::EditMaterialCommand(*context,registry,id,services.documentId(),services.documentGeneration(),
        *Assets::AssetCache::hashFile(path),changed,failure);
    services.closeProject();project.close();
    CHECK_FALSE(stale.execute(services));CHECK(*failure=="MATERIAL_CONTEXT_STALE");CHECK(Assets::loadMaterial(path,error)==surface);
}

TEST_CASE("Renderer slots inherit independently and commands round trip", "[lighting]")
{
    using namespace Arc;
    using Fields=Scene::MaterialOverrides;
    using Target=Editor::MaterialTarget;
    Editor::EditorServices services;
    auto& scene=services.editScene();
    const auto e=scene.createEntity();
    auto& mesh=scene.addComponent<Scene::MeshRendererComponent>(e);
    scene.addComponent<Scene::SpriteComponent>(e);
    const auto id=Core::Uuid::generate();
    mesh.materials={id};
    Scene::MaterialBinding local;
    local.parameters.mask=Fields::BaseColor|Fields::NormalTexture;
    local.parameters.values.baseColor={1,0,0,1};
    auto commit=[&](Target target,std::size_t slot,Scene::MaterialBinding value) {
        return services.executeCommand(std::make_unique<Editor::SetMaterialBindingCommand>(e,target,slot,value));
    };
    REQUIRE(commit(Target::Mesh,1,local));
    CHECK(mesh.binding(0).materialAsset==id);
    CHECK(mesh.binding(0).parameters.mask==0);
    CHECK(scene.getComponent<Scene::SpriteComponent>(e).material.empty());
    Core::SurfaceMaterial base;base.mode=2;base.normalTexture=id;base.baseTexture=id;base.roughness=.8F;
    auto result=mesh.binding(1).parameters.apply(base);
    CHECK(result.mode==2);
    CHECK(result.roughness==.8F);
    CHECK(result.baseTexture==id);
    CHECK_FALSE(result.normalTexture.isValid());
    CHECK(result.baseColor==local.parameters.values.baseColor);
    REQUIRE(services.undo());CHECK(mesh.binding(1).empty());
    REQUIRE(services.redo());CHECK(mesh.binding(1)==local);
    REQUIRE(commit(Target::Sprite,0,local));
    CHECK_FALSE(commit(Target::Sprite,1,local));
    CHECK_FALSE(commit(Target::Mesh,1024,local));
    auto invalid=local;invalid.parameters.mask=65536;
    CHECK_FALSE(commit(Target::Mesh,1,invalid));
    const auto text=Scene::SceneSerializer::serialize(scene);
    const auto loaded=Scene::SceneSerializer::deserialize(text);REQUIRE(loaded);
    CHECK(loaded.scene->getComponent<Scene::MeshRendererComponent>(e).binding(1)==local);
    CHECK(loaded.scene->getComponent<Scene::SpriteComponent>(e).material==local);
    REQUIRE(commit(Target::Mesh,1,{}));CHECK(mesh.binding(1).empty());
    CHECK(scene.getComponent<Scene::SpriteComponent>(e).material==local);
}

TEST_CASE("New material UUIDs require a project and cannot enter undo history", "[lighting][binding]")
{
    using namespace Arc;
    Editor::EditorServices services;
    auto& scene=services.editScene();
    const auto e=scene.createEntity();
    scene.addComponent<Scene::MeshRendererComponent>(e);
    scene.addComponent<Scene::SpriteComponent>(e);
    const auto original=Scene::SceneSerializer::serialize(scene);
    for(auto target:{Editor::MaterialTarget::Mesh,Editor::MaterialTarget::Sprite}) {
        auto error=std::make_shared<std::string>();
        Scene::MaterialBinding value{Core::Uuid::generate(),{}};
        CHECK_FALSE(services.executeCommand(std::make_unique<Editor::SetMaterialBindingCommand>(e,target,0,value,error)));
        CHECK(*error=="MATERIAL_PROJECT_REQUIRED");
        CHECK(Scene::SceneSerializer::serialize(scene)==original);
    }
    CHECK_FALSE(services.undo());
}

TEST_CASE("Clearing the last material field with stale draft values is reversible", "[lighting][binding]")
{
    using namespace Arc;
    using Target=Editor::MaterialTarget;
    for(auto target:{Target::Mesh,Target::Sprite}) {
        CAPTURE(static_cast<int>(target));
        Editor::EditorServices services;
        auto& scene=services.editScene();
        const auto e=scene.createEntity();
        auto& mesh=scene.addComponent<Scene::MeshRendererComponent>(e);
        auto& sprite=scene.addComponent<Scene::SpriteComponent>(e);
        auto read=[&]{return target==Target::Mesh?mesh.binding(1):sprite.material;};
        auto commit=[&](Scene::MaterialBinding value){
            return services.executeCommand(std::make_unique<Editor::SetMaterialBindingCommand>(
                e,target,target==Target::Mesh?1:0,value));
        };
        Scene::MaterialBinding draft;
        draft.parameters.mask=Scene::MaterialOverrides::Roughness;
        draft.parameters.values.roughness=.23F;
        draft.parameters.values.metallic=.75F;
        REQUIRE(commit(draft));
        CHECK(read().parameters.values.metallic==0.0F);
        draft.parameters.mask=0;
        draft.parameters.values.normalTexture=Core::Uuid::generate();
        REQUIRE(commit(draft));
        CHECK(mesh.overrides.empty());
        CHECK(read()==Scene::MaterialBinding{});
        REQUIRE(services.undo());
        CHECK(read().parameters.mask==Scene::MaterialOverrides::Roughness);
        CHECK(read().parameters.values.roughness==.23F);
        REQUIRE(services.redo());
        CHECK(read()==Scene::MaterialBinding{});
        REQUIRE(services.undo());
        REQUIRE(services.undo());
        CHECK(read().empty());
    }
}

TEST_CASE("Scene 21 material override migrates onto both renderer types", "[lighting]")
{
    using namespace Arc;
    Scene::Scene scene;auto e=scene.createEntity();
    scene.addComponent<Scene::MeshRendererComponent>(e);
    scene.addComponent<Scene::SpriteComponent>(e);
    auto text=Scene::SceneSerializer::serialize(scene);
    text.replace(0,12,"ARC_SCENE 21");
    Core::SurfaceMaterial values;values.roughness=.23F;
    auto data=nlohmann::json{{"version",1},{"material","none"},{"overrideParameters",false},
        {"surface",nlohmann::json::parse(Core::serializeSurfaceMaterial(values))}};
    std::ostringstream marker;marker<<"MaterialInstance 1 "<<std::quoted(data.dump())<<'\n';
    text.insert(text.find("extensions "),marker.str());
    auto loaded=Scene::SceneSerializer::deserialize(text);REQUIRE(loaded);
    auto& mesh=loaded.scene->getComponent<Scene::MeshRendererComponent>(e);
    CHECK(mesh.binding(3).parameters.apply({})==values);
    CHECK(loaded.scene->getComponent<Scene::SpriteComponent>(e).material.parameters.apply({})==values);
    REQUIRE(mesh.setBinding(1,{}));
    auto saved=Scene::SceneSerializer::serialize(*loaded.scene);
    CHECK(saved.find("MaterialInstance")==std::string::npos);
    auto again=Scene::SceneSerializer::deserialize(saved);REQUIRE(again);
    CHECK(again.scene->getComponent<Scene::MeshRendererComponent>(e).binding(1).empty());
    CHECK(again.scene->getComponent<Scene::MeshRendererComponent>(e).binding(2).parameters.apply({})==values);
}

TEST_CASE("Scene settings preserve lighting activation and isolate edit history from Play", "[lighting][scene-settings]")
{
    using namespace Arc;
    Editor::EditorServices services;
    auto& scene=services.editScene();
    REQUIRE_FALSE(Scene::ComponentRegistry::builtin("Environment"));
    REQUIRE_FALSE(Editor::ReflectionRegistry::findComponent("Environment"));
    std::string error;
    auto frame=Rendering::captureLighting(scene,error);
    REQUIRE(frame);CHECK_FALSE(frame->active);
    const auto initial=scene.settings();
    auto invalid=initial;
    invalid.physics.joltGravity.y=15;
    invalid.environment.ambientIntensity=std::numeric_limits<float>::infinity();
    CHECK_FALSE(scene.setSettings(invalid));
    CHECK(scene.settings()==initial);
    using Command=Editor::SetSceneEnvironmentCommand;
    CHECK_FALSE(services.executeCommand(std::make_unique<Command>(invalid.environment)));
    CHECK_FALSE(services.isDirty());
    const Scene::EnvironmentSettings env{{.25F,.5F,1},2,true};
    REQUIRE(services.executeCommand(std::make_unique<Command>(env)));
    CHECK(services.isDirty());CHECK(scene.entityCount()==0);
    Rendering::RenderSnapshot snapshot;snapshot.capture(scene);
    CHECK(snapshot.lighting.active);CHECK(snapshot.lighting.ambient==glm::vec3(.5F,1,2));
    REQUIRE(services.undo());CHECK(scene.settings()==initial);
    CHECK(snapshot.lighting.ambient==glm::vec3(.5F,1,2));
    REQUIRE(services.redo());CHECK(scene.environmentSettings()==env);
    REQUIRE(services.executeCommand(std::make_unique<Command>(Scene::EnvironmentSettings{})));
    CHECK(scene.settings()==initial);REQUIRE(services.undo());
    auto camera=scene.createEntity("Camera");
    scene.addComponent<Scene::CameraComponent>(camera).primary=true;
    const auto history=services.commandHistory().undoCount();
    REQUIRE(services.enterPlayMode());
    REQUIRE(services.runtimeScene()->environmentSettings()==env);
    REQUIRE(services.runtimeScene()->setEnvironmentSettings({{1,0,0},1,true}));
    CHECK_FALSE(services.executeCommand(std::make_unique<Command>(Scene::EnvironmentSettings{})));
    REQUIRE(services.stopPlayMode());
    CHECK(scene.environmentSettings()==env);CHECK(services.commandHistory().undoCount()==history);
    REQUIRE(services.undo());
    scene.addComponent<Scene::LightComponent>(camera).enabled=false;
    frame=Rendering::captureLighting(scene,error);REQUIRE(frame);
    CHECK(frame->active);CHECK(frame->count==0);CHECK(frame->ambient==glm::vec3(.03F));
}

TEST_CASE("Scene 21 and 22 migrate ambient without removing the owner or its hierarchy", "[lighting][scene-settings]")
{
    using namespace Arc;
    using IO=Scene::SceneSerializer;
    for(int version:{21,22}) {
        CAPTURE(version);
        Scene::Scene source;
        auto owner=source.createEntity("Existing owner"), child=source.createEntity("Child");
        REQUIRE(source.setParent(child,owner));
        source.addComponent<Scene::SpriteComponent>(owner).layer=7;
        auto legacy=IO::serialize(source);
        legacy.replace(0,12,"ARC_SCENE "+std::to_string(version));
        const auto untouched=IO::deserialize(legacy);REQUIRE(untouched);
        CHECK_FALSE(untouched.scene->environmentSettings().enabled);
        const auto offset=legacy.find("extensions ",legacy.find("entity "+owner.id.toString()));
        REQUIRE(offset!=std::string::npos);
        std::ostringstream marker;
        marker<<"Environment 1 "<<std::quoted(R"({"version":1,"ambient":[0.25,0.5,8]})")<<'\n';
        auto bad=legacy;bad.insert(offset,"Environment 1 \"{}\"\n");
        CHECK_FALSE(IO::deserialize(bad));
        legacy.insert(offset,marker.str());
        auto duplicate=legacy;
        duplicate.insert(duplicate.find("extensions ",duplicate.find("entity "+child.id.toString())),marker.str());
        CHECK_FALSE(IO::deserialize(duplicate));
        const auto path=std::filesystem::temp_directory_path()/("ambient-"+Core::Uuid::generate().toString()+".arcscene");
        std::string error;
        REQUIRE(Core::writeNewTextFileAtomic(path,legacy,&error));
        auto loaded=IO::load(path);INFO(loaded.message);REQUIRE(loaded);
        const Scene::EnvironmentSettings expected{{.25F,.5F,8},1,true};
        CHECK(loaded.scene->environmentSettings()==expected);
        CHECK(loaded.scene->entityCount()==2);
        CHECK(loaded.scene->entityName(owner)=="Existing owner");
        CHECK(loaded.scene->getComponent<Scene::SpriteComponent>(owner).layer==7);
        CHECK(loaded.scene->getComponent<Scene::TransformComponent>(child).parent==owner.id);
        REQUIRE(IO::save(*loaded.scene,path,&error));
        const auto backup=path.string()+".pre-v"+std::to_string(version)+"-to-v"+std::to_string(IO::currentVersion);
        std::ifstream original(backup,std::ios::binary);
        const std::string bytes(std::istreambuf_iterator<char>{original},{});
        CHECK(bytes==legacy);
        auto reopened=IO::load(path);REQUIRE(reopened);
        CHECK(reopened.scene->environmentSettings()==expected);
        const auto text=IO::serialize(*reopened.scene);
        CHECK(text.find("Environment 1 ")==std::string::npos);
        CHECK(text.find("ambient 1 ")!=std::string::npos);
        REQUIRE(reopened.scene->destroyEntity(owner));
        CHECK(reopened.scene->environmentSettings()==expected);
    }
}

TEST_CASE("L3 outdoor settings migrate v24 and select a deterministic directional shadow", "[scene-settings][lighting][l3]")
{
    using namespace Arc;
    using IO=Scene::SceneSerializer;
    auto loaded=IO::deserialize("ARC_SCENE 24\nname \"night\"\nphysics 0 -9 0 0 -9 0\ndisplay 1 0.1 0.2 0.3 -2 1\nentity_count 0\n");
    REQUIRE(loaded);
    auto& scene=*loaded.scene;
    auto env=scene.environmentSettings();
    CHECK_FALSE(env.shadows.enabled);
    CHECK_FALSE(env.sky.enabled);
    CHECK(env.display.exposureEV==-2);
    env.sky={Core::Uuid::generate(),true,90};
    env.shadows={true,12,.75F};
    REQUIRE(scene.setEnvironmentSettings(env));
    Rendering::RenderSnapshot snapshot;
    snapshot.capture(scene);
    CHECK_FALSE(snapshot.lighting.active);
    CHECK_FALSE(snapshot.lighting.shadowLight());
    CHECK(snapshot.lighting.sky==env.sky);
    CHECK(snapshot.lighting.shadows==env.shadows);
    const auto text=IO::serialize(scene);
    auto copy=IO::deserialize(text);
    REQUIRE(copy);
    CHECK(copy.scene->environmentSettings()==env);
    const auto start=text.find("outdoor ");
    REQUIRE(start!=std::string::npos);
    for(auto row:{"outdoor 1 none 0 0 30 1","outdoor 0 bad 0 0 30 1","outdoor 0 none 361 1 30 1",
                  "outdoor 0 none 0 1 0 1","outdoor 0 none 0 1 1 -1","outdoor 0 none 0 2 30 1"}) {
        auto broken=text;
        broken.replace(start,text.find('\n',start)-start,row);
        CHECK_FALSE(IO::deserialize(broken));
    }
    auto point=scene.createEntity();
    scene.addComponent<Scene::LightComponent>(point).type=1;
    snapshot.capture(scene);
    CHECK_FALSE(snapshot.lighting.shadowLight());
    auto a=scene.createEntity(), b=scene.createEntity();
    scene.addComponent<Scene::LightComponent>(b);
    scene.addComponent<Scene::LightComponent>(a);
    snapshot.capture(scene);
    auto index=snapshot.lighting.shadowLight();
    REQUIRE(index);
    CHECK(snapshot.lighting.lights[*index].entity==std::min(a.id,b.id));
    scene.getComponent<Scene::LightComponent>(a).enabled=false;
    scene.getComponent<Scene::LightComponent>(b).intensity=0;
    snapshot.capture(scene);
    CHECK_FALSE(snapshot.lighting.shadowLight());
}

TEST_CASE("IBL preserves older scenes and replaces ambient independently of the background", "[lighting][l3][scene-settings]")
{
    using namespace Arc;
    using Source=Scene::EnvironmentSource;
    using IO=Scene::SceneSerializer;
    auto loaded=IO::deserialize("ARC_SCENE 25\nname \"v25\"\nphysics 0 -9 0 0 -9 0\nambient 1 1 0 0 5\nentity_count 0\n");
    REQUIRE(loaded);
    auto& scene=*loaded.scene;
    auto env=scene.environmentSettings();
    CHECK(env.source()==Source::Solid);
    CHECK(env.ambient()==glm::vec3(5,0,0));
    env.setSource(Source::Sky);
    CHECK_FALSE(scene.setEnvironmentSettings(env));
    env.sky={Core::Uuid::generate(),false,60};
    env.ibl={Core::Uuid::generate(),.5F,-42,true};
    REQUIRE(scene.setEnvironmentSettings(env));
    Rendering::RenderSnapshot snap;
    snap.capture(scene);
    CHECK(snap.lighting.active);
    CHECK(snap.lighting.ambient==glm::vec3(0));
    CHECK_FALSE(snap.lighting.sky.enabled);
    CHECK(snap.lighting.iblTexture==env.sky.texture);
    CHECK(snap.lighting.iblRotationDegrees==60);
    Core::StateDigest a,b;
    IO::summarize(scene,a);
    env.setSource(Source::Texture);
    env.ibl.syncSkyRotation=false;
    REQUIRE(scene.setEnvironmentSettings(env));
    IO::summarize(scene,b);
    CHECK(a.value()!=b.value());
    CHECK(env.lightingTexture()==env.ibl.texture);
    CHECK(env.lightingRotation()==-42);
    auto text=IO::serialize(scene);
    auto copy=IO::deserialize(text);
    REQUIRE(copy);
    CHECK(copy.scene->environmentSettings()==env);
    const auto at=text.find("ibl ");
    REQUIRE(at!=std::string::npos);
    for(auto bad:{"ibl 3 none 1 0 0","ibl 2 none 1 361 0","ibl 8 none 1 0 0",
                  "ibl 0 none 1 0 2","ibl 2 none -1 0 1","ibl 1 none 1 0 1"}) {
        auto broken=text;
        broken.replace(at,text.find('\n',at)-at,bad);
        CHECK_FALSE(IO::deserialize(broken));
    }
    env.setSource(Source::None);
    REQUIRE(scene.setEnvironmentSettings(env));
    snap.capture(scene);
    CHECK_FALSE(snap.lighting.active);
    CHECK(snap.lighting.ambient==glm::vec3(.03F));
}

TEST_CASE("L3 sky uses project textures and participates in scene import and command history", "[scene-settings][lighting][l3]")
{
    using namespace Arc;
    using Command=Editor::SetSceneEnvironmentCommand;
    Editor::EditorServices services;
    auto env=services.editScene().environmentSettings();
    env.sky={Core::Uuid::generate(),true,0};
    CHECK_FALSE(services.executeCommand(std::make_unique<Command>(env)));
    const auto root=std::filesystem::temp_directory_path()/("sky-"+Core::Uuid::generate().toString());
    Project::ProjectService project;
    std::string error;
    REQUIRE(project.create(root/"Game.arcproj","Sky",&error));
    const auto assets=project.context()->assetsPath();
    const auto file=assets/"Outdoor.arcscene";
    REQUIRE(Core::writeNewTextFileAtomic(assets/"Sky.png",Tests::lightingTextureBytes().at("panorama"),&error));
    Assets::AssetRegistry registry;
    REQUIRE(Assets::AssetScanner(assets,registry).scan().succeeded());
    const auto* texture=registry.find(std::filesystem::path("Sky.png"));
    REQUIRE(texture);
    env.sky.texture=texture->id;
    REQUIRE(services.configureProjectScripting(*project.context(),registry));
    REQUIRE(services.executeCommand(std::make_unique<Command>(env)));
    REQUIRE(services.undo());
    CHECK_FALSE(services.editScene().environmentSettings().sky.texture.isValid());
    REQUIRE(services.redo());
    REQUIRE(Scene::SceneSerializer::save(services.editScene(),file,&error));
    REQUIRE(Assets::AssetScanner(assets,registry).scan().succeeded());
    const auto meta=Assets::AssetMetadataSerializer::load(Assets::AssetMetadataSerializer::metaPathFor(file));
    REQUIRE(meta);
    const auto importers=Assets::AssetImporterRegistry::createDefaults();
    const auto* importer=importers.find("SceneImporter",1,Assets::AssetType::Scene);
    REQUIRE(importer);
    const auto result=importer->import({file,*meta.metadata,assets});
    REQUIRE(result.succeeded);
    CHECK(result.dependencies==std::vector<Core::Uuid>{env.sky.texture});
    auto resources=Assets::resolveSceneMaterials(services.editScene(),assets,registry,error);
    REQUIRE(resources);
    CHECK(resources->textures.contains(env.sky.texture));
    env.ibl.texture=env.sky.texture;
    env.setSource(Scene::EnvironmentSource::Texture);
    REQUIRE(services.executeCommand(std::make_unique<Command>(env)));
    REQUIRE(services.undo());
    CHECK_FALSE(services.editScene().environmentSettings().useIbl);
    REQUIRE(services.redo());
    CHECK(services.editScene().environmentSettings()==env);
    env.ibl.texture=meta.metadata->id;
    CHECK_FALSE(services.executeCommand(std::make_unique<Command>(env)));
    REQUIRE(services.editScene().setEnvironmentSettings(env));
    CHECK_FALSE(Assets::resolveSceneMaterials(services.editScene(),assets,registry,error));
    CHECK(error.starts_with("IBL_TEXTURE_INVALID"));
    env.ibl.texture=env.sky.texture;
    env.sky.texture=meta.metadata->id;
    CHECK_FALSE(services.executeCommand(std::make_unique<Command>(env)));
    REQUIRE(services.editScene().setEnvironmentSettings(env));
    CHECK_FALSE(Assets::resolveSceneMaterials(services.editScene(),assets,registry,error));
    CHECK(error.starts_with("SKY_TEXTURE_INVALID"));
}

TEST_CASE("L3 display settings preserve camera defaults and upgrade v23 without activating lights", "[scene-settings][lighting][l3]")
{
    using namespace Arc;
    using IO=Scene::SceneSerializer;
    Editor::EditorServices services;
    auto& scene=services.editScene();
    const glm::vec4 camera(.1F,.2F,.3F,.4F);
    auto env=scene.environmentSettings();
    CHECK(env.display.clearColor(camera)==camera);
    env.display={true,{.5F,.25F,.75F},2,Scene::ToneMapping::Reinhard};
    REQUIRE(services.executeCommand(std::make_unique<Editor::SetSceneEnvironmentCommand>(env)));
    CHECK(services.isDirty());
    Rendering::RenderSnapshot snapshot;
    snapshot.capture(scene);
    CHECK_FALSE(snapshot.lighting.active);
    CHECK(snapshot.lighting.display.clearColor(camera)==glm::vec4(.5F,.25F,.75F,1));
    REQUIRE(services.undo());
    CHECK(scene.environmentSettings()==Scene::EnvironmentSettings{});
    CHECK(snapshot.lighting.display==env.display);
    REQUIRE(services.redo());
    const auto text=IO::serialize(scene);
    auto copy=IO::deserialize(text);
    REQUIRE(copy);
    CHECK(copy.scene->environmentSettings()==env);
    Core::StateDigest before,after;
    IO::summarize(scene,before);
    env.display.exposureEV=-10;
    REQUIRE(scene.setEnvironmentSettings(env));
    IO::summarize(scene,after);
    CHECK(before.value()!=after.value());
    const auto start=text.find("display ");
    REQUIRE(start!=std::string::npos);
    for(auto row:{"display 2 0 0 0 0 0","display 0 0 0 1.1 0 0","display 1 0 0 0 -11 0",
                  "display 1 0 0 0 0 2","display 1 0 0 0 0","display 1 0 0 0 0 0\ndisplay 1 0 0 0 0 0"}) {
        auto malformed=text;
        malformed.replace(start,text.find('\n',start)-start,row);
        CHECK_FALSE(IO::deserialize(malformed));
    }
    const std::string bytes="ARC_SCENE 23\nname \"legacy\"\nphysics 0 -9 0 0 -9 0\nambient 1 1 0 0 2\nentity_count 0\n";
    const auto path=std::filesystem::temp_directory_path()/("display-"+Core::Uuid::generate().toString()+".arcscene");
    std::string error;
    REQUIRE(Core::writeNewTextFileAtomic(path,bytes,&error));
    auto legacy=IO::load(path);
    REQUIRE(legacy);
    CHECK(legacy.scene->environmentSettings().ambient()==glm::vec3(2,0,0));
    CHECK(legacy.scene->environmentSettings().display==Scene::DisplaySettings{});
    CHECK(IO::serialize(*legacy.scene).find("display ")==std::string::npos);
    const auto backup=path.string()+".pre-v23-to-v"+std::to_string(IO::currentVersion);
    CHECK_FALSE(std::filesystem::exists(backup));
    auto upgraded=legacy.scene->environmentSettings();
    upgraded.display=env.display;
    REQUIRE(legacy.scene->setEnvironmentSettings(upgraded));
    REQUIRE(IO::save(*legacy.scene,path,&error));
    std::ifstream original(backup,std::ios::binary);
    const std::string preserved(std::istreambuf_iterator<char>{original},{});
    CHECK(preserved==bytes);
    auto reopened=IO::load(path);
    REQUIRE(reopened);
    CHECK(reopened.scene->environmentSettings()==upgraded);
}

TEST_CASE("Scene environment persists disabled drafts and rejects broken v23 records", "[scene-settings]")
{
    using namespace Arc;
    using IO=Scene::SceneSerializer;
    Scene::Scene scene;
    Core::StateDigest defaults,changed,restored;
    IO::summarize(scene,defaults);
    auto value=scene.settings();
    value.environment={{.2F,.4F,.6F},3,false};
    value.physics.joltGravity.y=-2;
    REQUIRE(scene.setSettings(value));
    const auto text=IO::serialize(scene);
    auto copy=IO::deserialize(text);REQUIRE(copy);
    CHECK(copy.scene->settings()==value);
    std::string error;
    const auto frame=Rendering::captureLighting(*copy.scene,error);REQUIRE(frame);
    CHECK_FALSE(frame->active);
    CHECK(frame->ambient==glm::vec3(.03F));
    REQUIRE(scene.setPhysicsSettings(Scene::PhysicsSettings{}));
    IO::summarize(scene,changed);
    CHECK(changed.value()!=defaults.value());
    REQUIRE(scene.setEnvironmentSettings({}));
    IO::summarize(scene,restored);
    CHECK(restored.value()==defaults.value());
    for(auto row:{"ambient 2 1 1 1 1","ambient 1 1 -1 1 1","ambient 1 1 1 1 1001",
                  "ambient 1 1 1 1","ambient 1 1 1 1 1\nambient 1 0 0 0 0"}) {
        auto malformed=text;
        const auto start=text.find("ambient ");
        malformed.replace(start,text.find('\n',start)-start,row);
        CHECK_FALSE(IO::deserialize(malformed));
    }
}
