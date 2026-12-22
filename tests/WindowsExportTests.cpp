#include <Arc/Export/WindowsExport.h>
#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Animation/AnimationGraphSystem.h>
#include <Arc/Animation/BoneAttachment.h>
#include <Arc/Assets/Model.h>
#include <Arc/Editor/BuiltinPrimitiveCommand.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Export/PeImports.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/ScriptComponentAssets.h>
#include <Arc/Scripting/ScriptComponents.h>
#include <Arc/Scripting/LogicGraph.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetFileOperations.h>
#include <Arc/Assets/AssetImportQueue.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include <Arc/Core/BuildInfo.h>
#include <Arc/Core/Path.h>
#include <Arc/Project/PlayerPackage.h>
#include <Arc/Project/ProjectSerializer.h>
#include <Arc/Project/ProjectService.h>
#include <nlohmann/json.hpp>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <Arc/Editor/ProjectTemplates.h>
#include "performance/PlayerMeasurementsTests.inl"
#include <Arc/Editor/EditorServices.h>
#include <Arc/Physics/ScenePhysics.h>
#include "models/ModelCollisionFixture.inl"
#include "models/SkeletalFixture.h"

namespace
{
using namespace Arc;

using Json = nlohmann::json;
void write(const std::filesystem::path& path, const std::string& text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path,std::ios::binary);
    output.write(text.data(),static_cast<std::streamsize>(text.size()));
}
std::string read(const std::filesystem::path& path)
{
    std::ifstream input(path,std::ios::binary);
    return {std::istreambuf_iterator<char>{input},{}};
}
void pe(const std::filesystem::path& file, const std::vector<std::string>& imports,
    const std::vector<std::string>& delayed = {})
{
    std::string bytes(0x1200,'\0');
    auto u16 = [&](std::size_t at,std::uint16_t value) {
        bytes[at]=static_cast<char>(value); bytes[at+1]=static_cast<char>(value>>8);
    };
    auto u32 = [&](std::size_t at,std::uint32_t value) {
        for(int i=0;i<4;++i) bytes[at+i]=static_cast<char>(value>>(i*8));
    };
    u16(0,0x5a4d); u32(60,0x80); u32(0x80,0x4550);
    u16(0x84,0x8664); u16(0x86,1); u16(0x94,240);
    const std::size_t optional=0x98, section=0x188;
    u16(optional,0x20b); u32(optional+60,0x200); u32(optional+108,16);
    u32(section+8,0x1000); u32(section+12,0x1000); u32(section+16,0x1000); u32(section+20,0x200);
    if(!imports.empty())
    {
        u32(optional+120,0x1000); u32(optional+124,static_cast<std::uint32_t>((imports.size()+1)*20));
        for(std::size_t i=0;i<imports.size();++i)
        {
            u32(0x200+i*20+12,static_cast<std::uint32_t>(0x1200+i*128));
            bytes.replace(0x400+i*128,imports[i].size(),imports[i]);
        }
    }
    if(!delayed.empty())
    {
        u32(optional+216,0x1600); u32(optional+220,static_cast<std::uint32_t>((delayed.size()+1)*32));
        for(std::size_t i=0;i<delayed.size();++i)
        {
            u32(0x800+i*32,1); u32(0x800+i*32+4,static_cast<std::uint32_t>(0x1800+i*128));
            bytes.replace(0xa00+i*128,delayed[i].size(),delayed[i]);
        }
    }
    write(file,bytes);
}
struct ExportFixture
{
    std::filesystem::path root = std::filesystem::temp_directory_path()
        / ("arc-export-"+Core::Uuid::generate().toString());
    std::filesystem::path source = root/"Source", runtime=root/"Runtime", redist=root/"Redist", notices=root/"Notices";
    Project::ProjectService project;
    ExportFixture()
    {
        const auto original=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples/SampleGame";
        std::filesystem::create_directories(source);
        std::filesystem::copy(original/"Assets",source/"Assets",std::filesystem::copy_options::recursive);
        std::filesystem::create_directories(source/"Settings");
        std::filesystem::copy_file(original/"Settings/Input.json",source/"Settings/Input.json");
        std::filesystem::copy_file(original/"SampleGame.arcproj",source/"Game.arcproj");
        REQUIRE(project.open(source/"Game.arcproj"));
        pe(runtime/"ArcPlayer.exe",{"SDL3.dll","KERNEL32.dll","vcruntime140.dll"});
        pe(runtime/"SDL3.dll",{"fmt.dll","USER32.dll"}); pe(runtime/"fmt.dll",{});
        pe(redist/"vcruntime140.dll",{"api-ms-win-crt-runtime-l1-1-0.dll"});
        pe(runtime/"Unused.dll",{}); pe(runtime/"Qt6Core.dll",{});
        for(const auto* name:{"vs_triangle.bin","fs_triangle.bin","vs_sprite.bin","fs_sprite.bin","vs_mesh.bin","fs_mesh.bin"})
            write(runtime/"shaders"/name,"test shader");
        write(notices/"sdl3/copyright","Test notice\n");
        stamp();
    }
    void stamp(const char* configuration="Release") const
    {
        const auto hash=Assets::AssetCache::hashFile(runtime/"ArcPlayer.exe"); REQUIRE(hash);
        write(runtime/"ArcPlayer.runtime.json",Json{{"formatVersion",1},{"configuration",configuration},
            {"architecture","x64"},{"subsystem","windows"},{"engineVersion",Core::version()},{"playerSha256",*hash}}.dump());
    }
    Export::WindowsExportOptions options() const { return {runtime,redist,notices,{}}; }
};
}

using namespace Arc;

