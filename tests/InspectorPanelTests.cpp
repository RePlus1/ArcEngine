#include "InspectorPanel.h"
#include "SceneSettingsPage.h"
#include "AssetsPanel.h"
#include <Arc/Project/ProjectContext.h>
#include <Arc/Project/ProjectService.h>
#include <Arc/Scripting/ScriptComponents.h>
#include <QGroupBox>
#include <QPushButton>
#include <QTreeWidget>

#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Editor/SceneCommands.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDialog>
#include <QEventLoop>
#include <QPointer>
#include <QTimer>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QLabel>
#include <QScrollArea>
#include <QScrollBar>
#include <QPushButton>
#include <QSpinBox>
#include <catch2/catch_test_macros.hpp>
#include "EditorLanguageTests.inl"
#include "LogicGraphEditorTests.inl"
#include "Stage9UiBindingTests.inl"
#include "BuiltinPrimitiveUiTests.inl"

TEST_CASE("B1 Inspector shows common Mixed fields and applies one atomic batch", "[level-edit][editor]")
{
    using namespace Arc;int argc=1;char name[]="MixedInspector";char* argv[]={name,nullptr};QApplication app(argc,argv);
    Editor::EditorServices services;Assets::AssetRegistry assets;
    const auto a=services.editScene().createEntity("A"),b=services.editScene().createEntity("B");
    services.editScene().addComponent<Scene::SpriteComponent>(a).layer=1;
    services.editScene().addComponent<Scene::SpriteComponent>(b).layer=3;
    REQUIRE(services.selectEntities({a,b}));InspectorPanel panel(services,assets,std::filesystem::path(ARC_TEST_SOURCE_DIR));
    bool mixed=false;for(auto* label:panel.findChildren<QLabel*>())mixed|=label->text().contains("Layer")&&label->text().contains("(Mixed)");CHECK(mixed);
    auto* layer=panel.findChild<QSpinBox*>("Sprite_layer");REQUIRE(layer);layer->setValue(5);REQUIRE(QMetaObject::invokeMethod(layer,"editingFinished",Qt::DirectConnection));QCoreApplication::processEvents();
    CHECK(services.editScene().getComponent<Scene::SpriteComponent>(a).layer==5);CHECK(services.editScene().getComponent<Scene::SpriteComponent>(b).layer==5);
    CHECK(services.commandHistory().undoCount()==1);REQUIRE(services.undo());
    CHECK(services.editScene().getComponent<Scene::SpriteComponent>(a).layer==1);CHECK(services.editScene().getComponent<Scene::SpriteComponent>(b).layer==3);
}
#include <QPlainTextEdit>
#include <Arc/Physics/ScenePhysics.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <memory>

namespace
{
// Drive the actual nested modal loop through stable object names. Always close
// an unaccepted dialog so assertion failures cannot strand the test process.
template<class Callback>
bool driveColliderSetup(InspectorPanel& panel, int shape, Callback callback)
{
    auto* selector=panel.findChild<QComboBox*>("Collider3D_shape");
    if(!selector)return false;
    bool visited=false;QEventLoop waiting;QTimer driver,watchdog;
    driver.setInterval(1);watchdog.setSingleShot(true);
    QObject::connect(&driver,&QTimer::timeout,&panel,[&] {
        auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if(!dialog || (dialog->objectName()!="ColliderConvexSetupDialog"
            && dialog->objectName()!="ColliderMeshSetupDialog"))return;
        visited=true;driver.stop();
        callback(*dialog);
        if(dialog->isVisible())dialog->reject();
        waiting.quit();
    });
    QObject::connect(&watchdog,&QTimer::timeout,&panel,[&] {
        if(auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget()))dialog->reject();
        waiting.quit();
    });
    driver.start();watchdog.start(5000);
    selector->setCurrentIndex(shape);
    if(!visited && watchdog.isActive())waiting.exec();
    driver.stop();watchdog.stop();
    QCoreApplication::processEvents();
    return visited;
}
}

TEST_CASE("Collider setup validates visible convex input and commits one undoable change", "[collider-setup][model-collision-review][editor]")
{
    using namespace Arc;int argc=1;char name[]="ConvexSetup";char* argv[]={name,nullptr};QApplication app(argc,argv);
    Assets::AssetRegistry assets;Editor::EditorServices services;const auto e=services.editScene().createEntity();
    services.editScene().addComponent<Scene::Collider3DComponent>(e);REQUIRE(services.selectEntity(e));
    InspectorPanel panel(services,assets,std::filesystem::path(ARC_TEST_SOURCE_DIR));
    CHECK_FALSE(panel.findChild<QPlainTextEdit*>("ColliderConvexPoints"));
    const auto before=services.commandHistory().undoCount();
    REQUIRE(driveColliderSetup(panel,3,[&](QDialog& dialog) {
        CHECK(dialog.objectName()=="ColliderConvexSetupDialog");
        auto* input=dialog.findChild<QPlainTextEdit*>("ColliderConvexSetupPoints");
        auto* apply=dialog.findChild<QPushButton*>("ColliderConvexSetupApply");
        auto* cancel=dialog.findChild<QPushButton*>("ColliderConvexSetupCancel");
        auto* status=dialog.findChild<QLabel*>("ColliderConvexSetupStatus");
        CHECK(input);CHECK(apply);CHECK(cancel);CHECK(status);if(!input||!apply||!cancel||!status)return;
        const QString invalid="20000 0 0\n20001 0 0\n20000 1 0\n20000 0 1";
        input->setPlainText(invalid);apply->click();
        CHECK(dialog.isVisible());CHECK_FALSE(status->text().isEmpty());CHECK(input->toPlainText()==invalid);
        CHECK(services.commandHistory().undoCount()==before);
        CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).shape==0);
        cancel->click();
    }));
    CHECK(services.commandHistory().undoCount()==before);
    CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).points.empty());
    REQUIRE(driveColliderSetup(panel,3,[&](QDialog& dialog) {
        auto* input=dialog.findChild<QPlainTextEdit*>("ColliderConvexSetupPoints");auto* apply=dialog.findChild<QPushButton*>("ColliderConvexSetupApply");
        auto* status=dialog.findChild<QLabel*>("ColliderConvexSetupStatus");CHECK(input);CHECK(apply);CHECK(status);if(!input||!apply||!status)return;
        input->setPlainText("0 0 0\n1 0 0\n0 1 0\n0 0 1");
        CHECK(services.beginTransaction("Other pending action"));apply->click();
        CHECK(dialog.isVisible());CHECK_FALSE(status->text().isEmpty());CHECK(services.commandHistory().undoCount()==before);
        CHECK(services.cancelTransaction());apply->click();CHECK(dialog.result()==QDialog::Accepted);
    }));
    CHECK(services.commandHistory().undoCount()==before+1);
    CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).shape==3);
    CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).points.size()==4);
    CHECK_FALSE(panel.findChild<QWidget*>("Collider3D_size"));
    REQUIRE(services.undo());QCoreApplication::processEvents();
    CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).shape==0);
    CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).points.empty());
    CHECK(panel.findChild<QWidget*>("Collider3D_size"));
    REQUIRE(services.redo());QCoreApplication::processEvents();
    CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).shape==3);
    CHECK_FALSE(panel.findChild<QWidget*>("Collider3D_size"));
}

