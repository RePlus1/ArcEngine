#include "Stage9MigrationFixtures.h"
#include <Arc/Editor/ProjectTemplates.h>
#include <Arc/Core/License.h>

TEST_CASE("Stage9 exports retain engine and project licenses without copying private documents", "[stage9][export][license]") {
    ExportFixture f;std::string error;Export::WindowsExportPlan plan;
    auto license=read(std::filesystem::path(ARC_TEST_SOURCE_DIR)/"LICENSE");
    std::erase(license,'\r');CHECK(license==Core::LicenseText);
    write(f.source/"LICENSE","User game license, distinct from the engine");
    write(f.source/"Assets/Models/LICENSE.txt","Existing CC0 model notice");
    write(f.source/"Assets/ArcEngineSample.LICENSE.txt","Scoped template notice");
    write(f.source/"private-notes.txt","private content not exported");
    const auto output=f.root/"LicensedGame";
    REQUIRE(Export::planWindowsExport(*f.project.context(),f.options(),output,plan,error));
    REQUIRE(Export::writeWindowsExport(plan,error));REQUIRE(Export::validateWindowsPackage(output,error));
    CHECK(read(output/"ThirdPartyNotices/ArcEngine-MIT.txt")==Core::LicenseText);
    CHECK(read(output/"project/LICENSE")=="User game license, distinct from the engine");
    CHECK(read(output/"project/Assets/Models/LICENSE.txt")=="Existing CC0 model notice");
    CHECK(read(output/"project/Assets/ArcEngineSample.LICENSE.txt")=="Scoped template notice");
    CHECK_FALSE(std::filesystem::exists(output/"project/private-notes.txt"));
    write(f.source/"Assets/NOTICE.txt",std::string(1024*1024+1,'x'));
    Export::WindowsExportPlan rejected;
    CHECK_FALSE(Export::planWindowsExport(*f.project.context(),f.options(),f.root/"OversizedNotice",rejected,error));
    CHECK_FALSE(std::filesystem::exists(f.root/"OversizedNotice"));
}

