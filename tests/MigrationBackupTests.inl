#include "Stage9MigrationFixtures.h"
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/SceneCommands.h>

TEST_CASE("BUG09 original path migrations isolate every source version and preserve historical backups", "[bug09][migration][serialization]")
{
    using namespace Arc;
    const auto dir=Stage9::fixture("bug09"), path=dir/"Main.arcscene";
    const auto root=Core::Uuid::generate(), child=Core::Uuid::generate();
    const auto historical=path.string()+".pre-v16";
    Stage9::write(historical,"ARC_SCENE 21\nHistorical bytes\n");
    const auto priorUpgrade=path.string()+".pre-v20-to-v21";
    const auto priorBytes=Stage9::legacyScene(20,root,child);
    Stage9::write(priorUpgrade,priorBytes); // Simulate an earlier engine's completed upgrade on this path.
    std::string error;
    for(unsigned version=15;version<=Scene::SceneSerializer::currentVersion;++version) {
        CAPTURE(version);
        const auto original=Stage9::legacyScene(version,root,child);
        Stage9::write(path,original);
        auto loaded=Scene::SceneSerializer::load(path);REQUIRE(loaded);
        const auto backup=path.string()+".pre-v"+std::to_string(version)+"-to-v"+std::to_string(Scene::SceneSerializer::currentVersion);
        REQUIRE(Scene::SceneSerializer::save(*loaded.scene,path,&error));
        if(version<Scene::SceneSerializer::currentVersion) {
            CHECK(Stage9::read(backup)==original);
            // Reuse identical backup on another original-path migration.
            Stage9::write(path,original);
            REQUIRE(Scene::SceneSerializer::save(*loaded.scene,path,&error));
        } else CHECK_FALSE(std::filesystem::exists(backup));
        REQUIRE(Scene::SceneSerializer::save(*loaded.scene,path,&error));
        REQUIRE(Scene::SceneSerializer::load(path));
        CHECK(Stage9::read(historical)=="ARC_SCENE 21\nHistorical bytes\n");
        CHECK(Stage9::read(priorUpgrade)==priorBytes);
    }
}

TEST_CASE("BUG09 conflicting original path backup preserves dirty scene and recovery originals", "[bug09][migration][editor]")
{
    using namespace Arc;
    const auto dir=Stage9::fixture("bug09-conflict"), path=dir/"Main.arcscene";
    const unsigned version=Scene::SceneSerializer::currentVersion-1;
    const auto original=Stage9::legacyScene(version,Core::Uuid::generate(),Core::Uuid::generate());
    const auto suffix=".pre-v"+std::to_string(version)+"-to-v"+std::to_string(Scene::SceneSerializer::currentVersion);
    Stage9::write(path,original);Stage9::write(path.string()+suffix,"conflicting backup");
    Editor::EditorServices services;std::string error;
    REQUIRE(services.openScene(path,&error));
    REQUIRE(services.executeCommand(std::make_unique<Editor::CreateEntityCommand>("Changed")));
    REQUIRE(services.isDirty());
    REQUIRE_FALSE(services.saveScene(&error));
    CHECK(services.isDirty());CHECK(Stage9::read(path)==original);
    CHECK(Stage9::read(path.string()+suffix)=="conflicting backup");
    CHECK(error.find(path.string())!=std::string::npos);
    CHECK(error.find(suffix)!=std::string::npos);
    CHECK(error.find(std::to_string(version))!=std::string::npos);
    const auto recovery=dir/"recovery.arcscene";
    services.setRecoveryPath(recovery);Stage9::write(recovery,original);
    Stage9::write(recovery.string()+suffix,"recovery conflict");
    REQUIRE_FALSE(services.writeRecovery(&error));
    CHECK(Stage9::read(recovery)==original);CHECK(services.isDirty());
    CHECK(Stage9::read(recovery.string()+suffix)=="recovery conflict");
    const auto freshRecovery=dir/"fresh-recovery.arcscene";
    services.setRecoveryPath(freshRecovery);Stage9::write(freshRecovery,original);
    REQUIRE(services.writeRecovery(&error));
    CHECK(Stage9::read(freshRecovery.string()+suffix)==original);
    CHECK(services.isDirty());
    REQUIRE(services.recoverScene(&error));
    CHECK(services.isDirty());
}

TEST_CASE("BUG09 prefab embedded scene migrations preserve legacy and dynamic backups", "[bug09][migration][prefab]")
{
    using namespace Arc;
    const auto dir=Stage9::fixture("bug09-prefab"),path=dir/"Main.arcprefab";
    const auto root=Core::Uuid::generate(),child=Core::Uuid::generate();std::string error;
    Stage9::write(path.string()+".pre-v5","historical prefab");
    for(unsigned version=15;version<Scene::SceneSerializer::currentVersion;++version) {
        const auto original="ARC_PREFAB 5\nroot "+root.toString()+"\n"+Stage9::legacyScene(version,root,child);
        Stage9::write(path,original);auto prefab=Scene::PrefabSerializer::load(path,error);REQUIRE(prefab);
        const auto backup=path.string()+".pre-v5-scene-v"+std::to_string(version)+"-to-v5-scene-v"+std::to_string(Scene::SceneSerializer::currentVersion);
        REQUIRE(Scene::PrefabSerializer::save(*prefab,path,error));CHECK(Stage9::read(backup)==original);
        Stage9::write(path,original);REQUIRE(Scene::PrefabSerializer::save(*prefab,path,error));
        Stage9::write(path,original);Stage9::write(backup,"conflict");
        REQUIRE_FALSE(Scene::PrefabSerializer::save(*prefab,path,error));CHECK(Stage9::read(path)==original);CHECK(Stage9::read(backup)=="conflict");
        CHECK(Stage9::read(path.string()+".pre-v5")=="historical prefab");
    }
}