TEST_CASE("Collider setup survives resource refresh and rejects stale selection document and geometry", "[collider-setup][model-collision-review][editor]")
{
    using namespace Arc;int argc=1;char name[]="ColliderSetupContext";char* argv[]={name,nullptr};QApplication app(argc,argv);
    for(int scenario=0;scenario<5;++scenario) {
        INFO(scenario);Assets::AssetRegistry assets;Editor::EditorServices services;const auto e=services.editScene().createEntity();
        services.editScene().addComponent<Scene::Collider3DComponent>(e);REQUIRE(services.selectEntity(e));
        InspectorPanel panel(services,assets,std::filesystem::path(ARC_TEST_SOURCE_DIR));
        QPointer<QComboBox> oldSelector=panel.findChild<QComboBox*>("Collider3D_shape");
        REQUIRE(driveColliderSetup(panel,3,[&](QDialog& dialog) {
            auto* input=dialog.findChild<QPlainTextEdit*>("ColliderConvexSetupPoints");auto* apply=dialog.findChild<QPushButton*>("ColliderConvexSetupApply");
            auto* status=dialog.findChild<QLabel*>("ColliderConvexSetupStatus");CHECK(input);CHECK(apply);CHECK(status);if(!input||!apply||!status)return;
            input->setPlainText("0 0 0\n1 0 0\n0 1 0\n0 0 1");
            if(scenario==0||scenario==1)panel.refreshAssets();
            if(scenario==2)CHECK(services.selectEntity(std::nullopt));
            if(scenario==3)CHECK(services.newScene("Replaced while configuring"));
            if(scenario==4)services.editScene().getComponent<Scene::Collider3DComponent>(e).points={{0,0,0},{2,0,0},{0,2,0},{0,0,2}};
            QCoreApplication::processEvents();
            if(scenario==0||scenario==1)CHECK(oldSelector.isNull());
            if(scenario==0){dialog.reject();return;}
            apply->click();
            if(scenario==1)CHECK(dialog.result()==QDialog::Accepted);
            else {CHECK(dialog.isVisible());CHECK_FALSE(status->text().isEmpty());CHECK(services.commandHistory().undoCount()==0);}
        }));
        CHECK(services.commandHistory().undoCount()==(scenario==1?1:0));
        if(scenario!=3)CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).shape==(scenario==1?3:0));
        else CHECK(services.editScene().entityCount()==0);
    }
}

