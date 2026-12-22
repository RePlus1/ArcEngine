#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/Reflection.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Assets/Asset.h>
#include <Arc/Scene/SceneSerializer.h>

#include <catch2/catch_test_macros.hpp>
#include "LevelEditingTests.inl"
#include <glm/vec2.hpp>

#include <memory>
#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>
#include <Arc/Scene/TransformGizmo.h>
#include "Collider3DPropertiesTests.inl"
#include "TransformSpaceTests.inl"

TEST_CASE("Pasted subtree preserves parent TRS resources and undo redo identities", "[entity-clipboard]")
{
    using namespace Arc;Editor::EditorServices services;auto& scene=services.editScene();
    const auto parent=scene.createEntity("Parent"),source=scene.createEntity("Source"),child=scene.createEntity("Child");
    REQUIRE(scene.setParent(source,parent));REQUIRE(scene.setParent(child,source));
    auto& transform=scene.getComponent<Scene::TransformComponent>(source);transform.translation={1,2,3};transform.scale={2,3,4};transform.rotation=glm::angleAxis(.5F,glm::vec3(0,1,0));
    const auto original=transform;const auto mesh=Core::Uuid::generate();scene.addComponent<Scene::MeshRendererComponent>(child).meshAsset=mesh;
    std::string error;auto prefab=Scene::Prefab::capture(scene,source,error);REQUIRE(prefab);
    auto command=std::make_unique<Editor::InstantiatePrefabCommand>(*prefab,original.translation,parent);auto* result=command.get();
    REQUIRE(services.executeCommand(std::move(command)));REQUIRE(result->root());const auto pasted=*result->root();
    CHECK(pasted!=source);CHECK(scene.entityCount()==5);
    const auto copy=scene.getComponent<Scene::TransformComponent>(pasted);CHECK(copy.parent==parent.id);CHECK(copy.translation==original.translation);CHECK(copy.rotation==original.rotation);CHECK(copy.scale==original.scale);
    std::optional<Scene::Entity> pastedChild;
    for(auto entity:scene.entities())if(scene.getComponent<Scene::TransformComponent>(entity).parent==pasted.id)pastedChild=entity;
    REQUIRE(pastedChild);CHECK(*pastedChild!=child);CHECK(scene.getComponent<Scene::MeshRendererComponent>(*pastedChild).meshAsset==mesh);
    REQUIRE(services.undo());CHECK_FALSE(scene.isAlive(pasted));CHECK(scene.isAlive(source));CHECK(scene.entityCount()==3);
    REQUIRE(services.redo());CHECK(scene.isAlive(pasted));CHECK(scene.isAlive(*pastedChild));CHECK(scene.entityCount()==5);
}

TEST_CASE("Rotation handles remain in their axis planes with rotated negative scales", "[transform-tools]")
{
    using namespace Arc::Scene;
    const auto world=glm::mat4_cast(glm::angleAxis(.6F,glm::vec3(0,0,1)))*glm::scale(glm::mat4(1),glm::vec3(2,-3,1));
    const glm::vec3 eye{0,0,10};const auto rotate=transformGizmoSegments(world,eye,1);REQUIRE_FALSE(rotate.empty());
    for(int axis=0;axis<3;++axis) {
        const auto direction=gizmoDirection(world,axis,1);
        CHECK(std::ranges::all_of(rotate,[&](const auto& segment){return segment.axis!=axis||
            (std::isfinite(segment.to.x)&&std::abs(glm::dot(segment.to,direction))<1e-4F&&std::abs(glm::length(segment.to)-gizmoLength({0,0,0},eye)*.85F)<1e-4F);}));
    }
}

