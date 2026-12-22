#include "EditorTreeBranches.h"
#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"
#include "HierarchyPanel.h"
#include "SceneDisplayRows.h"
#include "BuiltinPrimitiveUi.h"
#include <Arc/Editor/LevelEditing.h>

#include <Arc/Editor/SceneCommands.h>

#include <QAction>
#include <QComboBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>
#include <unordered_map>

namespace
{
constexpr auto EntityMimeType = "application/x-arc-hierarchy-entity";

// Scene commands own the mutation. Qt must never move tree items independently.
class SettingsEntry final : public QToolButton
{
public:
    using QToolButton::QToolButton;
protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent*>(event)->key();
            if (key == Qt::Key_Delete || key == Qt::Key_F2) {
                event->accept();
                return true;
            }
        }
        return QToolButton::event(event);
    }
};

class HierarchyTree final : public Arc::Editor::EditorBranches<QTreeWidget>
{
public:
    using Arc::Editor::EditorBranches<QTreeWidget>::EditorBranches;
    std::function<bool(const QString&, const QString&)> reparent;
    std::function<bool()> canEdit;
protected:
    void startDrag(Qt::DropActions) override
    {
        if (!canEdit || !canEdit() || selectedItems().size() != 1
            || !(selectedItems().front()->flags() & Qt::ItemIsDragEnabled)) return;
        QDrag drag(this);
        drag.setMimeData(mimeData(selectedItems()));
        // QAbstractItemView's default Move handler removes source rows. Refresh
        // from Scene instead, so only the command decides what actually changed.
        static_cast<void>(drag.exec(Qt::MoveAction, Qt::MoveAction));
    }
    QMimeData* mimeData(const QList<QTreeWidgetItem*>& items) const override
    {
        auto* data = QTreeWidget::mimeData(items);
        if (items.size() == 1)
            data->setData(EntityMimeType, items.front()->data(0, Qt::UserRole).toString().toUtf8());
        return data;
    }
    Qt::DropActions supportedDropActions() const override { return Qt::MoveAction; }
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event->source() == this && canEdit && canEdit()
            && event->mimeData()->hasFormat(EntityMimeType))
            QTreeWidget::dragEnterEvent(event);
        else event->ignore();
    }
    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (event->source() == this && canEdit && canEdit())
            QTreeWidget::dragMoveEvent(event);
        else event->ignore();
    }
    void dropEvent(QDropEvent* event) override
    {
        if (event->source() != this || !canEdit || !canEdit()
            || !event->mimeData()->hasFormat(EntityMimeType))
        { event->ignore(); return; }
        auto* target = itemAt(event->position().toPoint());
        if (target && (dropIndicatorPosition() == AboveItem || dropIndicatorPosition() == BelowItem))
            target = target->parent();
        const QString parent = target ? target->data(0, Qt::UserRole).toString() : QString();
        if (reparent && reparent(QString::fromUtf8(event->mimeData()->data(EntityMimeType)), parent))
        { event->setDropAction(Qt::MoveAction); event->accept(); }
        else event->ignore();
    }
};

bool wouldCycle(const Arc::Scene::Scene& scene, Arc::Scene::Entity child, Arc::Scene::Entity parent)
{
    for (std::size_t count = 0; count <= scene.entityCount(); ++count)
    {
        if (parent == child || !scene.isAlive(parent)) return true;
        const auto next = scene.getComponent<Arc::Scene::TransformComponent>(parent).parent;
        if (!next) return false;
        parent = {*next};
    }
    return true;
}

QIcon entityIconFor(const Arc::Scene::Scene& scene, const Arc::Scene::Entity entity)
{
    using namespace Arc::Editor;
    if (scene.hasComponent<Arc::Scene::CameraComponent>(entity))
        return Icons::icon(Icons::Id::SceneView, 14, Theme::color(Theme::Colors::accentPrimary));
    if (scene.hasComponent<Arc::Scene::MeshRendererComponent>(entity))
        return Icons::icon(Icons::Id::Cube3D, 14, Theme::color(Theme::Colors::accentSecondary));
    if (scene.hasComponent<Arc::Scene::SpriteComponent>(entity))
        return Icons::icon(Icons::Id::TextureAsset, 14, Theme::color(Theme::Colors::axisY));
    return Icons::icon(Icons::Id::Entity, 14, Theme::color(Theme::Colors::textSecondary));
}