TEST_CASE("Collider mesh setup validates resource and preserves atomic cancel undo and redo", "[collider-setup][model-collision-review][editor]")
{
    using namespace Arc;int argc=1;char name[]="MeshSetup";char* argv[]={name,nullptr};QApplication app(argc,argv);
    Assets::AssetRegistry assets;Editor::EditorServices services;const auto e=services.editScene().createEntity();
    services.editScene().addComponent<Scene::Collider3DComponent>(e);REQUIRE(services.selectEntity(e));
    const auto mesh=Core::Uuid::generate();REQUIRE(assets.registerAsset(mesh,Assets::AssetType::CollisionMesh,"Collisions/setup.arccollision"));
    REQUIRE(assets.setImportStatus(mesh,Assets::AssetImportStatus::Ready));
    InspectorPanel panel(services,assets,std::filesystem::path(ARC_TEST_SOURCE_DIR));
    REQUIRE(driveColliderSetup(panel,4,[&](QDialog& dialog) {
        CHECK(dialog.objectName()=="ColliderMeshSetupDialog");
        auto* picker=dialog.findChild<QComboBox*>("ColliderMeshSetupAsset");auto* apply=dialog.findChild<QPushButton*>("ColliderMeshSetupApply");
        auto* cancel=dialog.findChild<QPushButton*>("ColliderMeshSetupCancel");auto* status=dialog.findChild<QLabel*>("ColliderMeshSetupStatus");
        CHECK(picker);CHECK(apply);CHECK(cancel);CHECK(status);if(!picker||!apply||!cancel||!status)return;
        apply->click();CHECK(dialog.isVisible());CHECK_FALSE(status->text().isEmpty());
        const int entry=picker->findData(QString::fromStdString(mesh.toString()));CHECK(entry>=0);if(entry<0)return;picker->setCurrentIndex(entry);
        CHECK(assets.unregisterAsset(mesh));apply->click();
        CHECK(dialog.isVisible());CHECK(services.commandHistory().undoCount()==0);CHECK_FALSE(status->text().isEmpty());cancel->click();
    }));
    CHECK(services.commandHistory().undoCount()==0);CHECK_FALSE(services.editScene().getComponent<Scene::Collider3DComponent>(e).meshAsset.isValid());
    REQUIRE(assets.registerAsset(mesh,Assets::AssetType::CollisionMesh,"Collisions/setup.arccollision"));
    REQUIRE(assets.setImportStatus(mesh,Assets::AssetImportStatus::Ready));
    REQUIRE(driveColliderSetup(panel,4,[&](QDialog& dialog) {
        auto* picker=dialog.findChild<QComboBox*>("ColliderMeshSetupAsset");auto* apply=dialog.findChild<QPushButton*>("ColliderMeshSetupApply");
        auto* status=dialog.findChild<QLabel*>("ColliderMeshSetupStatus");CHECK(picker);CHECK(apply);CHECK(status);if(!picker||!apply||!status)return;
        const int entry=picker->findData(QString::fromStdString(mesh.toString()));CHECK(entry>=0);if(entry<0)return;picker->setCurrentIndex(entry);
        CHECK(services.selectEntity(std::nullopt));QCoreApplication::processEvents();apply->click();
        CHECK(dialog.isVisible());CHECK_FALSE(status->text().isEmpty());CHECK(services.commandHistory().undoCount()==0);
    }));
    REQUIRE(services.selectEntity(e));QCoreApplication::processEvents();
    REQUIRE(driveColliderSetup(panel,4,[&](QDialog& dialog) {
        auto* picker=dialog.findChild<QComboBox*>("ColliderMeshSetupAsset");auto* apply=dialog.findChild<QPushButton*>("ColliderMeshSetupApply");CHECK(picker);CHECK(apply);if(!picker||!apply)return;
        const int entry=picker->findData(QString::fromStdString(mesh.toString()));CHECK(entry>=0);if(entry<0)return;picker->setCurrentIndex(entry);apply->click();CHECK(dialog.result()==QDialog::Accepted);
    }));
    CHECK(services.commandHistory().undoCount()==1);CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).shape==4);
    CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).meshAsset==mesh);CHECK_FALSE(panel.findChild<QWidget*>("Collider3D_size"));
    REQUIRE(services.undo());QCoreApplication::processEvents();CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).shape==0);
    CHECK_FALSE(services.editScene().getComponent<Scene::Collider3DComponent>(e).meshAsset.isValid());
    REQUIRE(services.redo());QCoreApplication::processEvents();CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(e).shape==4);
}

TEST_CASE("Collider Inspector review covers active fields hints and mixed shape selection", "[model-collision-review][collider-properties][editor]")
{
    using namespace Arc;int argc=1;char name[]="ColliderReview";char* argv[]={name,nullptr};QApplication app(argc,argv);
    const std::vector<std::vector<std::string>> active{{"size"},{"radius"},{"radius","halfHeight"},{"points"},{"mesh"}};
    const std::vector<std::string> fields{"size","radius","halfHeight","points","mesh"};
    for(int shape=0;shape<5;++shape) {
        INFO("shape="<<shape);Assets::AssetRegistry assets;Editor::EditorServices services;auto& scene=services.editScene();
        const auto e=scene.createEntity("Reviewed collider");auto& c=scene.addComponent<Scene::Collider3DComponent>(e);c.shape=shape;c.meshAsset=Core::Uuid::generate();
        for(int i=0;i<8;++i)c.points.push_back({i&1?1.0F:-1.0F,i&2?1.0F:-1.0F,i&4?1.0F:-1.0F});
        REQUIRE(services.selectEntity(e));InspectorPanel panel(services,assets,std::filesystem::path(ARC_TEST_SOURCE_DIR));
        for(const auto& id:fields)CHECK((panel.findChild<QWidget*>(QString::fromStdString("Collider3D_"+id))!=nullptr)==(std::find(active[shape].begin(),active[shape].end(),id)!=active[shape].end()));
        auto* hint=panel.findChild<QLabel*>("Collider3DGeometryInfo");REQUIRE(hint);CHECK_FALSE(hint->text().isEmpty());CHECK(hint->property("muted").toBool());
    }
    for(const auto pair:std::vector<std::pair<int,int>>{{0,1},{1,2}}) {
        Assets::AssetRegistry assets;Editor::EditorServices services;auto& scene=services.editScene();
        const auto a=scene.createEntity(),b=scene.createEntity();scene.addComponent<Scene::Collider3DComponent>(a).shape=pair.first;scene.addComponent<Scene::Collider3DComponent>(b).shape=pair.second;
        REQUIRE(services.selectEntities({a,b}));InspectorPanel panel(services,assets,std::filesystem::path(ARC_TEST_SOURCE_DIR));
        CHECK_FALSE(panel.findChild<QWidget*>("Collider3D_size"));
        CHECK((panel.findChild<QWidget*>("Collider3D_radius")!=nullptr)==(pair.first==1));
        CHECK_FALSE(panel.findChild<QWidget*>("Collider3D_halfHeight"));
        REQUIRE(panel.findChild<QLabel*>("Collider3DGeometryInfo"));
    }
}

