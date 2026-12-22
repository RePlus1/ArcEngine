#include "EditorTreeBranches.h"
#include "AssetImportDialog.h"
#include "AssetsPanel.h"
#include "AssetBrowserViews.h"
#include <QKeyEvent>
#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorSettings.h"
#include "EditorTheme.h"
#include "LogicGraphDialog.h"

#include <Arc/Animation/Flipbook.h>
#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Core/SurfaceMaterial.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Assets/AssetFileOperations.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scene/SceneSerializer.h>

#include <QAction>
#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPixmap>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QSizePolicy>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QVBoxLayout>
#include <QVariant>

#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
constexpr auto AssetUuidMimeType = "application/x-arc-asset-uuid";
constexpr auto AssetUuidsMimeType = "application/x-arc-asset-uuids";
constexpr auto AssetFoldersMimeType = "application/x-arc-asset-folders";
constexpr int FolderRole = Qt::UserRole + 3;

class AssetTreeItem final : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem& other) const override
    {
        const bool folder = data(0, FolderRole).toBool();
        if (folder != other.data(0, FolderRole).toBool())
            return folder;
        return QTreeWidgetItem::operator<(other);
    }
};

class AssetTreeWidget final : public Arc::Editor::EditorBranches<QTreeWidget>
{
public:
    using Arc::Editor::EditorBranches<QTreeWidget>::EditorBranches;

    std::function<bool()> canAcceptExternalDrop;
    std::function<void(std::vector<std::filesystem::path>, QTreeWidgetItem*)> externalFilesDropped;

protected:
    QStringList mimeTypes() const override
    {
        QStringList types = QTreeWidget::mimeTypes();
        types.push_back(AssetUuidMimeType);
        types.push_back(AssetUuidsMimeType);
        types.push_back(AssetFoldersMimeType);
        types.push_back(QStringLiteral("text/uri-list"));
        return types;
    }

    QMimeData* mimeData(const QList<QTreeWidgetItem*>& items) const override
    {
        QMimeData* data = QTreeWidget::mimeData(items);
        if (!items.empty())
        {
            const QString firstId = items.front()->data(0, Qt::UserRole + 2).toString();
            if (!firstId.isEmpty())
                data->setData(AssetUuidMimeType, firstId.toUtf8());

            QStringList uuids;
            QStringList folders;
            for (QTreeWidgetItem* item : items)
            {
                if (item == nullptr)
                    continue;
                if (item->data(0, FolderRole).toBool())
                {
                    const QString folderRel = item->data(0, Qt::UserRole + 1).toString();
                    if (!folderRel.isEmpty())
                        folders.push_back(folderRel);
                }
                else
                {
                    const QString id = item->data(0, Qt::UserRole + 2).toString();
                    if (!id.isEmpty())
                        uuids.push_back(id);
                }
            }
            if (!uuids.isEmpty())
            {
                if (!data->hasFormat(AssetUuidMimeType))
                    data->setData(AssetUuidMimeType, uuids.front().toUtf8());
                data->setData(AssetUuidsMimeType, uuids.join(QChar('\n')).toUtf8());
            }
            if (!folders.isEmpty())
                data->setData(AssetFoldersMimeType, folders.join(QChar('\n')).toUtf8());
        }
        return data;
    }

    static bool hasExternalLocalFiles(const QMimeData* mime)
    {
        if (mime == nullptr
            || mime->hasFormat(AssetUuidMimeType)
            || mime->hasFormat(AssetUuidsMimeType)
            || mime->hasFormat(AssetFoldersMimeType)
            || !mime->hasUrls())
            return false;
        for (const QUrl& url : mime->urls())
        {
            if (url.isLocalFile() && !url.toLocalFile().isEmpty())
                return true;
        }
        return false;
    }

    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event != nullptr
            && canAcceptExternalDrop
            && canAcceptExternalDrop()
            && hasExternalLocalFiles(event->mimeData()))
        {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            return;
        }
        event->ignore();
    }

    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (event != nullptr
            && canAcceptExternalDrop
            && canAcceptExternalDrop()
            && hasExternalLocalFiles(event->mimeData()))
        {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            return;
        }
        event->ignore();
    }

    void dropEvent(QDropEvent* event) override
    {
        if (event == nullptr
            || !canAcceptExternalDrop
            || !canAcceptExternalDrop()
            || !hasExternalLocalFiles(event->mimeData()))
        {
            if (event != nullptr)
                event->ignore();
            return;
        }
        std::vector<std::filesystem::path> sources;
        for (const QUrl& url : event->mimeData()->urls())
        {
            if (url.isLocalFile())
            {
                const QString localPath = url.toLocalFile();
                if (!localPath.isEmpty())
                    sources.emplace_back(localPath.toStdWString());
            }
        }
        if (sources.empty())
        {
            event->ignore();
            return;
        }
        QTreeWidgetItem* dropItem = itemAt(event->position().toPoint());
        event->setDropAction(Qt::CopyAction);
        event->accept();
        if (externalFilesDropped)
            externalFilesDropped(std::move(sources), dropItem);
    }
};

bool isPathWithin(const std::filesystem::path& root, const std::filesystem::path& candidate)
{
    std::error_code ec;
    const auto normRoot = std::filesystem::weakly_canonical(root, ec);
    if (ec) return false;
    const auto normCand = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) return false;
    const auto rel = normCand.lexically_relative(normRoot);
    return !rel.empty() && !rel.is_absolute() && *rel.begin() != "..";
}

bool isSafeFilename(const QString& name)
{
    if (name.isEmpty() || name == "." || name == "..")
        return false;
    for (const QChar c : name)
    {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?'
            || c == '"' || c == '<' || c == '>' || c == '|')
            return false;
    }
    return true;
}

bool isValidIdentifier(const QString& name, const bool requireLeadingAlpha)
{
    if (name.isEmpty() || name.size() > 64)
        return false;
    if (requireLeadingAlpha && !(name[0].unicode() < 128 && name[0].isLetter()))
        return false;
    return std::all_of(name.begin(), name.end(), [](QChar c) {
        return c.unicode() < 128 && (c.isLetterOrNumber() || c == QChar('_'));
    });
}

QIcon assetCategoryIcon(const Arc::Assets::AssetRecord& record)
{
    using namespace Arc::Editor;
    using Type = Arc::Assets::AssetType;
    switch (record.type)
    {
    case Type::Scene:
        return Icons::icon(Icons::Id::SceneAsset, 64, Theme::color(Theme::Colors::accentPrimary));
    case Type::Prefab:
        return Icons::icon(Icons::Id::PrefabAsset, 64, Theme::color(Theme::Colors::accentSecondary));
    case Type::Script:
        return Icons::icon(Icons::Id::ScriptAsset, 64, Theme::color(Theme::Colors::axisY));
    case Type::Model:
        return Icons::icon(Icons::Id::ModelAsset, 64, Theme::color(Theme::Colors::accentSecondary));
    case Type::Texture:
        return Icons::icon(Icons::Id::TextureAsset, 64, Theme::color(Theme::Colors::accentPrimary));
    case Type::Audio:
        return Icons::icon(Icons::Id::AudioAsset, 64, Theme::color(Theme::Colors::statusWarn));
    case Type::Material:
        return Icons::icon(Icons::Id::MaterialAsset, 64, Theme::color(Theme::Colors::accentPrimary));
    case Type::Flipbook:
        return Icons::icon(Icons::Id::Play, 64, Theme::color(Theme::Colors::accentSecondary));
    case Type::Skeleton:
        return Icons::icon(Icons::Id::SkeletonAsset, 64, Theme::color(Theme::Colors::statusWarn));
    case Type::SkinnedMesh:
        return Icons::icon(Icons::Id::SkinnedMeshAsset, 64, Theme::color(Theme::Colors::accentPrimary));
    case Type::AnimationClip:
        return Icons::icon(Icons::Id::AnimationClipAsset, 64, Theme::color(Theme::Colors::axisY));
    case Type::AnimationGraph:
        return Icons::icon(Icons::Id::AnimationGraphAsset, 64, Theme::color(Theme::Colors::accentSecondary));
    default:
        return Icons::icon(Icons::Id::FileGeneric, 64, Theme::color(Theme::Colors::textSecondary));
    }
}

QString assetTypeDisplayName(const Arc::Assets::AssetType type, const std::filesystem::path& file)
{
    using namespace Arc::Editor;
    using Type = Arc::Assets::AssetType;
    switch (type)
    {
    case Type::Scene: return I18n::translate("Scene");
    case Type::Prefab: return I18n::translate("Prefab");
    case Type::Script: return I18n::translate("Lua Script");
    case Type::Flipbook: return I18n::translate("Flipbook");
    case Type::AnimationGraph: return I18n::translate("Animation Graph");
    case Type::Model: return I18n::translate("Model");
    case Type::Texture: return I18n::translate("Texture");
    case Type::Audio: return I18n::translate("Audio");
    case Type::Font: return I18n::translate("Font");
    case Type::Skeleton: return I18n::translate("Skeleton");
    case Type::SkinnedMesh: return I18n::translate("Skinned Mesh");
    case Type::AnimationClip: return I18n::translate("Animation Clip");
    case Type::Material: return I18n::translate("Material");
    case Type::CollisionMesh: return I18n::translate("Collision Mesh");
    default:
    {
        const QString ext = QString::fromStdWString(file.extension().wstring());
        return ext.isEmpty() ? I18n::translate("Asset") : ext;
    }
    }
}

bool filterAssetTreeRecursive(QTreeWidgetItem* item, const QString& needle)
{
    if (item == nullptr)
        return false;
    bool anyChildMatch = false;
    for (int i = 0; i < item->childCount(); ++i)
    {
        if (filterAssetTreeRecursive(item->child(i), needle))
            anyChildMatch = true;
    }
    const bool selfMatch = needle.isEmpty()
        || item->text(0).contains(needle, Qt::CaseInsensitive)
        || item->text(1).contains(needle, Qt::CaseInsensitive);
    const bool visible = selfMatch || anyChildMatch;
    item->setHidden(!visible);
    if (!needle.isEmpty() && anyChildMatch)
        item->setExpanded(true);
    return visible;
}
}

#include "AssetsBrowser.inl"