bool filterTreeRecursive(QTreeWidgetItem* item, const QString& needle)
{
    if (item == nullptr)
        return false;
    bool anyChildMatch = false;
    for (int i = 0; i < item->childCount(); ++i)
    {
        if (filterTreeRecursive(item->child(i), needle))
            anyChildMatch = true;
    }
    const bool selfMatch = needle.isEmpty() || item->text(0).contains(needle, Qt::CaseInsensitive);
    const bool visible = selfMatch || anyChildMatch;
    item->setHidden(!visible);
    if (!needle.isEmpty() && anyChildMatch)
        item->setExpanded(true);
    return visible;
}
}

HierarchyPanel::HierarchyPanel(
    Arc::Editor::EditorServices& services,
    QWidget* parent)
    : QWidget(parent), services_(services)
{
    using namespace Arc::Editor;

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);

    // Top search + quick action toolbar
    auto* topBar = new QHBoxLayout();
    topBar->setContentsMargins(0, 0, 0, 0);
    topBar->setSpacing(4);

    searchEdit_ = new QLineEdit(this);
    searchEdit_->setObjectName("HierarchySearch");
    searchEdit_->setPlaceholderText(I18n::translate("Filter entities..."));
    searchEdit_->setClearButtonEnabled(true);
    searchEdit_->addAction(
        Icons::icon(Icons::Id::Search, 14, Theme::color(Theme::Colors::textSecondary)),
        QLineEdit::LeadingPosition);
    connect(searchEdit_, &QLineEdit::textChanged, this, [this](const QString&) {
        applySearchFilter();
    });
    topBar->addWidget(searchEdit_, 1);

    addButton_ = new QToolButton(this);
    addButton_->setProperty("hierarchyAdd", true);
    addButton_->setIcon(Icons::icon(Icons::Id::Plus, 14, Theme::color(Theme::Colors::accentPrimary)));
    addButton_->setIconSize(QSize(14, 14));
    addButton_->setToolTip(I18n::translate("+ Entity"));
    addButton_->setPopupMode(QToolButton::InstantPopup);
    addButton_->setFixedSize(26, 24);
    addButton_->setShortcut(QKeySequence(Qt::Key_Insert));

    auto* presetMenu = new QMenu(addButton_);
    connect(presetMenu->addAction(
        Icons::icon(Icons::Id::Entity, 14),
        I18n::translate("Create Empty Entity")), &QAction::triggered, this, [this]() {
        createEntity();
    });
    presetMenu->addSeparator();
    connect(presetMenu->addAction(
        Icons::icon(Icons::Id::TextureAsset, 14, Theme::color(Theme::Colors::axisY)),
        I18n::translate("2D Sprite")), &QAction::triggered, this, [this]() {
        createPresetEntity("Sprite", "Sprite", "Create 2D Sprite");
    });
    connect(presetMenu->addAction(
        Icons::icon(Icons::Id::SceneView, 14, Theme::color(Theme::Colors::accentPrimary)),
        I18n::translate("Camera")), &QAction::triggered, this, [this]() {
        createPresetEntity("Camera", "Camera", "Create Camera");
    });
    connect(presetMenu->addAction(
        Icons::icon(Icons::Id::Cube3D, 14, Theme::color(Theme::Colors::accentSecondary)),
        I18n::translate("3D Mesh")), &QAction::triggered, this, [this]() {
        createPresetEntity("Mesh", "MeshRenderer", "Create 3D Mesh");
    });
    addButton_->setMenu(presetMenu);
    Arc::Editor::addBuiltinPrimitiveMenu(*presetMenu, services_);
    topBar->addWidget(addButton_);

    deleteButton_ = new QToolButton(this);
    deleteButton_->setProperty("dockAction", true);
    deleteButton_->setIcon(Icons::icon(Icons::Id::Trash, 14, Theme::color(Theme::Colors::textSecondary)));
    deleteButton_->setIconSize(QSize(14, 14));
    deleteButton_->setToolTip(I18n::translate("Delete"));
    deleteButton_->setFixedSize(24, 24);
    topBar->addWidget(deleteButton_);

    layout->addLayout(topBar);

    auto* settings = new SettingsEntry(this);
    settings->setObjectName("SceneSettingsEntry");
    settings->setAutoRaise(true);
    settings->setFocusPolicy(Qt::StrongFocus);
    settings->setIcon(Icons::icon(Icons::Id::Settings, 14, Theme::color(Theme::Colors::textSecondary)));
    settings->setIconSize(QSize(14, 14));
    settings->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    settings->setText(I18n::translate("Scene settings"));
    settings->setFixedHeight(24);
    settings->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(settings);

    auto* hierarchyTree = new HierarchyTree(this);
    tree_ = hierarchyTree;
    tree_->setObjectName("HierarchyTree");
    tree_->setHeaderHidden(true);
    tree_->setIconSize(QSize(14, 14));
    tree_->setUniformRowHeights(true);
    tree_->setIndentation(14);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setEditTriggers(QAbstractItemView::EditKeyPressed);
    tree_->setExpandsOnDoubleClick(false);
    tree_->header()->setStretchLastSection(true);
    tree_->setDragDropMode(QAbstractItemView::InternalMove);
    tree_->setDefaultDropAction(Qt::MoveAction);
    tree_->setDropIndicatorShown(true);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setToolTip(I18n::translate("Drop onto an entity to parent; drop on empty space to make a root."));
    hierarchyTree->canEdit = [this] { return services_.isEditing(); };
    hierarchyTree->reparent = [this](const QString& childText, const QString& parentText) {
        const auto child = Arc::Core::Uuid::parse(childText.toStdString());
        if (!child) return false;
        std::optional<Arc::Scene::Entity> parent;
        if (!parentText.isEmpty())
        {
            const auto id = Arc::Core::Uuid::parse(parentText.toStdString());
            if (!id) return false;
            parent = Arc::Scene::Entity{*id};
        }
        return reparentEntity({*child}, parent);
    };
    connect(tree_, &QWidget::customContextMenuRequested, this, &HierarchyPanel::showContextMenu);
    layout->addWidget(tree_, 1);

    // Bottom compact parent attachment footer
    auto* divider = new QFrame(this);
    divider->setFrameShape(QFrame::HLine);
    layout->addWidget(divider);

    auto* parentLayout = new QHBoxLayout();
    parentLayout->setContentsMargins(0, 0, 0, 0);
    parentLayout->setSpacing(4);
    auto* parentLabel = new QLabel(I18n::translate("Parent"), this);
    parentLabel->setProperty("muted", true);
    parentLayout->addWidget(parentLabel);
    parentPicker_ = new QComboBox(this);
    parentPicker_->setObjectName("HierarchyParentPicker");
    Theme::configureComboBox(parentPicker_);
    parentLayout->addWidget(parentPicker_, 1);
    layout->addLayout(parentLayout);

    auto* attachRow = new QHBoxLayout();
    attachRow->setContentsMargins(0, 0, 0, 0);
    attachRow->setSpacing(4);
    attachmentPicker_ = new QComboBox(this);
    attachmentPicker_->setObjectName("HierarchyAttachmentRule");
    Theme::configureComboBox(attachmentPicker_);
    attachmentPicker_->addItem(I18n::translate("Keep World Transform"));
    attachmentPicker_->addItem(I18n::translate("Keep Local Transform"));
    attachRow->addWidget(attachmentPicker_, 1);

    detachButton_ = new QPushButton(I18n::translate("Make Root"), this);
    detachButton_->setObjectName("HierarchyMakeRoot");
    attachRow->addWidget(detachButton_);
    layout->addLayout(attachRow);

    attachmentStatus_ = new QLabel(this);
    attachmentStatus_->setObjectName("HierarchyAttachmentStatus");
    attachmentStatus_->setProperty("warningBanner", true);
    attachmentStatus_->setWordWrap(true);
    attachmentStatus_->hide();
    layout->addWidget(attachmentStatus_);

    connect(parentPicker_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (refreshing_ || index < 0) return;
        const auto child = services_.selectedEntity();
        if (!child) return;
        const auto text = parentPicker_->itemData(index).toString();
        std::optional<Arc::Scene::Entity> parent;
        if (!text.isEmpty())
        {
            const auto id = Arc::Core::Uuid::parse(text.toStdString());
            if (!id) return;
            parent = Arc::Scene::Entity{*id};
        }
        static_cast<void>(reparentEntity(*child, parent));
    });
    connect(detachButton_, &QPushButton::clicked, this, [this] {
        if (const auto child = services_.selectedEntity())
            static_cast<void>(reparentEntity(*child, std::nullopt));
    });

    auto* deleteShortcut = new QShortcut(QKeySequence::Delete, tree_);
    deleteShortcut->setContext(Qt::WidgetShortcut);
    connect(deleteShortcut, &QShortcut::activated, this, &HierarchyPanel::deleteSelectedEntity);

    connect(addButton_, &QToolButton::clicked, this, [this]() { createEntity(); });
    connect(deleteButton_, &QToolButton::clicked, this, [this]() { deleteSelectedEntity(); });
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (refreshing_) return;
        std::vector<Arc::Scene::Entity> selected;
        for (auto* item : tree_->selectedItems())
            if (auto e = entityFromItem(item)) selected.push_back(*e);
        if (auto primary = entityFromItem(tree_->currentItem());
            primary && std::find(selected.begin(), selected.end(), *primary) != selected.end())
        {
            std::erase(selected, *primary);
            selected.push_back(*primary);
        }
        static_cast<void>(services_.selectEntities(std::move(selected)));
    });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this,
        [this](QTreeWidgetItem* item, int) {
            if (refreshing_ || item == nullptr)
                return;
            const auto entity = entityFromItem(item);
            if (!entity.has_value())
                return;
            if (services_.selectedEntity() != entity)
                static_cast<void>(services_.selectEntity(*entity));
            if (entityDoubleClickHandler_)
                entityDoubleClickHandler_(*entity);
        });
    connect(tree_, &QTreeWidget::itemChanged, this,
        [this](QTreeWidgetItem* item, int) {
            if (refreshing_)
                return;
            const auto entity = entityFromItem(item);
            if (!entity.has_value())
                return;
            const std::string name = item->text(0).trimmed().toStdString();
            if (services_.editScene().entityName(*entity) != name)
            {
                static_cast<void>(services_.executeCommand(
                    std::make_unique<Arc::Editor::RenameEntityCommand>(*entity, name)));
            }
        });

    sceneListener_ = services_.onEditSceneChanged(
        [this](const Arc::Scene::Scene&) {
            if (display_) display_->invalidateSnapshot();
            scheduleRefresh();
        });
    selectionListener_ = services_.onSelectionChanged(
        [this](std::optional<Arc::Scene::Entity>) { scheduleRefresh(); });
    modeListener_ = services_.onModeChanged(
        [this](Arc::Editor::EditorMode) { scheduleRefresh(); });
    refresh();
}

