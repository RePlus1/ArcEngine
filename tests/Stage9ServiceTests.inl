#include "Stage9MigrationFixtures.h"
#include <Arc/Editor/ProjectTemplates.h>
#include <Arc/Editor/EditorDiagnostics.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Scripting/Diagnostics.h>
#include <Arc/Project/ProjectSerializer.h>
#include <Arc/Project/ProjectSaveStore.h>
#include <Arc/Core/AtomicFile.h>
#include <cstdlib>
#include <thread>
#include <chrono>
#if defined(_WIN32)
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <Psapi.h>
#endif

TEST_CASE("Stage9 six templates create edit save reopen and run without modifying bundled examples", "[stage9][templates]") {
    using namespace Arc;const auto root=Stage9::fixture("templates");const auto examples=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples";
    REQUIRE(Editor::projectTemplates().size()==6);
    for(const auto& item:Editor::projectTemplates()) {
        CAPTURE(item.id);Project::ProjectService project;std::string error;const auto path=root/std::string(item.id)/"Project.arcproj";
        std::string source;if(!item.exampleDirectory.empty())source=Stage9::read(examples/item.exampleDirectory/item.projectFile);
        const auto created=Editor::createProjectFromTemplate(project,path,"Stage9 template",item.id,examples,error);INFO(error);REQUIRE(created);
        const auto identity=project.context()->definition().projectId;REQUIRE(identity.isValid());REQUIRE(project.context()->definition().startupScene);
        Assets::AssetRegistry assets;Assets::AssetScanner scanner(project.context()->assetsPath(),assets);REQUIRE(scanner.scan().succeeded());
        const auto* startup=assets.find(*project.context()->definition().startupScene);REQUIRE(startup);
        const auto scenePath=project.context()->assetsPath()/startup->relativePath;Editor::EditorServices editor;REQUIRE(editor.openScene(scenePath,&error));
        REQUIRE_FALSE(editor.editScene().entities().empty());const auto entity=editor.editScene().entities().front();
        REQUIRE(editor.executeCommand(std::make_unique<Editor::RenameEntityCommand>(entity,"Template edited")));CHECK(editor.isDirty());
        REQUIRE(editor.saveScene(&error));CHECK_FALSE(editor.isDirty());const auto saved=Scene::SceneSerializer::serialize(editor.editScene());
        REQUIRE(editor.openScene(scenePath,&error));CHECK(Scene::SceneSerializer::serialize(editor.editScene())==saved);
        REQUIRE(editor.configureProjectScripting(*project.context(),assets));REQUIRE(editor.enterPlayMode());REQUIRE(editor.stopPlayMode());
        project.close();REQUIRE(project.open(path,&error));CHECK(project.context()->definition().projectId==identity);
        if(!item.exampleDirectory.empty())CHECK(Stage9::read(examples/item.exampleDirectory/item.projectFile)==source);
        project.close();CHECK_FALSE(Editor::createProjectFromTemplate(project,path,"Overwrite",item.id,examples,error));
    }
    Project::ProjectService rejected;std::string error;const auto path=root/"unknown/Project.arcproj";
    CHECK_FALSE(Editor::createProjectFromTemplate(rejected,path,"Unknown","unknown",examples,error));CHECK_FALSE(std::filesystem::exists(path.parent_path()));
}

TEST_CASE("Stage9 editor diagnostics reconcile asset physics assistant and stale entity locations", "[stage9][diagnostics]") {
    using namespace Arc;PlanFixture f;Core::DiagnosticHub hub;Editor::EditorDiagnostics bridge(hub);
    f.services.editScene().addComponent<Scene::RigidBody2DComponent>(f.entity);f.services.editScene().addComponent<Scene::Collider3DComponent>(f.entity);
    REQUIRE_FALSE(f.services.enterPlayMode());const auto before=Scene::SceneSerializer::serialize(f.services.editScene());
    Assets::AssetMetadata asset;asset.id=Core::Uuid::generate();asset.type=Assets::AssetType::Texture;asset.importer="TextureImporter";asset.importerVersion=1;
    REQUIRE(f.assets.registerAsset(asset,"Missing.png",Assets::AssetImportStatus::Missing));
    Editor::Assistant::FailureDetail failure{"transport",7,{},"AI timed out"};bridge.refresh(f.project,f.services,f.assets,&failure);
    CHECK(Scene::SceneSerializer::serialize(f.services.editScene())==before);CHECK(hub.problems().size()==3);
    const auto physics=hub.problems({Core::DiagnosticSystem::Physics});REQUIRE(physics.size()==1);CHECK(physics[0].location.entity==f.entity.id);
    CHECK(bridge.canNavigate(physics[0],f.project,f.services,f.assets));
    REQUIRE(f.services.editScene().removeComponent<Scene::Collider3DComponent>(f.entity));REQUIRE(f.assets.setImportStatus(asset.id,Assets::AssetImportStatus::Ready));
    REQUIRE(f.services.editScene().removeComponent<Scene::RigidBody2DComponent>(f.entity));
    REQUIRE(f.services.enterPlayMode());REQUIRE(f.services.stopPlayMode());bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().empty());
    CHECK_FALSE(bridge.canNavigate(physics[0],f.project,f.services,f.assets));CHECK(f.services.commandHistory().undoCount()==0);
}

