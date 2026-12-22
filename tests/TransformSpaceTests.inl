#include <Arc/Animation/JointTransformSpace.h>
#include <Arc/Editor/TransformSpaceCommand.h>

TEST_CASE("World Transform uses the parent's full frame and saves the converted local fields", "[transform-space]")
{
    using namespace Arc;
    Editor::EditorServices services;
    auto& scene = services.editScene();
    const auto parent = scene.createEntity("Parent");
    const auto child = scene.createEntity("Child");
    auto& p = scene.getComponent<Scene::TransformComponent>(parent);
    p.scale = glm::vec3(10);
    REQUIRE(scene.setParent(child, parent));
    auto& local = scene.getComponent<Scene::TransformComponent>(child);
    local.translation.x = 1;
    local.scale = glm::vec3(2, 3, 4);
    REQUIRE(Editor::inspectEntityTransform(scene, child, Scene::TransformSpace::World).fields.position);
    CHECK(Editor::inspectEntityTransform(scene, child, Scene::TransformSpace::World).fields.position->x == 10);
    for (int i = 0; i < 12; ++i)
    {
        CHECK(Editor::inspectEntityTransform(scene, child, Scene::TransformSpace::Local).fields.position->x == 1);
        CHECK(Editor::inspectEntityTransform(scene, child, Scene::TransformSpace::World).fields.position->x == 10);
    }
    CHECK_FALSE(services.undo());
    const auto original = local;
    const auto edit = [&](Scene::TransformFieldsEdit fields) {
        return services.executeCommand(std::make_unique<Editor::TransformSpaceCommand>(services,
            std::vector{Editor::EntityTransformSpaceEdit{child, Scene::TransformSpace::World, fields}}));
    };
    REQUIRE(edit({.position = glm::vec3(1, 0, 0)}));
    CHECK(std::abs(local.translation.x - .1F) < 1e-6F);
    CHECK(local.rotation == original.rotation);
    CHECK(local.scale == original.scale);
    const auto rotated = glm::angleAxis(.7F, glm::vec3(0, 0, 1));
    REQUIRE(edit({.rotation = rotated, .scale = glm::vec3(20, 30, 40)}));
    CHECK(glm::length(glm::vec3(scene.worldTransform(child)[3]) - glm::vec3(1, 0, 0)) < 1e-5F);
    CHECK(std::abs(glm::dot(local.rotation, rotated)) > .99999F);
    const auto saved = Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));
    REQUIRE(saved);
    CHECK(glm::length(glm::vec3(saved.scene->worldTransform(child)[3]) - glm::vec3(1, 0, 0)) < 1e-5F);
}

TEST_CASE("World position stays editable through shear but rotation and scale cannot write an approximation", "[transform-space]")
{
    using namespace Arc::Scene;
    const auto parent = glm::translate(glm::mat4(1), glm::vec3(5, 2, 0))
        * glm::rotate(glm::mat4(1), .8F, glm::vec3(0, 0, 1))
        * glm::scale(glm::mat4(1), glm::vec3(2, 1, -3));
    TransformComponent child;
    child.rotation = glm::angleAxis(.6F, glm::vec3(0, 0, 1));
    child.scale = glm::vec3(3, 4, 5);
    const auto read = inspectTransformFields(child, parent);
    REQUIRE(read.fields.position);
    REQUIRE(read.fields.scale);
    CHECK_FALSE(read.fields.rotation);
    CHECK(read.positionEditError == TransformSpaceError::None);
    CHECK(read.basisEditError == TransformSpaceError::Shear);
    TransformSpaceError error;
    const auto moved = solveTransformFields(child, parent, {.position = glm::vec3(7, 5, 3)}, error);
    REQUIRE(moved);
    CHECK(moved->rotation == child.rotation);
    CHECK(moved->scale == child.scale);
    CHECK(glm::length(glm::vec3(parent * glm::vec4(moved->translation, 1)) - glm::vec3(7, 5, 3)) < 1e-5F);
    CHECK_FALSE(solveTransformFields(child, parent, {.scale = glm::vec3(1)}, error));
    CHECK(error == TransformSpaceError::Shear);
    child.rotation = glm::quat(1, 0, 0, 0);
    CHECK(inspectTransformFields(child, parent).basisEditError == TransformSpaceError::None);
    const auto flattened = solveTransformFields(child, parent, {.scale = glm::vec3(-6, 0, 15)}, error);
    REQUIRE(flattened);
    CHECK(flattened->rotation == child.rotation);
    CHECK(glm::length(flattened->scale - glm::vec3(3, 0, 5)) < 1e-6F);
    const auto flatRead = inspectTransformFields(*flattened, parent);
    CHECK(flatRead.positionEditError == TransformSpaceError::None);
    CHECK(flatRead.basisEditError == TransformSpaceError::DegenerateBasis);
    CHECK_FALSE(solveTransformFields(child, parent, {.rotation = glm::angleAxis(.4F, glm::vec3(0, 0, 1))}, error));
    CHECK(error == TransformSpaceError::Shear);
    const auto tinyParent = glm::scale(glm::mat4(1), glm::vec3(1e-8F));
    const auto tinyEdit = solveTransformFields(child, tinyParent, {.position = glm::vec3(1, 0, 0)}, error);
    REQUIRE(tinyEdit);
    CHECK(std::abs(tinyEdit->translation.x / 1e8F - 1) < 1e-6F);
}

