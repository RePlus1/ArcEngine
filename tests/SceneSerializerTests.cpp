#include <Arc/Scene/SceneSerializer.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <cstdint>
#include <vector>
#include <fstream>
#include <Arc/Scene/Prefab.h>
#include "MigrationBackupTests.inl"

TEST_CASE("Vec3 script parameters preserve XYZ across scene and Prefab saves", "[spatial][serialization]")
{
    using namespace Arc::Scene;Scene scene;const auto root=scene.createEntity();
    scene.addComponent<ScriptComponent>(root).parameters["offset"]=glm::vec3(1.25F,-2,17);
    const auto text=SceneSerializer::serialize(scene);auto loaded=SceneSerializer::deserialize(text);REQUIRE(loaded);
    CHECK(std::get<glm::vec3>(loaded.scene->getComponent<ScriptComponent>(root).parameters.at("offset"))==glm::vec3(1.25F,-2,17));
    CHECK(SceneSerializer::serialize(*loaded.scene)==text);
    std::string error;const auto prefab=Prefab::capture(scene,root,error);REQUIRE(prefab);
    const auto restored=PrefabSerializer::deserialize(PrefabSerializer::serialize(*prefab),error);REQUIRE(restored);
    CHECK(std::get<glm::vec3>(restored->scene.getComponent<ScriptComponent>(root).parameters.at("offset")).z==17);
}

TEST_CASE("Camera and Sprite policies roundtrip and v4 scenes retain legacy drawing defaults", "[spatial][serialization]")
{
    using namespace Arc::Scene;
    const std::string old="ARC_SCENE 4\nname \"Old\"\nentity_count 1\nentity 10000000-0000-0000-0000-000000000001 \"Sprite\"\ntransform 0 0 0 0 0 0 1 1 1 1 none\ncamera 1 10 1 0 0 0 1\nsprite 1 none 1 1 1 1 2 3 7\nscript 0\nrigidbody2d 0\nboxcollider2d 0\nend\n";
    auto loaded=SceneSerializer::deserialize(old); REQUIRE(loaded);
    const auto e=loaded.scene->entities().front();
    auto& camera=loaded.scene->getComponent<CameraComponent>(e);
    auto& sprite=loaded.scene->getComponent<SpriteComponent>(e);
    CHECK(camera.projectionMode==0); CHECK(camera.nearPlane==-1); CHECK(camera.farPlane==1);
    CHECK(sprite.depthMode==0); CHECK(sprite.alphaMode==2); CHECK(sprite.layer==7);
    camera.projectionMode=1; camera.nearPlane=0.1F; camera.farPlane=200; camera.verticalFovRadians=0.8F;
    sprite.depthMode=1; sprite.alphaMode=1; sprite.alphaCutoff=0.3F; sprite.doubleSided=false; sprite.billboard=true;
    const auto text=SceneSerializer::serialize(*loaded.scene);
    auto next=SceneSerializer::deserialize(text); REQUIRE(next);
    CHECK(SceneSerializer::serialize(*next.scene)==text);
    const auto& c=next.scene->getComponent<CameraComponent>(e); CHECK(c.projectionMode==1); CHECK(c.farPlane==200);
    const auto& s=next.scene->getComponent<SpriteComponent>(e); CHECK(s.depthMode==1); CHECK(s.billboard); CHECK_FALSE(s.doubleSided);
    CHECK_FALSE(s.castShadows);
    CHECK(s.receiveShadows);
    CHECK(s.billboardLock==0);
    camera.nearPlane=0; CHECK_FALSE(validCamera(camera));
    CHECK_FALSE(SceneSerializer::deserialize(SceneSerializer::serialize(*loaded.scene)));
}

