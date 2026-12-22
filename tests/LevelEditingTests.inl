#include <Arc/Editor/LevelEditing.h>
#include <chrono>

TEST_CASE("B1 repeated X45 rotation applies every step across complete turns", "[level-edit][rotation-repeat][editor]")
{
    using namespace Arc;
    for(bool local:{false,true})for(const auto size:{glm::vec3(1),glm::vec3(2,3,4),glm::vec3(-2,3,4),glm::vec3(10),glm::vec3(20),glm::vec3(100),glm::vec3(1000)}) {
        Editor::EditorServices services;auto entity=services.editScene().createEntity("Rotation probe");
        services.editScene().addComponent<Scene::SpriteComponent>(entity);
        services.editScene().getComponent<Scene::TransformComponent>(entity).scale=size;
        REQUIRE(services.selectEntity(entity));Editor::LevelTransform op;op.eulerDegrees.x=45;op.local=local;std::string error;
        for(int step=1;step<=32;++step) {
            CAPTURE(local,size.x,size.y,size.z,step,error);
            const auto before=services.editScene().getComponent<Scene::TransformComponent>(entity).rotation;
            const bool applied=Editor::executeLevelEdit(services,"Rotate X45",[&](auto& scene,auto&,auto& reason){return Editor::transformSelection(scene,{entity},op,reason);},error);
            INFO(error);REQUIRE(applied);
            const auto after=services.editScene().getComponent<Scene::TransformComponent>(entity).rotation;
            CHECK(std::abs(glm::dot(before,after))<.99F);
            const auto expected=glm::mat4_cast(glm::angleAxis(glm::radians(45.F*step),glm::vec3(1,0,0)))*glm::scale(glm::mat4(1),size);
            const auto actual=services.editScene().worldTransform(entity);
            float difference=0;for(int c=0;c<4;++c)for(int r=0;r<4;++r)difference=std::max(difference,std::abs(expected[c][r]-actual[c][r]));
            CHECK(difference<1e-4F*std::max(1.F,glm::length(size)));
        }
    }
}

TEST_CASE("B1 selection preserves primary deduplicates and validates document lifetime", "[level-edit][editor]")
{
    using namespace Arc;Editor::EditorServices services;auto a=services.editScene().createEntity("A"),b=services.editScene().createEntity("B");
    REQUIRE(services.selectEntities({a,b,a}));CHECK(services.selectedEntities().size()==2);CHECK(services.selectedEntity()==b);
    CHECK_FALSE(services.selectEntities({{Core::Uuid::generate()}}));CHECK(services.selectedEntity()==b);
    REQUIRE(services.editScene().destroyEntity(b));services.validateSelection();CHECK(services.selectedEntity()==a);
    REQUIRE(services.newScene());CHECK(services.selectedEntities().empty());
}

TEST_CASE("B1 duplicates complete forests and remaps cross-root script references atomically", "[level-edit][editor]")
{
    using namespace Arc;Editor::EditorServices services;auto& s=services.editScene();
    auto a=s.createEntity("A"),b=s.createEntity("B"),child=s.createEntity("Child"),external=s.createEntity("External");
    REQUIRE(s.setParent(child,a));s.addComponent<Scene::SpriteComponent>(child).tint={.2,.3,.4,1};
    s.addComponent<Scene::MeshRendererComponent>(a).enabled=false;
    auto& parameters=s.addComponent<Scene::ScriptComponent>(a).parameters;parameters["internal"]=Scene::EntityReference{b.id};parameters["external"]=Scene::EntityReference{external.id};
    REQUIRE(services.selectEntities({a,child,b}));const auto before=Scene::SceneSerializer::serialize(s);std::string error;
    REQUIRE(Editor::executeLevelEdit(services,"Duplicate",[&](auto& scene,auto& selected,auto& e){selected.clear();return Editor::duplicateSelection(scene,{a,child,b},2,{2,0,0},selected,e);},error));
    REQUIRE(services.selectedEntities().size()==4);CHECK(s.entityCount()==10);CHECK(services.commandHistory().undoCount()==1);
    const auto roots=services.selectedEntities();CHECK(s.hasComponent<Scene::MeshRendererComponent>(roots[0]));
    const auto& copied=s.getComponent<Scene::ScriptComponent>(roots[0]).parameters;
    CHECK(std::get<Scene::EntityReference>(copied.at("internal")).id==roots[1].id);
    CHECK(std::get<Scene::EntityReference>(copied.at("external")).id==external.id);
    const auto after=Scene::SceneSerializer::serialize(s);REQUIRE(services.undo());CHECK(Scene::SceneSerializer::serialize(s)==before);
    CHECK(services.selectedEntities()==std::vector<Scene::Entity>{a,child,b});REQUIRE(services.redo());CHECK(Scene::SceneSerializer::serialize(s)==after);CHECK(services.selectedEntities()==roots);
}