AssetsPanel::AssetsPanel(
    std::filesystem::path assetRoot,
    Arc::Assets::AssetRegistry& registry,
    QWidget* parent)
    : QWidget(parent)
    , assetRoot_(std::move(assetRoot))
    , registry_(registry)
{
    using namespace Arc::Editor;

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 2, 4, 2);
    layout->setSpacing(2);

    auto* topBar = new QHBoxLayout();
    topBar->setContentsMargins(0, 0, 0, 0);
    topBar->setSpacing(4);

    const QString fullPath = QString::fromStdWString(assetRoot_.wstring());

    // + New dropdown button
    auto* newButton = new QToolButton(this);
    newButton->setIcon(Icons::icon(Icons::Id::Plus, 13, Theme::color(Theme::Colors::accentPrimary)));
    newButton->setText(I18n::translate("New"));
    newButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    newButton->setPopupMode(QToolButton::InstantPopup);
    newButton->setFixedHeight(22);
    auto* newButtonMenu = new QMenu(newButton);
    connect(newButtonMenu, &QMenu::aboutToShow, this, [this, newButtonMenu]() {
        newButtonMenu->clear();
        populateNewAssetMenu(*newButtonMenu, resolveTargetDirectory(nullptr));
    });
    newButton->setMenu(newButtonMenu);
    topBar->addWidget(newButton);

    // Persistent Import Files / Folder actions shared by top bar and context menu
    importFilesAction_ = new QAction(
        Icons::icon(Icons::Id::NewFile, 13, Theme::color(Theme::Colors::accentPrimary)),
        I18n::translate("Import Files..."),
        this);
    importFilesAction_->setObjectName("AssetsImportFiles");
    addAction(importFilesAction_);
    connect(importFilesAction_, &QAction::triggered, this, [this]() {
        const std::filesystem::path targetDir = contextImportTargetDir_.has_value()
            ? *contextImportTargetDir_
            : resolveTargetDirectory(nullptr);
        openImportFilePicker(targetDir);
    });

    importFolderAction_ = new QAction(
        Icons::icon(Icons::Id::OpenFolder, 13, Theme::color(Theme::Colors::statusWarn)),
        I18n::translate("Import Folder..."),
        this);
    importFolderAction_->setObjectName("AssetsImportFolder");
    addAction(importFolderAction_);
    connect(importFolderAction_, &QAction::triggered, this, [this]() {
        const std::filesystem::path targetDir = contextImportTargetDir_.has_value()
            ? *contextImportTargetDir_
            : resolveTargetDirectory(nullptr);
        openImportFolderPicker(targetDir);
    });

    newFlipbookAction_ = new QAction(
        Icons::icon(Icons::Id::Play, 14, Theme::color(Theme::Colors::accentSecondary)),
        I18n::translate("New Flipbook (.arcflipbook)..."),
        this);
    newFlipbookAction_->setObjectName("AssetsNewFlipbook");
    addAction(newFlipbookAction_);
    connect(newFlipbookAction_, &QAction::triggered, this, [this]() {
        if (!editingEnabled_ || newFlipbookDialogOpen_ || (sessionCheckHandler_ && !sessionCheckHandler_()))
            return;
        const auto targetDir=assetRoot_/"Animations";
        QPointer<AssetsPanel> safePanel(this);
        QTimer::singleShot(0, this, [this, safePanel, targetDir]() {
            if (!safePanel || newFlipbookDialogOpen_ || !editingEnabled_)
                return;
            if (sessionCheckHandler_ && !sessionCheckHandler_())
                return;
            createNewFlipbookAsset(targetDir);
        });
    });

    newMaterialAction_=new QAction(Icons::icon(Icons::Id::MaterialAsset,14),I18n::translate("New Material"),this);
    newMaterialAction_->setObjectName("AssetsNewMaterial");
    addAction(newMaterialAction_);
    connect(newMaterialAction_,&QAction::triggered,this,[this]{
        if(!editingEnabled_||!documentContextProvider_)return;
        const auto target=assetRoot_/"Materials";
        QTimer::singleShot(0,this,[this,target,doc=documentContextProvider_()]{
            if(documentContextProvider_ && doc==documentContextProvider_())createMaterial(target);
        });
    });
    newAnimationGraphAction_ = new QAction(
        Icons::icon(Icons::Id::AnimationGraphAsset, 14, Theme::color(Theme::Colors::accentSecondary)),
        I18n::translate("New Animation Graph (.arcanimgraph)..."),
        this);
    newAnimationGraphAction_->setObjectName("AssetsNewAnimationGraph");
    addAction(newAnimationGraphAction_);
    connect(newAnimationGraphAction_, &QAction::triggered, this, [this]() {
        if (!editingEnabled_ || newAnimationGraphDialogOpen_ || (sessionCheckHandler_ && !sessionCheckHandler_()))
            return;
        const auto targetDir=assetRoot_/"Animations";
        QPointer<AssetsPanel> safePanel(this);
        QTimer::singleShot(0, this, [this, safePanel, targetDir]() {
            if (!safePanel || newAnimationGraphDialogOpen_ || !editingEnabled_)
                return;
            if (sessionCheckHandler_ && !sessionCheckHandler_())
                return;
            createNewAnimationGraphAsset(targetDir);
        });
    });

    auto* importButton = new QToolButton(this);
    importButton->setIcon(Icons::icon(Icons::Id::OpenFolder, 13, Theme::color(Theme::Colors::accentPrimary)));
    importButton->setText(I18n::translate("Import"));
    importButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    importButton->setPopupMode(QToolButton::InstantPopup);
    importButton->setFixedHeight(22);
    auto* importMenu = new QMenu(importButton);
    importMenu->addAction(importFilesAction_);
    importMenu->addAction(importFolderAction_);
    importButton->setMenu(importMenu);
    topBar->addWidget(importButton);
    updateImportActionState();

    // Real-time search filter
    searchEdit_ = new QLineEdit(this);
    searchEdit_->setObjectName("AssetsSearch");
    searchEdit_->setProperty("compact", true);
    searchEdit_->setFixedHeight(22);
    searchEdit_->setPlaceholderText(I18n::translate("Filter assets..."));
    searchEdit_->setClearButtonEnabled(true);
    searchEdit_->addAction(
        Icons::icon(Icons::Id::Search, 14, Theme::color(Theme::Colors::textSecondary)),
        QLineEdit::LeadingPosition);
    connect(searchEdit_, &QLineEdit::textChanged, this, [this](const QString&) {
        applySearchFilter();
        if(browser_)browser_->search();
    });
    topBar->addWidget(searchEdit_, 1);

    // Thumbnail size preset selector (20px / 40px / 64px, default 20px)
    auto* sizeCombo = new QComboBox(this);
    sizeCombo->setObjectName("AssetsThumbnailSize");
    Theme::configureComboBox(sizeCombo, 12, 160);
    sizeCombo->setProperty("compact", true);
    sizeCombo->setFixedHeight(22);
    sizeCombo->addItem(I18n::translate("Small Icons"), 20);
    sizeCombo->addItem(I18n::translate("Medium Icons"), 40);
    sizeCombo->addItem(I18n::translate("Large Icons"), 64);
    sizeCombo->setCurrentIndex(0);
    sizeCombo->setFixedWidth(82);
    sizeCombo->setToolTip(I18n::translate("Thumbnail size"));
    sizeCombo->hide();

    // Import status badge (hidden when idle)
    importProgressLabel_ = new QLabel(I18n::translate("Import: idle"), this);
    importProgressLabel_->setProperty("badge", "muted");
    importProgressLabel_->setFixedHeight(20);
    importProgressLabel_->hide();


    // Iconized Refresh & Rebuild Cache buttons
    auto* refreshButton = new QToolButton(this);
    refreshButton->setProperty("assetIconAction", true);
    refreshButton->setIcon(Icons::icon(Icons::Id::Refresh, 14, Theme::color(Theme::Colors::textSecondary)));
    refreshButton->setIconSize(QSize(14, 14));
    refreshButton->setFixedSize(24, 22);
    refreshButton->setToolTip(I18n::translate("Refresh") + QStringLiteral("\n") + fullPath);
    topBar->insertWidget(2,refreshButton);

    auto* rebuildCacheButton = new QToolButton(this);
    rebuildCacheButton->setProperty("assetIconAction", true);
    rebuildCacheButton->setIcon(Icons::icon(Icons::Id::Rebuild, 14, Theme::color(Theme::Colors::accentPrimary)));
    rebuildCacheButton->setIconSize(QSize(14, 14));
    rebuildCacheButton->setFixedSize(24, 22);
    rebuildCacheButton->setToolTip(I18n::translate("Rebuild Cache"));
    rebuildCacheButton->hide();

    layout->addLayout(topBar);

    auto* assetTree = new AssetTreeWidget(this);
    assetTree->canAcceptExternalDrop = [this]() {
        return editingEnabled_ && !importBusy_ && !assetRoot_.empty();
    };
    assetTree->externalFilesDropped = [this](std::vector<std::filesystem::path> sources, QTreeWidgetItem* dropItem) {
        const std::filesystem::path targetDir = resolveTargetDirectory(dropItem);
        QTimer::singleShot(0, this, [this, sources = std::move(sources), targetDir]() {
            openImportDialog(sources, targetDir);
        });
    };
    tree_ = assetTree;
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setDragEnabled(true);
    tree_->setAcceptDrops(true);
    tree_->viewport()->setAcceptDrops(true);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setDragDropMode(QAbstractItemView::DragDrop);
    tree_->setHeaderLabels({I18n::translate("Asset"), I18n::translate("Type"), I18n::translate("Status")});
    tree_->setIconSize(QSize(20, 20));
    tree_->setIndentation(14);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    scenesDir_=scriptsDir_=assetRoot_;
    browser_=new Browser(*this,layout,topBar,sizeCombo,rebuildCacheButton);
    auto* deleteShortcut = new QShortcut(QKeySequence::Delete, tree_);
    deleteShortcut->setContext(Qt::WidgetShortcut);
    connect(deleteShortcut, &QShortcut::activated, this, &AssetsPanel::deleteSelectedAssets);
    connect(refreshButton, &QToolButton::clicked, this, [this]() { refresh(); });
    connect(rebuildCacheButton, &QToolButton::clicked, this, [this]() {
        if (assetCacheRebuildHandler_)
            assetCacheRebuildHandler_();
    });

    connect(tree_, &QTreeWidget::itemDoubleClicked, this,
        [this](QTreeWidgetItem* item, int) {
            if (item == nullptr || item->data(0, FolderRole).toBool())
                return;
            const std::filesystem::path path(item->data(0, Qt::UserRole).toString().toStdWString());
            const QString ext = QString::fromStdWString(path.extension().wstring());
            const auto parsedId = Arc::Core::Uuid::parse(
                item->data(0, Qt::UserRole + 2).toString().toStdString());
            const Arc::Assets::AssetRecord* rec = parsedId.has_value() ? registry_.find(*parsedId) : nullptr;
            const Arc::Assets::AssetType recType = rec != nullptr ? rec->type : Arc::Assets::AssetType::Unknown;

            if (recType == Arc::Assets::AssetType::Script || ext.compare(".lua", Qt::CaseInsensitive) == 0)
            {
                QFile file(QString::fromStdWString(path.wstring()));
                if (file.open(QIODevice::ReadOnly) && file.read(22).startsWith("-- ARC_LOGIC_GRAPH_V1 "))
                {
                    if (logicGraphOpenHandler_)
                    {
                        logicGraphOpenHandler_(path);
                    }
                    else
                    {
                        LogicGraphDialog dialog(path, this, [this]() {
                            if (assetChangedHandler_) assetChangedHandler_();
                            else refresh();
                        });
                        dialog.exec();
                    }
                }
                else
                {
                    Arc::Editor::Settings::openScriptInExternalEditor(this, path);
                }
                return;
            }
            if (recType == Arc::Assets::AssetType::Flipbook || ext.compare(".arcflipbook", Qt::CaseInsensitive) == 0)
            {
                if (flipbookOpenHandler_ && parsedId.has_value())
                {
                    const Arc::Core::Uuid flipId = *parsedId;
                    QTimer::singleShot(0, this, [this, flipId]() {
                        if (flipbookOpenHandler_)
                            flipbookOpenHandler_(flipId);
                    });
                }
                return;
            }
            if(recType==Arc::Assets::AssetType::Material && parsedId && materialOpenHandler){
                materialOpenHandler(*parsedId);
                return;
            }
            if (recType == Arc::Assets::AssetType::AnimationGraph || ext.compare(".arcanimgraph", Qt::CaseInsensitive) == 0)
            {
                if (animationGraphOpenHandler_ && parsedId.has_value())
                {
                    const Arc::Core::Uuid graphId = *parsedId;
                    QTimer::singleShot(0, this, [this, graphId]() {
                        if (animationGraphOpenHandler_)
                            animationGraphOpenHandler_(graphId);
                    });
                }
                return;
            }
            if (skeletonInspectHandler_ && parsedId.has_value()
                && (recType == Arc::Assets::AssetType::Skeleton || recType == Arc::Assets::AssetType::SkinnedMesh))
            {
                const Arc::Core::Uuid skelId = *parsedId;
                QTimer::singleShot(0, this, [this, skelId]() {
                    if (skeletonInspectHandler_)
                        skeletonInspectHandler_(skelId);
                });
                return;
            }
            if (!sceneOpenHandler_
                || (recType != Arc::Assets::AssetType::Scene
                    && recType != Arc::Assets::AssetType::Prefab
                    && ext.compare(".arcscene", Qt::CaseInsensitive) != 0
                    && ext.compare(".arcprefab", Qt::CaseInsensitive) != 0))
            {
                return;
            }
            sceneOpenHandler_(path);
        });

    connect(tree_, &QTreeWidget::customContextMenuRequested, this,
        [this](const QPoint& position) {
            auto* item=tree_->itemAt(position);
            if(!item || !item->isSelected()){
                tree_->clearSelection();
                tree_->setCurrentItem(item);
            }
            showAssetMenu(item,tree_->viewport()->mapToGlobal(position));
        });
    refresh();
}