TEST_CASE("Inspector planar checkbox and depth support colliderless and compound owners", "[planar-compound][compound-collision][editor]")
{
    using namespace Arc;int argc=1;char name[]="PlanarInspector";char* argv[]={name,nullptr};QApplication app(argc,argv);
    for(bool compound:{false,true}) {
        Assets::AssetRegistry assets;Editor::EditorServices services;auto& scene=services.editScene();
        const auto root=scene.createEntity("Plane owner");scene.getComponent<Scene::TransformComponent>(root).translation.z=4;
        scene.addComponent<Scene::RigidBody3DComponent>(root);
        std::optional<Scene::Entity> child;
        if(compound){child=scene.createEntity("Child collider");REQUIRE(scene.setParent(*child,root));scene.addComponent<Scene::Collider3DComponent>(*child);scene.getComponent<Scene::TransformComponent>(*child).translation={1,0,.5F};}
        REQUIRE(services.selectEntity(root));InspectorPanel panel(services,assets,std::filesystem::path(ARC_TEST_SOURCE_DIR));
        auto* toggle=panel.findChild<QCheckBox*>("RigidBody3D_planar");REQUIRE(toggle);toggle->click();QApplication::processEvents();
        CHECK(scene.getComponent<Scene::RigidBody3DComponent>(root).planar);CHECK(scene.getComponent<Scene::RigidBody3DComponent>(root).planeDepth==4);
        CHECK_FALSE(scene.hasComponent<Scene::Collider3DComponent>(root));
        auto* depth=panel.findChild<QDoubleSpinBox*>("RigidBody3D_planeDepth");REQUIRE(depth);depth->setValue(6);
        REQUIRE(QMetaObject::invokeMethod(depth,"editingFinished",Qt::DirectConnection));QApplication::processEvents();
        CHECK(scene.getComponent<Scene::TransformComponent>(root).translation.z==6);CHECK(scene.getComponent<Scene::RigidBody3DComponent>(root).planeDepth==6);
        if(child)CHECK(scene.getComponent<Scene::TransformComponent>(*child).translation==glm::vec3(1,0,.5F));
        REQUIRE(services.undo());CHECK(scene.getComponent<Scene::TransformComponent>(root).translation.z==4);
        REQUIRE(services.undo());CHECK_FALSE(scene.getComponent<Scene::RigidBody3DComponent>(root).planar);
        REQUIRE(services.redo());CHECK(scene.getComponent<Scene::RigidBody3DComponent>(root).planar);
    }
}

TEST_CASE("Collider Inspector keeps collider-only static state and supports an explicit body", "[editor][collider-ownership]")
{
    using namespace Arc;int argc=1;char name[]="ColliderInspector";char* argv[]={name,nullptr};QApplication app(argc,argv);
    Assets::AssetRegistry assets;Editor::EditorServices services;auto e=services.editScene().createEntity("Ground");
    REQUIRE(services.executeCommand(std::make_unique<Editor::AddComponentCommand>(e,"Collider3D")));
    REQUIRE_FALSE(services.editScene().hasComponent<Scene::RigidBody3DComponent>(e));
    REQUIRE(services.executeCommand(std::make_unique<Editor::AddComponentCommand>(e,"RigidBody3D")));
    services.editScene().getComponent<Scene::RigidBody3DComponent>(e).bodyType=0;
    REQUIRE(services.selectEntity(e));InspectorPanel panel(services,assets,std::filesystem::path(ARC_TEST_SOURCE_DIR));
    REQUIRE_FALSE(panel.findChild<QWidget*>("ScenePhysicsSettings"));
    REQUIRE_FALSE(panel.findChild<QWidget*>("SceneGravityFields"));
    REQUIRE_FALSE(panel.findChild<QPushButton*>("SceneGravityToggle"));

    Editor::SceneSettingsPage page(services);
    auto* environment=page.findChild<QPushButton*>("SceneEnvironmentToggle");
    auto* physics=page.findChild<QPushButton*>("SceneGravityToggle");
    auto* settings=page.findChild<QWidget*>("ScenePhysicsSettings");
    auto* gravity=page.findChild<QWidget*>("SceneGravityFields");
    REQUIRE(environment);
    REQUIRE(physics);
    REQUIRE(settings);
    REQUIRE(gravity);
    const auto checkCategory=[&](bool physicsSelected) {
        QCoreApplication::processEvents();
        REQUIRE(environment->isChecked()==!physicsSelected);
        REQUIRE(physics->isChecked()==physicsSelected);
        REQUIRE(settings->isVisibleTo(&page)==physicsSelected);
        REQUIRE(gravity->isVisibleTo(&page)==physicsSelected);
    };
    checkCategory(false);
    physics->click();
    checkCategory(true);
    physics->click();
    checkCategory(true);
    environment->click();
    checkCategory(false);
    REQUIRE(panel.findChild<QComboBox*>("RigidBody3D_bodyType"));
    auto* target=panel.findChild<QComboBox*>("PhysicsConversionTarget");REQUIRE(target);REQUIRE(target->count()==3);
    REQUIRE(target->currentData().toInt()==2);REQUIRE(target->findData(1)==1);
    auto* apply=panel.findChild<QPushButton*>("ApplyPhysicsConversion");REQUIRE(apply);REQUIRE_FALSE(apply->isEnabled());
    target->setCurrentIndex(target->findData(0));REQUIRE(apply->isEnabled());apply->click();QCoreApplication::processEvents();
    REQUIRE(services.editScene().hasComponent<Scene::BoxCollider2DComponent>(e));
    REQUIRE(services.editScene().hasComponent<Scene::RigidBody2DComponent>(e));
    REQUIRE_FALSE(services.editScene().hasComponent<Scene::RigidBody3DComponent>(e));
    REQUIRE(services.executeCommand(std::make_unique<Editor::RemoveComponentCommand>(e,"BoxCollider2D")));QCoreApplication::processEvents();
    REQUIRE_FALSE(panel.findChild<QComboBox*>("PhysicsConversionTarget"));
    REQUIRE_FALSE(panel.findChild<QWidget*>("ScenePhysicsSettings"));
    REQUIRE(services.editScene().hasComponent<Scene::RigidBody2DComponent>(e));
    REQUIRE(panel.findChild<QLabel*>("RigidBody2DMissingCollider"));
    REQUIRE(services.undo());QCoreApplication::processEvents();REQUIRE(services.editScene().hasComponent<Scene::BoxCollider2DComponent>(e));
}