void HierarchyPanel::installSceneDisplay(QMenu& menu, const std::filesystem::path& settings, bool legacy,
    std::function<Arc::Core::Uuid()> asset, std::function<void()> invalidate, std::function<void(QString)> notify)
{
    display_ = new Arc::Editor::SceneDisplay(services_,*tree_,menu,settings,legacy,
                                           std::move(asset),std::move(invalidate),std::move(notify));
    tree_->setItemDelegate(new Arc::Editor::SceneDisplayRows(*tree_,*display_));
}

std::shared_ptr<const Arc::Scene::ViewportFilter> HierarchyPanel::sceneFilter() const
{
    return display_ ? display_->snapshot() : nullptr;
}

void HierarchyPanel::syncSceneDisplay()
{
    if (display_) display_->refresh();
}

HierarchyPanel::~HierarchyPanel()
{
    services_.removeListener(sceneListener_);
    services_.removeListener(selectionListener_);
    services_.removeListener(modeListener_);
}

void HierarchyPanel::setEntityDoubleClickHandler(std::function<void(Arc::Scene::Entity)> handler)
{
    entityDoubleClickHandler_ = std::move(handler);
}

void HierarchyPanel::applySearchFilter()
{
    if (tree_ == nullptr || searchEdit_ == nullptr)
        return;
    const QString needle = searchEdit_->text().trimmed();
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        filterTreeRecursive(tree_->topLevelItem(i), needle);
}