void AssetsPanel::showAssetMenu(QTreeWidgetItem* item, QPoint global, bool root) {
    using namespace Arc::Editor;
    const auto key=Browser::id(item);
    const auto keys=browser_->keys();
            const std::filesystem::path targetDir = root ? assetRoot_ : resolveTargetDirectory(item);
            QMenu menu(this);

            // Top: New ▸ submenu (blank space, folder, or file)
            auto* newSubmenu = menu.addMenu(
                Icons::icon(Icons::Id::Plus, 14, Theme::color(Theme::Colors::accentPrimary)),
                I18n::translate("New"));
            populateNewAssetMenu(*newSubmenu, targetDir);
            if(Destinations::validate(assetRoot_,targetDir,true))
                populateNewAssetMenu(*menu.addMenu(I18n::translate("Create in this folder")),targetDir,true);
            if (importFilesAction_ != nullptr)
                menu.addAction(importFilesAction_);
            if (importFolderAction_ != nullptr)
                menu.addAction(importFolderAction_);

            const bool isFolder = item != nullptr && item->data(0, FolderRole).toBool();
            const std::filesystem::path relative = item != nullptr
                ? std::filesystem::path(item->data(0, Qt::UserRole + 1).toString().toStdWString())
                : std::filesystem::path{};
            const Arc::Assets::AssetRecord* record = (item != nullptr && !isFolder)
                ? registry_.find(relative)
                : nullptr;
            const std::optional<Arc::Core::Uuid> recordId = record == nullptr
                ? std::nullopt
                : std::optional(record->id);

            QAction* startupAction = nullptr;
            QAction* instantiateAction = nullptr;
            QAction* editFlipbookAction = nullptr;
            QAction* editMaterial=nullptr;
            QAction* editAnimGraphAction = nullptr;
            QAction* editSpriteSlicesAction = nullptr;
            QAction* inspectSkeletonAction = nullptr;
            QAction* moveAction = nullptr;
            QAction* deleteAction = nullptr;

            if (item != nullptr)
            {
                menu.addSeparator();
                if (record != nullptr && record->type == Arc::Assets::AssetType::Scene)
                {
                    startupAction = menu.addAction(
                        startupScene_ == record->id
                            ? I18n::translate("Clear Startup Scene")
                            : I18n::translate("Set as Startup Scene"));
                    menu.addSeparator();
                }
                if (record != nullptr && record->type == Arc::Assets::AssetType::Prefab)
                {
                    instantiateAction = menu.addAction(I18n::translate("Instantiate Prefab"));
                    menu.addSeparator();
                }
                if (record != nullptr && record->type == Arc::Assets::AssetType::Flipbook && flipbookOpenHandler_)
                {
                    editFlipbookAction = menu.addAction(
                        Icons::icon(Icons::Id::Play, 14, Theme::color(Theme::Colors::accentSecondary)),
                        I18n::translate("Edit Flipbook..."));
                    menu.addSeparator();
                }
                if(record && record->importer=="MaterialImporter" && record->importerVersion==1)
                    editMaterial=menu.addAction(Icons::icon(Icons::Id::MaterialAsset,14),I18n::translate("Edit Material"));
                if (record != nullptr && record->type == Arc::Assets::AssetType::AnimationGraph && animationGraphOpenHandler_)
                {
                    editAnimGraphAction = menu.addAction(
                        Icons::icon(Icons::Id::AnimationGraphAsset, 14, Theme::color(Theme::Colors::accentSecondary)),
                        I18n::translate("Edit Animation Graph..."));
                    menu.addSeparator();
                }
                if (record != nullptr && record->type == Arc::Assets::AssetType::Texture && spriteAtlasEditHandler_)
                {
                    editSpriteSlicesAction = menu.addAction(
                        Icons::icon(Icons::Id::TextureAsset, 14, Theme::color(Theme::Colors::accentSecondary)),
                        I18n::translate("Edit Sprite Slices..."));
                    menu.addSeparator();
                }
                if (record != nullptr && skeletonInspectHandler_
                    && (record->type == Arc::Assets::AssetType::Model
                        || record->type == Arc::Assets::AssetType::Skeleton
                        || record->type == Arc::Assets::AssetType::SkinnedMesh
                        || record->type == Arc::Assets::AssetType::AnimationClip))
                {
                    inspectSkeletonAction = menu.addAction(
                        Icons::icon(Icons::Id::SkeletonAsset, 14, Theme::color(Theme::Colors::statusWarn)),
                        I18n::translate("Inspect Skeleton & Skinning..."));
                    menu.addSeparator();
                }
                moveAction = menu.addAction(I18n::translate("Move / Rename..."));
                moveAction->setEnabled(record != nullptr && keys.size() == 1 && writable());
                deleteAction = menu.addAction(
                    Icons::icon(Icons::Id::Trash, 14, Theme::color(Theme::Colors::statusError)),
                    I18n::translate("Delete Selected / Folder..."));
            }

            menu.addSeparator();
            auto* revealAction = menu.addAction(
                Icons::icon(Icons::Id::OpenFolder, 14),
                I18n::translate("Reveal in File Explorer"));

            contextImportTargetDir_ = targetDir;
            QAction* selected = menu.exec(global);
            contextImportTargetDir_.reset();
            if (!selected || keys!=browser_->keys() || (sessionCheckHandler_ && !sessionCheckHandler_()))return;
            item=browser_->source.value(key);
            if(!key.isEmpty() && (!item || item->data(0,AV::Path).toString().toStdWString()!=relative.wstring()))return;

            if (startupAction != nullptr
                && selected == startupAction
                && startupSceneHandler_
                && recordId.has_value())
            {
                startupSceneHandler_(startupScene_ == *recordId ? std::nullopt : recordId);
            }
            else if (instantiateAction != nullptr && selected == instantiateAction && prefabInstantiateHandler_)
            {
                prefabInstantiateHandler_(assetRoot_ / relative);
            }
            else if (editFlipbookAction != nullptr && selected == editFlipbookAction && flipbookOpenHandler_ && recordId.has_value())
            {
                const Arc::Core::Uuid flipId = *recordId;
                QTimer::singleShot(0, this, [this, flipId]() {
                    if (flipbookOpenHandler_)
                        flipbookOpenHandler_(flipId);
                });
            }
            else if(editMaterial && selected==editMaterial && materialOpenHandler && recordId)
                materialOpenHandler(*recordId);
            else if (editAnimGraphAction != nullptr && selected == editAnimGraphAction && animationGraphOpenHandler_ && recordId.has_value())
            {
                const Arc::Core::Uuid graphId = *recordId;
                QTimer::singleShot(0, this, [this, graphId]() {
                    if (animationGraphOpenHandler_)
                        animationGraphOpenHandler_(graphId);
                });
            }
            else if (editSpriteSlicesAction != nullptr && selected == editSpriteSlicesAction && spriteAtlasEditHandler_ && recordId.has_value())
            {
                const Arc::Core::Uuid texId = *recordId;
                QTimer::singleShot(0, this, [this, texId]() {
                    if (spriteAtlasEditHandler_)
                        spriteAtlasEditHandler_(texId);
                });
            }
            else if (inspectSkeletonAction != nullptr && selected == inspectSkeletonAction && skeletonInspectHandler_ && recordId.has_value())
            {
                const Arc::Core::Uuid resId = *recordId;
                QTimer::singleShot(0, this, [this, resId]() {
                    if (skeletonInspectHandler_)
                        skeletonInspectHandler_(resId);
                });
            }
            else if (moveAction != nullptr && selected == moveAction)
            {
                moveAsset(item);
            }
            else if (deleteAction != nullptr && selected == deleteAction)
            {
                deleteSelectedAssets();
            }
            else if (selected == revealAction)
            {
                if (item != nullptr && !isFolder)
                    revealInExplorer(assetRoot_ / relative, true);
                else
                    revealInExplorer(targetDir, false);
            }
}

void AssetsPanel::applySearchFilter()
{
    if (tree_ == nullptr || searchEdit_ == nullptr)
        return;
    const QString needle = searchEdit_->text().trimmed();
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        filterAssetTreeRecursive(tree_->topLevelItem(i), needle);
}

std::filesystem::path AssetsPanel::resolveTargetDirectory(QTreeWidgetItem* item) const
{
    if (item != nullptr)
    {
        const std::filesystem::path rel(item->data(0, Qt::UserRole + 1).toString().toStdWString());
        if (item->data(0, FolderRole).toBool())
            return assetRoot_ / rel;
        return (assetRoot_ / rel).parent_path();
    }
    return currentDirectory();
}

void AssetsPanel::setProjectDirectories(std::filesystem::path scenes,std::filesystem::path scripts)
{
    scenesDir_=std::move(scenes);
    scriptsDir_=std::move(scripts);
}
void AssetsPanel::newLogicGraph(){createNewLogicGraph(scriptsDir_);}
std::filesystem::path AssetsPanel::chooseSavePath(bool prefab,const std::filesystem::path& suggested,QString title)
{
    using namespace Arc::Editor;
    auto context=documentContextProvider_?documentContextProvider_():std::pair<Arc::Core::Uuid,std::size_t>{};
    return Destinations::ask(this,assetRoot_,prefab?assetRoot_/"Prefabs":scenesDir_,title,
        I18n::translate("Name"),Destinations::text(suggested.filename()),prefab?".arcprefab":".arcscene",
        true,[this,context]{return writable()&&(!documentContextProvider_||context==documentContextProvider_());});
}