TEST_CASE("All existing SampleGame scenes and prefabs migrate without changing source assets", "[spatial][serialization]")
{
    using namespace Arc::Scene;
    int scenes=0, prefabs=0;
    const auto assets=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples/SampleGame/Assets";
    for(const auto& entry:std::filesystem::recursive_directory_iterator(assets)) {
        if(entry.path().extension()==".arcscene") {
            INFO(entry.path()); auto loaded=SceneSerializer::load(entry.path()); REQUIRE(loaded);
            const auto text=SceneSerializer::serialize(*loaded.scene);
            auto next=SceneSerializer::deserialize(text); REQUIRE(next);
            CHECK(SceneSerializer::serialize(*next.scene)==text); ++scenes;
        }
        if(entry.path().extension()==".arcprefab") {
            INFO(entry.path()); std::string error;
            auto loaded=PrefabSerializer::load(entry.path(),error); INFO(error); REQUIRE(loaded);
            const auto text=PrefabSerializer::serialize(*loaded);
            auto next=PrefabSerializer::deserialize(text,error); REQUIRE(next);
            CHECK(PrefabSerializer::serialize(*next)==text); ++prefabs;
        }
    }
    CHECK(scenes>=5); CHECK(prefabs>=1);
}

TEST_CASE("Legacy scene and prefab migration refuse conflicting backups and retain originals", "[spatial][serialization]")
{
    using namespace Arc::Scene;
    const auto directory=std::filesystem::temp_directory_path()/("arc-migrate-"+Arc::Core::Uuid::generate().toString());
    std::filesystem::create_directories(directory);
    const std::string old="ARC_SCENE 1\nname \"Old\"\nentity_count 1\nentity 10000000-0000-0000-0000-000000000001 \"Root\"\ntransform 0 0 0 1 1 none\ncamera 0\nsprite 0\nend\n";
    const auto path=directory/"Old.arcscene";
    std::ofstream(path)<<old; std::ofstream(path.string()+".pre-v7")<<"another original";
    auto scene=SceneSerializer::load(path); REQUIRE(scene);
    std::string error; REQUIRE_FALSE(SceneSerializer::save(*scene.scene,path,&error));
    std::ifstream preserved(path); CHECK(std::string(std::istreambuf_iterator<char>{preserved},{})==old);
    const std::string oldPrefab="ARC_PREFAB 1\nroot 10000000-0000-0000-0000-000000000001\n"+old;
    const auto prefabPath=directory/"Old.arcprefab"; std::ofstream(prefabPath)<<oldPrefab;
    auto prefab=PrefabSerializer::load(prefabPath,error); REQUIRE(prefab);
    REQUIRE(PrefabSerializer::save(*prefab,prefabPath,error));
    std::ifstream backup(prefabPath.string()+".pre-v5");
    CHECK(std::string(std::istreambuf_iterator<char>{backup},{})==oldPrefab);
    const auto conflict=directory/"Conflict.arcprefab";
    std::ofstream(conflict)<<oldPrefab; std::ofstream(conflict.string()+".pre-v5")<<"different";
    REQUIRE_FALSE(PrefabSerializer::save(*prefab,conflict,error));
    std::ifstream preservedPrefab(conflict); CHECK(std::string(std::istreambuf_iterator<char>{preservedPrefab},{})==oldPrefab);
}