void HierarchyPanel::refresh()
{
    refreshPending_ = false;
    refreshing_ = true;
    const QSignalBlocker blocker(tree_);
    const QSignalBlocker parentBlocker(parentPicker_);
    QSet<QString> expanded;
    const bool sameDocument = documentGeneration_ == services_.documentGeneration();
    if (sameDocument)
        for (QTreeWidgetItemIterator it(tree_); *it; ++it)
            if ((*it)->isExpanded()) expanded.insert((*it)->data(0, Qt::UserRole).toString());
    const int scrollPosition = sameDocument ? tree_->verticalScrollBar()->value() : 0;
    documentGeneration_ = services_.documentGeneration();
    tree_->clear();
    parentPicker_->clear();

    const auto entities = services_.editScene().entities();
    std::unordered_map<Arc::Core::Uuid, QTreeWidgetItem*> items;
    items.reserve(entities.size());
    for (const auto entity : entities)
    {
        auto* item = new QTreeWidgetItem();
        item->setText(0, QString::fromStdString(std::string(services_.editScene().entityName(entity))));
        item->setIcon(0, entityIconFor(services_.editScene(), entity));
        item->setData(0, Qt::UserRole, QString::fromStdString(entity.id.toString()));
        auto flags = item->flags() & ~(Qt::ItemIsEditable | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled);
        if (services_.isEditing())
        {
            flags |= Qt::ItemIsEditable | Qt::ItemIsDropEnabled;
            if (services_.prefabRoot() != entity) flags |= Qt::ItemIsDragEnabled;
        }
        item->setFlags(flags);
        items.emplace(entity.id, item);
    }

    for (const auto entity : entities)
    {
        QTreeWidgetItem* item = items.at(entity.id);
        const auto& transform = services_.editScene()
                                    .getComponent<Arc::Scene::TransformComponent>(entity);
        const auto parent = transform.parent;
        const auto foundParent = parent.has_value() ? items.find(*parent) : items.end();
        if (foundParent != items.end())
            foundParent->second->addChild(item);
        else
            tree_->addTopLevelItem(item);
    }

    const auto selected = services_.selectedEntity();
    if (selected.has_value())
    {
        const auto found = items.find(selected->id);
        if (found != items.end())
            tree_->setCurrentItem(found->second);
    }
    for (auto e : services_.selectedEntities())
        if (const auto found = items.find(e.id); found != items.end()) found->second->setSelected(true);
    // Restore after selection: selecting a hidden descendant must not reopen a
    // branch the user collapsed. Newly opened documents start fully collapsed.
    for (QTreeWidgetItemIterator it(tree_); *it; ++it)
        (*it)->setExpanded(expanded.contains((*it)->data(0, Qt::UserRole).toString()));
    applySearchFilter();
    tree_->verticalScrollBar()->setValue(scrollPosition);

    const bool editable = services_.isEditing();
    if (!services_.isPrefabDocument()) parentPicker_->addItem(Arc::Editor::I18n::translate("(Scene Root)"), QString());
    std::optional<Arc::Core::Uuid> currentParent;
    if (selected && services_.editScene().isAlive(*selected))
    {
        currentParent = services_.editScene().getComponent<Arc::Scene::TransformComponent>(*selected).parent;
        for (const auto candidate : entities)
            if (!wouldCycle(services_.editScene(), *selected, candidate))
                parentPicker_->addItem(QString::fromStdString(std::string(services_.editScene().entityName(candidate)))
                    + " [" + QString::fromStdString(candidate.id.toString()) + "]",
                    QString::fromStdString(candidate.id.toString()));
    }
    parentPicker_->setCurrentIndex(parentPicker_->findData(currentParent
        ? QString::fromStdString(currentParent->toString()) : QString()));
    const bool canReparent = editable && selected && services_.prefabRoot() != selected;
    parentPicker_->setEnabled(canReparent);
    attachmentPicker_->setEnabled(canReparent);
    detachButton_->setEnabled(canReparent && currentParent && !services_.isPrefabDocument());
    addButton_->setEnabled(editable);
    deleteButton_->setEnabled(editable && selected.has_value());
    tree_->setEnabled(editable || !entities.empty());
    refreshing_ = false;
}