void AssetsPanel::populateNewAssetMenu(QMenu& menu, const std::filesystem::path& targetDir, bool here)
{
    using namespace Arc::Editor;
    menu.setEnabled(writable());
    connect(menu.addAction(
        Icons::icon(Icons::Id::Folder, 14, Theme::color(Theme::Colors::statusWarn)),
        I18n::translate("New Folder...")), &QAction::triggered, this, [this, targetDir,here]() {
        createNewFolder(targetDir);
    });
    menu.addSeparator();
    connect(menu.addAction(
        Icons::icon(Icons::Id::SceneAsset, 14, Theme::color(Theme::Colors::accentPrimary)),
        I18n::translate("New Scene (.arcscene)...")), &QAction::triggered, this, [this, targetDir,here]() {
        createNewSceneAsset(here?targetDir:scenesDir_);
    });
    connect(menu.addAction(
        Icons::icon(Icons::Id::ScriptAsset, 14, Theme::color(Theme::Colors::axisY)),
        I18n::translate("New Lua Script (.lua)...")), &QAction::triggered, this, [this, targetDir,here]() {
        createNewLuaScript(here?targetDir:scriptsDir_);
    });
    connect(menu.addAction(
        Icons::icon(Icons::Id::PrefabAsset, 14, Theme::color(Theme::Colors::accentSecondary)),
        I18n::translate("New Custom Component (.lua)...")), &QAction::triggered, this, [this, targetDir,here]() {
        createNewCustomComponent(here?targetDir:scriptsDir_);
    });
    connect(menu.addAction(
        Icons::icon(Icons::Id::LogicGraph, 14, Theme::color(Theme::Colors::accentPrimary)),
        I18n::translate("New Logic Graph (.lua)...")), &QAction::triggered, this, [this, targetDir,here]() {
        createNewLogicGraph(here?targetDir:scriptsDir_);
    });
    if(here){
        auto add=[&](QAction* action,auto method){
            menu.addAction(action->icon(),action->text(),this,[this,targetDir,method]{
                QTimer::singleShot(0,this,[this,targetDir,method]{if(writable())(this->*method)(targetDir);});
            });
        };
        add(newFlipbookAction_,&AssetsPanel::createNewFlipbookAsset);
        add(newAnimationGraphAction_,&AssetsPanel::createNewAnimationGraphAsset);
        add(newMaterialAction_,&AssetsPanel::createMaterial);return;
    }
    if (newFlipbookAction_ != nullptr)
        menu.addAction(newFlipbookAction_);
    if (newAnimationGraphAction_ != nullptr)
        menu.addAction(newAnimationGraphAction_);
    menu.addAction(newMaterialAction_);
}

void AssetsPanel::createNewFolder(const std::filesystem::path& targetDir)
{
    using namespace Arc::Editor;
    if(!writable())return;
    const auto dest=Destinations::ask(this,assetRoot_,targetDir,I18n::translate("New Folder"),
        I18n::translate("Folder name:"),QStringLiteral("NewFolder"),QStringLiteral(""),false,[this]{return writable();});
    if(dest.empty())return;
    if(!Destinations::prepare(assetRoot_,dest.parent_path())){
        QMessageBox::warning(this,I18n::translate("Create"),I18n::translate("Invalid asset destination"));return;
    }
    std::error_code ec;
    if (!std::filesystem::create_directories(dest, ec) && ec)
    {
        QMessageBox::critical(this, I18n::translate("New Folder"), QString::fromStdString(ec.message()));
        return;
    }
    refresh();
}

void AssetsPanel::createNewSceneAsset(const std::filesystem::path& targetDir)
{
    using namespace Arc::Editor;
    if(!writable())return;
    const auto dest=Destinations::ask(this,assetRoot_,targetDir,I18n::translate("New Scene"),
        I18n::translate("Scene name:"),QStringLiteral("NewScene"),QStringLiteral(".arcscene"),false,[this]{return writable();});
    if(dest.empty())return;
    if(!Destinations::prepare(assetRoot_,dest.parent_path())){
        QMessageBox::warning(this,I18n::translate("Create"),I18n::translate("Invalid asset destination"));return;
    }
    Arc::Scene::Scene scene(Destinations::text(dest.stem()).toStdString());
    std::string error;
    if (!Arc::Scene::SceneSerializer::save(scene, dest, &error))
    {
        QMessageBox::critical(this, I18n::translate("New Scene"), QString::fromStdString(error));
        return;
    }
    if (assetChangedHandler_)
        assetChangedHandler_();
    else
        refresh();
}

void AssetsPanel::createNewLuaScript(const std::filesystem::path& targetDir)
{
    using namespace Arc::Editor;
    if(!writable())return;
    const auto dest=Destinations::ask(this,assetRoot_,targetDir,I18n::translate("New Lua Script"),
        I18n::translate("Script name:"),QStringLiteral("NewScript"),QStringLiteral(".lua"),false,[this]{return writable();});
    if(dest.empty())return;
    if(!Destinations::prepare(assetRoot_,dest.parent_path())){
        QMessageBox::warning(this,I18n::translate("Create"),I18n::translate("Invalid asset destination"));return;
    }
    const std::string content =
        "return {\n"
        "    init = function(self)\n"
        "    end,\n"
        "\n"
        "    update = function(self, dt)\n"
        "    end,\n"
        "}\n";
    std::string error;
    if (!Arc::Core::writeNewTextFileAtomic(dest, content, &error))
    {
        QMessageBox::critical(this, I18n::translate("New Lua Script"), QString::fromStdString(error));
        return;
    }
    if (assetChangedHandler_)
        assetChangedHandler_();
    else
        refresh();
}

void AssetsPanel::createNewCustomComponent(const std::filesystem::path& targetDir)
{
    using namespace Arc::Editor;
    if(!writable())return;
    const auto dest=Destinations::ask(this,assetRoot_,targetDir,I18n::translate("New Custom Component"),
        I18n::translate("Component name (letters, digits, underscore):"),QStringLiteral("CustomComponent"),QStringLiteral(".lua"),false,[this]{return writable();});
    if(dest.empty())return;
    const auto stem=Destinations::text(dest.stem());
    if(!isValidIdentifier(stem,true)){
        QMessageBox::warning(this,I18n::translate("Invalid file name."),I18n::translate("Name may only contain ASCII letters, digits, and underscores."));return;
    }
    if(!Destinations::prepare(assetRoot_,dest.parent_path())){
        QMessageBox::warning(this,I18n::translate("Create"),I18n::translate("Invalid asset destination"));return;
    }
    const std::string idName = stem.toStdString();
    const std::string content =
        "return {\n"
        "    component = {\n"
        "        id = \"project." + idName + "\",\n"
        "        name = \"" + idName + "\",\n"
        "        version = 1,\n"
        "        fields = {\n"
        "            { id = \"value\", name = \"Value\", type = \"number\", default = 0 },\n"
        "        },\n"
        "    },\n"
        "\n"
        "    init = function(self)\n"
        "    end,\n"
        "\n"
        "    update = function(self, dt)\n"
        "    end,\n"
        "}\n";
    std::string error;
    if (!Arc::Core::writeNewTextFileAtomic(dest, content, &error))
    {
        QMessageBox::critical(this, I18n::translate("New Custom Component"), QString::fromStdString(error));
        return;
    }
    if (assetChangedHandler_)
        assetChangedHandler_();
    else
        refresh();
}

void AssetsPanel::createNewLogicGraph(const std::filesystem::path& targetDir)
{
    using namespace Arc::Editor;
    if(!writable())return;
    const auto dest=Destinations::ask(this,assetRoot_,targetDir,I18n::translate("New Logic Graph"),
        I18n::translate("Logic graph name (letters, digits, underscore):"),QStringLiteral("LogicGraph"),QStringLiteral(".lua"),false,[this]{return writable();});
    if(dest.empty())return;
    const auto stem=Destinations::text(dest.stem());
    if(!isValidIdentifier(stem,false)){
        QMessageBox::warning(this,I18n::translate("Invalid file name."),I18n::translate("Name may only contain ASCII letters, digits, and underscores."));return;
    }
    if(!Destinations::prepare(assetRoot_,dest.parent_path())){
        QMessageBox::warning(this,I18n::translate("Create"),I18n::translate("Invalid asset destination"));return;
    }
    if (logicGraphOpenHandler_)
    {
        logicGraphOpenHandler_(dest);
        return;
    }
    LogicGraphDialog dialog(dest, this, [this]() {
        if (assetChangedHandler_) assetChangedHandler_();
        else refresh();
    });
    dialog.exec();
}