TEST_CASE("BUG03 missing scene references reconcile deletion undo repair and component removal", "[bug03][diagnostics]") {
    using namespace Arc;PlanFixture f;Core::DiagnosticHub hub;Editor::EditorDiagnostics bridge(hub);
    const auto id=Core::Uuid::generate();
    REQUIRE(f.assets.registerAsset(id,Assets::AssetType::Texture,"Hero.png"));
    f.services.editScene().getComponent<Scene::SpriteComponent>(f.entity).textureAsset=id;
    bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().empty());
    REQUIRE(f.assets.unregisterAsset(id));
    bridge.refresh(f.project,f.services,f.assets);REQUIRE(hub.problems().size()==1);
    const auto diagnostic=hub.problems().front();CHECK(diagnostic.location.entity==f.entity.id);
    CHECK(bridge.canNavigate(diagnostic,f.project,f.services,f.assets));
    bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().front().repeats==1);
    const auto second=f.services.editScene().createEntity("Also missing");
    f.services.editScene().addComponent<Scene::SpriteComponent>(second).textureAsset=id;
    bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().size()==2);
    REQUIRE(f.services.executeCommand(std::make_unique<Editor::DeleteEntityCommand>(f.entity)));
    bridge.refresh(f.project,f.services,f.assets);REQUIRE(hub.problems().size()==1);
    CHECK(hub.problems().front().location.entity==second.id);
    CHECK_FALSE(bridge.canNavigate(diagnostic,f.project,f.services,f.assets));
    REQUIRE(f.services.undo());bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().size()==2);
    REQUIRE(f.assets.registerAsset(id,Assets::AssetType::Texture,"Hero.png"));
    bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().empty());
    REQUIRE(f.assets.setImportStatus(id,Assets::AssetImportStatus::Missing));
    bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().size()==3);
    REQUIRE(f.services.editScene().removeComponent<Scene::SpriteComponent>(f.entity));
    f.services.editScene().getComponent<Scene::SpriteComponent>(second).textureAsset={};
    bridge.refresh(f.project,f.services,f.assets);REQUIRE(hub.problems().size()==1);
    CHECK_FALSE(hub.problems().front().location.entity.isValid()); // External Missing record remains actionable.
}

TEST_CASE("BUG03 diagnoses mesh material animation collision and script references", "[bug03][diagnostics]") {
    using namespace Arc;PlanFixture f;Core::DiagnosticHub hub;Editor::EditorDiagnostics bridge(hub);
    auto& scene=f.services.editScene();
    const auto missing=Core::Uuid::generate();
    const auto material=Core::Uuid::generate();
    auto& mesh=scene.addComponent<Scene::MeshRendererComponent>(f.entity);mesh.meshAsset=missing;mesh.materials={material,material,{}};
    scene.addComponent<Scene::AnimatorComponent>(f.entity).animationAsset=Core::Uuid::generate();
    auto& collider=scene.addComponent<Scene::Collider3DComponent>(f.entity);collider.shape=4;collider.meshAsset=Core::Uuid::generate();
    auto& scripts=scene.addComponent<Scene::ScriptComponent>(f.entity);scripts.scriptAsset=Core::Uuid::generate();
    scripts.parameters["asset"]=Core::Uuid::generate();
    scripts.fields.emplace();scripts.fields->assetReferences["texture"]=Core::Uuid::generate();
    bridge.refresh(f.project,f.services,f.assets);
    CHECK(hub.problems().size()==7); // Empty and duplicate slots do not create extra problems.
    REQUIRE(scene.destroyEntity(f.entity));bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().empty());
}