void HierarchyPanel::showContextMenu(const QPoint& localPos)
{
    using namespace Arc::Editor;

    QTreeWidgetItem* clickedItem = tree_->itemAt(localPos);
    std::optional<Arc::Scene::Entity> clickedEntity = entityFromItem(clickedItem);
    if (clickedItem != nullptr && !clickedItem->isSelected())
    {
        tree_->clearSelection();
        tree_->setCurrentItem(clickedItem);
        clickedItem->setSelected(true);
    }

    const bool editable = services_.isEditing();
    const auto selected = services_.selectedEntity();
    const std::optional<Arc::Scene::Entity> presetParent = clickedEntity.has_value()
        ? clickedEntity
        : (services_.isPrefabDocument() ? services_.prefabRoot() : std::nullopt);

    QMenu menu(this);

    if (clickedEntity && display_)
    {
        auto* section = menu.addMenu(I18n::translate("Scene Viewport"));
        section->setObjectName("HierarchySceneViewport");
        display_->populate(*section,services_.selectedEntities(),true);
        menu.addSeparator();
    }

    auto* createEmpty = menu.addAction(
        Icons::icon(Icons::Id::Plus, 14),
        I18n::translate("Create Empty Entity"));
    createEmpty->setEnabled(editable);
    connect(createEmpty, &QAction::triggered, this, [this]() { createEntity(); });

    if (clickedEntity.has_value())
    {
        auto* createChild = menu.addAction(
            Icons::icon(Icons::Id::Hierarchy, 14),
            I18n::translate("Create Child Entity"));
        createChild->setEnabled(editable);
        connect(createChild, &QAction::triggered, this, [this, clickedEntity]() {
            createEntity(clickedEntity);
        });
    }

    auto* presetSubmenu = menu.addMenu(I18n::translate("Create Preset"));
    presetSubmenu->setEnabled(editable);
    connect(presetSubmenu->addAction(
        Icons::icon(Icons::Id::TextureAsset, 14, Theme::color(Theme::Colors::axisY)),
        I18n::translate("2D Sprite")), &QAction::triggered, this, [this, presetParent]() {
        createPresetEntity("Sprite", "Sprite", "Create 2D Sprite", presetParent);
    });
    connect(presetSubmenu->addAction(
        Icons::icon(Icons::Id::SceneView, 14, Theme::color(Theme::Colors::accentPrimary)),
        I18n::translate("Camera")), &QAction::triggered, this, [this, presetParent]() {
        createPresetEntity("Camera", "Camera", "Create Camera", presetParent);
    });
    connect(presetSubmenu->addAction(
        Icons::icon(Icons::Id::Cube3D, 14, Theme::color(Theme::Colors::accentSecondary)),
        I18n::translate("3D Mesh")), &QAction::triggered, this, [this, presetParent]() {
        createPresetEntity("Mesh", "MeshRenderer", "Create 3D Mesh", presetParent);
    });
    Arc::Editor::addBuiltinPrimitiveMenu(*presetSubmenu, services_, presetParent);

    menu.addSeparator();

    if (clickedItem != nullptr && clickedEntity.has_value())
    {
        auto* renameAction = menu.addAction(I18n::translate("Rename (F2)"));
        renameAction->setEnabled(editable);
        connect(renameAction, &QAction::triggered, this, [this, clickedItem]() {
            tree_->editItem(clickedItem, 0);
        });
    }

    QWidget* topWin = window();
    auto addWindowAction = [&](const char* objName, bool requireSelection) {
        if (topWin == nullptr)
            return;
        if (auto* act = topWin->findChild<QAction*>(QLatin1String(objName)))
        {
            auto* proxy = menu.addAction(act->text());
            proxy->setEnabled(editable && (!requireSelection || selected.has_value()));
            connect(proxy, &QAction::triggered, act, &QAction::trigger);
        }
    };
    addWindowAction("CopyEntityAction", true);
    addWindowAction("PasteEntityAction", false);
    addWindowAction("DuplicateEntityAction", true);

    if (selected.has_value())
    {
        auto* makeRoot = menu.addAction(I18n::translate("Make Root"));
        makeRoot->setEnabled(detachButton_->isEnabled());
        connect(makeRoot, &QAction::triggered, this, [this, selected]() {
            static_cast<void>(reparentEntity(*selected, std::nullopt));
        });
    }

    // Preserve any externally injected actions (e.g. Save Selection as Prefab...)
    const QList<QAction*> externalActions = actions();
    if (!externalActions.isEmpty())
    {
        menu.addSeparator();
        for (QAction* external : externalActions)
            menu.addAction(external);
    }

    if (selected.has_value())
    {
        menu.addSeparator();
        auto* delAction = menu.addAction(
            Icons::icon(Icons::Id::Trash, 14, Theme::color(Theme::Colors::statusError)),
            I18n::translate("Delete"));
        delAction->setEnabled(deleteButton_->isEnabled());
        connect(delAction, &QAction::triggered, this, &HierarchyPanel::deleteSelectedEntity);
    }

    menu.exec(tree_->viewport()->mapToGlobal(localPos));
}