void AssetsPanel::createNewFlipbookAsset(const std::filesystem::path& targetDir)
{
    using namespace Arc::Editor;
    if (!editingEnabled_ || newFlipbookDialogOpen_ || assetRoot_.empty())
        return;
    if (sessionCheckHandler_ && !sessionCheckHandler_())
        return;

    struct OpenGuard final
    {
        AssetsPanel* panel;
        explicit OpenGuard(AssetsPanel* p) : panel(p)
        {
            panel->newFlipbookDialogOpen_ = true;
            panel->updateImportActionState();
        }
        ~OpenGuard()
        {
            panel->newFlipbookDialogOpen_ = false;
            panel->updateImportActionState();
        }
    } openGuard(this);

    const std::filesystem::path capturedProjectRoot = assetRoot_;
    const bool hasDocProvider = static_cast<bool>(documentContextProvider_);
    Arc::Core::Uuid capturedDocId{};
    std::size_t capturedDocGen = 0;
    if (hasDocProvider)
    {
        const auto [docId, docGen] = documentContextProvider_();
        capturedDocId = docId;
        capturedDocGen = docGen;
    }

    QDialog dialog(this);
    dialog.setObjectName("AssetsNewFlipbookDialog");
    dialog.setWindowTitle(I18n::translate("New Flipbook"));
    dialog.setModal(true);
    dialog.resize(440, 210);

    auto* root = new QVBoxLayout(&dialog);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    auto* form = new QFormLayout();
    form->setContentsMargins(0, 0, 0, 0);
    form->setSpacing(6);

    auto* nameEdit = new QLineEdit(&dialog);
    nameEdit->setObjectName("AssetsNewFlipbookName");
    nameEdit->setMaxLength(64);
    nameEdit->setPlaceholderText(I18n::translate("Flipbook name"));
    nameEdit->setText(QStringLiteral("NewFlipbook"));
    auto* location=new Destinations::Location(assetRoot_,targetDir,false,&dialog);
    location->bind(nameEdit,".arcflipbook");root->addWidget(location);
    form->addRow(new QLabel(I18n::translate("Name"), &dialog), nameEdit);

    auto* textureCombo = new QComboBox(&dialog);
    textureCombo->setObjectName("AssetsNewFlipbookTexture");
    Theme::configureComboBox(textureCombo);
    std::vector<const Arc::Assets::AssetRecord*> textures = registry_.findByType(Arc::Assets::AssetType::Texture);
    std::sort(textures.begin(), textures.end(), [](const Arc::Assets::AssetRecord* a, const Arc::Assets::AssetRecord* b) {
        return a->relativePath.generic_string() < b->relativePath.generic_string();
    });
    for (const auto* tex : textures)
    {
        if (tex == nullptr || tex->status != Arc::Assets::AssetImportStatus::Ready)
            continue;
        textureCombo->addItem(
            QString::fromStdWString(tex->relativePath.wstring()),
            QString::fromStdString(tex->id.toString()));
    }
    form->addRow(new QLabel(I18n::translate("Initial Frame Texture"), &dialog), textureCombo);
    root->addLayout(form);

    auto* statusLabel = new QLabel(&dialog);
    statusLabel->setObjectName("AssetsNewFlipbookStatus");
    statusLabel->setWordWrap(true);
    statusLabel->setProperty("muted", true);
    root->addWidget(statusLabel);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto* cancelBtn = new QPushButton(I18n::translate("Cancel"), &dialog);
    cancelBtn->setObjectName("AssetsNewFlipbookCancel");
    auto* confirmBtn = new QPushButton(I18n::translate("Create Flipbook"), &dialog);
    confirmBtn->setObjectName("AssetsNewFlipbookConfirm");
    confirmBtn->setProperty("variant", "primary");
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(confirmBtn);
    root->addLayout(btnRow);

    const auto showStatus = [statusLabel](const QString& text, const bool isError) {
        statusLabel->setProperty("muted", !isError);
        statusLabel->setProperty("warningBanner", isError);
        statusLabel->setText(text);
        statusLabel->style()->unpolish(statusLabel);
        statusLabel->style()->polish(statusLabel);
    };

    if (textureCombo->count() == 0)
    {
        showStatus(I18n::translate("No ready texture assets found. Import an image first."), true);
        confirmBtn->setEnabled(false);
    }
    else
    {
        showStatus(I18n::translate("Creates a single-clip Idle flipbook (0.1s frame) without overwriting existing files."), false);
    }

    std::filesystem::path createdDest;
    connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(confirmBtn, &QPushButton::clicked, &dialog, [&]() {
        if (!editingEnabled_
            || (sessionCheckHandler_ && !sessionCheckHandler_())
            || assetRoot_ != capturedProjectRoot)
        {
            showStatus(I18n::translate("Project session changed or editor is not in Edit mode."), true);
            return;
        }
        if (hasDocProvider)
        {
            const auto [currentDocId, currentDocGen] = documentContextProvider_();
            if (!capturedDocId.isValid()
                || currentDocId != capturedDocId
                || currentDocGen != capturedDocGen)
            {
                showStatus(
                    I18n::translate("Scene document changed while dialog was open. Cancel and try again."),
                    true);
                return;
            }
        }
        QString rawName = nameEdit->text().trimmed();
        if (rawName.endsWith(QStringLiteral(".arcflipbook"), Qt::CaseInsensitive))
            rawName.chop(12);
        if (!isSafeFilename(rawName))
        {
            showStatus(I18n::translate("Invalid flipbook file name."), true);
            return;
        }
        if (!location->valid())
        {
            showStatus(I18n::translate("Target directory is outside the project Assets folder."), true);
            return;
        }
        const std::filesystem::path dest = location->path() / (rawName.toStdWString() + L".arcflipbook");
        std::error_code ec;
        if (std::filesystem::exists(dest, ec))
        {
            showStatus(I18n::translate("A flipbook file with that name already exists."), true);
            return;
        }
        const auto texId = Arc::Core::Uuid::parse(textureCombo->currentData().toString().toStdString());
        if (!texId.has_value() || !registry_.isValidReference(*texId, Arc::Assets::AssetType::Texture))
        {
            showStatus(I18n::translate("Select a valid imported texture asset."), true);
            return;
        }

        Arc::Animation::Flipbook flipbook;
        flipbook.clips.push_back(Arc::Animation::Clip{"Idle", true, {{*texId, 0.1}}, {}});
        std::string validErr;
        if (!Arc::Animation::valid(flipbook, validErr))
        {
            showStatus(I18n::translate(validErr.c_str()), true);
            return;
        }
        std::string json;
        try
        {
            json = Arc::Assets::serializeFlipbook(flipbook);
        }
        catch (const std::exception& ex)
        {
            showStatus(QString::fromStdString(ex.what()), true);
            return;
        }
        if(!writable()||!location->valid()||!Destinations::prepare(assetRoot_,dest.parent_path())){
            showStatus(I18n::translate("Invalid asset destination"),true);return;
        }
        std::string writeErr;
        if (!Arc::Core::writeNewTextFileAtomic(dest, json, &writeErr))
        {
            showStatus(writeErr.empty()
                ? I18n::translate("Failed to write new flipbook file.")
                : QString::fromStdString(writeErr), true);
            return;
        }
        createdDest = dest;
        dialog.accept();
    });

    if (dialog.exec() != QDialog::Accepted || createdDest.empty())
        return;

    if (assetChangedHandler_)
        assetChangedHandler_();
    else
        refresh();

    std::error_code ec;
    const std::filesystem::path rel = createdDest.lexically_relative(assetRoot_);
    if (!rel.empty() && !ec)
    {
        if (const auto* record = registry_.find(rel);
            record != nullptr && record->type == Arc::Assets::AssetType::Flipbook)
        {
            static_cast<void>(selectAsset(record->id));
            if (flipbookOpenHandler_ && editingEnabled_
                && (!sessionCheckHandler_ || sessionCheckHandler_()))
            {
                const Arc::Core::Uuid newId = record->id;
                QPointer<AssetsPanel> safePanel(this);
                QTimer::singleShot(0, this, [this, safePanel, newId, hasDocProvider, capturedDocId, capturedDocGen]() {
                    if (!safePanel || !editingEnabled_)
                        return;
                    if (sessionCheckHandler_ && !sessionCheckHandler_())
                        return;
                    if (hasDocProvider && documentContextProvider_)
                    {
                        const auto [currentDocId, currentDocGen] = documentContextProvider_();
                        if (!capturedDocId.isValid()
                            || currentDocId != capturedDocId
                            || currentDocGen != capturedDocGen)
                        {
                            return;
                        }
                    }
                    if (registry_.find(newId) != nullptr && flipbookOpenHandler_)
                        flipbookOpenHandler_(newId);
                });
            }
        }
    }
}

void AssetsPanel::createMaterial(const std::filesystem::path& dir)
{
    using namespace Arc;
    using Editor::I18n::translate;
    if(!editingEnabled_ || !documentContextProvider_ || (sessionCheckHandler_&&!sessionCheckHandler_()))return;
    const auto doc=documentContextProvider_();
    QDialog dialog(this);
    dialog.setWindowTitle(translate("New Material"));
    dialog.setObjectName("NewMaterialDialog");
    auto* layout=new QVBoxLayout(&dialog);
    auto* name=new QLineEdit(translate("New Material"));
    name->selectAll();
    layout->addWidget(name);
    auto* location=new Editor::Destinations::Location(assetRoot_,dir,false,&dialog);
    location->bind(name,".arcmaterial");layout->addWidget(location);
    dialog.setMinimumWidth(510);
    auto* error=new QLabel;
    error->setProperty("warningBanner",true);
    error->setWordWrap(true);
    layout->addWidget(error);
    auto* row=new QHBoxLayout;
    auto* create=new QPushButton(translate("Create"));
    create->setObjectName("CreateMaterial");
    create->setProperty("variant","primary");
    auto* cancel=new QPushButton(translate("Cancel"));
    for(auto* b:{cancel,create}){b->setDefault(false);b->setAutoDefault(false);row->addWidget(b);}
    layout->addLayout(row);
    std::filesystem::path rel;
    connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    connect(create,&QPushButton::clicked,&dialog,[&]{
        if(!editingEnabled_ || (sessionCheckHandler_&&!sessionCheckHandler_()) || doc!=documentContextProvider_()){
            error->setText(translate("Project session is no longer active."));return;
        }
        auto stem=name->text().trimmed();
        if(stem.endsWith(".arcmaterial",Qt::CaseInsensitive))stem.chop(12);
        std::error_code ec;
        auto root=std::filesystem::canonical(assetRoot_,ec);
        if(ec)return error->setText(translate("Invalid file name."));
        if(!isSafeFilename(stem)||!location->valid()||!Editor::Destinations::prepare(assetRoot_,location->path()))
            return error->setText(translate("Invalid asset destination"));
        auto folder=std::filesystem::canonical(location->path(),ec);
        if(ec||!isSafeFilename(stem)||(folder!=root&&!isPathWithin(root,folder)))
            return error->setText(translate("Invalid file name."));
        const auto dest=folder/(stem.toStdWString()+L".arcmaterial");
        for(const auto& path:{dest,Assets::AssetMetadataSerializer::metaPathFor(dest)}){
            auto stat=std::filesystem::symlink_status(path,ec);
            if(stat.type()!=std::filesystem::file_type::not_found)
                return error->setText(translate("File or metadata already exists."));
        }
        std::string why;
        if(!Core::writeNewTextFileAtomic(dest,Core::serializeSurfaceMaterial({}),&why))
            return error->setText(translate("Cannot apply changes")+" "+QString::fromStdString(why));
        rel=dest.lexically_relative(root);
        dialog.accept();
    });
    if(dialog.exec()!=QDialog::Accepted || doc!=documentContextProvider_())return;
    if(assetChangedHandler_)assetChangedHandler_();
    if(auto* rec=registry_.find(rel);rec&&rec->importer=="MaterialImporter"){
        const auto id=rec->id;
        static_cast<void>(selectAsset(id));
        if(materialOpenHandler && doc==documentContextProvider_())materialOpenHandler(id);
    }
}