TEST_CASE("Character Inspector configures a plane atomically and undoes tuning", "[editor][character34]")
{
    using namespace Arc;int argc=1;char name[]="CharacterInspector";char* argv[]={name,nullptr};QApplication app(argc,argv);
    Assets::AssetRegistry assets;Editor::EditorServices services;auto e=services.editScene().createEntity("Character");
    services.editScene().getComponent<Scene::TransformComponent>(e).translation={2,3,4};
    REQUIRE(services.executeCommand(std::make_unique<Editor::AddComponentCommand>(e,"CharacterController")));
    REQUIRE(services.selectEntity(e));InspectorPanel panel(services,assets,std::filesystem::path(ARC_TEST_SOURCE_DIR));
    auto* mode=panel.findChild<QComboBox*>("CharacterController_mode");REQUIRE(mode);mode->setCurrentIndex(1);QCoreApplication::processEvents();
    REQUIRE(services.editScene().getComponent<Scene::CharacterControllerComponent>(e).planeOrigin==glm::vec3(2,3,4));
    REQUIRE(services.editScene().getComponent<Scene::CharacterControllerComponent>(e).mode==1);
    auto* normal=panel.findChild<QComboBox*>("CharacterController_planeNormal");REQUIRE(normal);normal->setCurrentIndex(2);QCoreApplication::processEvents();
    REQUIRE(services.editScene().getComponent<Scene::CharacterControllerComponent>(e).planeAxis==glm::vec3(0,0,-1));
    REQUIRE(services.undo());QCoreApplication::processEvents();
    REQUIRE(services.editScene().getComponent<Scene::CharacterControllerComponent>(e).planeNormal==glm::vec3(0,0,1));
    auto* speed=panel.findChild<QDoubleSpinBox*>("CharacterController_speed");REQUIRE(speed);speed->setValue(8);speed->editingFinished();QCoreApplication::processEvents();
    REQUIRE(services.editScene().getComponent<Scene::CharacterControllerComponent>(e).speed==8);
    REQUIRE(services.undo());QCoreApplication::processEvents();REQUIRE(services.editScene().getComponent<Scene::CharacterControllerComponent>(e).speed==4);
    std::string error;REQUIRE(Physics::ScenePhysics::preflight(services.editScene(),error));REQUIRE(services.physicsDebugLines().size()>90);
}

TEST_CASE("Inspector edits gravity plane depth and convex points through undoable controls", "[editor][inspector][physics45]")
{
    using namespace Arc;int argc=1;char name[]="PhysicsControls";char* argv[]={name,nullptr};QApplication app(argc,argv);
    Assets::AssetRegistry assets;Editor::EditorServices services;auto e=services.editScene().createEntity("Planar");
    services.editScene().getComponent<Scene::TransformComponent>(e).translation.z=3;
    services.editScene().addComponent<Scene::RigidBody3DComponent>(e);services.editScene().addComponent<Scene::Collider3DComponent>(e);
    REQUIRE(services.selectEntity(e));InspectorPanel panel(services,assets,std::filesystem::path(ARC_TEST_SOURCE_DIR));
    auto* planar=panel.findChild<QCheckBox*>("RigidBody3D_planar");REQUIRE(planar);planar->click();QCoreApplication::processEvents();
    REQUIRE(services.editScene().getComponent<Scene::RigidBody3DComponent>(e).planar);
    REQUIRE(services.editScene().getComponent<Scene::RigidBody3DComponent>(e).planeDepth==3);
    auto* depth=panel.findChild<QDoubleSpinBox*>("RigidBody3D_planeDepth");REQUIRE(depth);depth->setValue(4);depth->editingFinished();QCoreApplication::processEvents();
    REQUIRE(services.editScene().getComponent<Scene::TransformComponent>(e).translation.z==4);
    REQUIRE(services.editScene().getComponent<Scene::RigidBody3DComponent>(e).planeDepth==4);
    REQUIRE(services.undo());QCoreApplication::processEvents();
    REQUIRE(services.editScene().getComponent<Scene::TransformComponent>(e).translation.z==3);
    REQUIRE(services.editScene().getComponent<Scene::RigidBody3DComponent>(e).planeDepth==3);
    REQUIRE_FALSE(panel.findChild<QDoubleSpinBox*>("JoltGravity_1"));
    Editor::SceneSettingsPage page(services);
    auto* physics=page.findChild<QPushButton*>("SceneGravityToggle");
    REQUIRE(physics);
    physics->click();
    QCoreApplication::processEvents();
    auto* gravity=page.findChild<QDoubleSpinBox*>("JoltGravity_1");
    REQUIRE(gravity);
    REQUIRE(gravity->isVisibleTo(&page));
    REQUIRE(gravity->isEnabled());
    const auto original=services.editScene().physicsSettings().joltGravity.y;
    REQUIRE(original!=-2);
    const auto checkGravity=[&](float expected) {
        REQUIRE(services.editScene().physicsSettings().joltGravity.y==expected);
        REQUIRE(static_cast<float>(gravity->value())==expected);
    };
    checkGravity(original);
    gravity->setValue(-2);
    gravity->editingFinished();
    QCoreApplication::processEvents();
    checkGravity(-2);
    REQUIRE(services.undo());
    page.sync();
    QCoreApplication::processEvents();
    checkGravity(original);
    REQUIRE(services.redo());
    page.sync();
    QCoreApplication::processEvents();
    checkGravity(-2);
    REQUIRE(services.undo());
    page.sync();
    QCoreApplication::processEvents();
    checkGravity(original);
    REQUIRE(driveColliderSetup(panel,3,[&](QDialog& dialog) {
        auto* points=dialog.findChild<QPlainTextEdit*>("ColliderConvexSetupPoints");auto* apply=dialog.findChild<QPushButton*>("ColliderConvexSetupApply");
        CHECK(points);CHECK(apply);if(!points||!apply)return;
        points->setPlainText("0 0 0\n1 0 0\n0 1 0\n0 0 1");apply->click();
    }));
    REQUIRE(services.editScene().getComponent<Scene::Collider3DComponent>(e).points.size()==4);
    REQUIRE(services.editScene().getComponent<Scene::Collider3DComponent>(e).shape==3);
    REQUIRE(services.undo());QCoreApplication::processEvents();REQUIRE(services.editScene().getComponent<Scene::Collider3DComponent>(e).shape==0);
    std::string error;REQUIRE(Physics::ScenePhysics::preflight(services.editScene(),error));
}