TEST_CASE("Built-in primitive scenes export and reopen without external mesh files", "[imp14][export]")
{
    ExportFixture f;
    Editor::EditorServices services;
    const auto camera = services.editScene().createEntity("Camera");
    services.editScene().addComponent<Scene::CameraComponent>(camera).primary = true;
    for (unsigned i = 0; i < 5; ++i)
        REQUIRE(services.executeCommand(std::make_unique<Editor::CreateBuiltinPrimitiveCommand>(static_cast<Assets::BuiltinPrimitive>(i))));
    std::string error;
    const auto scenePath = f.source / "Assets/Scenes/Primitives.arcscene";
    REQUIRE(Scene::SceneSerializer::save(services.editScene(), scenePath, &error));
    Assets::AssetRegistry assets;
    REQUIRE(Assets::AssetScanner(f.source / "Assets", assets).scan().succeeded());
    const auto count = assets.records().size();
    auto options = f.options();
    options.startupScene = assets.find(std::filesystem::path("Scenes/Primitives.arcscene"))->id;
    Export::WindowsExportPlan plan;
    const auto output = f.root / "PrimitiveGame";
    const bool planned = Export::planWindowsExport(*f.project.context(), options, output, plan, error);
    INFO(error);
    REQUIRE(planned);
    REQUIRE(Export::writeWindowsExport(plan, error));
    REQUIRE(Export::validateWindowsPackage(output, error));
    CHECK_FALSE(std::filesystem::exists(output / "project/RuntimeModels"));
    Assets::AssetRegistry packaged;
    REQUIRE(Assets::AssetScanner(output / "project/Assets", packaged).scan().succeeded());
    CHECK(packaged.records().size() == count);
    auto loaded = Scene::SceneSerializer::load(output / "project/Assets/Scenes/Primitives.arcscene");
    REQUIRE(loaded);
    for (const auto entity : loaded.scene->entities()) {
        if (!loaded.scene->hasComponent<Scene::MeshRendererComponent>(entity)) continue;
        const auto& mesh = loaded.scene->getComponent<Scene::MeshRendererComponent>(entity);
        CHECK(packaged.isValidReference(mesh.meshAsset, Assets::AssetType::Mesh));
        REQUIRE(Assets::builtinPrimitiveMesh(mesh.meshAsset));
        CHECK(packaged.isValidReference(mesh.materials.front(), Assets::AssetType::Material));
    }
}