TEST_CASE("Spatial scene migration preserves legacy inputs canonical bytes and pre migration backup", "[scene][spatial][serialization]")
{
    using namespace Arc::Scene;
    const auto root=std::filesystem::temp_directory_path()/("arc-spatial-"+Arc::Core::Uuid::generate().toString());
    std::filesystem::create_directories(root); // Retained under the configured D-drive TEMP.
    const std::string legacy="ARC_SCENE 1\nname \"Old\"\nentity_count 1\nentity 10000000-0000-0000-0000-000000000001 \"Sprite\"\ntransform 2 3 0.7 -2 4 none\ncamera 0\nsprite 0\nend\n";
    const auto path=root/std::filesystem::path(u8"旧 场景.arcscene");
    std::ofstream(path)<<legacy;
    auto loaded=SceneSerializer::load(path); REQUIRE(loaded);
    const auto entity=loaded.scene->entities().front();
    auto& t=loaded.scene->getComponent<TransformComponent>(entity);
    CHECK(t.translation==glm::vec3(2,3,0)); CHECK(t.scale==glm::vec3(-2,4,1));
    CHECK(std::abs(t.rotation2D()-0.7F)<1e-6F);
    t.translation.z=9; t.rotation=glm::angleAxis(1.2F,glm::normalize(glm::vec3(1,2,3))); t.scale.z=5;
    REQUIRE(SceneSerializer::save(*loaded.scene,path));
    auto backupPath=path; backupPath += ".pre-v7";
    std::ifstream backup(backupPath);
    CHECK(std::string(std::istreambuf_iterator<char>{backup},{})==legacy);
    auto text=SceneSerializer::serialize(*loaded.scene);
    REQUIRE(text.starts_with("ARC_SCENE " + std::to_string(SceneSerializer::currentVersion) + "\n"));
    for(int i=0;i<10;++i) {
        auto next=SceneSerializer::deserialize(text); REQUIRE(next);
        const auto result=SceneSerializer::serialize(*next.scene); REQUIRE(result==text);
        text=result;
    }
    auto invalid=*loaded.scene; invalid.getComponent<TransformComponent>(entity).rotation={0,0,0,0};
    REQUIRE_FALSE(SceneSerializer::save(invalid,path));
    auto after=SceneSerializer::load(path); REQUIRE(after); CHECK(SceneSerializer::serialize(*after.scene)==text);
    auto broken=text;
    const auto begin=broken.find("transform "), end=broken.find('\n',begin);
    broken.replace(begin,end-begin,"transform 0 0 0 0 0 0 0 1 1 1 none");
    REQUIRE_FALSE(SceneSerializer::deserialize(broken));
}

namespace
{
std::string scriptScene(const std::string& scriptRecord)
{
    const Arc::Core::Uuid entity = Arc::Core::Uuid::generate();
    return
        "ARC_SCENE 2\n"
        "name \"Script Validation\"\n"
        "entity_count 1\n"
        "entity " + entity.toString() + " \"Entity\"\n"
        "transform 0 0 0 1 1 none\n"
        "camera 0\n"
        "sprite 0\n"
        + scriptRecord
        + "end\n";
}
}