TEST_CASE("Spatial property snapshots reparent prefab deletion and undo preserve complete TRS", "[spatial][editor]")
{
    using namespace Arc;
    Editor::EditorServices services;
    auto& scene=services.editScene();
    const auto parent=scene.createEntity(), child=scene.createEntity();
    auto& p=scene.getComponent<Scene::TransformComponent>(parent);
    p.translation={2,3,4}; p.scale={2,2,2};
    auto& t=scene.getComponent<Scene::TransformComponent>(child);
    t.translation={5,6,7}; t.rotation=glm::angleAxis(0.8F,glm::vec3(0,1,0)); t.scale={1,2,3};
    const auto original=t;
    REQUIRE(services.executeCommand(std::make_unique<Editor::ReparentEntityCommand>(child,parent,Scene::Scene::AttachmentRule::KeepWorld)));
    const auto attached=t;
    REQUIRE(services.undo()); CHECK(t.translation==original.translation); CHECK(t.rotation==original.rotation); CHECK(t.scale==original.scale); CHECK_FALSE(t.parent);
    REQUIRE(services.redo()); CHECK(t.translation==attached.translation); CHECK(t.rotation==attached.rotation); CHECK(t.parent==parent.id);
    REQUIRE(services.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(child,"Transform","translation3D",glm::vec3(9,8,7))));
    REQUIRE(services.undo()); CHECK(t.translation==attached.translation);
    REQUIRE(services.redo()); CHECK(t.translation==glm::vec3(9,8,7));
    REQUIRE_FALSE(services.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(child,"Transform","quaternion",glm::vec4(0))));
    CHECK(t.rotation==attached.rotation);
    const auto beforeDelete=t;
    REQUIRE(services.executeCommand(std::make_unique<Editor::DeleteEntityCommand>(parent)));
    REQUIRE_FALSE(scene.isAlive(child)); REQUIRE(services.undo());
    const auto& restored=scene.getComponent<Scene::TransformComponent>(child);
    CHECK(restored.translation==beforeDelete.translation); CHECK(restored.rotation==beforeDelete.rotation); CHECK(restored.scale==beforeDelete.scale);
    std::string error;
    const auto prefab=Scene::Prefab::capture(scene,parent,error); REQUIRE(prefab);
    auto roundtrip=Scene::PrefabSerializer::deserialize(Scene::PrefabSerializer::serialize(*prefab),error); REQUIRE(roundtrip);
    Scene::Scene target;
    const auto instance=roundtrip->instantiateSpatial(target,{1,2,30},error); REQUIRE(instance);
    CHECK(target.getComponent<Scene::TransformComponent>(*instance).translation.z==30);
    for(const auto e:target.entities()) if(e!=*instance) {
        const auto& copy=target.getComponent<Scene::TransformComponent>(e);
        CHECK(copy.translation==beforeDelete.translation); CHECK(copy.rotation==beforeDelete.rotation); CHECK(copy.scale==beforeDelete.scale);
        CHECK(copy.parent==instance->id); CHECK(e.id!=child.id);
    }
    Editor::EditorServices instances;
    auto spawn=std::make_unique<Editor::InstantiatePrefabCommand>(*roundtrip,glm::vec3(10,20,30));
    auto* spawned=spawn.get();
    REQUIRE(instances.executeCommand(std::move(spawn)));
    const auto spawnedId=spawned->root(); REQUIRE(spawnedId);
    const auto snapshot=Scene::SceneSerializer::serialize(instances.editScene());
    REQUIRE(instances.undo()); CHECK(instances.editScene().entityCount()==0);
    REQUIRE(instances.redo());
    CHECK(Scene::SceneSerializer::serialize(instances.editScene())==snapshot);
    CHECK(instances.editScene().getComponent<Scene::TransformComponent>(*spawnedId).translation==glm::vec3(10,20,30));
    auto zero=scene.getComponent<Scene::TransformComponent>(parent); zero.scale={0,1,1};
    REQUIRE(scene.setTransform(parent,zero));
    const auto before=scene.getComponent<Scene::TransformComponent>(child);
    REQUIRE_FALSE(services.executeCommand(std::make_unique<Editor::ReparentEntityCommand>(child,std::nullopt,Scene::Scene::AttachmentRule::KeepWorld)));
    CHECK(scene.getComponent<Scene::TransformComponent>(child).parent==before.parent);
}