TEST_CASE("BUG03 runtime references follow the active scene and wrong types remain errors", "[bug03][diagnostics]") {
    using namespace Arc;PlanFixture f;Core::DiagnosticHub hub;Editor::EditorDiagnostics bridge(hub);
    const auto id=Core::Uuid::generate();
    REQUIRE(f.assets.registerAsset(id,Assets::AssetType::Material,"Wrong.material"));
    f.services.editScene().getComponent<Scene::SpriteComponent>(f.entity).textureAsset=id;
    bridge.refresh(f.project,f.services,f.assets);REQUIRE(hub.problems().size()==1);
    REQUIRE(f.services.enterPlayMode());
    REQUIRE(f.services.runtimeScene());REQUIRE(f.services.runtimeScene()->destroyEntity(f.entity));
    bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().empty());
    REQUIRE(f.services.stopPlayMode());bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().size()==1);
    REQUIRE(f.assets.unregisterAsset(id));REQUIRE(f.assets.registerAsset(id,Assets::AssetType::Texture,"Fixed.png"));
    bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().empty());
}

TEST_CASE("BUG03 editable document dependencies reconcile without stale saved scene errors", "[bug03][diagnostics]") {
    using namespace Arc;PlanFixture f;Core::DiagnosticHub hub;Editor::EditorDiagnostics bridge(hub);
    const auto missing=Core::Uuid::generate(),other=Core::Uuid::generate();
    const auto flipbook=f.assets.registerAsset(Assets::AssetType::Flipbook,"NewFlipbook.arcflipbook");REQUIRE(flipbook);
    REQUIRE(f.assets.setImportStatus(*flipbook,Assets::AssetImportStatus::Ready));
    REQUIRE(f.assets.setDependencies(*flipbook,{missing,other}));
    const auto document=f.assets.registerAsset(Assets::AssetType::Scene,"Main.arcscene");REQUIRE(document);
    REQUIRE(f.assets.setDependencies(*document,{missing}));
    f.services.editScene().getComponent<Scene::SpriteComponent>(f.entity).textureAsset=missing;
    std::string error;REQUIRE(f.services.saveSceneAs(f.project.assetsPath()/"Main.arcscene",&error));
    bridge.refresh(f.project,f.services,f.assets);REQUIRE(hub.problems().size()==2);
    const auto problems=hub.problems();const auto found=std::find_if(problems.begin(),problems.end(),[&](const auto& d){return d.location.asset==*flipbook;});
    REQUIRE(found!=problems.end());CHECK(found->message.find(missing.toString())!=std::string::npos);
    CHECK(found->message.find(other.toString())!=std::string::npos);
    REQUIRE(f.services.editScene().removeComponent<Scene::SpriteComponent>(f.entity));
    bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().size()==1);
    REQUIRE(f.assets.setDependencies(*flipbook,{}));bridge.refresh(f.project,f.services,f.assets);CHECK(hub.problems().empty());
    REQUIRE(f.services.newScene());bridge.refresh(f.project,f.services,f.assets);REQUIRE(hub.problems().size()==1);
    CHECK(hub.problems().front().location.asset==*document); // Closed document still has its saved missing reference.
}

TEST_CASE("Stage9 graph navigation uses typed node revision and rejects stale owners", "[stage9][diagnostics]") {
    using namespace Arc;PlanFixture f;Core::DiagnosticHub hub;Editor::EditorDiagnostics bridge(hub);
    Assets::AssetMetadata asset;asset.id=Core::Uuid::generate();asset.type=Assets::AssetType::Script;asset.importer="LuaImporter";asset.importerVersion=1;
    REQUIRE(f.assets.registerAsset(asset,"Scripts/Graph.lua"));
    const auto result=Scripting::compileLogicGraph(R"({"version":1,"nodes":[{"id":"start","type":"event","event":"on_create","next":"wait-node"},{"id":"wait-node","type":"wait","seconds":-1}]})");
    REQUIRE_FALSE(result);REQUIRE(result.node=="wait-node");
    const auto scope=Core::DiagnosticScope{f.project.definition().projectId,f.project.sessionId(),f.services.documentId(),f.services.documentGeneration(),f.services.editEpoch(),f.services.runtimeSceneGeneration(),f.services.isRunning()};
    hub.publish(Scripting::diagnosticRecord(result,scope,asset.id,"revision-1"));const auto diagnostic=hub.problems()[0];
    bridge.refresh(f.project,f.services,f.assets);REQUIRE(hub.problems({Core::DiagnosticSystem::Graph}).size()==1);
    CHECK_FALSE(bridge.canNavigate(diagnostic,f.project,f.services,f.assets));
    CHECK(bridge.canNavigate(diagnostic,f.project,f.services,f.assets,[](const auto& where){return where.graphNode=="wait-node" && where.sourceRevision=="revision-1";}));
    CHECK_FALSE(bridge.canNavigate(diagnostic,f.project,f.services,f.assets,[](const auto&){return false;}));
    REQUIRE(f.assets.unregisterAsset(asset.id));CHECK_FALSE(bridge.canNavigate(diagnostic,f.project,f.services,f.assets,[](const auto&){return true;}));
}