TEST_CASE("Parent and child World edits solve against the planned hierarchy and undo as one batch", "[transform-space]")
{
    using namespace Arc;
    Editor::EditorServices services;
    auto& scene = services.editScene();
    const auto parent = scene.createEntity("Parent");
    const auto middle = scene.createEntity("Middle");
    const auto child = scene.createEntity("Child");
    REQUIRE(scene.setParent(middle,parent));
    REQUIRE(scene.setParent(child,middle));
    scene.getComponent<Scene::TransformComponent>(middle).translation.x = 2;
    const auto error = std::make_shared<Editor::TransformSpaceFailure>();
    const auto edit = [&](glm::vec3 parentScale) {
        return services.executeCommand(std::make_unique<Editor::TransformSpaceCommand>(services,
            std::vector{Editor::EntityTransformSpaceEdit{child, Scene::TransformSpace::World, {.position = glm::vec3(19, 0, 0)}},
                        Editor::EntityTransformSpaceEdit{parent, Scene::TransformSpace::Local, {.position = glm::vec3(10, 0, 0), .scale = parentScale}}},
            error));
    };
    CHECK_FALSE(edit(glm::vec3(0,1,1)));
    CHECK(error->error == Scene::TransformSpaceError::SingularParent);
    CHECK(error->entity == child);
    CHECK(scene.getComponent<Scene::TransformComponent>(parent).translation.x == 0);
    CHECK_FALSE(services.undo());
    REQUIRE(edit(glm::vec3(3)));
    CHECK(scene.getComponent<Scene::TransformComponent>(child).translation.x == 1);
    CHECK(scene.worldTransform(child)[3].x == 19);
    REQUIRE(services.undo());
    CHECK(scene.worldTransform(child)[3].x == 2);
    REQUIRE(services.redo());
    CHECK(scene.worldTransform(child)[3].x == 19);
}

TEST_CASE("Joint Local Model World edits use the character frame and independent preview history", "[transform-space]")
{
    using namespace Arc;
    const Animation::Skeleton skeleton{Core::Uuid::generate(),
        {{"Root", -1, {{0,0,0}, {1,0,0,0}, {2,2,2}}},
         {"Helper", 0, {{1,0,0}, {1,0,0,0}, {1,1,1}}},
         {"Arm", 1, {{1,0,0}, {1,0,0,0}, {.003745507F, .003745507F, .003745507F}}}},
        {2}, {glm::mat4(1)}};
    const auto reference = Animation::referencePose(skeleton);
    Animation::JointPoseHistory first(reference), second(reference);
    const auto firstWorld = glm::translate(glm::mat4(1), glm::vec3(10, 0, 0))
        * glm::scale(glm::mat4(1), glm::vec3(10));
    const auto secondWorld = glm::translate(glm::mat4(1), glm::vec3(-10, 0, 0));
    using Space = Animation::JointTransformSpace;
    CHECK(Animation::inspectJointTransform(skeleton, first.pose(), 2, Space::Local).fields.position->x == 1);
    CHECK(Animation::inspectJointTransform(skeleton, first.pose(), 2, Space::Model).fields.position->x == 4);
    CHECK(Animation::inspectJointTransform(skeleton, first.pose(), 2, Space::World, firstWorld).fields.position->x == 50);
    CHECK(Animation::inspectJointTransform(skeleton, first.pose(), 2, Space::World).positionEditError
        == Scene::TransformSpaceError::MissingInstance);
    Scene::TransformSpaceError error;
    REQUIRE(first.edit(skeleton, 2, Space::World, firstWorld, {.position = glm::vec3(51, 0, 0)}, error));
    CHECK(std::abs(first.pose().local[2].translation.x - 1.05F) < 1e-6F);
    CHECK(first.pose().local[2].scale == reference.local[2].scale);
    CHECK(second.pose().local[2].translation.x == 1);
    CHECK(Animation::inspectJointTransform(skeleton, second.pose(), 2, Space::World, secondWorld).fields.position->x == -6);
    CHECK_FALSE(first.edit(skeleton, 2, Space::Local, {}, {.scale = glm::vec3(0)}, error));
    REQUIRE(first.undo(skeleton));
    CHECK(first.pose().local[2].translation.x == 1);
    REQUIRE(first.redo(skeleton));
    CHECK(std::abs(first.pose().local[2].translation.x - 1.05F) < 1e-6F);
    const std::array batch{
        Animation::JointTransformSpaceEdit{2, Space::World, {.position = glm::vec3(85, 0, 0)}},
        Animation::JointTransformSpaceEdit{0, Space::Local, {.scale = glm::vec3(5)}}};
    REQUIRE(first.editBatch(skeleton, batch, firstWorld, error));
    CHECK(std::abs(first.pose().local[2].translation.x - .5F) < 1e-6F);
    REQUIRE(first.undo(skeleton));
    CHECK(std::abs(first.pose().local[2].translation.x - 1.05F) < 1e-6F);
    CHECK(first.pose().local[0].scale == glm::vec3(2));
    auto changed = skeleton;
    changed.nodes[1].rest.translation.x += 1;
    CHECK_FALSE(first.undo(changed));
    CHECK(Animation::inspectJointTransform(changed, first.pose(), 2, Space::Local).positionEditError
        == Scene::TransformSpaceError::StalePose);
}
