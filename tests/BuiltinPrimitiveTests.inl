#include <Arc/Assets/BuiltinPrimitives.h>
#include <Arc/Editor/BuiltinPrimitiveCommand.h>

TEST_CASE("Built-in primitives provide stable complete outward geometry without project assets", "[imp14][model]")
{
    using namespace Arc;
    const auto& model = Assets::builtinPrimitiveModel();
    REQUIRE(model.meshes.size() == 5);
    REQUIRE(model.materials.size() == 1);
    CHECK(model.materials[0].baseColor == glm::vec4(1));
    CHECK_FALSE(model.materials[0].image.isValid());
    Assets::AssetRegistry registry;
    for (unsigned i = 0; i < 5; ++i) {
        const auto kind = static_cast<Assets::BuiltinPrimitive>(i);
        const auto id = Assets::builtinPrimitiveId(kind);
        REQUIRE(id == *Core::Uuid::parse("a14b0000-0000-4000-8000-00000000000" + std::to_string(i + 1)));
        REQUIRE(registry.isValidReference(id, Assets::AssetType::Mesh));
        CHECK_FALSE(registry.isValidReference(id, Assets::AssetType::Texture));
        CHECK_FALSE(registry.registerAsset(id, Assets::AssetType::Mesh, "Override.mesh"));
        const auto* mesh = Assets::builtinPrimitiveMesh(id);
        REQUIRE(mesh);
        REQUIRE(mesh->indices.size() % 3 == 0);
        REQUIRE_FALSE(mesh->indices.empty());
        CHECK(mesh->submeshes.size() == 1);
        const glm::vec3 expectedMinimum(-.5F, i == 4 ? 0.F : i == 3 ? -1.F : -.5F, -.5F);
        const glm::vec3 expectedMaximum(.5F, i == 4 ? 0.F : i == 3 ? 1.F : .5F, .5F);
        CHECK(glm::length(mesh->bounds.minimum - expectedMinimum) < 1e-5F);
        CHECK(glm::length(mesh->bounds.maximum - expectedMaximum) < 1e-5F);
        for (const auto& v : mesh->vertices) {
            REQUIRE(std::abs(glm::length(v.normal) - 1.F) < 1e-5F);
            REQUIRE(glm::all(glm::greaterThanEqual(v.uv0, glm::vec2(0))));
            REQUIRE(glm::all(glm::lessThanEqual(v.uv0, glm::vec2(1))));
            REQUIRE(glm::all(glm::greaterThanEqual(v.position, mesh->bounds.minimum)));
            REQUIRE(glm::all(glm::lessThanEqual(v.position, mesh->bounds.maximum)));
        }
        for (std::size_t j = 0; j < mesh->indices.size(); j += 3) {
            REQUIRE(mesh->indices[j + 2] < mesh->vertices.size());
            const auto& a = mesh->vertices.at(mesh->indices[j]);
            const auto& b = mesh->vertices.at(mesh->indices[j + 1]);
            const auto& c = mesh->vertices.at(mesh->indices[j + 2]);
            REQUIRE(glm::dot(glm::cross(b.position-a.position, c.position-a.position), a.normal+b.normal+c.normal) > 0.F);
        }
    }
    CHECK(registry.isValidReference(Assets::builtinPrimitiveMaterialId(), Assets::AssetType::Material));
    CHECK(registry.records().empty());
    CHECK_FALSE(Assets::builtinPrimitiveMesh(Core::Uuid::generate()));
    CHECK_FALSE(Assets::builtinPrimitiveId(static_cast<Assets::BuiltinPrimitive>(-1)).isValid());
    const auto root = std::filesystem::temp_directory_path() / ("arc-imp14-" + Core::Uuid::generate().toString());
    std::filesystem::create_directories(root);
    const auto path = root / "procedural-cache.json";
    { std::ofstream file(path); file << Assets::serializeModel(model); }
    std::string error;
    const auto loaded = Assets::loadModel(path, error);
    INFO(error);
    REQUIRE(loaded);
    CHECK(loaded->meshes.size() == 5);
}

TEST_CASE("Built-in primitive creation saves and reopens with single-step stable Undo Redo", "[imp14][editor][model]")
{
    using namespace Arc;
    for (unsigned i = 0; i < 5; ++i) {
        Editor::EditorServices services;
        const auto parent = services.editScene().createEntity("Parent");
        auto command = std::make_unique<Editor::CreateBuiltinPrimitiveCommand>(static_cast<Assets::BuiltinPrimitive>(i), parent);
        const auto* observed = command.get();
        REQUIRE(services.executeCommand(std::move(command)));
        const auto entity = *observed->createdEntity();
        const auto check = [&](const Scene::Scene& scene) {
            REQUIRE(scene.isAlive(entity));
            CHECK(scene.getComponent<Scene::TransformComponent>(entity).parent == parent.id);
            const auto& mesh = scene.getComponent<Scene::MeshRendererComponent>(entity);
            CHECK(mesh.meshAsset == Assets::builtinPrimitiveId(static_cast<Assets::BuiltinPrimitive>(i)));
            REQUIRE(mesh.materials.size() == 1);
            CHECK(mesh.materials[0] == Assets::builtinPrimitiveMaterialId());
        };
        check(services.editScene());
        auto reopened = Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(services.editScene()));
        REQUIRE(reopened);
        check(*reopened.scene);
        REQUIRE(services.undo());
        CHECK(services.editScene().entityCount() == 1);
        CHECK_FALSE(services.editScene().isAlive(entity));
        REQUIRE(services.redo());
        check(services.editScene());
    }
    Editor::EditorServices services;
    CHECK_FALSE(services.executeCommand(std::make_unique<Editor::CreateBuiltinPrimitiveCommand>(static_cast<Assets::BuiltinPrimitive>(-1))));
    CHECK(services.editScene().entityCount() == 0);
}