TEST_CASE("Stage9 project and asset metadata saves refuse externally introduced future or malformed versions", "[stage9][migration]") {
    using namespace Arc;const auto root=Stage9::fixture("versions");Project::ProjectService service;const auto project=root/"Project.arcproj";std::string error;
    REQUIRE(service.create(project,"Project",&error));const auto definition=service.context()->definition();const auto original=Stage9::read(project);
    auto future=nlohmann::json::parse(original);future["formatVersion"]=999;Stage9::write(project,future.dump());const auto bytes=Stage9::read(project);
    CHECK_FALSE(Project::ProjectSerializer::saveAtomic(definition,project,&error));CHECK(Stage9::read(project)==bytes);
    Assets::AssetMetadata asset;asset.id=Core::Uuid::generate();asset.type=Assets::AssetType::Script;asset.importer="LuaImporter";asset.importerVersion=1;
    const auto meta=root/"Script.lua.meta";REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(asset,meta,&error));
    auto metadata=nlohmann::json::parse(Stage9::read(meta));metadata["formatVersion"]=999;Stage9::write(meta,metadata.dump());const auto old=Stage9::read(meta);
    CHECK_FALSE(Assets::AssetMetadataSerializer::saveAtomic(asset,meta,&error));CHECK(Stage9::read(meta)==old);
    Stage9::write(project,"invalid");CHECK_FALSE(Project::ProjectSerializer::saveAtomic(definition,project,&error));CHECK(Stage9::read(project)=="invalid");
    Stage9::write(meta,"invalid");CHECK_FALSE(Assets::AssetMetadataSerializer::saveAtomic(asset,meta,&error));CHECK(Stage9::read(meta)=="invalid");
}

TEST_CASE("Stage9 isolated recovery writer", "[.stage9-recovery-writer]") {
    using namespace Arc;const auto* raw=std::getenv("ARC_STAGE9_RECOVERY_ROOT");const auto* token=std::getenv("ARC_STAGE9_ISOLATED");
    if(!raw || !token || std::string_view(token)!="explicit-isolated-stage9")SKIP("Explicit isolated recovery runner required");
    const auto root=std::filesystem::path(raw);REQUIRE(root.is_absolute());
    REQUIRE(Stage9::read(root/"allow-recovery")=="explicit-isolated-stage9");const bool prefab=std::getenv("ARC_STAGE9_RECOVERY_PREFAB")!=nullptr;
    const auto source=root/(prefab?"original.arcprefab":"original.arcscene");Scene::Scene scene("Original");const auto entity=scene.createEntity("Original root");std::string error;
    if(prefab){const auto value=Scene::Prefab::capture(scene,entity,error);REQUIRE(value);REQUIRE(Scene::PrefabSerializer::save(*value,source,error));}
    else REQUIRE(Scene::SceneSerializer::save(scene,source,&error));
    Editor::EditorServices editor;REQUIRE(editor.openScene(source,&error));REQUIRE(editor.executeCommand(std::make_unique<Editor::RenameEntityCommand>(entity,"Recovered edit")));
    editor.setRecoveryPath(root/"recovery.arcscene");REQUIRE(editor.writeRecovery(&error));
    std::_Exit(73); // Deliberately bypass destructors after durable snapshot; isolated process only.
}