void AssetsPanel::createNewAnimationGraphAsset(const std::filesystem::path& targetDir)
{
    using namespace Arc::Editor;
    if (!editingEnabled_ || newAnimationGraphDialogOpen_ || (sessionCheckHandler_ && !sessionCheckHandler_()))
        return;
    if (!Destinations::validate(assetRoot_, targetDir, false))
    {
        QMessageBox::warning(this, I18n::translate("Create"), I18n::translate("Invalid asset destination"));
        return;
    }

    newAnimationGraphDialogOpen_ = true;
    updateImportActionState();
    struct Guard
    {
        AssetsPanel* self = nullptr;
        ~Guard()
        {
            if (self != nullptr)
            {
                self->newAnimationGraphDialogOpen_ = false;
                self->updateImportActionState();
            }
        }
    } guard{this};

    const bool hasDocProvider = static_cast<bool>(documentContextProvider_);
    Arc::Core::Uuid capturedDocId;
    std::size_t capturedDocGen = 0;
    if (hasDocProvider)
    {
        const auto [docId, docGen] = documentContextProvider_();
        capturedDocId = docId;
        capturedDocGen = docGen;
    }

    QDialog dialog(this);
    dialog.setObjectName("NewAnimationGraphDialog");
    dialog.setWindowTitle(I18n::translate("New Animation Graph"));
    dialog.setMinimumWidth(420);
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    auto* form = new QFormLayout();
    auto* nameEdit = new QLineEdit(QStringLiteral("NewAnimationGraph"), &dialog);
    auto* location=new Destinations::Location(assetRoot_,targetDir,false,&dialog);
    location->bind(nameEdit,".arcanimgraph");layout->addWidget(location);
    auto* kindCombo = new QComboBox(&dialog);
    Theme::configureComboBox(kindCombo);
    kindCombo->addItem(I18n::translate("2D Flipbook"), 0);
    kindCombo->addItem(I18n::translate("3D Skeletal"), 1);

    auto* flipbookCombo = new QComboBox(&dialog);
    Theme::configureComboBox(flipbookCombo);
    for (const auto* rec : registry_.findByType(Arc::Assets::AssetType::Flipbook))
    {
        if (rec != nullptr && rec->status != Arc::Assets::AssetImportStatus::Missing)
        {
            flipbookCombo->addItem(
                QString::fromStdWString(rec->relativePath.wstring()),
                QString::fromStdString(rec->id.toString()));
        }
    }

    auto* modelCombo = new QComboBox(&dialog);
    Theme::configureComboBox(modelCombo);
    for (const auto* rec : registry_.findByType(Arc::Assets::AssetType::Model))
    {
        if (rec != nullptr && rec->status == Arc::Assets::AssetImportStatus::Ready)
        {
            modelCombo->addItem(
                QString::fromStdWString(rec->relativePath.wstring()),
                QString::fromStdString(rec->id.toString()));
        }
    }

    auto* skeletonCombo = new QComboBox(&dialog);
    Theme::configureComboBox(skeletonCombo);
    auto* clipCombo = new QComboBox(&dialog);
    Theme::configureComboBox(clipCombo);
    auto repopulateModelDerived = [&]() {
        skeletonCombo->clear();
        clipCombo->clear();
        const auto modelId = Arc::Core::Uuid::parse(modelCombo->currentData().toString().toStdString());
        if (!modelId.has_value())
            return;
        auto belongsToModel = [&](const Arc::Assets::AssetRecord* rec) {
            return rec != nullptr
                && (rec->dependencies.empty()
                    || std::find(rec->dependencies.begin(), rec->dependencies.end(), *modelId) != rec->dependencies.end());
        };
        for (const auto* rec : registry_.findByType(Arc::Assets::AssetType::Skeleton))
        {
            if (rec != nullptr && rec->status == Arc::Assets::AssetImportStatus::Ready && belongsToModel(rec))
            {
                skeletonCombo->addItem(
                    QString::fromStdWString(rec->relativePath.wstring()),
                    QString::fromStdString(rec->id.toString()));
            }
        }
        for (const auto* rec : registry_.findByType(Arc::Assets::AssetType::AnimationClip))
        {
            if (rec != nullptr && rec->status == Arc::Assets::AssetImportStatus::Ready && belongsToModel(rec))
            {
                clipCombo->addItem(
                    QString::fromStdWString(rec->relativePath.wstring()),
                    QString::fromStdString(rec->id.toString()));
            }
        }
    };
    repopulateModelDerived();
    connect(modelCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog, [&](int) {
        repopulateModelDerived();
    });

    auto* fbLbl = new QLabel(I18n::translate("Flipbook"), &dialog);
    auto* modLbl = new QLabel(I18n::translate("Model"), &dialog);
    auto* skelLbl = new QLabel(I18n::translate("Skeleton"), &dialog);
    auto* clipLbl = new QLabel(I18n::translate("Initial Clip"), &dialog);

    form->addRow(I18n::translate("Name"), nameEdit);
    form->addRow(I18n::translate("Graph Type"), kindCombo);
    form->addRow(fbLbl, flipbookCombo);
    form->addRow(modLbl, modelCombo);
    form->addRow(skelLbl, skeletonCombo);
    form->addRow(clipLbl, clipCombo);
    layout->addLayout(form);

    auto syncKindVisibility = [&]() {
        const bool is3d = (kindCombo->currentData().toInt() == 1);
        fbLbl->setVisible(!is3d);
        flipbookCombo->setVisible(!is3d);
        modLbl->setVisible(is3d);
        modelCombo->setVisible(is3d);
        skelLbl->setVisible(is3d);
        skeletonCombo->setVisible(is3d);
        clipLbl->setVisible(is3d);
        clipCombo->setVisible(is3d);
    };
    syncKindVisibility();
    connect(kindCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog, [&](int) {
        syncKindVisibility();
    });

    auto* statusLbl = new QLabel(&dialog);
    statusLbl->setWordWrap(true);
    statusLbl->setVisible(false);
    layout->addWidget(statusLbl);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto* createBtn = new QPushButton(I18n::translate("Create"), &dialog);
    createBtn->setProperty("variant", "primary");
    createBtn->setAutoDefault(false);
    createBtn->setDefault(false);
    auto* cancelBtn = new QPushButton(I18n::translate("Cancel"), &dialog);
    cancelBtn->setAutoDefault(false);
    cancelBtn->setDefault(false);
    btnRow->addWidget(createBtn);
    btnRow->addWidget(cancelBtn);
    layout->addLayout(btnRow);

    auto showError = [&](const QString& msg) {
        statusLbl->setText(msg);
        statusLbl->setProperty("warningBanner", true);
        statusLbl->setVisible(true);
        if (statusLbl->style() != nullptr)
        {
            statusLbl->style()->unpolish(statusLbl);
            statusLbl->style()->polish(statusLbl);
        }
    };

    std::filesystem::path createdDest;
    connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(createBtn, &QPushButton::clicked, &dialog, [&]() {
        if (!editingEnabled_ || (sessionCheckHandler_ && !sessionCheckHandler_()))
        {
            showError(I18n::translate("Project session is no longer active."));
            return;
        }
        QString rawName = nameEdit->text().trimmed();
        if (rawName.endsWith(QStringLiteral(".arcanimgraph"), Qt::CaseInsensitive))
            rawName.chop(13);
        if (!isSafeFilename(rawName))
        {
            showError(I18n::translate("Invalid file name."));
            return;
        }
        const std::filesystem::path dest = location->path() / (rawName.toStdWString() + L".arcanimgraph");
        std::error_code existsEc;
        if (std::filesystem::exists(dest, existsEc))
        {
            showError(I18n::translate("An animation graph with that name already exists."));
            return;
        }

        Arc::Assets::AnimationGraphAsset asset;
        Arc::Animation::GraphState idle;
        idle.id = Arc::Core::Uuid::generate();
        idle.name = "Idle";
        asset.graph.defaultState = idle.id;
        asset.nodePositions[idle.id] = glm::vec2(80.0F, 80.0F);

        const bool is3d = (kindCombo->currentData().toInt() == 1);
        if (!is3d)
        {
            const auto fbId = Arc::Core::Uuid::parse(flipbookCombo->currentData().toString().toStdString());
            if (!fbId.has_value() || !registry_.isValidReference(*fbId, Arc::Assets::AssetType::Flipbook))
            {
                showError(I18n::translate("Select a valid imported Flipbook asset."));
                return;
            }
            const auto* fbRec = registry_.find(*fbId);
            std::string clipName = "Idle";
            if (fbRec != nullptr)
            {
                std::ifstream in(assetRoot_ / fbRec->relativePath, std::ios::binary);
                if (in)
                {
                    const std::string txt(std::istreambuf_iterator<char>{in}, {});
                    std::string parseErr;
                    if (auto parsedFb = Arc::Assets::parseFlipbook(txt, parseErr);
                        parsedFb.has_value() && !parsedFb->clips.empty())
                    {
                        clipName = parsedFb->clips.front().name;
                    }
                }
            }
            asset.source = *fbId;
            idle.clip = std::move(clipName);
        }
        else
        {
            const auto modelId = Arc::Core::Uuid::parse(modelCombo->currentData().toString().toStdString());
            const auto skelId = Arc::Core::Uuid::parse(skeletonCombo->currentData().toString().toStdString());
            const auto clipId = Arc::Core::Uuid::parse(clipCombo->currentData().toString().toStdString());
            if (!modelId.has_value() || !skelId.has_value() || !clipId.has_value())
            {
                showError(I18n::translate("Select a valid Model, Skeleton, and Animation Clip."));
                return;
            }
            asset.source = *modelId;
            asset.skeleton = *skelId;
            Arc::Animation::SkeletalState sk;
            sk.clip = *clipId;
            idle.clip = std::move(sk);
        }
        asset.graph.states.push_back(std::move(idle));

        std::string json;
        try
        {
            json = Arc::Assets::serializeAnimationGraph(asset);
        }
        catch (const std::exception& ex)
        {
            showError(QString::fromStdString(ex.what()));
            return;
        }
        if(!writable()||!location->valid()||!Destinations::prepare(assetRoot_,dest.parent_path())){
            showError(I18n::translate("Invalid asset destination"));return;
        }
        std::string writeErr;
        if (!Arc::Core::writeNewTextFileAtomic(dest, json, &writeErr))
        {
            showError(writeErr.empty()
                ? I18n::translate("Failed to write new animation graph file.")
                : QString::fromStdString(writeErr));
            return;
        }
        createdDest = dest;
        dialog.accept();
    });

    if (dialog.exec() != QDialog::Accepted || createdDest.empty())
        return;

    if (assetChangedHandler_)
        assetChangedHandler_();
    else
        refresh();

    std::error_code ec;
    const std::filesystem::path rel = createdDest.lexically_relative(assetRoot_);
    if (!rel.empty() && !ec)
    {
        if (const auto* record = registry_.find(rel);
            record != nullptr && record->type == Arc::Assets::AssetType::AnimationGraph)
        {
            static_cast<void>(selectAsset(record->id));
            if (animationGraphOpenHandler_ && editingEnabled_
                && (!sessionCheckHandler_ || sessionCheckHandler_()))
            {
                const Arc::Core::Uuid newId = record->id;
                QPointer<AssetsPanel> safePanel(this);
                QTimer::singleShot(0, this, [this, safePanel, newId, hasDocProvider, capturedDocId, capturedDocGen]() {
                    if (!safePanel || !editingEnabled_)
                        return;
                    if (sessionCheckHandler_ && !sessionCheckHandler_())
                        return;
                    if (hasDocProvider && documentContextProvider_)
                    {
                        const auto [currentDocId, currentDocGen] = documentContextProvider_();
                        if (!capturedDocId.isValid()
                            || currentDocId != capturedDocId
                            || currentDocGen != capturedDocGen)
                        {
                            return;
                        }
                    }
                    if (registry_.find(newId) != nullptr && animationGraphOpenHandler_)
                        animationGraphOpenHandler_(newId);
                });
            }
        }
    }
}

void AssetsPanel::revealInExplorer(const std::filesystem::path& targetPath, const bool isFile)
{
#ifdef _WIN32
    if (isFile)
    {
        const QString native = QDir::toNativeSeparators(QString::fromStdWString(targetPath.wstring()));
        if (QProcess::startDetached("explorer.exe", {QStringLiteral("/select,") + native}))
            return;
    }
#else
    (void)isFile;
#endif
    const std::filesystem::path dir = isFile ? targetPath.parent_path() : targetPath;
    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(dir.wstring())));
}

void AssetsPanel::setImportProgress(
    const std::size_t queued,
    const std::size_t running,
    const std::size_t completed)
{
    const bool active = queued > 0 || running > 0;
    const char* badgeKind = active ? "ai" : "muted";
    if (importProgressLabel_->property("badge").toString() != QLatin1String(badgeKind))
    {
        importProgressLabel_->setProperty("badge", badgeKind);
        importProgressLabel_->style()->unpolish(importProgressLabel_);
        importProgressLabel_->style()->polish(importProgressLabel_);
    }

    if (queued == 0 && running == 0 && completed == 0)
    {
        importProgressLabel_->setText(Arc::Editor::I18n::translate("Import: idle"));
        importProgressLabel_->hide();
        return;
    }
    importProgressLabel_->setText(QString(Arc::Editor::I18n::translate("Import: %1 queued, %2 running, %3 ready"))
        .arg(queued)
        .arg(running)
        .arg(completed));
    importProgressLabel_->show();
}