TEST_CASE("Built-in component properties are reflected with stable identifiers")
{
    const auto* transform = Arc::Editor::ReflectionRegistry::findComponent("Transform");
    REQUIRE(transform != nullptr);
    CHECK(transform->displayName == "Transform");
    REQUIRE(transform->findProperty("translation") != nullptr);
    CHECK(transform->findProperty("translation")->type == Arc::Editor::PropertyType::Vector2);
    const auto* sprite = Arc::Editor::ReflectionRegistry::findComponent("Sprite");
    REQUIRE(sprite != nullptr);
    REQUIRE(sprite->findProperty("texture") != nullptr);
    REQUIRE(sprite->findProperty("texture")->assetType.has_value());
    CHECK(*sprite->findProperty("texture")->assetType == Arc::Assets::AssetType::Texture);
    const auto* script = Arc::Editor::ReflectionRegistry::findComponent("Script");
    REQUIRE(script != nullptr);
    REQUIRE(script->findProperty("script") != nullptr);
    REQUIRE(script->findProperty("script")->assetType.has_value());
    CHECK(*script->findProperty("script")->assetType == Arc::Assets::AssetType::Script);
    CHECK(Arc::Editor::ReflectionRegistry::findComponent("Missing") == nullptr);
}

TEST_CASE("Script component edits and full snapshots support undo and redo")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Scripted");
    const Arc::Core::Uuid scriptId = Arc::Core::Uuid::generate();

    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::AddComponentCommand>(entity, "Script")));
    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(
            entity, "Script", "script", scriptId)));
    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(
            entity, "Script", "enabled", false)));

    auto& script = services.editScene().getComponent<Arc::Scene::ScriptComponent>(entity);
    CHECK(script.scriptAsset == scriptId);
    CHECK_FALSE(script.enabled);
    script.parameters["speed"] = 7.5;
    script.parameters["label"] = std::string("Player");

    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::RemoveComponentCommand>(entity, "Script")));
    CHECK_FALSE(services.editScene().hasComponent<Arc::Scene::ScriptComponent>(entity));
    REQUIRE(services.undo());

    const auto& restored = services.editScene().getComponent<Arc::Scene::ScriptComponent>(entity);
    CHECK(restored.scriptAsset == scriptId);
    CHECK_FALSE(restored.enabled);
    REQUIRE(restored.parameters.size() == 2);
    CHECK(std::get<double>(restored.parameters.at("speed")) == 7.5);
    CHECK(std::get<std::string>(restored.parameters.at("label")) == "Player");

    REQUIRE(services.undo());
    CHECK(services.editScene().getComponent<Arc::Scene::ScriptComponent>(entity).enabled);
    REQUIRE(services.redo());
    CHECK_FALSE(services.editScene().getComponent<Arc::Scene::ScriptComponent>(entity).enabled);
    REQUIRE(services.redo());
    CHECK_FALSE(services.editScene().hasComponent<Arc::Scene::ScriptComponent>(entity));
}

TEST_CASE("Script parameter overrides use shared undo redo history")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Configured");
    services.editScene().addComponent<Arc::Scene::ScriptComponent>(entity);

    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::SetScriptParameterCommand>(
            entity, "speed", 4.5)));
    CHECK(std::get<double>(services.editScene()
        .getComponent<Arc::Scene::ScriptComponent>(entity)
        .parameters.at("speed")) == 4.5);
    CHECK(services.commandHistory().undoLabel() == "Set Script Parameter");

    REQUIRE(services.undo());
    CHECK_FALSE(services.editScene()
        .getComponent<Arc::Scene::ScriptComponent>(entity)
        .parameters.contains("speed"));
    REQUIRE(services.redo());
    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::SetScriptParameterCommand>(
            entity, "speed", std::nullopt)));
    CHECK_FALSE(services.editScene()
        .getComponent<Arc::Scene::ScriptComponent>(entity)
        .parameters.contains("speed"));
    REQUIRE(services.undo());
    CHECK(std::get<double>(services.editScene()
        .getComponent<Arc::Scene::ScriptComponent>(entity)
        .parameters.at("speed")) == 4.5);
}