TEST_CASE("Inspector fits narrow 3D fields and offers automatic worlds and undoable conversion", "[editor][inspector][physics23]")
{
    using namespace Arc;
    int argc = 1;
    char name[] = "PhysicsInspector";
    char* argv[] = {name, nullptr};
    QApplication application(argc, argv);
    Assets::AssetRegistry assets;
    Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Dani");
    services.editScene().addComponent<Scene::RigidBody3DComponent>(entity);
    services.editScene().addComponent<Scene::Collider3DComponent>(entity);
    REQUIRE(services.selectEntity(entity));
    InspectorPanel panel(services, assets, std::filesystem::path(ARC_TEST_SOURCE_DIR));
    panel.resize(320, 700);
    panel.show();
    QCoreApplication::processEvents();
    auto* scroll = panel.findChild<QScrollArea*>();
    REQUIRE(scroll);
    CHECK(scroll->horizontalScrollBar()->maximum() == 0);
    for (auto* spin : panel.findChildren<QDoubleSpinBox*>())
        CHECK(spin->width() <= 112);
    std::string error;
    REQUIRE(Physics::ScenePhysics::preflight(services.editScene(), error));
    CHECK_FALSE(panel.findChild<QCheckBox*>("ScenePhysicsJolt"));
    CHECK_FALSE(panel.findChild<QCheckBox*>("ScenePhysicsBox2D"));
    auto* target=panel.findChild<QComboBox*>("PhysicsConversionTarget");REQUIRE(target);
    target->setCurrentIndex(1);
    auto* apply=panel.findChild<QPushButton*>("ApplyPhysicsConversion");REQUIRE(apply);REQUIRE(apply->isEnabled());apply->click();
    QCoreApplication::processEvents();
    CHECK(services.editScene().getComponent<Scene::RigidBody3DComponent>(entity).planar);
    REQUIRE(services.undo());REQUIRE_FALSE(services.editScene().getComponent<Scene::RigidBody3DComponent>(entity).planar);
    REQUIRE(services.redo());CHECK(services.editScene().getComponent<Scene::RigidBody3DComponent>(entity).planar);
    REQUIRE(services.enterPlayMode());QCoreApplication::processEvents();
    CHECK_FALSE(panel.findChild<QComboBox*>("PhysicsConversionTarget")->isEnabled());
    auto settings=services.editScene().physicsSettings();settings.joltGravity.y=-2;
    CHECK_FALSE(services.executeCommand(std::make_unique<Editor::SetScenePhysicsSettingsCommand>(settings)));
    REQUIRE(services.stopPlayMode());
}