TEST_CASE("SceneSerializer round-trips entities and components", "[scene][serialization]")
{
    Arc::Scene::Scene source("Serializer Test");
    const Arc::Scene::Entity parent = source.createEntity("Parent Entity");
    const Arc::Scene::Entity child = source.createEntity("Child Entity");
    const Arc::Core::Uuid textureId = Arc::Core::Uuid::generate();

    auto& parentTransform = source.getComponent<Arc::Scene::TransformComponent>(parent);
    parentTransform.translation = {3.25F, -7.5F, 0};
    parentTransform.setRotation2D(0.75F);
    parentTransform.scale = {2.0F, 3.0F, 1};

    auto& camera = source.addComponent<Arc::Scene::CameraComponent>(parent);
    camera.orthographicHeight = 12.5F;
    camera.primary = true;
    camera.clearColor = {0.1F, 0.2F, 0.3F, 1.0F};

    auto& childTransform = source.getComponent<Arc::Scene::TransformComponent>(child);
    childTransform.translation = {1.0F, 2.0F, 0};
    REQUIRE(source.setParent(child, parent));

    auto& sprite = source.addComponent<Arc::Scene::SpriteComponent>(child);
    sprite.textureAsset = textureId;
    sprite.tint = {0.9F, 0.8F, 0.7F, 0.6F};
    sprite.size = {4.0F, 5.0F};
    sprite.layer = 7;

    const Arc::Core::Uuid scriptId = Arc::Core::Uuid::generate();
    auto& script = source.addComponent<Arc::Scene::ScriptComponent>(child);
    script.scriptAsset = scriptId;
    script.enabled = true;
    script.parameters["speed"] = 4.5;
    script.parameters["label"] = std::string("Player One");
    script.parameters["target"] = parent.id;
    script.parameters["enabled"] = true;
    script.parameters["lives"] = std::int64_t{3};
    script.parameters["direction"] = glm::vec2{1.0F, -2.0F};

    const std::string serialized = Arc::Scene::SceneSerializer::serialize(source);
    const auto loaded = Arc::Scene::SceneSerializer::deserialize(serialized);

    REQUIRE(loaded);
    REQUIRE(loaded.scene->name() == "Serializer Test");
    REQUIRE(loaded.scene->entityCount() == 2);
    const Arc::Scene::Entity loadedParent{parent.id};
    const Arc::Scene::Entity loadedChild{child.id};
    REQUIRE(loaded.scene->isAlive(loadedParent));
    REQUIRE(loaded.scene->isAlive(loadedChild));
    REQUIRE(loaded.scene->entityName(loadedChild) == "Child Entity");

    const auto& loadedTransform = loaded.scene->getComponent<Arc::Scene::TransformComponent>(loadedChild);
    REQUIRE(loadedTransform.parent == parent.id);
    REQUIRE(loadedTransform.translation == childTransform.translation);

    const auto& loadedCamera = loaded.scene->getComponent<Arc::Scene::CameraComponent>(loadedParent);
    REQUIRE(loadedCamera.primary);
    REQUIRE(loadedCamera.orthographicHeight == camera.orthographicHeight);
    REQUIRE(loadedCamera.clearColor == camera.clearColor);

    const auto& loadedSprite = loaded.scene->getComponent<Arc::Scene::SpriteComponent>(loadedChild);
    REQUIRE(loadedSprite.textureAsset == textureId);
    REQUIRE(loadedSprite.tint == sprite.tint);
    REQUIRE(loadedSprite.size == sprite.size);
    REQUIRE(loadedSprite.layer == sprite.layer);
    const auto& loadedScript = loaded.scene->getComponent<Arc::Scene::ScriptComponent>(loadedChild);
    REQUIRE(loadedScript.scriptAsset == scriptId);
    REQUIRE(loadedScript.enabled);
    REQUIRE(loadedScript.parameters == script.parameters);
    REQUIRE(Arc::Scene::SceneSerializer::serialize(*loaded.scene) == serialized);
}

TEST_CASE("SceneSerializer reads legacy version one scenes", "[scene][serialization]")
{
    const auto entity = Arc::Core::Uuid::generate();
    const std::string text =
        "ARC_SCENE 1\n"
        "name \"Legacy\"\n"
        "entity_count 1\n"
        "entity " + entity.toString() + " \"Entity\"\n"
        "transform 0 0 0 1 1 none\n"
        "camera 0\n"
        "sprite 0\n"
        "end\n";

    const auto loaded = Arc::Scene::SceneSerializer::deserialize(text);
    REQUIRE(loaded);
    CHECK_FALSE(loaded.scene->hasComponent<Arc::Scene::ScriptComponent>({entity}));
}

TEST_CASE("SceneSerializer saves and loads a scene file", "[scene][serialization]")
{
    Arc::Scene::Scene source("Disk Scene");
    const Arc::Scene::Entity entity = source.createEntity("Saved Entity");
    const std::filesystem::path path = std::filesystem::temp_directory_path()
        / ("arcengine-" + entity.id.toString() + ".arcscene");

    std::string error;
    REQUIRE(Arc::Scene::SceneSerializer::save(source, path, &error));
    const auto loaded = Arc::Scene::SceneSerializer::load(path);
    std::filesystem::remove(path);

    REQUIRE(loaded);
    REQUIRE(loaded.scene->name() == "Disk Scene");
    REQUIRE(loaded.scene->isAlive(entity));
}