TEST_CASE("A4 exported graph retains source dependencies and activates from a reopened package", "[animation-a4][export]")
{
    ExportFixture fixture;
    const auto& project = *fixture.project.context();
    Assets::AssetRegistry assets;
    Assets::AssetScanner scanner(project.assetsPath(), assets);
    REQUIRE(scanner.scan().succeeded());
    const auto frame = std::filesystem::path(ARC_TEST_SOURCE_DIR) / "examples/FlipbookSample/Assets/Textures/frame0.bmp";
    std::filesystem::copy_file(frame, project.assetsPath() / "GraphFrame.bmp");
    REQUIRE(scanner.scan().succeeded());
    const auto texture = assets.find("GraphFrame.bmp")->id;
    write(project.assetsPath() / "GraphTest.arcflipbook", Assets::serializeFlipbook({{
        {"Idle", true, {{texture, .125}}, {}}, {"Run", true, {{texture, .125}}, {}}}}));
    REQUIRE(scanner.scan().succeeded());
    Assets::AnimationGraphAsset graph;
    graph.source = assets.find("GraphTest.arcflipbook")->id;
    const Core::Uuid idle{4, 1}, run{4, 2};
    graph.graph.defaultState = idle;
    graph.graph.states = {{idle, "Idle", std::string("Idle")}, {run, "Run", std::string("Run")}};
    graph.graph.parameters = {{"moving", Animation::ParameterType::Boolean, false}};
    graph.graph.transitions = {{idle, run, {{"moving"}}}};
    write(project.assetsPath() / "GraphTest.arcanimgraph", Assets::serializeAnimationGraph(graph));
    Tests::SkeletalFixture rig(project.assetsPath() / "GraphRig");
    std::string error;
    auto model = rig.load(error);
    REQUIRE(model);
    rig.metadata.importSettings = model->settings;
    REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(rig.metadata,
        Assets::AssetMetadataSerializer::metaPathFor(rig.root / "rig.gltf")));
    const auto& skeleton = model->skeletons.front();
    Assets::AnimationGraphAsset skeletalGraph;
    skeletalGraph.source = model->id;
    skeletalGraph.skeleton = skeleton.id;
    skeletalGraph.graph.defaultState = idle;
    skeletalGraph.graph.states = {{idle, "Idle", Animation::SkeletalState{model->animations.front().id}}};
    const Core::Uuid jump{4, 3}, hurt{4, 4};
    for (const auto& [id, name] : {std::pair{run, "Run"}, std::pair{jump, "Jump"}, std::pair{hurt, "Hurt"}})
        skeletalGraph.graph.states.push_back({id, name, Animation::SkeletalState{model->animations.front().id}});
    skeletalGraph.graph.parameters = {{"stage", Animation::ParameterType::Number, 0.0}};
    skeletalGraph.graph.transitions = {{idle, run, {{"stage", Animation::Comparison::GreaterEqual, 1.0}}},
        {run, jump, {{"stage", Animation::Comparison::GreaterEqual, 2.0}}},
        {jump, hurt, {{"stage", Animation::Comparison::GreaterEqual, 3.0}}}};
    write(project.assetsPath() / "GraphRig.arcanimgraph", Assets::serializeAnimationGraph(skeletalGraph));
    for (const auto* name : {"vs_skinned_mesh.bin", "fs_skinned_mesh.bin"})
        write(fixture.runtime / "shaders" / name, "skin shader fixture");
    REQUIRE(scanner.scan().succeeded());
    Scene::Scene scene;
    const auto camera = scene.createEntity("Camera");
    scene.addComponent<Scene::CameraComponent>(camera).primary = true;
    const auto sprite = scene.createEntity("Graph Sprite");
    scene.addComponent<Scene::SpriteComponent>(sprite);
    const auto graphId = assets.find("GraphTest.arcanimgraph")->id;
    auto& binding = scene.addComponent<Scene::AnimatorComponent>(sprite);
    binding.animationAsset = graphId;
    binding.boolOverrides["moving"] = true;
    const auto prefab = Assets::modelPrefab(*model, error);
    REQUIRE(prefab);
    const auto character = prefab->instantiateSpatial(scene, {}, error);
    REQUIRE(character);
    scene.addComponent<Scene::AnimatorComponent>(*character).animationAsset = assets.find("GraphRig.arcanimgraph")->id;
    const auto weapon = scene.createEntity("Weapon");
    REQUIRE(scene.setParent(weapon, *character));
    scene.addComponent<Scene::BoneAttachmentComponent>(weapon,
        Scene::BoneAttachmentComponent{skeleton.id, Animation::boneJointPath(skeleton, skeleton.joints.back())});
    const auto secondCharacter = prefab->instantiateSpatial(scene, {2, 0, 0}, error);
    REQUIRE(secondCharacter);
    scene.addComponent<Scene::AnimatorComponent>(*secondCharacter).animationAsset = assets.find("GraphRig.arcanimgraph")->id;
    write(project.scriptsPath() / "GraphAcceptance.lua", R"lua(
local elapsed = 0
local emitted = -1
return { update = function(self, dt)
    elapsed = elapsed + dt
    local stage = math.min(3, math.floor(elapsed / 0.25))
    assert(Animation.set_number('stage', stage))
    if emitted ~= stage then print('stage10-state:' .. stage); emitted = stage end
end }
)lua");
    REQUIRE(scanner.scan().succeeded());
    scene.addComponent<Scene::ScriptComponent>(*character).scriptAsset = assets.find("Scripts/GraphAcceptance.lua")->id;
    REQUIRE(Scene::SceneSerializer::save(scene, project.scenesPath() / "GraphTest.arcscene", &error));
    REQUIRE(scanner.scan().succeeded());
    auto options = fixture.options();
    options.startupScene = assets.find("Scenes/GraphTest.arcscene")->id;
    const auto output = fixture.root / "GraphGame";
    Export::WindowsExportPlan plan;
    const bool planned = Export::planWindowsExport(project, options, output, plan, error);
    INFO(error);
    REQUIRE(planned);
    REQUIRE(Export::writeWindowsExport(plan, error));
    REQUIRE(Export::validateWindowsPackage(output, error));
    Project::ProjectService packaged;
    REQUIRE(packaged.open(output / "project/Game.arcproj", &error));
    Assets::AssetRegistry packedAssets;
    REQUIRE(Assets::AssetScanner(packaged.context()->assetsPath(), packedAssets).scan().succeeded());
    REQUIRE(packedAssets.find(graphId));
    auto loaded = Scene::SceneSerializer::load(packaged.context()->scenesPath() / "GraphTest.arcscene");
    REQUIRE(loaded);
    Scripting::ProjectScriptRuntime runtime(*loaded.scene, *packaged.context(), packedAssets);
    REQUIRE(runtime.start());
    runtime.update(.1);
    REQUIRE(runtime.animationGraphs()->player(sprite));
    CHECK(runtime.animationGraphs()->player(sprite)->playback().state == run);
    REQUIRE(runtime.animationGraphs()->player(*character));
    CHECK(loaded.scene->worldTransform(weapon)[3].y > 1);
    const auto firstPosition = loaded.scene->worldTransform(weapon)[3];
    for (int i = 0; i < 12; ++i) runtime.update(.1);
    CHECK(runtime.animationGraphs()->player(*character)->playback().state == hurt);
    CHECK(runtime.animationGraphs()->player(*secondCharacter)->playback().state == idle);
    CHECK(loaded.scene->worldTransform(weapon)[3] != firstPosition);
    const auto& diagnostics = runtime.diagnostics();
    CHECK(diagnostics.end() == std::ranges::find_if(diagnostics, [](const auto& diagnostic) {
        return diagnostic.severity == Scripting::ScriptDiagnosticSeverity::Error;
    }));
    // A changed imported-model revision must rebuild the runtime binding while
    // preserving the other character's independent parameters.
    const auto modelRecord = *packedAssets.find(model->id);
    REQUIRE(packedAssets.setImportArtifact(model->id, "stage10-reimport-revision",
        "stage10/reimport.arcmodel", modelRecord.dependencies));
    runtime.update(.1);
    REQUIRE(runtime.animationGraphs()->player(*character));
    REQUIRE(runtime.animationGraphs()->player(*secondCharacter));
    CHECK(runtime.animationGraphs()->player(*secondCharacter)->playback().state == idle);
    const auto startupScene = packedAssets.find("Scenes/GraphTest.arcscene")->id;
    REQUIRE(runtime.requestScene(startupScene));
    runtime.update(.1);
    CHECK(runtime.sceneGeneration() == 1);
    REQUIRE(runtime.animationGraphs()->player(*character));
    runtime.update(.1);
    CHECK(runtime.animationGraphs()->player(*character)->playback().state == idle);
    {
        Project::ProjectService otherProject;
        REQUIRE(otherProject.open(output / "project/Game.arcproj", &error));
        Assets::AssetRegistry otherAssets;
        REQUIRE(Assets::AssetScanner(otherProject.context()->assetsPath(), otherAssets).scan().succeeded());
        auto otherScene = Scene::SceneSerializer::load(otherProject.context()->scenesPath() / "GraphTest.arcscene");
        REQUIRE(otherScene);
        Scripting::ProjectScriptRuntime otherRuntime(*otherScene.scene, *otherProject.context(), otherAssets);
        REQUIRE(otherRuntime.start());
        otherRuntime.update(.8);
        CHECK(otherRuntime.animationGraphs()->player(*character)->playback().state == run);
        CHECK(runtime.animationGraphs()->player(*character)->playback().state == idle);
        CHECK(runtime.animationGraphs()->player(*character)->playback().time !=
            otherRuntime.animationGraphs()->player(*character)->playback().time);
    }
    runtime.close();
}