bool HierarchyPanel::reparentEntity(
    Arc::Scene::Entity child, std::optional<Arc::Scene::Entity> parent)
{
    const auto fail = [this](const QString& message) {
        attachmentStatus_->setText(message);
        attachmentStatus_->show();
        scheduleRefresh();
        return false;
    };
    auto& scene = services_.editScene();
    if (!services_.isEditing() || !scene.isAlive(child) || (parent && !scene.isAlive(*parent)))
        return fail("Parent changes require a live entity in Edit mode.");
    if (services_.isPrefabDocument() && (services_.prefabRoot() == child || !parent))
        return fail("Keep the Prefab root fixed and its children inside the Prefab.");
    if (parent && wouldCycle(scene, child, *parent))
        return fail("An entity cannot be parented to itself or its descendants.");
    if (parent && (scene.hasComponent<Arc::Scene::RigidBody2DComponent>(child)
        || scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(child)))
        return fail("Box2D entities must stay at the scene root. Parent a visual Sprite instead.");
    const auto parentId = parent ? std::optional<Arc::Core::Uuid>(parent->id) : std::nullopt;
    if (scene.getComponent<Arc::Scene::TransformComponent>(child).parent == parentId) return true;
    const auto rule = attachmentPicker_->currentIndex() == 0
        ? Arc::Scene::Scene::AttachmentRule::KeepWorld : Arc::Scene::Scene::AttachmentRule::KeepLocal;
    if (!services_.executeCommand(std::make_unique<Arc::Editor::ReparentEntityCommand>(child, parent, rule)))
        return fail("Cannot preserve this world transform (shear or singular scale). Check the parent or choose Keep Local Transform.");
    attachmentStatus_->clear();
    attachmentStatus_->hide();
    static_cast<void>(services_.selectEntity(child));
    scheduleRefresh();
    return true;
}