TEST_CASE("Stage9 isolated recovery reader", "[.stage9-recovery-reader]") {
    using namespace Arc;const auto* raw=std::getenv("ARC_STAGE9_RECOVERY_ROOT");const auto* token=std::getenv("ARC_STAGE9_ISOLATED");
    if(!raw || !token || std::string_view(token)!="explicit-isolated-stage9")SKIP("Explicit isolated recovery runner required");
    const auto root=std::filesystem::path(raw);REQUIRE(root.is_absolute());
    REQUIRE(Stage9::read(root/"allow-recovery")=="explicit-isolated-stage9");const bool prefab=std::getenv("ARC_STAGE9_RECOVERY_PREFAB")!=nullptr;
    const auto source=root/(prefab?"original.arcprefab":"original.arcscene");const auto original=Stage9::read(source);
    Editor::EditorServices editor;editor.setRecoveryPath(root/"recovery.arcscene");std::string error;REQUIRE(editor.recoverScene(&error));
    CHECK(editor.isDirty());CHECK_FALSE(editor.scenePath());CHECK(editor.isPrefabDocument()==prefab);REQUIRE(editor.editScene().entityCount()==1);
    CHECK(editor.editScene().entityName(editor.editScene().entities()[0])=="Recovered edit");CHECK(Stage9::read(source)==original);
    const auto state=Scene::SceneSerializer::serialize(editor.editScene());
    for(auto bad:{"ARC_SCENE 999\n","ARC_PREFAB 999\nroot invalid\n","broken"}) {
        const auto path=root/"bad-recovery.arcscene";Stage9::write(path,bad);editor.setRecoveryPath(path);CHECK_FALSE(editor.recoverScene(&error));
        CHECK(Scene::SceneSerializer::serialize(editor.editScene())==state);CHECK(Stage9::read(path)==bad);CHECK(Stage9::read(source)==original);
    }
    const auto blocked=root/"blocked";Stage9::write(blocked,"not a directory");editor.setRecoveryPath(blocked/"recovery.arcscene");CHECK_FALSE(editor.writeRecovery(&error));
    CHECK_FALSE(editor.saveSceneAs(blocked/(prefab?"document.arcprefab":"document.arcscene"),&error));CHECK(Stage9::read(source)==original);
    CHECK(Scene::SceneSerializer::serialize(editor.editScene())==state);CHECK(editor.isDirty());
}

TEST_CASE("Stage9 successful script reload resolves Problems while retaining Console history", "[stage9][diagnostics]") {
    using namespace Arc;PlanFixture f;Core::DiagnosticHub hub;Editor::EditorDiagnostics bridge(hub);
    const auto id=Core::Uuid::generate();Assets::AssetMetadata asset;asset.id=id;asset.type=Assets::AssetType::Script;asset.importer="LuaImporter";asset.importerVersion=1;
    REQUIRE(f.assets.registerAsset(asset,"Scripts/Failure.lua",Assets::AssetImportStatus::Ready));
    Stage9::write(f.project.scriptsPath()/"Failure.lua","return {update=function(self) error('stage9 failure') end}");
    f.services.editScene().addComponent<Scene::ScriptComponent>(f.entity).scriptAsset=id;
    REQUIRE(f.services.enterPlayMode());REQUIRE(f.services.tickRuntime(0.02));bridge.refresh(f.project,f.services,f.assets);
    REQUIRE_FALSE(hub.problems({Core::DiagnosticSystem::Scripting}).empty());
    Stage9::write(f.project.scriptsPath()/"Failure.lua","return {update=function(self) self.repaired=true end}");
    REQUIRE(f.services.reloadProjectScript(id,f.project.sessionId()));REQUIRE(f.services.tickRuntime(0.02));bridge.refresh(f.project,f.services,f.assets);
    CHECK(hub.problems({Core::DiagnosticSystem::Scripting}).empty());
    const auto& history=f.services.scriptDiagnostics();CHECK(std::any_of(history.begin(),history.end(),[](const auto& d){return d.resolved;}));
    REQUIRE(f.services.stopPlayMode());CHECK_FALSE(f.services.isDirty());
}