TEST_CASE("Generated model collision exports independently and supports actual falling-body contacts", "[model-collision][export]")
{
    ModelCollisionFixture f;ExportFixture delivery;std::string error;
    const auto preview=f.preview(Editor::ModelCollisionShape::StaticMesh);INFO(preview.message);REQUIRE(preview);REQUIRE(f.apply(preview));
    auto& scene=f.services.editScene();const auto ball=scene.createEntity("Falling probe");
    scene.getComponent<Scene::TransformComponent>(ball).translation={2,5,-1};scene.addComponent<Scene::RigidBody3DComponent>(ball);
    auto& sphere=scene.addComponent<Scene::Collider3DComponent>(ball);sphere.shape=1;sphere.radius=0.25F;
    const auto camera=scene.createEntity("Camera");scene.addComponent<Scene::CameraComponent>(camera).primary=true;
    std::filesystem::create_directories(f.project.scenesPath());const auto path=f.project.scenesPath()/"Generated.arcscene";
    REQUIRE(Scene::SceneSerializer::save(scene,path,&error));REQUIRE(Assets::AssetScanner(f.project.assetsPath(),f.assets).scan().succeeded());
    const auto startup=f.assets.find(std::filesystem::path("Scenes/Generated.arcscene"))->id;
    auto options=delivery.options();options.startupScene=startup;Export::WindowsExportPlan plan;const auto output=f.root/"CollisionGame";
    REQUIRE(Export::planWindowsExport(f.project,options,output,plan,error));REQUIRE(Export::writeWindowsExport(plan,error));REQUIRE(Export::validateWindowsPackage(output,error));
    CHECK(std::ranges::find(plan.physicsWorlds,std::string("Jolt"))!=plan.physicsWorlds.end());
    Project::ProjectService packaged;REQUIRE(packaged.open(output/"project/Game.arcproj",&error));Assets::AssetRegistry assets;
    REQUIRE(Assets::AssetScanner(packaged.context()->assetsPath(),assets).scan().succeeded());
    const auto id=preview.collider.meshAsset;REQUIRE(assets.isValidReference(id,Assets::AssetType::CollisionMesh));
    auto loaded=Scene::SceneSerializer::load(output/"project/Assets/Scenes/Generated.arcscene");REQUIRE(loaded);
    Physics::ScenePhysics physics(*loaded.scene,Assets::collisionMeshProvider(packaged.context()->assetsPath(),packaged.context()->cachePath(),packaged.context()->root(),assets));
    REQUIRE(physics.start(error));for(int i=0;i<180;++i)REQUIRE(physics.step(1.0/60,error));
    const auto height=loaded.scene->getComponent<Scene::TransformComponent>(ball).translation.y;
    CHECK(height>2.1F);CHECK(height<2.4F);physics.stop();
    if(const char* receipt=std::getenv("ARC_MODEL_COLLISION_RECEIPT"))write(std::filesystem::path(receipt),
        Json{{"project",f.project.projectFile().generic_string()},{"startupScene",startup.toString()},
            {"collisionResource",f.assets.find(id)->relativePath.generic_string()},{"landingHeight",height}}.dump(2));
}