TEST_CASE("B1 parent child transforms filter roots snap lock axes and preserve signed scale", "[level-edit][editor]")
{
    using namespace Arc;Editor::EditorServices services;auto& s=services.editScene();auto a=s.createEntity(),child=s.createEntity();
    REQUIRE(s.setParent(child,a));s.getComponent<Scene::TransformComponent>(a).scale={-1,1,1};
    s.getComponent<Scene::TransformComponent>(child).translation={1,0,0};
    REQUIRE(services.selectEntities({a,child}));Editor::LevelTransform op;op.translation={1.3,5,0};op.grid=1;op.axes.y=false;std::string error;
    REQUIRE(Editor::executeLevelEdit(services,"Move",[&](auto& scene,auto&,auto& e){return Editor::transformSelection(scene,{a,child},op,e);},error));
    CHECK(s.getComponent<Scene::TransformComponent>(a).translation==glm::vec3(1,0,0));
    CHECK(s.getComponent<Scene::TransformComponent>(child).translation==glm::vec3(1,0,0));
    CHECK(glm::length(glm::vec3(s.worldTransform(child)[3])-glm::vec3(0,0,0))<1e-5F);
    CHECK(s.getComponent<Scene::TransformComponent>(a).scale.x==-1);
    REQUIRE(services.undo());op.scale={0,1,1};CHECK_FALSE(Editor::executeLevelEdit(services,"Invalid",[&](auto& scene,auto&,auto& e){return Editor::transformSelection(scene,{a},op,e);},error));
    auto& parent=s.getComponent<Scene::TransformComponent>(a);parent.scale={2,1,1};parent.rotation=glm::angleAxis(glm::radians(45.F),glm::vec3(0,0,1));
    const auto before=Scene::SceneSerializer::serialize(s);op={};op.eulerDegrees.z=45;
    CHECK_FALSE(Editor::executeLevelEdit(services,"Reject shear",[&](auto& scene,auto&,auto& e){return Editor::transformSelection(scene,{child},op,e);},error));
    CHECK(Scene::SceneSerializer::serialize(s)==before);
    parent.scale={1000000,1,1};parent.rotation={1,0,0,0};op.eulerDegrees.z=1;
    const auto anisotropicBefore=Scene::SceneSerializer::serialize(s);
    CHECK_FALSE(Editor::executeLevelEdit(services,"Reject anisotropic shear",[&](auto& scene,auto&,auto& e){return Editor::transformSelection(scene,{child},op,e);},error));
    CHECK(Scene::SceneSerializer::serialize(s)==anisotropicBefore);
}