TEST_CASE("Reflected property edits use the shared undo and redo history")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Mover");

    REQUIRE(services.executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(
        entity,
        "Transform",
        "translation",
        glm::vec2{4.0F, 7.0F})));
    CHECK(services.editScene().getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{4.0F, 7.0F,0});
    CHECK(services.commandHistory().undoLabel() == "Set Property");

    REQUIRE(services.undo());
    CHECK(services.editScene().getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{0.0F, 0.0F,0});
    REQUIRE(services.redo());
    CHECK(services.editScene().getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{4.0F, 7.0F,0});
}

TEST_CASE("A transaction is undone and redone as one editor operation")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Before");

    REQUIRE(services.beginTransaction("Configure Entity"));
    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::RenameEntityCommand>(entity, "After")));
    REQUIRE(services.executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(
        entity,
        "Transform",
        "scale",
        glm::vec2{2.0F, 3.0F})));
    REQUIRE(services.commitTransaction());

    CHECK(services.commandHistory().undoCount() == 1);
    CHECK(services.commandHistory().undoLabel() == "Configure Entity");
    REQUIRE(services.undo());
    CHECK(services.editScene().entityName(entity) == "Before");
    CHECK(services.editScene().getComponent<Arc::Scene::TransformComponent>(entity).scale
        == glm::vec3{1.0F, 1.0F,1});

    REQUIRE(services.redo());
    CHECK(services.editScene().entityName(entity) == "After");
    CHECK(services.editScene().getComponent<Arc::Scene::TransformComponent>(entity).scale
        == glm::vec3{2.0F, 3.0F,1});
}

TEST_CASE("Cancelling a transaction rolls back its executed commands")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Original");

    REQUIRE(services.beginTransaction("Cancelled Edit"));
    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::RenameEntityCommand>(entity, "Temporary")));
    CHECK(services.isDirty());
    REQUIRE(services.cancelTransaction());

    CHECK(services.editScene().entityName(entity) == "Original");
    CHECK_FALSE(services.commandHistory().canUndo());
    CHECK_FALSE(services.isDirty());
}

TEST_CASE("Commands cannot mutate the edit scene during play mode")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Before");
    REQUIRE(services.enterPlayMode());

    CHECK_FALSE(services.executeCommand(
        std::make_unique<Arc::Editor::RenameEntityCommand>(entity, "After")));
    CHECK(services.editScene().entityName(entity) == "Before");
}

TEST_CASE("Creating an entity is reversible and preserves its identity on redo")
{
    Arc::Editor::EditorServices services;
    auto command = std::make_unique<Arc::Editor::CreateEntityCommand>("Created");
    auto* commandView = command.get();

    REQUIRE(services.executeCommand(std::move(command)));
    REQUIRE(commandView->createdEntity().has_value());
    const auto entity = *commandView->createdEntity();
    REQUIRE(services.editScene().isAlive(entity));

    REQUIRE(services.undo());
    CHECK_FALSE(services.editScene().isAlive(entity));
    REQUIRE(services.redo());
    CHECK(services.editScene().isAlive(entity));
    CHECK(services.editScene().entityName(entity) == "Created");
}

TEST_CASE("Invalid reflected values do not enter command history")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity();

    CHECK_FALSE(services.executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(
        entity,
        "Transform",
        "translation",
        42.0F)));
    CHECK_FALSE(services.commandHistory().canUndo());
    CHECK(services.editScene().getComponent<Arc::Scene::TransformComponent>(entity).translation
        == glm::vec3{0.0F, 0.0F,0});
}