void HierarchyPanel::scheduleRefresh()
{
    if (refreshPending_)
        return;
    refreshPending_ = true;
    QTimer::singleShot(0, this, [this]() { refresh(); });
}

void HierarchyPanel::createEntity(const std::optional<Arc::Scene::Entity> explicitParent)
{
    if (!services_.isEditing())
        return;
    const auto parent = explicitParent.has_value()
        ? explicitParent
        : (services_.isPrefabDocument()
            ? (services_.selectedEntity() ? services_.selectedEntity() : services_.prefabRoot())
            : std::nullopt);
    auto command = std::make_unique<Arc::Editor::CreateEntityCommand>("Entity", parent);
    auto* commandView = command.get();
    if (services_.executeCommand(std::move(command)) && commandView->createdEntity().has_value())
        static_cast<void>(services_.selectEntity(commandView->createdEntity()));
}

void HierarchyPanel::createPresetEntity(
    const std::string& entityName,
    const std::string& componentId,
    const std::string& transactionLabel,
    const std::optional<Arc::Scene::Entity> explicitParent)
{
    if (!services_.isEditing())
        return;
    const auto parent = explicitParent.has_value()
        ? explicitParent
        : (services_.isPrefabDocument()
            ? (services_.selectedEntity() ? services_.selectedEntity() : services_.prefabRoot())
            : std::nullopt);

    if (!services_.beginTransaction(transactionLabel))
        return;

    auto createCmd = std::make_unique<Arc::Editor::CreateEntityCommand>(entityName, parent);
    auto* createView = createCmd.get();
    bool ok = services_.executeCommand(std::move(createCmd)) && createView->createdEntity().has_value();
    std::optional<Arc::Scene::Entity> created = ok ? createView->createdEntity() : std::nullopt;
    if (ok && !componentId.empty())
    {
        ok = services_.executeCommand(
            std::make_unique<Arc::Editor::AddComponentCommand>(*created, componentId));
    }

    if (ok)
    {
        static_cast<void>(services_.commitTransaction());
        static_cast<void>(services_.selectEntity(created));
    }
    else
    {
        static_cast<void>(services_.cancelTransaction());
    }
}