TEST_CASE("Imported folder model survives scene reopen and independent Windows export", "[asset-source-import][export]")
{
    ExportFixture f;std::string error;
    Assets::AssetRegistry assets;
    const auto fixtures=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"tests/models/contract-v1";
    const auto source=f.root/"External/Robot";
    std::filesystem::create_directories(source/"Models");
    std::filesystem::create_directories(source/"Data");
    std::filesystem::create_directories(source/"Textures");
    auto document=Json::parse(read(fixtures/"external.gltf"));
    document["buffers"][0]["uri"]="../Data/triangle.bin";
    document["images"][0]["uri"]="../Textures/checker.png";
    write(source/"Models/external.gltf",document.dump());
    std::filesystem::copy_file(fixtures/"triangle.bin",source/"Data/triangle.bin");
    std::filesystem::copy_file(fixtures/"checker.png",source/"Textures/checker.png");
    Assets::AssetFileOperations operations(f.source/"Assets",assets);
    const auto imported=operations.importFiles({source},"Imported");INFO(imported.message);REQUIRE(imported.succeeded);
    REQUIRE(Assets::AssetScanner(f.source/"Assets",assets).scan().succeeded());
    const auto id=assets.find(std::filesystem::path("Imported/Robot/Models/external.gltf"))->id;
    Assets::AssetImportQueue queue(f.source/"Assets",f.source/"Library");
    queue.enqueue(*assets.find(id));queue.waitIdle();auto completed=queue.drainCompleted();
    REQUIRE(completed.size()==1);REQUIRE(completed[0].succeeded);REQUIRE(queue.commit(completed[0],assets));
    REQUIRE(completed[0].modelAsset);auto prefab=Assets::modelPrefab(*completed[0].modelAsset,error);INFO(error);REQUIRE(prefab);
    const auto camera=prefab->scene.createEntity("Import camera");
    prefab->scene.addComponent<Scene::CameraComponent>(camera).primary=true;
    const auto scenePath=f.source/"Assets/Scenes/Imported.arcscene";
    REQUIRE(Scene::SceneSerializer::save(prefab->scene,scenePath,&error));
    auto loaded=Scene::SceneSerializer::load(scenePath);REQUIRE(loaded);
    CHECK(loaded.scene->entityCount()==prefab->scene.entityCount());
    REQUIRE(Assets::AssetScanner(f.source/"Assets",assets).scan().succeeded());
    auto options=f.options();options.startupScene=assets.find(std::filesystem::path("Scenes/Imported.arcscene"))->id;
    Export::WindowsExportPlan plan;const auto output=f.root/"ImportedGame";
    REQUIRE(Export::planWindowsExport(*f.project.context(),options,output,plan,error));
    REQUIRE(Export::writeWindowsExport(plan,error));REQUIRE(Export::validateWindowsPackage(output,error));
    for(const auto* name:{"Robot/Models/external.gltf","Robot/Data/triangle.bin","Robot/Textures/checker.png"})
        CHECK(Assets::AssetCache::hashFile(f.source/"Assets/Imported"/name)==Assets::AssetCache::hashFile(output/"project/Assets/Imported"/name));
    Project::ProjectService reopened;REQUIRE(reopened.open(output/"project/Game.arcproj",&error));
    Assets::AssetRegistry exported;REQUIRE(Assets::AssetScanner(reopened.context()->assetsPath(),exported).scan().succeeded());
    REQUIRE(exported.find(std::filesystem::path("Imported/Robot/Models/external.gltf")));CHECK(exported.find(std::filesystem::path("Imported/Robot/Models/external.gltf"))->id==id);
    auto model=Assets::importModel(output/"project/Assets/Imported/Robot/Models/external.gltf",reopened.context()->assetsPath(),
        *Assets::AssetMetadataSerializer::load(output/"project/Assets/Imported/Robot/Models/external.gltf.meta").metadata,error);
    INFO(error);REQUIRE(model);CHECK(Assets::modelPrefab(*model,error));
    if(const char* receipt=std::getenv("ARC_SOURCE_IMPORT_RECEIPT"))
        write(std::filesystem::path(receipt),Json{{"project",(f.source/"Game.arcproj").generic_string()},
            {"startupScene",options.startupScene->toString()}}.dump(2));
}


TEST_CASE("Unified Lua components export fields behavior and migrations without Editor dependencies", "[export][custom-components][unified]")
{
    ExportFixture f;std::string error;
    write(f.source/"Assets/Scripts/Health.lua",R"(return {component={id='project.Health',name='Health',version=1,fields={{id='hp',type='number',default=100,min=0,max=100}}},on_create=function(self) self.hp=self.hp-25 end})");
    write(f.source/"Assets/Scripts/Observe.lua","return {on_create=function(self) local h=Entity.get_component(Entity.id,'project.Health');assert(h.hp==75);Transform.set_local_position(Vec3(h.hp,0,0)) end}");
    Assets::AssetRegistry assets;Assets::AssetScanner scanner(f.source/"Assets",assets);REQUIRE(scanner.scan().succeeded());
    const auto* health=assets.find(std::filesystem::path("Scripts/Health.lua"));const auto* observe=assets.find(std::filesystem::path("Scripts/Observe.lua"));REQUIRE(health);REQUIRE(observe);
    std::vector<std::string> diagnostics;auto catalog=Scripting::loadScriptComponentCatalog(f.source/"Assets",assets,diagnostics);REQUIRE(diagnostics.empty());
    Scene::Scene scene;const auto entity=scene.createEntity("Combined Hero");REQUIRE(catalog.attach(scene,entity,"project.Health",error));Scene::ScriptInstance other;other.scriptAsset=observe->id;scene.getComponent<Scene::ScriptComponent>(entity).additional.push_back(other);
    REQUIRE(Scene::SceneSerializer::save(scene,f.source/"Assets/Scenes/Components.arcscene",&error));REQUIRE(scanner.scan().succeeded());const auto* sceneAsset=assets.find(std::filesystem::path("Scenes/Components.arcscene"));REQUIRE(sceneAsset);
    auto options=f.options();options.startupScene=sceneAsset->id;Export::WindowsExportPlan plan;const auto output=f.root/"ComponentGame";
    REQUIRE(Export::planWindowsExport(*f.project.context(),options,output,plan,error));REQUIRE(Export::writeWindowsExport(plan,error));CHECK(std::filesystem::exists(output/"project/Assets/Scripts/Health.lua"));
    Project::ProjectService game;REQUIRE(game.open(output/"project/Game.arcproj",&error));Assets::AssetRegistry gameAssets;Assets::AssetScanner gameScanner(game.context()->assetsPath(),gameAssets);REQUIRE(gameScanner.scan().succeeded());
    auto loaded=Scene::SceneSerializer::load(output/"project/Assets/Scenes/Components.arcscene");REQUIRE(loaded);Scripting::ProjectScriptRuntime runtime(*loaded.scene,*game.context(),gameAssets);REQUIRE(runtime.start());CHECK(loaded.scene->getComponent<Scene::TransformComponent>(entity).translation.x==75);CHECK(runtime.instanceCount()==2);CHECK(runtime.diagnostics().empty());runtime.close();
    scene.getComponent<Scene::ScriptComponent>(entity).fields->type="project.Missing";REQUIRE(Scene::SceneSerializer::save(scene,f.source/"Assets/Scenes/Components.arcscene",&error));Export::WindowsExportPlan rejected;CHECK_FALSE(Export::planWindowsExport(*f.project.context(),options,f.root/"MissingComponentGame",rejected,error));
}