TEST_CASE("Play mode cannot begin with an unfinished transaction")
{
    Arc::Editor::EditorServices services;
    REQUIRE(services.beginTransaction("In Progress"));
    CHECK_FALSE(services.enterPlayMode());
    REQUIRE(services.cancelTransaction());
    CHECK(services.enterPlayMode());
}

TEST_CASE("Component add and remove commands restore reflected values")
{
    Arc::Editor::EditorServices services;
    const auto entity = services.editScene().createEntity();

    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::AddComponentCommand>(entity, "Camera")));
    auto& camera = services.editScene().getComponent<Arc::Scene::CameraComponent>(entity);
    camera.orthographicHeight = 24.0F;

    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::RemoveComponentCommand>(entity, "Camera")));
    CHECK_FALSE(services.editScene().hasComponent<Arc::Scene::CameraComponent>(entity));
    REQUIRE(services.undo());
    REQUIRE(services.editScene().hasComponent<Arc::Scene::CameraComponent>(entity));
    CHECK(services.editScene().getComponent<Arc::Scene::CameraComponent>(entity).orthographicHeight
        == 24.0F);
}

TEST_CASE("Deleting an entity can restore its subtree")
{
    Arc::Editor::EditorServices services;
    const auto parent = services.editScene().createEntity("Parent");
    const auto child = services.editScene().createEntity("Child");
    REQUIRE(services.editScene().setParent(child, parent));
    REQUIRE(services.selectEntity(parent));

    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::DeleteEntityCommand>(parent)));
    CHECK_FALSE(services.editScene().isAlive(parent));
    CHECK_FALSE(services.selectedEntity().has_value());

    std::size_t observedEntities = 0;
    const auto listener = services.onSelectionChanged([&](auto selected) {
        if (selected == parent) observedEntities = services.editScene().borrowEntities().size();
    });
    REQUIRE(services.undo());
    services.removeListener(listener);
    CHECK(observedEntities == 2); // The ordering batch must end before host notifications.
    CHECK(services.editScene().isAlive(parent));
    CHECK(services.editScene().isAlive(child));
    CHECK(services.selectedEntity() == parent);
}

TEST_CASE("Undoing entity deletion preserves unrelated scene edits")
{
    Arc::Editor::EditorServices services;
    const auto deleted = services.editScene().createEntity("Deleted");
    const auto child = services.editScene().createEntity("Child");
    const auto unrelated = services.editScene().createEntity("Unrelated");
    REQUIRE(services.editScene().setParent(child, deleted));

    REQUIRE(services.executeCommand(
        std::make_unique<Arc::Editor::DeleteEntityCommand>(deleted)));
    services.editScene().setEntityName(unrelated, "Changed outside history");

    REQUIRE(services.undo());
    CHECK(services.editScene().isAlive(deleted));
    CHECK(services.editScene().isAlive(child));
    CHECK(services.editScene().entityName(unrelated) == "Changed outside history");
}

TEST_CASE("Inspector canonical fields consume runtime registration and preserve undo", "[registry][editor]")
{
    using namespace Arc;
    Editor::EditorServices services;auto& scene=services.editScene();auto e=scene.createEntity();
    const auto* runtime=Scene::ComponentRegistry::builtin("Transform");
    const auto* editor=Editor::ReflectionRegistry::findComponent("Transform");
    REQUIRE(runtime);REQUIRE(editor);
    for(const auto& field:runtime->fields) {
        const auto* property=editor->findProperty(field.id);REQUIRE(property);
        CHECK(property->type==field.type);
        CHECK(property->read(editor->read(scene,e))==field.read(runtime->read(scene,e)));
    }
    REQUIRE(services.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(e,"Transform","translation3D",glm::vec3(1,2,3))));
    REQUIRE(services.undo());CHECK(scene.getComponent<Scene::TransformComponent>(e).translation==glm::vec3(0));
    REQUIRE(services.redo());CHECK(scene.getComponent<Scene::TransformComponent>(e).translation==glm::vec3(1,2,3));
}