TEST_CASE("Stage9 service memory remains stable after twenty Play Stop cycles", "[.stage9-service-memory]") {
    using namespace Arc;const auto* raw=std::getenv("ARC_STAGE9_MEMORY_FILE");if(!raw)SKIP("Explicit Release memory measurement output required");
#if defined(_WIN32)
    const auto root=Stage9::fixture("memory");Project::ProjectService project;std::string error;
    REQUIRE(Editor::createProjectFromTemplate(project,root/"Project/Memory.arcproj","Memory","logic-graph",std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples",error));
    Assets::AssetRegistry assets;Assets::AssetScanner scanner(project.context()->assetsPath(),assets);REQUIRE(scanner.scan().succeeded());
    const auto* startup=assets.find(*project.context()->definition().startupScene);REQUIRE(startup);Editor::EditorServices services;
    REQUIRE(services.openScene(project.context()->assetsPath()/startup->relativePath,&error));REQUIRE(services.configureProjectScripting(*project.context(),assets));
    const auto original=Scene::SceneSerializer::serialize(services.editScene());
    const auto cycle=[&]{REQUIRE(services.enterPlayMode());for(int frame=0;frame<10;++frame)REQUIRE(services.tickRuntime(1.0/60));REQUIRE(services.stopPlayMode());};
    const auto memory=[] {
        PROCESS_MEMORY_COUNTERS_EX info{};info.cb=sizeof(info);REQUIRE(K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info),sizeof(info)));
        return std::pair<std::uint64_t,std::uint64_t>{info.WorkingSetSize,info.PrivateUsage};
    };
    for(int i=0;i<3;++i)cycle();static_cast<void>(memory());std::this_thread::sleep_for(std::chrono::milliseconds(100));const auto before=memory();
    nlohmann::json samples=nlohmann::json::array();for(int i=0;i<20;++i){cycle();const auto current=memory();samples.push_back({{"cycle",i+1},{"workingSet",current.first},{"privateBytes",current.second}});}
    std::this_thread::sleep_for(std::chrono::milliseconds(100));const auto after=memory();
    CHECK(after.first<=static_cast<double>(before.first)*1.10);CHECK(Scene::SceneSerializer::serialize(services.editScene())==original);CHECK_FALSE(services.isDirty());
    const auto output=std::filesystem::path(raw);REQUIRE(output.is_absolute());
    REQUIRE(Core::writeNewTextFileAtomic(output,nlohmann::json{{"scope","EditorServices in-process; no Qt window or renderer hooks"},{"warmupCycles",3},{"cycles",20},
        {"beforeWorkingSet",before.first},{"beforePrivateBytes",before.second},{"afterWorkingSet",after.first},{"afterPrivateBytes",after.second},
        {"workingSetLimit",static_cast<double>(before.first)*1.10},{"samples",samples}}.dump(2),&error));
#else
    SKIP("Windows process working-set measurement");
#endif
}

TEST_CASE("Stage9 isolated template fixture", "[.stage9-template-fixture]") {
    using namespace Arc;const auto* raw=std::getenv("ARC_STAGE9_TEMPLATE_ROOT");if(!raw)SKIP("Explicit retained fixture root required");
    const auto root=std::filesystem::path(raw);REQUIRE(root.is_absolute());
    REQUIRE(std::filesystem::is_directory(root));nlohmann::json projects=nlohmann::json::array();
    const auto* examplesOverride=std::getenv("ARC_STAGE9_EXAMPLES_ROOT");
    const auto examples=examplesOverride?std::filesystem::path(examplesOverride):std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples";
    REQUIRE(examples.is_absolute());REQUIRE(std::filesystem::is_directory(examples));
    for(const auto& item:Editor::projectTemplates()) {
        Project::ProjectService service;std::string error;const auto path=root/std::string(item.id)/"Template.arcproj";
        REQUIRE(Editor::createProjectFromTemplate(service,path,"Stage9 runtime template",item.id,examples,error));
        projects.push_back({{"id",item.id},{"project",path.string()}});
    }
    Stage9::write(root/"fixtures.json",projects.dump(2));
}

TEST_CASE("Stage9 isolated packaged save roundtrip", "[.stage9-packaged-save]") {
    using namespace Arc;const auto* raw=std::getenv("ARC_STAGE9_PACKAGED_PROJECT");if(!raw)SKIP("Explicit exported project required");
    const auto path=std::filesystem::path(raw);REQUIRE(path.is_absolute());
    const auto original=Stage9::read(path);Project::ProjectService project;std::string error;REQUIRE(project.open(path,&error));
    Project::ProjectSaveStore store(*project.context());Project::SaveValues saved{{"stage9",std::int64_t{17}},{"text",std::string("portable")}};
    REQUIRE(store.save("stage9-portable",saved,error));Project::SaveValues restored;REQUIRE(store.load("stage9-portable",restored,error));
    CHECK(saved==restored);CHECK(Stage9::read(path)==original);CHECK(store.directory().string().starts_with(project.context()->root().string()));
}