void HierarchyPanel::deleteSelectedEntity()
{
    if (services_.selectedEntities().size() > 1)
    {
        const auto selected = services_.selectedEntities();
        std::string error;
        if (services_.prefabRoot() && std::find(selected.begin(), selected.end(), *services_.prefabRoot()) != selected.end())
            return;
        static_cast<void>(Arc::Editor::executeLevelEdit(services_, "Delete Selection", [selected](auto& scene, auto& selection, auto& error) {
            selection.clear();
            return Arc::Editor::eraseTargets(scene, selected, error);
        }, error));
        return;
    }
    const auto selected = services_.selectedEntity();
    if (services_.isEditing() && selected.has_value() && (!services_.isPrefabDocument() || selected != services_.prefabRoot()))
    {
        static_cast<void>(services_.executeCommand(
            std::make_unique<Arc::Editor::DeleteEntityCommand>(*selected)));
    }
}

std::optional<Arc::Scene::Entity> HierarchyPanel::entityFromItem(
    const QTreeWidgetItem* item)
{
    if (item == nullptr)
        return std::nullopt;
    const auto id = Arc::Core::Uuid::parse(item->data(0, Qt::UserRole).toString().toStdString());
    if (!id.has_value())
        return std::nullopt;
    return Arc::Scene::Entity{*id};
}

#include "AnimationGraphSmoke.inl"
#include "ReplayUi.inl"