TEST_CASE("Installed editor exports using its bundled runtime and notices", "[export][installer]")
{
    ExportFixture f;
    pe(f.runtime/"msvcp140.dll",{});
    std::filesystem::copy_file(f.redist/"vcruntime140.dll",f.runtime/"vcruntime140.dll");
    write(f.runtime/"ThirdPartyNotices/sdl3/copyright","Bundled notice\n");
    const auto options=Export::defaultWindowsExportOptions(f.runtime);
    CHECK(options.redistributableDirectory==f.runtime);
    CHECK(options.noticesDirectory==f.runtime/"ThirdPartyNotices");
    Export::WindowsExportPlan plan;std::string error;
    REQUIRE(Export::planWindowsExport(*f.project.context(),options,f.root/"InstalledExport",plan,error));
    REQUIRE(Export::writeWindowsExport(plan,error));
    CHECK(std::filesystem::is_regular_file(f.root/"InstalledExport/vcruntime140.dll"));
    CHECK(read(f.root/"InstalledExport/ThirdPartyNotices/sdl3.txt")=="Bundled notice\n");
}

TEST_CASE("PE dependency reading includes delay imports and rejects malformed files", "[export][pe]")
{
    const auto root=std::filesystem::temp_directory_path()/("arc-pe-"+Arc::Core::Uuid::generate().toString());
    const auto path=root/"Test.exe";
    pe(path,{"SDL3.DLL","kernel32.dll"},{"FMT.dll"});
    std::vector<std::string> imports;
    std::string error;
    REQUIRE(Arc::Export::readPeImports(path,imports,error));
    REQUIRE(imports==std::vector<std::string>{"sdl3.dll","kernel32.dll","fmt.dll"});
    pe(path,{"../outside.dll"});
    REQUIRE_FALSE(Arc::Export::readPeImports(path,imports,error));
    REQUIRE(imports.size()==3);
    write(path,"not an executable");
    REQUIRE_FALSE(Arc::Export::readPeImports(path,imports,error));
    REQUIRE_FALSE(error.empty());
}

TEST_CASE("Windows export planning is read only and copies only Player runtime dependencies", "[export]")
{
    ExportFixture f;
    write(f.source/".arc/Saves/progress.json","private saved progress");
    write(f.source/"Settings/Editor.ini","private editor state");
    write(f.source/"Assets/.arc/cache.wav","cache contents");
    Export::WindowsExportPlan plan;
    std::string error;
    const auto sourceProject=read(f.source/"Game.arcproj");
    REQUIRE(Export::planWindowsExport(*f.project.context(),f.options(),f.root/"Export",plan,error));
    REQUIRE_FALSE(std::filesystem::exists(f.root/"Export"));
    REQUIRE(read(f.source/"Game.arcproj")==sourceProject);
    auto contains=[&](std::string_view name) {
        return std::any_of(plan.files.begin(),plan.files.end(),[&](const auto& file){return file.relativePath.generic_string()==name;});
    };
    REQUIRE(contains("ArcPlayer.exe")); REQUIRE(contains("SDL3.dll")); REQUIRE(contains("fmt.dll"));
    REQUIRE(contains("vcruntime140.dll")); REQUIRE(contains("shaders/vs_sprite.bin"));
    REQUIRE(contains("shaders/vs_mesh.bin")); REQUIRE(contains("shaders/fs_mesh.bin"));
    REQUIRE(contains("project/Settings/Input.json"));
    REQUIRE_FALSE(contains("Qt6Core.dll")); REQUIRE_FALSE(contains("Unused.dll"));
    REQUIRE_FALSE(contains("project/Settings/Editor.ini"));
    REQUIRE_FALSE(contains("project/.arc/Saves/progress.json"));
    REQUIRE_FALSE(contains("project/Assets/.arc/cache.wav"));
    REQUIRE(plan.totalBytes>0);
}

TEST_CASE("Windows packages use relative boot paths preserve UUIDs and exclude development state", "[export]")
{
    ExportFixture f;
    const auto output=f.root/std::filesystem::path(u8"游戏 Export");
    Export::WindowsExportPlan plan;
    std::string error;
    auto options=f.options(); options.startupScene=Arc::Core::Uuid::parse("a790ce31-f36b-46af-90ab-25e81c6a0041");
    REQUIRE(Export::planWindowsExport(*f.project.context(),options,output,plan,error));
    REQUIRE(Export::writeWindowsExport(plan,error));
    const auto project=Project::resolvePlayerProject(output,error);
    REQUIRE(project); REQUIRE(*project==std::filesystem::canonical(output/"project/Game.arcproj"));
    const auto loaded=Project::ProjectSerializer::load(*project);
    REQUIRE(loaded); REQUIRE(loaded.project->projectId==f.project.context()->definition().projectId);
    REQUIRE(loaded.project->startupScene==options.startupScene);
    REQUIRE(loaded.project->paths.assets=="Assets");
    REQUIRE_FALSE(std::filesystem::exists(output/"ArcEditor.exe"));
    REQUIRE_FALSE(std::filesystem::exists(output/"project/.arc"));
    const auto manifest=Json::parse(read(output/"export-manifest.json"));
    REQUIRE(manifest.at("configuration")=="Release");
    for(const auto& file:manifest.at("files"))
    {
        const auto path=Core::pathFromUtf8(file.at("path").get<std::string>());
        REQUIRE_FALSE(path.is_absolute());
        REQUIRE(Assets::AssetCache::hashFile(output/path)==file.at("sha256").get<std::string>());
    }
    REQUIRE_FALSE(Export::writeWindowsExport(plan,error));
    REQUIRE(std::filesystem::is_regular_file(output/"ArcPlayer.exe"));
    REQUIRE_FALSE(Export::planWindowsExport(*f.project.context(),options,output,plan,error));
}