TEST_CASE("B1 shared and individual pivots local axes alignment and distribution", "[level-edit][editor]")
{
    using namespace Arc;Scene::Scene s;auto a=s.createEntity(),b=s.createEntity(),c=s.createEntity();
    s.getComponent<Scene::TransformComponent>(b).translation={2,2,0};s.getComponent<Scene::TransformComponent>(c).translation={8,4,0};std::string error;
    REQUIRE(Editor::arrangeSelection(s,{a,b,c},0,true,error));CHECK(s.getComponent<Scene::TransformComponent>(b).translation.x==4);
    REQUIRE(Editor::arrangeSelection(s,{a,b,c},1,false,error));CHECK(s.getComponent<Scene::TransformComponent>(a).translation.y==4);
    Editor::LevelTransform op;op.scale={2,2,2};op.individual=true;
    REQUIRE(Editor::transformSelection(s,{a,b},op,error));CHECK(s.getComponent<Scene::TransformComponent>(b).translation.x==4);
    op.individual=false;REQUIRE(Editor::transformSelection(s,{a,b},op,error));CHECK(s.getComponent<Scene::TransformComponent>(a).translation.x==-2);
    auto& t=s.getComponent<Scene::TransformComponent>(c);t.rotation=glm::angleAxis(glm::radians(90.F),glm::vec3(0,0,1));
    op={};op.local=true;op.translation={1,0,0};REQUIRE(Editor::transformSelection(s,{c},op,error));CHECK(std::abs(s.getComponent<Scene::TransformComponent>(c).translation.y-5)<1e-4F);
    Scene::Scene hierarchy;auto parent=hierarchy.createEntity(),child=hierarchy.createEntity();REQUIRE(hierarchy.setParent(child,parent));
    hierarchy.getComponent<Scene::TransformComponent>(child).rotation=glm::angleAxis(glm::radians(90.F),glm::vec3(0,0,1));
    REQUIRE(Editor::transformSelection(hierarchy,{parent,child},op,error));
    CHECK(glm::length(hierarchy.getComponent<Scene::TransformComponent>(parent).translation-glm::vec3(0,1,0))<1e-4F);
}

TEST_CASE("B1 collection Prefab preserves separate physical roots and persists forest semantics", "[level-edit][editor]")
{
    using namespace Arc;Editor::EditorServices services;auto& s=services.editScene();auto a=s.createEntity("Platform"),b=s.createEntity("Wall");
    s.addComponent<Scene::RigidBody2DComponent>(a);s.addComponent<Scene::BoxCollider2DComponent>(a);
    s.addComponent<Scene::RigidBody3DComponent>(b);s.addComponent<Scene::Collider3DComponent>(b);
    s.getComponent<Scene::TransformComponent>(b).translation={3,0,0};std::string error;
    auto prefab=Editor::selectionPrefab(s,{a,b},error);INFO(error);REQUIRE(prefab);REQUIRE(prefab->collection);
    auto loaded=Scene::PrefabSerializer::deserialize(Scene::PrefabSerializer::serialize(*prefab),error);REQUIRE(loaded);CHECK(loaded->collection);
    REQUIRE(services.executeCommand(std::make_unique<Editor::InstantiatePrefabCommand>(*loaded,glm::vec3(10,0,0))));CHECK(s.entityCount()==5);
    for(auto e:services.selectedEntities())CHECK_FALSE(s.getComponent<Scene::TransformComponent>(e).parent);
    const auto after=Scene::SceneSerializer::serialize(s);REQUIRE(services.undo());CHECK(s.entityCount()==2);REQUIRE(services.redo());CHECK(Scene::SceneSerializer::serialize(s)==after);
}

TEST_CASE("B2 brush resamples continuous distance excludes duplicates and repeats seeded layouts", "[level-edit][editor]")
{
    using namespace Arc;Editor::BrushSettings brush;brush.spacing=1;brush.rotationMin=-20;brush.rotationMax=20;brush.scaleMin=.8F;brush.scaleMax=1.2F;brush.weights={1,3};brush.seed=42;
    std::string error;const auto sparse=Editor::sampleBrush({{0,0,0},{4,0,0}},brush,2,error);REQUIRE(error.empty());REQUIRE(sparse.size()==5);
    const auto dense=Editor::sampleBrush({{0,0,0},{.5,0,0},{1,0,0},{2,0,0},{4,0,0}},brush,2,error);REQUIRE(dense.size()==sparse.size());
    for(std::size_t i=0;i<sparse.size();++i){CHECK(dense[i].position==sparse[i].position);CHECK(dense[i].prefab==sparse[i].prefab);CHECK(dense[i].eulerDegrees==sparse[i].eulerDegrees);CHECK(dense[i].scale==sparse[i].scale);}
    CHECK(Editor::sampleBrush({{0,0,0},{4,0,0},{0,0,0}},brush,2,error).size()==5);
    CHECK(Editor::sampleBrush({{0,0,0},{200,0,0}},brush,2,error).empty());CHECK_FALSE(error.empty());
    brush.weights={-1,1};CHECK(Editor::sampleBrush({{0,0,0}},brush,2,error).empty());
}