TEST_CASE("Stage9 package audit detects tampering undeclared files unsafe paths and absent DLLs", "[stage9][export]") {
    ExportFixture f;std::string error;Export::WindowsExportPlan plan;const auto output=f.root/"AuditedGame";
    REQUIRE(Export::planWindowsExport(*f.project.context(),f.options(),output,plan,error));REQUIRE(Export::writeWindowsExport(plan,error));
    REQUIRE(Export::validateWindowsPackage(output,error));const auto original=read(output/"game.runtime.json");
    SECTION("tampered payload") {write(output/"game.runtime.json",original+" ");CHECK_FALSE(Export::validateWindowsPackage(output,error));}
    SECTION("unmanifested editor DLL") {write(output/"Qt6Injected.dll","unexpected");CHECK_FALSE(Export::validateWindowsPackage(output,error));}
    SECTION("unsafe manifest path") {auto manifest=Json::parse(read(output/"export-manifest.json"));manifest["files"][0]["path"]="../outside";write(output/"export-manifest.json",manifest.dump());CHECK_FALSE(Export::validateWindowsPackage(output,error));}
    SECTION("missing DLL") {const auto preserved=output/"SDL3.dll.retained";std::filesystem::rename(output/"SDL3.dll",preserved);CHECK_FALSE(Export::validateWindowsPackage(output,error));}
    CHECK(read(f.source/"Game.arcproj")==read(std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples/SampleGame/SampleGame.arcproj"));
}

TEST_CASE("Stage9 all supported scene versions preserve UUID hierarchy originals through save reopen and export", "[stage9][migration][export]") {
    ExportFixture f;std::string error;
    for(unsigned version=1;version<=Scene::SceneSerializer::currentVersion;++version) {
        CAPTURE(version);const auto root=Core::Uuid::generate(),child=Core::Uuid::generate();const auto original=Stage9::legacyScene(version,root,child);
        const auto input=f.source/"Assets/Scenes"/("Legacy"+std::to_string(version)+".arcscene");write(input,original);
        auto loaded=Scene::SceneSerializer::load(input);INFO(loaded.message);REQUIRE(loaded);REQUIRE(loaded.scene->isAlive({root}));REQUIRE(loaded.scene->isAlive({child}));
        CHECK(loaded.scene->getComponent<Scene::TransformComponent>({child}).parent==root);
        const auto output=f.source/"Assets/Scenes"/("Migrated"+std::to_string(version)+".arcscene");
        write(output,original); // Exercise migration in place before reopen/export, not only Save As.
        REQUIRE(Scene::SceneSerializer::save(*loaded.scene,output,&error));
        const auto canonical=Scene::SceneSerializer::serialize(*loaded.scene);auto reopened=Scene::SceneSerializer::load(output);REQUIRE(reopened);
        CHECK(Scene::SceneSerializer::serialize(*reopened.scene)==canonical);CHECK(read(input)==original);
        Assets::AssetRegistry assets;Assets::AssetScanner scanner(f.source/"Assets",assets);REQUIRE(scanner.scan().succeeded());const auto* startup=assets.find(output.lexically_relative(f.source/"Assets"));REQUIRE(startup);
        auto options=f.options();options.startupScene=startup->id;Export::WindowsExportPlan plan;const auto game=f.root/("MigratedGame"+std::to_string(version));
        REQUIRE(Export::planWindowsExport(*f.project.context(),options,game,plan,error));REQUIRE(Export::writeWindowsExport(plan,error));
        auto exported=Scene::SceneSerializer::load(game/"project/Assets/Scenes"/output.filename());REQUIRE(exported);CHECK(Scene::SceneSerializer::serialize(*exported.scene)==canonical);
        CHECK(read(input)==original);CHECK(read(game/"project/Assets/Scenes"/input.filename())==original);
    }
}

TEST_CASE("Stage9 supported Prefab versions preserve source bytes and reject backup conflicts", "[stage9][migration]") {
    const auto directory=Stage9::fixture("prefab-matrix");std::string error;
    for(unsigned version=1;version<=6;++version) {
        CAPTURE(version);const auto root=Core::Uuid::generate(),child=Core::Uuid::generate();
        const auto text="ARC_PREFAB "+std::to_string(version)+"\nroot "+root.toString()+"\n"+Stage9::legacyScene(1,root,child);
        const auto source=directory/("legacy-"+std::to_string(version)+".arcprefab");Stage9::write(source,text);
        auto loaded=Scene::PrefabSerializer::load(source,error);INFO(error);REQUIRE(loaded);CHECK(loaded->root.id==root);CHECK(loaded->scene.getComponent<Scene::TransformComponent>({child}).parent==root);
        const auto saved=directory/("saved-"+std::to_string(version)+".arcprefab");REQUIRE(Scene::PrefabSerializer::save(*loaded,saved,error));
        auto reopened=Scene::PrefabSerializer::load(saved,error);REQUIRE(reopened);CHECK(Scene::PrefabSerializer::serialize(*reopened)==Scene::PrefabSerializer::serialize(*loaded));CHECK(Stage9::read(source)==text);
        if(version<5){auto backup=source;backup+=".pre-v5";Stage9::write(backup,"conflicting backup");CHECK_FALSE(Scene::PrefabSerializer::save(*loaded,source,error));CHECK(Stage9::read(source)==text);CHECK(Stage9::read(backup)=="conflicting backup");}
    }
    for(auto header:{"ARC_PREFAB 0\n","ARC_PREFAB 999\n","invalid"}) {
        const auto source=directory/"invalid.arcprefab";Stage9::write(source,header);CHECK_FALSE(Scene::PrefabSerializer::load(source,error));CHECK(Stage9::read(source)==header);
    }
}

TEST_CASE("Stage9 template projects reach independent portable export", "[stage9][templates][export]") {
    ExportFixture runtime;const auto root=Stage9::fixture("template-exports");const auto examples=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples";
    for(const auto& item:Editor::projectTemplates()) {
        CAPTURE(item.id);Project::ProjectService service;std::string error;const auto project=root/std::string(item.id)/"Template.arcproj";
        REQUIRE(Editor::createProjectFromTemplate(service,project,"Template export",item.id,examples,error));
        Export::WindowsExportPlan plan;const auto output=root/(std::string(item.id)+"-game");
        const auto planned=Export::planWindowsExport(*service.context(),runtime.options(),output,plan,error);INFO(error);REQUIRE(planned);
        const auto written=Export::writeWindowsExport(plan,error);INFO(error);REQUIRE(written);REQUIRE(Export::validateWindowsPackage(output,error));CHECK_FALSE(std::filesystem::exists(output/"Qt6Core.dll"));
        if(!item.exampleDirectory.empty()) {
            const auto notice=project.parent_path()/"Assets/ArcEngineSample.LICENSE.txt";
            REQUIRE(std::filesystem::is_regular_file(notice));
            CHECK(read(output/"project/Assets/ArcEngineSample.LICENSE.txt")==read(notice));
            if(item.id=="models")CHECK(read(output/"project/Assets/Models/LICENSE.txt").find("CC0")!=std::string::npos);
        }
        Project::ProjectService exported;REQUIRE(exported.open(output/"project/Game.arcproj",&error));CHECK(exported.context()->definition().projectId==service.context()->definition().projectId);
    }
}