TEST_CASE("Windows export rejects incomplete assets mismatched runtimes and missing DLLs", "[export]")
{
    ExportFixture f;
    Export::WindowsExportPlan plan;
    plan.outputDirectory="unchanged";
    std::string error;
    const auto output=f.root/"Export";
    f.stamp("Debug");
    REQUIRE_FALSE(Export::planWindowsExport(*f.project.context(),f.options(),output,plan,error));
    REQUIRE(plan.outputDirectory=="unchanged");
    f.stamp();
    pe(f.runtime/"ArcPlayer.exe",{"Missing.dll"}); f.stamp();
    REQUIRE_FALSE(Export::planWindowsExport(*f.project.context(),f.options(),output,plan,error));
    REQUIRE(error.find("Missing runtime DLL")!=std::string::npos);
    pe(f.runtime/"ArcPlayer.exe",{"MSVCP140D.dll"}); f.stamp();
    REQUIRE_FALSE(Export::planWindowsExport(*f.project.context(),f.options(),output,plan,error));
    REQUIRE(error.find("Debug/editor")!=std::string::npos);
    pe(f.runtime/"ArcPlayer.exe",{}); f.stamp();
    write(f.source/"Assets/Scripts/NoMetadata.lua","return {}");
    REQUIRE_FALSE(Export::planWindowsExport(*f.project.context(),f.options(),output,plan,error));
    REQUIRE_FALSE(std::filesystem::exists(f.source/"Assets/Scripts/NoMetadata.lua.meta"));
    REQUIRE_FALSE(std::filesystem::exists(output));
}

TEST_CASE("Export refuses source changes and package path traversal before creating output", "[export]")
{
    ExportFixture f;
    Export::WindowsExportPlan plan;
    std::string error;
    REQUIRE(Export::planWindowsExport(*f.project.context(),f.options(),f.root/"Export",plan,error));
    const auto saved=read(plan.files.front().source);
    write(plan.files.front().source,saved+"changed");
    REQUIRE_FALSE(Export::writeWindowsExport(plan,error));
    REQUIRE_FALSE(std::filesystem::exists(plan.outputDirectory));
    write(plan.files.front().source,saved);
    plan.files.front().relativePath="game.runtime.json";
    REQUIRE_FALSE(Export::writeWindowsExport(plan,error));
    REQUIRE_FALSE(std::filesystem::exists(plan.outputDirectory));
    plan.files.front().relativePath="../outside.dll";
    REQUIRE_FALSE(Export::writeWindowsExport(plan,error));
    REQUIRE_FALSE(std::filesystem::exists(f.root/"outside.dll"));
    REQUIRE_FALSE(std::filesystem::exists(plan.outputDirectory));
}

TEST_CASE("Player boot configuration rejects absolute escaped and future project paths", "[export][project]")
{
    const auto root=std::filesystem::temp_directory_path()/("arc-boot-"+Core::Uuid::generate().toString());
    std::filesystem::create_directories(root);
    std::string error;
    const auto fallback=Project::resolvePlayerProject(root,error);
    REQUIRE(fallback); REQUIRE(*fallback==root/"project/SampleGame.arcproj");
    write(root/"game.runtime.json",R"({"formatVersion":1,"project":"project/Game.arcproj"})");
    REQUIRE(Project::resolvePlayerProject(root,error)==root/"project/Game.arcproj");
    for(const auto& text:{R"({"formatVersion":2,"project":"project/Game.arcproj"})",
        R"({"formatVersion":1,"project":"../Source/Game.arcproj"})",
        R"({"formatVersion":1,"project":"C:/Source/Game.arcproj"})",
        R"({"formatVersion":1,"project":"project/Game.txt"})", "{"})
    {
        write(root/"game.runtime.json",text);
        REQUIRE_FALSE(Project::resolvePlayerProject(root,error)); REQUIRE_FALSE(error.empty());
    }
}

TEST_CASE("Windows model export bundles converted mesh material images and external buffers", "[model-export]")
{
    ExportFixture f;const auto root=f.source/"Assets";const auto models=root/"Models";std::filesystem::create_directories(models);
    const auto fixtures=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"tests/models/contract-v1";
    for(const auto* name:{"external.gltf","triangle.bin","checker.png"})std::filesystem::copy_file(fixtures/name,models/name);
    Assets::AssetMetadata metadata;metadata.id=Core::Uuid::generate();metadata.type=Assets::AssetType::Model;metadata.importer="ModelImporter";metadata.importerVersion=1;
    std::string error;auto model=Assets::importModel(models/"external.gltf",root,metadata,error);REQUIRE(model);metadata.importSettings=model->settings;
    REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(metadata,models/"external.gltf.meta"));
    Assets::AssetMetadata texture;texture.id=Core::Uuid::generate();texture.type=Assets::AssetType::Texture;texture.importer="TextureImporter";texture.importerVersion=1;
    REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(texture,models/"checker.png.meta"));
    const auto scenePath=root/"Scenes/ScriptSample.arcscene";auto scene=Scene::SceneSerializer::load(scenePath);REQUIRE(scene);
    scene.scene->addComponent<Scene::MeshRendererComponent>(scene.scene->createEntity("Model")).meshAsset=model->meshes[0].id;
    REQUIRE(Scene::SceneSerializer::save(*scene.scene,scenePath));
    const auto before=Assets::AssetCache::hashFile(models/"external.gltf.meta");
    Export::WindowsExportPlan plan;REQUIRE(Export::planWindowsExport(*f.project.context(),f.options(),f.root/"Export",plan,error));
    REQUIRE(plan.generatedFiles.contains("project/RuntimeModels/catalog.json"));
    CHECK(std::any_of(plan.files.begin(),plan.files.end(),[](const auto& file){return file.relativePath=="project/Assets/Models/triangle.bin";}));
    REQUIRE(Export::writeWindowsExport(plan,error));CHECK(Assets::AssetCache::hashFile(models/"external.gltf.meta")==before);
    auto path=Assets::packagedModelPath(f.root/"Export/project",metadata.id,error);INFO(error);REQUIRE(path);
    auto bundled=Assets::loadModel(*path,error);REQUIRE(bundled);CHECK(bundled->meshes[0].id==model->meshes[0].id);CHECK(bundled->images[0].encoded==model->images[0].encoded);
    CHECK_FALSE(std::filesystem::exists(f.root/"Export/project/.arc/Cache/AssetCache"));
}