TEST_CASE("SceneSerializer rejects unsupported versions", "[scene][serialization]")
{
    const auto result = Arc::Scene::SceneSerializer::deserialize(
        "ARC_SCENE 99\nname \"Future\"\nentity_count 0\n");

    REQUIRE_FALSE(result);
    REQUIRE(result.error == Arc::Scene::SceneIoError::UnsupportedVersion);
}

TEST_CASE("Scene loading finalizes unordered entity batches before publishing", "[scene][serialization][traversal]")
{
    std::string text = "ARC_SCENE 1\nname \"Unordered\"\nentity_count 3\n";
    for (std::uint64_t value : {3, 2, 1})
    {
        text += "entity " + Arc::Core::Uuid{1, value}.toString() + " \"Entity\"\n";
        text += "transform 1 0 0 1 1 ";
        text += value == 3 ? Arc::Core::Uuid{1, 1}.toString() : "none";
        text += "\ncamera 0\nsprite 0\nend\n";
    }
    auto loaded = Arc::Scene::SceneSerializer::deserialize(text);
    REQUIRE(loaded);
    {
        auto entities = loaded.scene->borrowEntities();
        REQUIRE(entities.size() == 3);
        REQUIRE(entities[0].id == Arc::Core::Uuid{1, 1});
        REQUIRE(entities[2].id == Arc::Core::Uuid{1, 3});
        REQUIRE(loaded.scene->worldTransform(entities[2])[3].x == 2);
    }
    const auto normalized = Arc::Scene::SceneSerializer::serialize(*loaded.scene);
    auto again = Arc::Scene::SceneSerializer::deserialize(normalized);
    REQUIRE(again);
    REQUIRE(Arc::Scene::SceneSerializer::serialize(*again.scene) == normalized);
    REQUIRE(loaded.scene->createEntityWithId({1, 4}).id == Arc::Core::Uuid{1, 4});
}

TEST_CASE("SceneSerializer rejects missing parent references", "[scene][serialization]")
{
    const Arc::Core::Uuid child = Arc::Core::Uuid::generate();
    const Arc::Core::Uuid missingParent = Arc::Core::Uuid::generate();
    const std::string text =
        "ARC_SCENE 1\n"
        "name \"Broken\"\n"
        "entity_count 1\n"
        "entity " + child.toString() + " \"Child\"\n"
        "transform 0 0 0 1 1 " + missingParent.toString() + "\n"
        "camera 0\n"
        "sprite 0\n"
        "end\n";

    const auto result = Arc::Scene::SceneSerializer::deserialize(text);
    REQUIRE_FALSE(result);
    REQUIRE(result.error == Arc::Scene::SceneIoError::InvalidData);
}

TEST_CASE("SceneSerializer rejects invalid script component data", "[scene][serialization][script]")
{
    const Arc::Core::Uuid scriptId = Arc::Core::Uuid::generate();
    const std::vector<std::string> invalidScenes{
        scriptScene("script 1 not-a-uuid 1 0\n"),
        scriptScene(
            "script 1 " + scriptId.toString() + " 1 2\n"
            "script_param \"duplicate\" bool 1\n"
            "script_param \"duplicate\" integer 2\n"),
        scriptScene(
            "script 1 " + scriptId.toString() + " 1 1\n"
            "script_param \"unknown\" unsupported 1\n"),
        scriptScene(
            "script 1 " + scriptId.toString() + " 1 1\n"
            "script_param \"target\" uuid not-a-uuid\n"),
        scriptScene(
            "script 1 " + scriptId.toString() + " 1 1\n"
            "script_param \"number\" number nan\n"),
        scriptScene(
            "script 1 " + scriptId.toString() + " 1 1025\n"),
    };
    for (const std::string& text : invalidScenes)
    {
        CAPTURE(text);
        const auto result = Arc::Scene::SceneSerializer::deserialize(text);
        CHECK_FALSE(result);
        CHECK(result.error == Arc::Scene::SceneIoError::InvalidData);
    }
}
