#include "BuiltinPrimitiveUi.h"

TEST_CASE("IMP14 menu creates selects and undoes all five localized primitive actions", "[imp14][primitive-ui][editor]")
{
    using namespace Arc;
    int argc = 1; char name[] = "PrimitiveMenu"; char* argv[] = {name, nullptr};
    QApplication app(argc, argv);
    struct Restore { bool previous = Editor::I18n::chinese; ~Restore() { Editor::I18n::chinese = previous; } } restore;
    Editor::I18n::chinese = true;
    Editor::EditorServices services;
    QMenu parent;
    auto* menu = Editor::addBuiltinPrimitiveMenu(parent, services);
    CHECK(menu->title() == QString::fromUtf16(u"3D 基础体"));
    const std::array<const char*, 5> anchors{"createPrimitiveCubeAction", "createPrimitiveSphereAction",
        "createPrimitiveCylinderAction", "createPrimitiveCapsuleAction", "createPrimitivePlaneAction"};
    const std::array<QString, 5> labels{QString::fromUtf16(u"立方体"), QString::fromUtf16(u"球体"),
        QString::fromUtf16(u"圆柱"), QString::fromUtf16(u"胶囊"), QString::fromUtf16(u"平面")};
    for (unsigned i = 0; i < anchors.size(); ++i) {
        auto* action = menu->findChild<QAction*>(anchors[i]);
        REQUIRE(action);
        CHECK(action->text() == labels[i]);
        action->trigger();
        const auto selected = services.selectedEntity();
        REQUIRE(selected);
        CHECK(services.editScene().entityCount() == 1);
        CHECK(services.editScene().getComponent<Scene::MeshRendererComponent>(*selected).meshAsset ==
            Assets::builtinPrimitiveId(static_cast<Assets::BuiltinPrimitive>(i)));
        REQUIRE(services.undo());
        CHECK(services.editScene().entityCount() == 0);
        REQUIRE(services.redo());
        CHECK(services.editScene().isAlive(*selected));
        REQUIRE(services.undo());
    }
}

TEST_CASE("IMP14 context menu respects parenting stale targets and runtime mode", "[imp14][primitive-ui][editor]")
{
    using namespace Arc;
    int argc = 1; char name[] = "PrimitiveContext"; char* argv[] = {name, nullptr};
    QApplication app(argc, argv);
    Editor::EditorServices services;
    const auto target = services.editScene().createEntity("Parent");
    QMenu parent;
    auto* menu = Editor::addBuiltinPrimitiveMenu(parent, services, target);
    auto* action = menu->findChild<QAction*>("createPrimitiveCubeAction");
    REQUIRE(action);
    action->trigger();
    REQUIRE(services.selectedEntity());
    CHECK(services.editScene().getComponent<Scene::TransformComponent>(*services.selectedEntity()).parent == target.id);
    REQUIRE(services.undo());
    REQUIRE(services.enterPlayMode());
    REQUIRE(QMetaObject::invokeMethod(&parent, "aboutToShow", Qt::DirectConnection));
    CHECK_FALSE(menu->isEnabled());
    action->trigger();
    CHECK(services.editScene().entityCount() == 1);
    REQUIRE(services.stopPlayMode());
    REQUIRE(QMetaObject::invokeMethod(&parent, "aboutToShow", Qt::DirectConnection));
    CHECK(menu->isEnabled());
    REQUIRE(services.editScene().destroyEntity(target));
    action->trigger();
    CHECK(services.editScene().entityCount() == 0);
}