TEST_CASE("Inspector refreshes script parameters on selection clear undo and redo", "[editor][inspector][scripting]")
{
    using namespace Arc;
    int argc = 1;
    char name[] = "ArcInspectorTests";
    char* argv[] = {name, nullptr};
    QApplication application(argc, argv);
    // Retain this small fixture under the configured D-drive TEMP for inspection.
    const auto root = std::filesystem::temp_directory_path()
        / ("arc-inspector-" + Core::Uuid::generate().toString());
    std::filesystem::create_directories(root);
    std::ofstream(root / "A.lua") << R"(return {parameters = {
        {name='old_amount', label='Old amount', type='number', default=1}
    }})";
    std::ofstream(root / "B.lua") << R"(return {parameters = {
        {name='new_toggle', label='New toggle', type='boolean', default=true},
        {name='new_cue', label='New cue', type='asset', asset_type='Audio', default=''},
        {name='target', label='Target', type='entity'}
    }})";
    Assets::AssetRegistry assets;
    const auto a = Core::Uuid::generate(), b = Core::Uuid::generate(), sound = Core::Uuid::generate();
    REQUIRE(assets.registerAsset(a, Assets::AssetType::Script, "A.lua"));
    REQUIRE(assets.registerAsset(b, Assets::AssetType::Script, "B.lua"));
    REQUIRE(assets.registerAsset(sound, Assets::AssetType::Audio, "Cue.wav"));
    for (const auto id : {a, b, sound}) REQUIRE(assets.setImportStatus(id, Assets::AssetImportStatus::Ready));
    Editor::EditorServices services;
    const auto entity = services.editScene().createEntity("Scripted");
    const auto target = services.editScene().createEntity("Target");
    services.editScene().addComponent<Scene::ScriptComponent>(entity).scriptAsset = a;
    REQUIRE(services.selectEntity(entity));
    InspectorPanel panel(services, assets, root);
    auto hasLabel = [&](const char* text) {
        for (auto* label : panel.findChildren<QLabel*>())
            if (label->text() == QString::fromUtf8(text)) return true;
        return false;
    };
    auto scriptPicker = [&]() -> QComboBox* {
        for (auto* combo : panel.findChildren<QComboBox*>())
            if (combo->findData(QString::fromStdString(a.toString())) >= 0
                && combo->findData(QString::fromStdString(b.toString())) >= 0) return combo;
        return nullptr;
    };
    REQUIRE(hasLabel("Position XYZ"));
    REQUIRE_FALSE(hasLabel("Position XY"));
    REQUIRE_FALSE(hasLabel("Rotation Z (degrees)"));
    REQUIRE(hasLabel("Rotation XYZ (degrees)"));
    REQUIRE(hasLabel("Scale XYZ"));
    REQUIRE(hasLabel("Old amount"));
    auto* picker = scriptPicker();
    REQUIRE(picker != nullptr);
    picker->setCurrentIndex(picker->findData(QString::fromStdString(b.toString())));
    QCoreApplication::processEvents();
    REQUIRE(services.editScene().getComponent<Scene::ScriptComponent>(entity).scriptAsset == b);
    REQUIRE_FALSE(hasLabel("Old amount"));
    REQUIRE(hasLabel("New toggle"));
    REQUIRE(hasLabel("New cue"));
    bool audioPicker = false;
    for (auto* combo : panel.findChildren<QComboBox*>())
        if (combo->findData(QString::fromStdString(sound.toString())) >= 0)
        {
            audioPicker = true;
            REQUIRE(combo->findData(QString::fromStdString(a.toString())) < 0);
        }
    REQUIRE(audioPicker);
    REQUIRE(services.undo());
    QCoreApplication::processEvents();
    REQUIRE(hasLabel("Old amount"));
    REQUIRE_FALSE(hasLabel("New cue"));
    REQUIRE(services.redo());
    QCoreApplication::processEvents();
    REQUIRE(hasLabel("New cue"));
    picker = scriptPicker();
    REQUIRE(picker != nullptr);
    picker->setCurrentIndex(0);
    QCoreApplication::processEvents();
    REQUIRE_FALSE(hasLabel("New cue"));
    REQUIRE_FALSE(hasLabel("Old amount"));
    REQUIRE(services.undo());
    QCoreApplication::processEvents();
    REQUIRE(hasLabel("New cue"));
    auto* entityPicker = panel.findChild<QComboBox*>("EntityParameter_target");
    REQUIRE(entityPicker);
    QMimeData mime;
    mime.setData("application/x-arc-hierarchy-entity", QByteArray::fromStdString(target.id.toString()));
    QDragEnterEvent enter(QPoint(2, 2), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(entityPicker, &enter);
    REQUIRE(enter.isAccepted());
    QDropEvent drop(QPointF(2, 2), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(entityPicker, &drop);
    REQUIRE(drop.isAccepted());
    QCoreApplication::processEvents();
    auto targetId = [&] {
        const auto& parameters = services.editScene().getComponent<Scene::ScriptComponent>(entity).parameters;
        const auto found = parameters.find("target");
        return found == parameters.end() ? Core::Uuid{} : std::get<Scene::EntityReference>(found->second).id;
    };
    CHECK(targetId() == target.id);
    REQUIRE(services.undo());
    CHECK_FALSE(targetId().isValid());
    REQUIRE(services.redo());
    CHECK(targetId() == target.id);
    REQUIRE(services.executeCommand(std::make_unique<Editor::DeleteEntityCommand>(target)));
    QCoreApplication::processEvents();
    entityPicker = panel.findChild<QComboBox*>("EntityParameter_target");
    REQUIRE(entityPicker);
    CHECK(entityPicker->currentText().startsWith("[Missing]"));
    REQUIRE(services.undo());
    QCoreApplication::processEvents();
    entityPicker = panel.findChild<QComboBox*>("EntityParameter_target");
    REQUIRE(entityPicker);
    CHECK_FALSE(entityPicker->currentText().startsWith("[Missing]"));
}

TEST_CASE("Assets tree groups folders and preserves state paths drag and thumbnails", "[editor][assets-tree]")
{
    using namespace Arc;
    int argc=1;char name[]="ArcAssetsTreeTests";char* argv[]={name,nullptr};
    QApplication application(argc,argv);
    Assets::AssetRegistry registry;
    const auto sceneId=registry.registerAsset(Assets::AssetType::Scene,"Scenes/A.arcscene");
    REQUIRE(sceneId);
    REQUIRE(registry.registerAsset(Assets::AssetType::Scene,"Scenes/Z.arcscene"));
    const auto textureId=registry.registerAsset(Assets::AssetType::Texture,"Textures/UI/icon.png");
    REQUIRE(textureId);
    REQUIRE(registry.registerAsset(Assets::AssetType::Script,"a.lua"));
    const auto root=std::filesystem::temp_directory_path()/("assets-tree-"+Core::Uuid::generate().toString());
    std::filesystem::create_directories(root);
    AssetsPanel panel(root,registry);
    auto* tree=panel.findChild<QTreeWidget*>();REQUIRE(tree);
    CHECK(tree->selectionMode()==QAbstractItemView::ExtendedSelection);
    REQUIRE(tree->topLevelItemCount()==3);
    auto* scenes=tree->topLevelItem(0);auto* textures=tree->topLevelItem(1);
    CHECK(scenes->text(0)=="Scenes");CHECK(textures->text(0)=="Textures");
    CHECK(tree->topLevelItem(2)->text(0)=="a.lua");
    REQUIRE(scenes->childCount()==2);REQUIRE(textures->childCount()==1);
    auto* ui=textures->child(0);CHECK(ui->text(0)=="UI");REQUIRE(ui->childCount()==1);
    auto* icon=ui->child(0);CHECK(icon->text(0)=="icon.png");
    CHECK(scenes->isExpanded());CHECK_FALSE(ui->isExpanded());
    CHECK_FALSE(scenes->flags().testFlag(Qt::ItemIsDragEnabled));
    CHECK(scenes->child(0)->flags().testFlag(Qt::ItemIsDragEnabled));
    std::filesystem::path opened;
    panel.setSceneOpenHandler([&](const auto& path){opened=path;});
    tree->itemDoubleClicked(scenes->child(0),0);
    CHECK(opened==root/"Scenes/A.arcscene");
    const auto index=tree->model()->index(0,0,tree->model()->index(0,0));
    std::unique_ptr<QMimeData> mime(tree->model()->mimeData({index}));
    REQUIRE(mime);CHECK(mime->data("application/x-arc-asset-uuid")==QByteArray::fromStdString(sceneId->toString()));
    scenes->setExpanded(false);ui->setExpanded(true);tree->setCurrentItem(icon);
    panel.refresh();
    scenes=tree->topLevelItem(0);ui=tree->topLevelItem(1)->child(0);icon=ui->child(0);
    CHECK_FALSE(scenes->isExpanded());CHECK(ui->isExpanded());CHECK(tree->currentItem()==icon);
    QImage thumbnail(2,2,QImage::Format_RGBA8888);thumbnail.fill(Qt::red);
    panel.setAssetThumbnail(*textureId,thumbnail);CHECK_FALSE(icon->icon(0).isNull());
    panel.refresh();CHECK_FALSE(tree->topLevelItem(1)->child(0)->child(0)->icon(0).isNull());
    ui=tree->topLevelItem(1)->child(0);tree->setCurrentItem(ui);panel.refresh();
    CHECK(tree->currentItem()==tree->topLevelItem(1)->child(0));
    tree->clearSelection();tree->topLevelItem(0)->setSelected(true);tree->topLevelItem(2)->setSelected(true);
    panel.refresh();CHECK(tree->selectedItems().size()==2);
    std::filesystem::create_directories(root/"Empty/Nested");panel.refresh();
    const auto empty=tree->findItems("Empty",Qt::MatchExactly);REQUIRE(empty.size()==1);
    CHECK(empty[0]->childCount()==1);CHECK(empty[0]->child(0)->text(0)=="Nested");

}

TEST_CASE("Mesh material slot controls edit references and restore on undo", "[model-ui]")
{
    using namespace Arc;int argc=1;char name[]="MeshSlots";char* argv[]={name,nullptr};QApplication application(argc,argv);
    const auto root=std::filesystem::temp_directory_path()/("arc-mesh-slots-"+Core::Uuid::generate().toString());
    Project::ProjectService project;
    std::string error;
    REQUIRE(project.create(root/"Game.arcproj","Mesh slots",&error));
    const auto* context=project.context();
    REQUIRE(context);
    Assets::AssetRegistry assets;Assets::AssetMetadata model;model.id=Core::Uuid::generate();model.type=Assets::AssetType::Model;model.importer="ModelImporter";model.importerVersion=1;
    const auto mesh=Core::Uuid::generate(),material=Core::Uuid::generate();
    model.importSettings["model.id/mesh/测试网格"]=mesh.toString();model.importSettings["model.live/mesh/测试网格"]=true;
    model.importSettings["model.id/material/测试材质"]=material.toString();model.importSettings["model.live/material/测试材质"]=true;
    model.importSettings["model.slots/"+mesh.toString()]=std::int64_t(2);
    REQUIRE(assets.registerAsset(model,"Model.gltf",Assets::AssetImportStatus::Ready));CHECK(assets.isValidReference(mesh,Assets::AssetType::Mesh));
    REQUIRE(assets.isValidReference(material,Assets::AssetType::Material));
    Editor::EditorServices services;
    REQUIRE(services.configureProjectScripting(*context,assets));
    auto e=services.editScene().createEntity();services.editScene().addComponent<Scene::MeshRendererComponent>(e).meshAsset=mesh;REQUIRE(services.selectEntity(e));
    InspectorPanel panel(services,assets,context->assetsPath());
    auto* slot=panel.findChild<QComboBox*>("MeshMaterialSlot_0");REQUIRE(slot);REQUIRE(panel.findChild<QComboBox*>("MeshMaterialSlot_1"));
    const auto choice=slot->findData(QString::fromStdString(material.toString()));
    REQUIRE(choice>=0);
    slot->setCurrentIndex(choice);
    CHECK(services.editScene().getComponent<Scene::MeshRendererComponent>(e).binding(0).materialAsset==material);
    CHECK(services.editScene().getComponent<Scene::MeshRendererComponent>(e).binding(1).empty());
    REQUIRE(services.undo());QCoreApplication::processEvents();CHECK(services.editScene().getComponent<Scene::MeshRendererComponent>(e).materials.empty());
}

TEST_CASE("Inspector adds named Lua components and edits instance fields through the common Add Component entry", "[custom-components][unified][inspector]")
{
    using namespace Arc;int argc=1;char name[]="ComponentInspector";char* argv[]={name,nullptr};QApplication app(argc,argv);
    const auto root=std::filesystem::temp_directory_path()/("arc-unified-inspector-"+Core::Uuid::generate().toString());Project::ProjectDefinition definition;definition.projectId=Core::Uuid::generate();definition.name="Components";Project::ProjectContext project(definition,root/"Game.arcproj");std::filesystem::create_directories(project.scriptsPath());
    std::ofstream(project.scriptsPath()/"Health.lua")<<R"(return {component={id='project.Health',name='Health',version=1,fields={{id='hp',name='Hit Points',type='number',default=100,min=0,max=100}}}})";
    Assets::AssetRegistry assets;const auto script=Core::Uuid::generate();REQUIRE(assets.registerAsset(script,Assets::AssetType::Script,"Scripts/Health.lua"));REQUIRE(assets.setImportStatus(script,Assets::AssetImportStatus::Ready));Editor::EditorServices services;REQUIRE(services.configureProjectScripting(project,assets));const auto entity=services.editScene().createEntity();REQUIRE(services.selectEntity(entity));InspectorPanel panel(services,assets,project.assetsPath());
    QComboBox* picker=nullptr;for(auto* combo:panel.findChildren<QComboBox*>())if(combo->findData(QString::fromStdString("lua/"+script.toString()))>=0)picker=combo;REQUIRE(picker);picker->setCurrentIndex(picker->findData(QString::fromStdString("lua/"+script.toString())));
    QPushButton* add=nullptr;for(auto* button:panel.findChildren<QPushButton*>())if(button->text()=="Add Component")add=button;REQUIRE(add);add->click();QCoreApplication::processEvents();REQUIRE(services.editScene().hasComponent<Scene::ScriptComponent>(entity));REQUIRE(services.editScene().getComponent<Scene::ScriptComponent>(entity).fields);
    auto* amount=panel.findChild<QDoubleSpinBox*>("ComponentField_hp");REQUIRE(amount);amount->setValue(45);REQUIRE(QMetaObject::invokeMethod(amount,"editingFinished",Qt::DirectConnection));CHECK(services.components().fields().get(*services.editScene().getComponent<Scene::ScriptComponent>(entity).fields,"hp")=="45.0");REQUIRE(services.undo());QCoreApplication::processEvents();CHECK(services.components().fields().get(*services.editScene().getComponent<Scene::ScriptComponent>(entity).fields,"hp")=="100");
    for(auto* button:panel.findChildren<QPushButton*>()){CHECK(button->text()!="Add Script Instance");CHECK(button->text()!="Add Project Component");}
}
