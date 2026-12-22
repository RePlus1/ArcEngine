#include <Arc/Editor/Collider3DProperties.h>

TEST_CASE("Collider property applicability matches registered geometry fields", "[collider-properties]")
{
    using namespace Arc;const auto* descriptor=Editor::ReflectionRegistry::findComponent("Collider3D");REQUIRE(descriptor);
    const std::vector<std::vector<std::string_view>> active{{"size"},{"radius"},{"radius","halfHeight"},{"points"},{"mesh"}};
    const std::vector<std::string_view> geometry{"size","radius","halfHeight","points","mesh"};
    for(int shape=0;shape<5;++shape) {
        Scene::Collider3DComponent c;c.shape=shape;
        for(auto id:geometry){REQUIRE(descriptor->findProperty(id));CHECK(Editor::collider3DPropertyApplies(c,id)==(std::ranges::find(active[shape],id)!=active[shape].end()));}
        for(const auto& field:descriptor->properties)if(std::ranges::find(geometry,field.id)==geometry.end())CHECK(Editor::collider3DPropertyApplies(c,field.id));
        CHECK_FALSE(Editor::collider3DGeometryHint(c).empty());
    }
    Scene::Collider3DComponent generatedBox;generatedBox.shape=3;
    CHECK_FALSE(Editor::collider3DPropertyApplies(generatedBox,"size"));CHECK(Editor::collider3DPropertyApplies(generatedBox,"points"));
    CHECK(Editor::collider3DGeometryHint(generatedBox).find("points")!=std::string_view::npos);
}

TEST_CASE("Dormant collider fields survive shape commands and persistence", "[collider-properties]")
{
    using namespace Arc;Editor::EditorServices editor;auto& scene=editor.editScene();const auto entity=scene.createEntity("Latent geometry");
    auto& c=scene.addComponent<Scene::Collider3DComponent>(entity);c.size={3,4,5};c.radius=2;c.halfHeight=3;
    for(int i=0;i<8;++i)c.points.push_back({i&1?1.0F:-1.0F,i&2?1.0F:-1.0F,i&4?1.0F:-1.0F});
    const auto before=Scene::SceneSerializer::serialize(scene);
    REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(entity,"Collider3D","shape",3)));
    CHECK_FALSE(Editor::collider3DPropertyApplies(scene.getComponent<Scene::Collider3DComponent>(entity),"size"));
    auto loaded=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));REQUIRE(loaded);
    CHECK(loaded.scene->getComponent<Scene::Collider3DComponent>(entity).size==glm::vec3(3,4,5));
    CHECK(loaded.scene->getComponent<Scene::Collider3DComponent>(entity).radius==2);
    REQUIRE(editor.undo());CHECK(Scene::SceneSerializer::serialize(scene)==before);REQUIRE(editor.redo());
    REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(entity,"Collider3D","shape",0)));
    CHECK(Editor::collider3DPropertyApplies(scene.getComponent<Scene::Collider3DComponent>(entity),"size"));
    CHECK(scene.getComponent<Scene::Collider3DComponent>(entity).size==glm::vec3(3,4,5));
}