void AssetsPanel::setAssetThumbnail(
    const Arc::Core::Uuid id,
    QImage thumbnail)
{
    thumbnails_[id] = std::move(thumbnail);
    if (const auto item = assetItems_.find(id); item != assetItems_.end())
    {
        item->second->setIcon(0, QIcon(QPixmap::fromImage(thumbnails_.at(id))));
        if(auto* row=browser_->rows->itemFromIndex(browser_->contentIndexes.value(Browser::id(item->second))))
            row->setIcon(item->second->icon(0));
    }
}

void AssetsPanel::setAssetChangedHandler(std::function<void()> handler)
{
    assetChangedHandler_ = std::move(handler);
}

void AssetsPanel::setAssetCacheRebuildHandler(std::function<void()> handler)
{
    assetCacheRebuildHandler_ = std::move(handler);
}

void AssetsPanel::setStartupScene(std::optional<Arc::Core::Uuid> scene)
{
    startupScene_ = scene;
    refresh();
}

void AssetsPanel::setStartupSceneHandler(
    std::function<void(std::optional<Arc::Core::Uuid>)> handler)
{
    startupSceneHandler_ = std::move(handler);
}

void AssetsPanel::setLogicGraphOpenHandler(
    std::function<void(const std::filesystem::path&)> handler)
{
    logicGraphOpenHandler_ = std::move(handler);
}

void AssetsPanel::setFlipbookOpenHandler(
    std::function<void(Arc::Core::Uuid)> handler)
{
    flipbookOpenHandler_ = std::move(handler);
}

void AssetsPanel::setAnimationGraphOpenHandler(
    std::function<void(Arc::Core::Uuid)> handler)
{
    animationGraphOpenHandler_ = std::move(handler);
}

void AssetsPanel::setSkeletonInspectHandler(
    std::function<void(Arc::Core::Uuid)> handler)
{
    skeletonInspectHandler_ = std::move(handler);
}

void AssetsPanel::setSpriteAtlasEditHandler(
    std::function<void(Arc::Core::Uuid)> handler)
{
    spriteAtlasEditHandler_ = std::move(handler);
}

void AssetsPanel::setSceneOpenHandler(
    std::function<void(const std::filesystem::path&)> handler)
{
    sceneOpenHandler_ = std::move(handler);
}

void AssetsPanel::refresh()
{
    using namespace Arc::Editor;

    QSet<QString> physical;
    std::error_code directoryError;
    for (std::filesystem::recursive_directory_iterator it(assetRoot_, std::filesystem::directory_options::skip_permission_denied, directoryError), end;
         it != end; it.increment(directoryError))
    {
        if (directoryError) { directoryError.clear(); continue; }
        if (it->is_symlink(directoryError)) { it.disable_recursion_pending(); continue; }
        if (!it->is_directory(directoryError)) continue;
        const auto name = it->path().filename().wstring();
        if (name.starts_with(L".")) { it.disable_recursion_pending(); continue; }
        const auto path=it->path().lexically_relative(assetRoot_);
        if (QFileInfo(Destinations::text(it->path())).isJunction() || !isPathWithin(assetRoot_,it->path())){it.disable_recursion_pending();continue;}
        physical.insert("d:"+AV::relative(path));

    }

    auto records=registry_.records();
    const auto updateStatus=[](QTreeWidgetItem* item,const Arc::Assets::AssetRecord& record){
        using Status=Arc::Assets::AssetImportStatus;
        if(item->data(0,AV::State).isValid() && item->data(0,AV::State).toInt()==int(record.status)
            && item->toolTip(2)==QString::fromStdString(record.errorMessage))return false;
        const bool error=record.status==Status::Failed||record.status==Status::Missing;
        item->setData(0,AV::State,int(record.status));
        item->setData(0,AV::Alert,error);
        item->setText(2,record.status==Status::Ready?QString{}:
            I18n::displayName(std::string(Arc::Assets::assetImportStatusName(record.status))));
        item->setToolTip(2,QString::fromStdString(record.errorMessage));
        item->setForeground(2,QBrush(Theme::color(error?Theme::Colors::statusError:Theme::Colors::accentPrimary)));
        return true;
    };
    if(browser_->directoryIndexes.contains("d:") && physical==browser_->physical &&
        browser_->startup==startupScene_ && records.size()==assetItems_.size() &&
        std::ranges::all_of(records,[this](const auto& rec){
            auto it=assetItems_.find(rec.id);
            return it!=assetItems_.end() && it->second->data(0,AV::Path).toString()==AV::relative(rec.relativePath)
                && it->second->data(0,AV::Kind).toInt()==int(rec.type);
        })){
        for(const auto& rec:records){
            auto* item=assetItems_.at(rec.id);
            if(updateStatus(item,rec))
                if(auto* row=browser_->rows->itemFromIndex(browser_->contentIndexes.value(Browser::id(item))))
                    browser_->metadata(row,item);
        }
        return;
    }
    browser_->startup=startupScene_;
    browser_->beforeRefresh();
    std::set<QString> selectedPaths;
    for (const auto* item : tree_->selectedItems())
        selectedPaths.insert(Browser::id(item));
    std::map<std::filesystem::path, bool> expanded;
    for (QTreeWidgetItemIterator it(tree_); *it; ++it)
        if ((*it)->data(0, FolderRole).toBool())
            expanded.emplace(std::filesystem::path((*it)->data(0, Qt::UserRole + 1).toString().toStdWString()), (*it)->isExpanded());
    const auto* current = tree_->currentItem();
    const QString selectedId = current ? current->data(0, Qt::UserRole + 2).toString() : QString{};
    const QString selectedFolder = current && current->data(0, FolderRole).toBool()
        ? current->data(0, Qt::UserRole + 1).toString() : QString{};
    const int scroll = tree_->verticalScrollBar()->value();
    tree_->setUpdatesEnabled(false);
    assetItems_.clear();
    tree_->clear();

    const QIcon folderIcon = Icons::icon(Icons::Id::Folder, 64, Theme::color(Theme::Colors::statusWarn));
    std::map<std::filesystem::path, QTreeWidgetItem*> folders;
    QTreeWidgetItem* selection = nullptr;

    std::ranges::sort(records, [](const auto& left, const auto& right) {
        return left.relativePath < right.relativePath;
    });
    const auto ensureFolder = [&](const std::filesystem::path& folderPath) {
        QTreeWidgetItem* parent = nullptr;
        std::filesystem::path directory;
        for (const auto& part : folderPath)
        {
            directory /= part;
            auto found = folders.find(directory);
            if (found == folders.end())
            {
                auto* folder = parent ? new AssetTreeItem(parent) : new AssetTreeItem(tree_);
                folder->setText(0, QString::fromStdWString(part.wstring()));
                folder->setText(1, I18n::translate("Folder"));
                folder->setIcon(0, folderIcon);
                folder->setData(0, FolderRole, true);
                folder->setData(0, Qt::UserRole + 1, AV::relative(directory));
                folder->setToolTip(0, QString::fromStdWString((assetRoot_ / directory).wstring()));
                folder->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
                folder->setSelected(selectedPaths.contains("d:"+AV::relative(directory)));
                const auto state = expanded.find(directory);
                folder->setExpanded(state != expanded.end() ? state->second
                    : parent == nullptr);
                if (folder->data(0, Qt::UserRole + 1).toString() == selectedFolder)
                    selection = folder;
                found = folders.emplace(directory, folder).first;
            }
            parent = found->second;
        }
        return parent;
    };
    for (const Arc::Assets::AssetRecord& record : records)
    {
        const std::filesystem::path file = assetRoot_ / record.relativePath;
        auto* parent = ensureFolder(record.relativePath.parent_path());
        auto* item = parent ? new AssetTreeItem(parent) : new AssetTreeItem(tree_);
        assetItems_.emplace(record.id, item);
        item->setSelected(selectedPaths.contains("a:"+QString::fromStdString(record.id.toString())));
        item->setText(0, QString::fromStdWString(record.relativePath.filename().wstring()));
        if (startupScene_ == record.id)
        {
            item->setText(0, item->text(0) + I18n::translate(" [Startup]"));
            QFont font = item->font(0);
            font.setBold(true);
            item->setFont(0, font);
        }
        item->setData(0,AV::Kind,int(record.type));
        item->setText(1, assetTypeDisplayName(record.type, file));
        item->setToolTip(0, QString::fromStdWString(file.wstring())
            + (startupScene_ == record.id ? "\n"+I18n::translate("Project startup scene") : QString{}));
        item->setData(0, Qt::UserRole, QString::fromStdWString(file.wstring()));
        item->setData(0, Qt::UserRole + 1,
            AV::relative(record.relativePath));
        item->setData(0, Qt::UserRole + 2,
            QString::fromStdString(record.id.toString()));
        if (!selectedId.isEmpty() && item->data(0, Qt::UserRole + 2).toString() == selectedId)
            selection = item;
        const auto thumbnail = thumbnails_.find(record.id);
        if (thumbnail != thumbnails_.end())
            item->setIcon(0, QIcon(QPixmap::fromImage(thumbnail->second)));
        else
            item->setIcon(0, assetCategoryIcon(record));

        updateStatus(item,record);

    }
    browser_->physical=physical;
    for (const auto& k: physical) static_cast<void>(ensureFolder(std::filesystem::path(k.mid(2).toStdWString())));
    tree_->sortItems(0, Qt::AscendingOrder);
    applySearchFilter();
    if (selection)
        tree_->setCurrentItem(selection, 0, QItemSelectionModel::NoUpdate);
    tree_->verticalScrollBar()->setValue(scroll);
    browser_->afterRefresh();
    tree_->setUpdatesEnabled(true);
}

void AssetsPanel::moveAsset(QTreeWidgetItem* item)
{
    if(!item||!writable())return;
    const auto keys=browser_->keys();
    const std::filesystem::path relative(
        item->data(0, Qt::UserRole + 1).toString().toStdWString());
    const Arc::Assets::AssetRecord* record = registry_.find(relative);
    if (record == nullptr)
    {
        QMessageBox::warning(this, Arc::Editor::I18n::translate("Move Asset"), Arc::Editor::I18n::translate("The selected asset is not registered."));
        return;
    }

    const auto uuid=record->id;
    bool accepted = false;
    const QString destination = QInputDialog::getText(
        this,
        Arc::Editor::I18n::translate("Move / Rename Asset"),
        Arc::Editor::I18n::translate("New path relative to the assets folder:"),
        QLineEdit::Normal,
        QString::fromStdWString(relative.wstring()),
        &accepted);
    if (!writable() || keys!=browser_->keys() || !registry_.find(uuid) || registry_.find(uuid)->relativePath!=relative || !accepted || destination.trimmed().isEmpty())
        return;

    Arc::Assets::AssetFileOperationResult result;
    {
        struct ScanPauseGuard final
        {
            const std::function<void(bool)>& handler;
            explicit ScanPauseGuard(const std::function<void(bool)>& h) : handler(h)
            {
                if (handler)
                    handler(true);
            }
            ~ScanPauseGuard()
            {
                if (handler)
                    handler(false);
            }
        } pauseGuard(scanPauseHandler_);
        Arc::Assets::AssetFileOperations operations(assetRoot_, registry_);
        result = operations.move(
            uuid,
            std::filesystem::path(destination.trimmed().toStdWString()));
    }
    if (!result)
    {
        QMessageBox::critical(
            this, Arc::Editor::I18n::translate("Move Asset Failed"), QString::fromStdString(result.message));
        return;
    }
    if (assetChangedHandler_)
        assetChangedHandler_();
    else
        refresh();
}