TEST_CASE("B2 nearly straight pointer jitter does not discard regularly sampled placements", "[level-edit][brush-spacing][editor]")
{
    using namespace Arc;Editor::BrushSettings settings;settings.spacing=1;
    std::vector<glm::vec3> path{{0,0,0}};
    for(int i=1;i<=50;++i)path.push_back({i*.2F,i%2?.01F:-.01F,0});
    std::string error;const auto placements=Editor::sampleBrush(path,settings,1,error);
    REQUIRE(error.empty());REQUIRE(placements.size()==11);
    for(std::size_t i=1;i<placements.size();++i){
        const auto distance=glm::distance(placements[i-1].position,placements[i].position);
        CHECK(distance>.98F);CHECK(distance<1.01F);
    }
}

TEST_CASE("B2 brush keeps arc length samples through corners and excludes repeated locations", "[level-edit][brush-spacing][editor]")
{
    using namespace Arc;Editor::BrushSettings settings;settings.spacing=1;
    std::string error;const auto placements=Editor::sampleBrush({{0,0,0},{.6F,0,0},{.6F,2,0}},settings,1,error);
    REQUIRE(error.empty());REQUIRE(placements.size()==3);
    CHECK(glm::distance(placements[1].position,glm::vec3(.6F,.4F,0))<1e-5F);
    CHECK(glm::distance(placements[2].position,glm::vec3(.6F,1.4F,0))<1e-5F);
    const auto retraced=Editor::sampleBrush({{0,0,0},{4,0,0},{0,0,0}},settings,1,error);
    REQUIRE(error.empty());CHECK(retraced.size()==5);
    const auto offGridRetrace=Editor::sampleBrush({{0,0,0},{4.3F,0,0},{0,0,0}},settings,1,error);
    REQUIRE(error.empty());CHECK(offGridRetrace.size()==5);
}

TEST_CASE("B1 collection documents and placed scenes save and reopen with physical roots intact", "[level-edit][editor]")
{
    using namespace Arc;Editor::EditorServices services;auto& scene=services.editScene();auto a=scene.createEntity("A"),b=scene.createEntity("B");
    scene.addComponent<Scene::RigidBody2DComponent>(a);scene.addComponent<Scene::BoxCollider2DComponent>(a);
    scene.getComponent<Scene::TransformComponent>(b).translation={3,4,5};std::string error;
    auto prefab=Editor::selectionPrefab(scene,{a,b},error);REQUIRE(prefab);
    const auto directory=std::filesystem::temp_directory_path()/("arc-level-"+Core::Uuid::generate().toString());std::filesystem::create_directories(directory);
    const auto path=directory/"Collection.arcprefab";REQUIRE(Scene::PrefabSerializer::save(*prefab,path,error));
    REQUIRE(services.openScene(path,&error));CHECK(services.isPrefabCollection());REQUIRE(services.saveScene(&error));
    auto reopened=Scene::PrefabSerializer::load(path,error);REQUIRE(reopened);CHECK(reopened->collection);
    Editor::EditorServices placed;REQUIRE(placed.executeCommand(std::make_unique<Editor::InstantiatePrefabCommand>(*reopened,glm::vec3(10,0,0))));
    const auto before=Scene::SceneSerializer::serialize(placed.editScene());REQUIRE(placed.saveSceneAs(directory/"Level.arcscene",&error));
    REQUIRE(placed.newScene());REQUIRE(placed.openScene(directory/"Level.arcscene",&error));CHECK(Scene::SceneSerializer::serialize(placed.editScene())==before);
    for(auto e:placed.editScene().entities())CHECK_FALSE(placed.editScene().getComponent<Scene::TransformComponent>(e).parent);
}

