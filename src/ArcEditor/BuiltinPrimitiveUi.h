#pragma once

#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"
#include <Arc/Editor/BuiltinPrimitiveCommand.h>
#include <QAction>
#include <QMenu>

namespace Arc::Editor
{
// Shared by the Hierarchy add menu and its context menu. No widget styling.
inline QMenu* addBuiltinPrimitiveMenu(QMenu& parentMenu, EditorServices& services,
    std::optional<Scene::Entity> explicitParent = std::nullopt)
{
    const QColor iconColor = Theme::color(Theme::Colors::accentSecondary);
    auto* menu = parentMenu.addMenu(
        Icons::icon(Icons::Id::Cube3D, 14, iconColor),
        I18n::translate("3D Primitives"));
    menu->setObjectName("builtinPrimitiveMenu");
    menu->setToolTipsVisible(true);
    constexpr std::array<const char*, 5> names{"Cube", "Sphere", "Cylinder", "Capsule", "Plane"};
    constexpr std::array<const char*, 5> anchors{"createPrimitiveCubeAction", "createPrimitiveSphereAction",
        "createPrimitiveCylinderAction", "createPrimitiveCapsuleAction", "createPrimitivePlaneAction"};
    constexpr std::array<Icons::Id, 5> icons{
        Icons::Id::Cube3D,
        Icons::Id::PrimitiveSphere,
        Icons::Id::PrimitiveCylinder,
        Icons::Id::PrimitiveCapsule,
        Icons::Id::PrimitivePlane};
    constexpr std::array<const char*, 5> tooltips{
        "Create a built-in Cube mesh entity",
        "Create a built-in Sphere mesh entity",
        "Create a built-in Cylinder mesh entity",
        "Create a built-in Capsule mesh entity",
        "Create a built-in Plane mesh entity"};
    menu->setEnabled(services.isEditing());
    QObject::connect(&parentMenu, &QMenu::aboutToShow, menu, [&services, menu] {
        menu->setEnabled(services.isEditing());
    });
    for (unsigned i = 0; i < names.size(); ++i) {
        auto* action = menu->addAction(
            Icons::icon(icons[i], 14, iconColor),
            I18n::translate(names[i]));
        action->setObjectName(anchors[i]);
        action->setToolTip(I18n::translate(tooltips[i]));
        QObject::connect(action, &QAction::triggered, menu, [&services, explicitParent, i] {
            if (!services.isEditing()) return;
            const auto parent = explicitParent ? explicitParent : services.isPrefabDocument()
                ? (services.selectedEntity() ? services.selectedEntity() : services.prefabRoot()) : std::nullopt;
            auto command = std::make_unique<CreateBuiltinPrimitiveCommand>(static_cast<Assets::BuiltinPrimitive>(i), parent);
            auto* observed = command.get();
            if (services.executeCommand(std::move(command)))
                static_cast<void>(services.selectEntity(observed->createdEntity()));
        });
    }
    return menu;
}
}