void AssetsPanel::deleteSelectedAssets()
{
    if(!writable())return;
    const auto keys=browser_->keys();
    std::vector<std::filesystem::path> paths;
    for(const auto& k:keys){
        auto* item=browser_->source.value(k);
        if(!item || (k.startsWith("d:")&&!browser_->physical.contains(k)))return;
        std::filesystem::path path(item->data(0,AV::Path).toString().toStdWString());
        if(!isPathWithin(assetRoot_,assetRoot_/path))return;
        if(k.startsWith("a:")){
            auto* rec=registry_.find(path);
            if(!rec||k!="a:"+QString::fromStdString(rec->id.toString()))return;
        }
        paths.push_back(path);
    }
    if (paths.empty()) return;
    Arc::Assets::AssetFileOperations operations(assetRoot_, registry_);
    std::string error;
    const auto plan = operations.planRemoval(paths, error);
    if (!plan) { QMessageBox::warning(this, Arc::Editor::I18n::translate("Delete Assets"), QString::fromStdString(error)); return; }
    if (startupScene_ && std::ranges::find(plan->assets, *startupScene_) != plan->assets.end())
    {
        QMessageBox::warning(this, Arc::Editor::I18n::translate("Delete Assets"), Arc::Editor::I18n::translate("Clear or change the project startup scene before deleting its file or folder."));
        return;
    }
    using Arc::Editor::I18n::translate;
    QString details;
    for (const auto& entry : plan->entries)
        details += QString::fromStdWString((plan->root / entry.relativePath).wstring())
            + translate(" (%1, %2 files, %3 bytes)\n").arg(translate(entry.directory ? "Folder" : "File")).arg(entry.files).arg(entry.bytes);
    for (const auto id : plan->dependents)
        if (const auto* dependent = registry_.find(id))
            details += translate("Referenced by: ") + QString::fromStdWString((plan->root / dependent->relativePath).wstring()) + "\n";
    QMessageBox prompt(QMessageBox::Warning, translate("Delete Selected Assets"),
        translate("Move %1 files (%2 bytes) and selected folders out of the asset directory?\n\nDestination: %3\nSpace freed now: 0 bytes (files are retained for recovery).")
            .arg(plan->files).arg(plan->bytes).arg(QString::fromStdWString(plan->archive.wstring())), QMessageBox::Yes | QMessageBox::No, this);
    if (!plan->dependents.empty()) prompt.setInformativeText(translate("Other resources reference this selection. Their references will become unresolved."));
    prompt.setDetailedText(details);
    prompt.setDefaultButton(QMessageBox::No);
    if (prompt.exec() != QMessageBox::Yes || !writable() || keys!=browser_->keys())return;
    for (qsizetype i = 0; i < keys.size(); ++i)
    {
        const auto* item = browser_->source.value(keys[i]);
        if (!item || item->data(0, AV::Path).toString().toStdWString() != paths[i].wstring())
            return;
    }
    if(startupScene_ && std::ranges::find(plan->assets,*startupScene_)!=plan->assets.end())return;
    Arc::Assets::AssetFileOperationResult result;
    {
        struct ScanPauseGuard final
        {
            const std::function<void(bool)>& handler;
            explicit ScanPauseGuard(const std::function<void(bool)>& h) : handler(h)
            {
                if (handler)
                    handler(true);
            }
            ~ScanPauseGuard()
            {
                if (handler)
                    handler(false);
            }
        } pauseGuard(scanPauseHandler_);
        result = operations.archiveRemoval(*plan, !plan->dependents.empty());
    }
    if (!result) { QMessageBox::critical(this, Arc::Editor::I18n::translate("Delete Assets"), QString::fromStdString(result.message)); return; }
    for (const auto id : plan->assets) thumbnails_.erase(id);
    if (assetChangedHandler_) assetChangedHandler_();
    else refresh();
}

void AssetsPanel::setPrefabInstantiateHandler(std::function<void(const std::filesystem::path&)> handler)
{
    prefabInstantiateHandler_ = std::move(handler);
}

bool AssetsPanel::selectAsset(const Arc::Core::Uuid id)
{
    const auto it = assetItems_.find(id);
    if (it == assetItems_.end() || it->second == nullptr || tree_ == nullptr)
        return false;
    searchEdit_->clear();
    QTreeWidgetItem* item = it->second;
    if(browser_->dual){
        const auto k=Browser::id(item);
        const auto path=Browser::parentOf(item->data(0,AV::Path).toString());
        if(browser_->directoryIndexes.contains("d:"+path)) browser_->navigate(path);
        else {
            browser_->scope->setChecked(false);
            searchEdit_->setText(item->text(0).split(" [").first());
        }
        auto index=browser_->contentIndexes.value(k);
        if(!index.isValid())return false;
        browser_->origin=browser_->files;
        browser_->files->selectionModel()->setCurrentIndex(index,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
        browser_->files->scrollTo(index);
        return true;
    }
    for (QTreeWidgetItem* parent = item->parent(); parent != nullptr; parent = parent->parent())
        parent->setExpanded(true);
    item->setHidden(false);
    tree_->clearSelection();
    tree_->setCurrentItem(item);
    item->setSelected(true);
    tree_->scrollToItem(item, QAbstractItemView::PositionAtCenter);
    return true;
}

std::optional<Arc::Core::Uuid> AssetsPanel::selectedAssetId() const
{
    if (tree_ == nullptr)
        return std::nullopt;
    if(browser_->dual){
        if(browser_->origin!=browser_->files)return {};
        auto index=browser_->files->currentIndex();
        if(!index.isValid() || !browser_->files->selectionModel()->isSelected(index))return {};
        return Arc::Core::Uuid::parse(index.data(AV::Uuid).toString().toStdString());
    }
    const QTreeWidgetItem* current = tree_->currentItem();
    if(current && (!current->isSelected()||current->isHidden()))return {};
    if (current == nullptr || current->data(0, FolderRole).toBool())
        return std::nullopt;
    return Arc::Core::Uuid::parse(current->data(0, Qt::UserRole + 2).toString().toStdString());
}

void AssetsPanel::setEditingEnabled(const bool enabled)
{
    editingEnabled_ = enabled;
    updateImportActionState();
}

void AssetsPanel::setScanPauseHandler(std::function<void(bool)> handler)
{
    scanPauseHandler_ = std::move(handler);
}

void AssetsPanel::setSessionCheckHandler(std::function<bool()> handler)
{
    sessionCheckHandler_ = std::move(handler);
}

void AssetsPanel::setDocumentContextProvider(
    std::function<std::pair<Arc::Core::Uuid, std::size_t>()> provider)
{
    documentContextProvider_ = std::move(provider);
}

void AssetsPanel::updateImportActionState()
{
    if(newMaterialAction_)newMaterialAction_->setEnabled(editingEnabled_);
    const bool enabled = editingEnabled_ && !importBusy_ && !assetRoot_.empty();
    if (importFilesAction_ != nullptr)
        importFilesAction_->setEnabled(enabled);
    if (importFolderAction_ != nullptr)
        importFolderAction_->setEnabled(enabled);
    if (newFlipbookAction_ != nullptr)
        newFlipbookAction_->setEnabled(editingEnabled_ && !newFlipbookDialogOpen_);
    if (newAnimationGraphAction_ != nullptr)
        newAnimationGraphAction_->setEnabled(editingEnabled_ && !newAnimationGraphDialogOpen_);
}

void AssetsPanel::openImportFilePicker(const std::filesystem::path& targetDir)
{
    if (!editingEnabled_ || importBusy_ || assetRoot_.empty())
        return;

    using namespace Arc::Editor;
    const QString filter = QStringLiteral("%1 (*.png *.jpg *.jpeg *.bmp *.tga *.dds *.wav *.ogg *.mp3 *.flac *.ttf *.otf *.lua *.arcscene *.arcprefab *.arcflipbook *.arcanimgraph *.gltf *.glb);;"
                                          "%2 (*.gltf *.glb);;"
                                          "%3 (*.png *.jpg *.jpeg *.bmp *.tga *.dds);;"
                                          "%4 (*.wav *.ogg *.mp3 *.flac);;"
                                          "%5 (*.ttf *.otf);;"
                                          "%6 (*.arcflipbook *.arcanimgraph);;"
                                          "%7 (*.lua *.arcscene *.arcprefab);;"
                                          "%8 (*.*)")
        .arg(I18n::translate("Supported Assets"))
        .arg(I18n::translate("Models"))
        .arg(I18n::translate("Images"))
        .arg(I18n::translate("Audio"))
        .arg(I18n::translate("Fonts"))
        .arg(I18n::translate("Flipbooks"))
        .arg(I18n::translate("Scripts & Scenes"))
        .arg(I18n::translate("All Files"));

    const QStringList chosen = QFileDialog::getOpenFileNames(
        this,
        I18n::translate("Select Files to Import"),
        QString{},
        filter);
    if (chosen.isEmpty())
        return;

    std::vector<std::filesystem::path> sources;
    sources.reserve(static_cast<std::size_t>(chosen.size()));
    for (const QString& path : chosen)
    {
        if (!path.isEmpty())
            sources.emplace_back(path.toStdWString());
    }
    if (sources.empty())
        return;
    openImportDialog(sources, targetDir);
}

void AssetsPanel::openImportFolderPicker(const std::filesystem::path& targetDir)
{
    if (!editingEnabled_ || importBusy_ || assetRoot_.empty())
        return;

    const QString chosen = QFileDialog::getExistingDirectory(
        this,
        Arc::Editor::I18n::translate("Select Folder to Import"),
        QString{},
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (chosen.isEmpty())
        return;
    openImportDialog({std::filesystem::path(chosen.toStdWString())}, targetDir);
}

void AssetsPanel::openImportDialog(
    const std::vector<std::filesystem::path>& sources,
    const std::filesystem::path& targetDir)
{
    if (!editingEnabled_ || importBusy_ || assetRoot_.empty() || sources.empty())
        return;

    if(!writable())return;
    if(!Arc::Editor::Destinations::validate(assetRoot_,targetDir,true)){
        QMessageBox::warning(this,Arc::Editor::I18n::translate("Import"),Arc::Editor::I18n::translate("Invalid asset destination"));
        return;
    }
    auto destinationRel=targetDir.lexically_relative(assetRoot_).lexically_normal();
    if(destinationRel==".")destinationRel.clear();

    importBusy_ = true;
    updateImportActionState();

    Arc::Editor::AssetImportDialog dialog(
        assetRoot_,
        registry_,
        sources,
        destinationRel,
        [this]() {
            if (assetChangedHandler_)
                assetChangedHandler_();
            else
                refresh();
        },
        [this]() {
            if (sessionCheckHandler_ && !sessionCheckHandler_())
                return false;
            return editingEnabled_ && !assetRoot_.empty() && std::filesystem::is_directory(assetRoot_);
        },
        scanPauseHandler_,
        this);
    dialog.locate=[this](std::filesystem::path rel){
        if(auto* r=registry_.find(rel))static_cast<void>(selectAsset(r->id));
        else if(browser_->dual)browser_->navigate(AV::relative(rel));
    };
    dialog.exec();

    importBusy_ = false;
    updateImportActionState();
}

#include "AssetsBrowserSmoke.inl"