TEST_CASE("B2 placement and target erasure are atomic stable undo operations and preserve physics", "[level-edit][editor]")
{
    using namespace Arc;Scene::Scene source;auto root=source.createEntity("Stone");source.addComponent<Scene::SpriteComponent>(root);
    source.addComponent<Scene::RigidBody2DComponent>(root);source.addComponent<Scene::BoxCollider2DComponent>(root);std::string error;
    auto prefab=Scene::Prefab::capture(source,root,error);REQUIRE(prefab);Editor::EditorServices services;auto unrelated=services.editScene().createEntity("Do not erase");
    Editor::BrushSettings brush;auto placements=Editor::sampleBrush({{0,0,0},{4,0,0}},brush,1,error);const auto before=Scene::SceneSerializer::serialize(services.editScene());
    REQUIRE(Editor::executeLevelEdit(services,"Paint",[&](auto& scene,auto& selection,auto& reason){selection.clear();return Editor::placePrefabs(scene,{*prefab},placements,selection,reason);},error));
    const auto roots=services.selectedEntities();REQUIRE(roots.size()==5);const auto after=Scene::SceneSerializer::serialize(services.editScene());
    for(auto e:roots){CHECK(services.editScene().hasComponent<Scene::BoxCollider2DComponent>(e));CHECK_FALSE(services.editScene().getComponent<Scene::TransformComponent>(e).parent);}
    REQUIRE(services.undo());CHECK(Scene::SceneSerializer::serialize(services.editScene())==before);REQUIRE(services.redo());CHECK(Scene::SceneSerializer::serialize(services.editScene())==after);
    REQUIRE(Editor::executeLevelEdit(services,"Erase",[&](auto& scene,auto& selection,auto& reason){selection.clear();return Editor::eraseTargets(scene,{roots.front()},reason);},error));
    CHECK(services.editScene().isAlive(unrelated));CHECK(services.editScene().entityCount()==5);REQUIRE(services.undo());CHECK(Scene::SceneSerializer::serialize(services.editScene())==after);
}

TEST_CASE("B2 invalid batches and structural borrows do not modify scene history or dirty", "[level-edit][editor]")
{
    using namespace Arc;Editor::EditorServices services;auto e=services.editScene().createEntity();REQUIRE(services.selectEntity(e));std::string error;
    const auto before=Scene::SceneSerializer::serialize(services.editScene());
    const auto edit=[&](auto& scene,auto& selection,auto& reason){selection.clear();return Editor::duplicateSelection(scene,{e},2,{1,0,0},selection,reason);};
    {const auto borrow=services.editScene().borrowEntities();CHECK_FALSE(Editor::executeLevelEdit(services,"Borrowed",edit,error));CHECK(borrow.size()==1);}
    CHECK_FALSE(services.isDirty());CHECK(services.commandHistory().undoCount()==0);CHECK(Scene::SceneSerializer::serialize(services.editScene())==before);
    CHECK_FALSE(Editor::executeLevelEdit(services,"Bad batch",[&](auto& scene,auto& selected,auto& reason){selected.clear();return Editor::duplicateSelection(scene,{e},129,{1,0,0},selected,reason);},error));
    CHECK(Scene::SceneSerializer::serialize(services.editScene())==before);
}

TEST_CASE("B2 bounded stroke stages 128 placements with one notification and history item", "[level-edit][editor]")
{
    using namespace Arc;Scene::Scene source;auto e=source.createEntity();source.addComponent<Scene::SpriteComponent>(e);std::string error;
    auto prefab=Scene::Prefab::capture(source,e,error);REQUIRE(prefab);Editor::EditorServices services;int notices=0;
    static_cast<void>(services.onEditSceneChanged([&](const auto&){++notices;}));
    Editor::BrushSettings brush;auto placements=Editor::sampleBrush({{0,0,0},{127,0,0}},brush,1,error);REQUIRE(placements.size()==128);
    const auto start=std::chrono::steady_clock::now();
    REQUIRE(Editor::executeLevelEdit(services,"Large stroke",[&](auto& scene,auto& selected,auto& reason){return Editor::placePrefabs(scene,{*prefab},placements,selected,reason);},error));
    const auto milliseconds=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
    INFO("128 placement commit milliseconds: "<<milliseconds);CHECK(milliseconds<2000);CHECK(notices==1);CHECK(services.commandHistory().undoCount()==1);
    REQUIRE(services.undo());CHECK(services.editScene().entityCount()==0);REQUIRE(services.redo());CHECK(services.editScene().entityCount()==128);
}