TEST_CASE("AI export validates references excludes credential files and packages the sample launcher", "[ai][export]")
{
    ExportFixture f;
    const auto config=read(std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples/AIProviderSample/Settings/AI.json");
    write(f.source/"Settings/AI.json",config);
    write(f.source/"Settings/credentials.env","PRIVATE-CREDENTIAL-FILE");
    write(f.source/"Logs/AI.log","PRIVATE-PROMPT-LOG");
    Export::WindowsExportPlan plan; std::string error;
    REQUIRE(Export::planWindowsExport(*f.project.context(),f.options(),f.root/"AIExport",plan,error));
    REQUIRE(Export::writeWindowsExport(plan,error));
    CHECK(read(f.root/"AIExport/project/Settings/AI.json")==config);
    CHECK(std::filesystem::is_regular_file(f.root/"AIExport/AI Provider Sample.cmd"));
    CHECK_FALSE(std::filesystem::exists(f.root/"AIExport/project/Settings/credentials.env"));
    CHECK_FALSE(std::filesystem::exists(f.root/"AIExport/Logs/AI.log"));
    write(f.source/"Settings/AI.json",R"({"apiKey":"PRIVATE-CREDENTIAL-FILE"})");
    CHECK_FALSE(Export::planWindowsExport(*f.project.context(),f.options(),f.root/"RejectedAI",plan,error));
    CHECK_FALSE(std::filesystem::exists(f.root/"RejectedAI"));
    CHECK(error.find("PRIVATE-CREDENTIAL-FILE")==std::string::npos);
}

TEST_CASE("Logic graph export validates documents and reopens executable scene and Prefab without AI", "[logic-graph][export]")
{
    ExportFixture f;std::string error;
    const auto compiled=Scripting::compileLogicGraph(R"({"version":1,"nodes":[{"id":"start","type":"event","event":"on_create","next":"move"},{"id":"move","type":"write","component":"Transform","field":"translation3D","value":{"x":8,"y":0,"z":0},"next":"watch"},{"id":"watch","type":"debug","value":"exported graph"}]})");REQUIRE(compiled);
    write(f.source/"Assets/Scripts/Flow.lua",compiled.source);
    Assets::AssetRegistry assets;Assets::AssetScanner scanner(f.source/"Assets",assets);REQUIRE(scanner.scan().succeeded());
    const auto* graph=assets.find(std::filesystem::path("Scripts/Flow.lua"));REQUIRE(graph);
    Scene::Scene scene("Graph export");const auto entity=scene.createEntity("Graph");scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset=graph->id;
    REQUIRE(Scene::SceneSerializer::save(scene,f.source/"Assets/Scenes/Flow.arcscene",&error));
    const auto prefab=Scene::Prefab::capture(scene,entity,error);REQUIRE(prefab);REQUIRE(Scene::PrefabSerializer::save(*prefab,f.source/"Assets/Flow.arcprefab",error));
    REQUIRE(scanner.scan().succeeded());const auto* startup=assets.find(std::filesystem::path("Scenes/Flow.arcscene"));REQUIRE(startup);
    auto options=f.options();options.startupScene=startup->id;const auto output=f.root/"GraphGame";Export::WindowsExportPlan plan;
    REQUIRE(Export::planWindowsExport(*f.project.context(),options,output,plan,error));REQUIRE(Export::writeWindowsExport(plan,error));
    CHECK(read(output/"project/Assets/Scripts/Flow.lua")==compiled.source);CHECK_FALSE(std::filesystem::exists(output/"Qt6Core.dll"));
    Project::ProjectService game;REQUIRE(game.open(output/"project/Game.arcproj",&error));Assets::AssetRegistry exportedAssets;Assets::AssetScanner gameScanner(game.context()->assetsPath(),exportedAssets);REQUIRE(gameScanner.scan().succeeded());
    auto loaded=Scene::SceneSerializer::load(output/"project/Assets/Scenes/Flow.arcscene");REQUIRE(loaded);
    Scripting::ProjectScriptRuntime runtime(*loaded.scene,*game.context(),exportedAssets);REQUIRE(runtime.start());CHECK(loaded.scene->getComponent<Scene::TransformComponent>(entity).translation.x==8);runtime.close();
    auto exportedPrefab=Scene::PrefabSerializer::load(output/"project/Assets/Flow.arcprefab",error);REQUIRE(exportedPrefab);
    write(f.source/"Assets/Scripts/Flow.lua","-- ARC_LOGIC_GRAPH_V1 {\"version\":1,\"nodes\":[]}\nreturn {}\n");
    Export::WindowsExportPlan rejected;CHECK_FALSE(Export::planWindowsExport(*f.project.context(),options,f.root/"InvalidGraphGame",rejected,error));CHECK(error.find("1..256")!=std::string::npos);
}

#include "Stage9ReleaseTests.inl"

#include "CompoundExportTests.inl"
#include "lighting/NativeFixture.inl"
#include "lighting/IblStorageTests.inl"
#include "lighting/HdSpriteTests.inl"
#include "lighting/HdFixture.inl"
