// Projections contain presentation roles only. Resolve actions against the current source by key.
namespace AV = Arc::Editor::AssetViews;
struct AssetsPanel::Browser final : QObject
{
    AssetsPanel &p;
    QSplitter *split = new QSplitter(Qt::Horizontal);
    QTreeView *folders = new Arc::Editor::EditorBranches<QTreeView>;
    QListView *files = new QListView;
    QStackedWidget *pages = new QStackedWidget;
    AV::Projection *dirs = new AV::Projection(folders);
    AV::Projection *rows = new AV::Projection(files);
    AV::Tile *tile = new AV::Tile(files);
    QHBoxLayout *trail = new QHBoxLayout;
    QLabel *count = new QLabel;
    QToolButton *back{}, *forward{}, *up{};
    QSlider *slider = new QSlider(Qt::Horizontal);
    QAction *scope{};
    bool dual = true, local = false, changing = false;
    std::optional<Arc::Core::Uuid> startup;
    QString cwd, query;
    QStringList past, future;
    QHash<QString, AV::Anchor> positions;
    QHash<QString, QModelIndex> directoryIndexes, contentIndexes;
    QHash<QString, QTreeWidgetItem *> source;
    QSet<QString> physical;
    QSet<QString> expanded;
    AV::Anchor left, single;
    QStringList selected;
    QString current;
    QAbstractItemView *origin{};
    int preferredWidth = 176;
    QString rootName() const
    {
        return QString::fromStdWString(p.assetRoot_.filename().wstring());
    }
    QString lastSearch;
    QString location() const
    {
        return query.isEmpty() ? cwd : cwd + "|" + query + (local ? "|local" : "");
    }
    static QString id(const QTreeWidgetItem *item)
    {
        if (!item)
            return {};
        return item->data(0, AV::Folder).toBool()
                   ? "d:" + QDir::fromNativeSeparators(item->data(0, AV::Path).toString())
                   : "a:" + item->data(0, AV::Uuid).toString();
    }
    QStringList keys() const
    {
        QStringList result;
        auto *view = dual ? origin : static_cast<QAbstractItemView *>(p.tree_);
        if (view && (!dual || view == files || view == folders))
            for (const auto &i : view->selectionModel()->selectedRows())
            {
                const QString k = AV::key(i);
                if (source.contains(k))
                    result << k;
            }
        result.sort();
        return result;
    }
    void status()
    {
        if (changing)
            return;
        count->setText(Arc::Editor::I18n::translate("%1 items · %2 selected")
                           .arg(dual ? rows->rowCount() : source.size())
                           .arg(keys().size()));
    }
    void remember()
    {
        if (dual)
        {
            if (!query.isEmpty())
                positions.remove(lastSearch);
            if (!query.isEmpty())
                lastSearch = location();
            positions[location()] = AV::Anchor::capture(files);
        }
        else
            single = AV::Anchor::capture(p.tree_);
    }
    void beforeRefresh()
    {
        remember();
        left = AV::Anchor::capture(folders);
        expanded.clear();
        for (auto i : directoryIndexes)
            if (folders->isExpanded(i))
                expanded.insert(AV::key(i));
        selected = keys();
        current = AV::key(files->currentIndex());
        changing = true;
        source.clear();
        physical.clear();
    }
    void afterRefresh()
    {
        using namespace Arc::Editor;
        dirs->clear();
        directoryIndexes.clear();
        auto *root = new QStandardItem(
            Icons::icon(Icons::Id::OpenFolder, 16, Theme::color(Theme::Colors::statusWarn)), rootName());
        root->setData(true, AV::Folder);
        root->setDragEnabled(false);
        dirs->appendRow(root);
        directoryIndexes["d:"] = root->index();
        QHash<QString, QModelIndex> treeIndexes;
        for (QTreeWidgetItemIterator it(p.tree_); *it; ++it)
        {
            auto *item = *it;
            const auto k = id(item);
            source[k] = item;
            treeIndexes[k] = p.tree_->indexFromItem(item);
            if (!item->data(0, AV::Folder).toBool() || !physical.contains(k))
                continue;
            auto *parent = item->parent() ? dirs->itemFromIndex(directoryIndexes.value(id(item->parent()))) : root;
            if (!parent)
                continue;
            auto *folder = new QStandardItem(item->icon(0), item->text(0));
            folder->setData(true, AV::Folder);
            folder->setData(k.mid(2), AV::Path);
            folder->setToolTip(item->toolTip(0));
            parent->appendRow(folder);
            directoryIndexes[k] = folder->index();
            if (expanded.contains(k))
                folders->setExpanded(folder->index(), true);
        }
        folders->setExpanded(root->index(), expanded.isEmpty() || expanded.contains("d:"));
        while (!cwd.isEmpty() && !directoryIndexes.contains("d:" + cwd))
            cwd = parentOf(cwd);
        highlightFolder(false);
        left.restore(folders, directoryIndexes);
        rebuild(true);
        if (!dual)
            single.restore(p.tree_, treeIndexes);
        changing = false;
        status();
    }
    static QString parentOf(QString path)
    {
        int sep = path.lastIndexOf('/');
        return sep < 0 ? QString{} : path.left(sep);
    }
    void highlightFolder(bool reveal)
    {
        const auto i = directoryIndexes.value("d:" + cwd);
        for (auto parent = i.parent(); parent.isValid(); parent = parent.parent())
            folders->setExpanded(parent, true);
        folders->selectionModel()->setCurrentIndex(i, QItemSelectionModel::ClearAndSelect |
                                                          QItemSelectionModel::Rows);
        if (reveal)
            folders->scrollTo(i);
    }
    void metadata(QStandardItem *row, QTreeWidgetItem *item)
    {
        row->setIcon(item->icon(0));
        row->setData(item->text(1), AV::Kind);
        row->setData(item->text(2), AV::State);
        row->setData(item->data(0, AV::Alert), AV::Alert);
        row->setToolTip(item->toolTip(0) + "\n" + item->text(1) + " " + item->text(2) + " " + item->toolTip(2));
    }
    void rebuild(bool restoreSelection = false)
    {
        changing = true;
        files->setUpdatesEnabled(false);
        rows->clear();
        contentIndexes.clear();
        tile->search = !query.isEmpty();
        QList<QTreeWidgetItem *> matches;
        for (auto it = source.cbegin(); it != source.cend(); ++it)
        {
            auto *item = it.value();
            const bool folder = item->data(0, AV::Folder).toBool();
            if (folder && !physical.contains(it.key()))
                continue;
            auto path = QDir::fromNativeSeparators(item->data(0, AV::Path).toString());
            if (query.isEmpty())
            {
                if (parentOf(path) != cwd)
                    continue;
            }
            else if ((local && !cwd.isEmpty() && !path.startsWith(cwd + "/")) ||
                     !(path.contains(query, Qt::CaseInsensitive) ||
                       item->text(1).contains(query, Qt::CaseInsensitive)))
                continue;
            matches << item;
        }
        std::sort(matches.begin(), matches.end(), [](auto *a, auto *b) {
            bool fa = a->data(0, AV::Folder).toBool(), fb = b->data(0, AV::Folder).toBool();
            if (fa != fb)
                return fa;
            int cmp = a->text(0).compare(b->text(0), Qt::CaseInsensitive);
            return cmp ? cmp < 0 : a->data(0, AV::Path).toString() < b->data(0, AV::Path).toString();
        });
        for (auto *item : matches)
        {
            auto *row = new QStandardItem(item->text(0));
            for (int role : {AV::Folder, AV::Uuid, AV::Path, Qt::UserRole + 0})
                row->setData(item->data(0, role), role);
            auto path = QDir::fromNativeSeparators(row->data(AV::Path).toString());
            row->setData(path, AV::Path);
            row->setData(rootName() + "/" + parentOf(path), AV::Parent);
            metadata(row, item);
            rows->appendRow(row);
            contentIndexes[id(item)] = row->index();
        }
        if (restoreSelection && origin == files)
        {
            for (const auto &k : selected)
                if (contentIndexes.contains(k))
                    files->selectionModel()->select(contentIndexes.value(k),
                                                    QItemSelectionModel::Select | QItemSelectionModel::Rows);
            if (contentIndexes.contains(current))
                files->selectionModel()->setCurrentIndex(contentIndexes.value(current),
                                                         QItemSelectionModel::NoUpdate);
        }
        positions.value(location()).restore(files, contentIndexes);
        files->setUpdatesEnabled(true);
        breadcrumbs();
        changing = false;
        status();
    }
    void breadcrumbs()
    {
        while (auto *item = trail->takeAt(0))
        {
            if (auto *w = item->widget())
            {
                w->hide();
                w->deleteLater();
            }
            delete item;
        }
        auto crumb = [this](QString name, QString path) {
            auto *b = new QToolButton;
            b->setText(name);
            b->setToolTip(rootName() + "/" + path);
            b->setAutoRaise(true);
            b->setFixedHeight(22);
            b->setMinimumWidth(0);
            b->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            connect(b, &QToolButton::clicked, this, [this, path] { navigate(path); });
            trail->addWidget(b);
        };
        crumb(rootName(), {});
        QString path;
        for (const auto &part : cwd.split('/', Qt::SkipEmptyParts))
        {
            path = path.isEmpty() ? part : path + "/" + part;
            auto *sep = new QLabel;
            sep->setPixmap(Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::ChevronRight, 11).pixmap(11));
            trail->addWidget(sep);
            crumb(part, path);
        }
        trail->addStretch();
        back->setEnabled(!past.isEmpty());
        forward->setEnabled(!future.isEmpty());
        up->setEnabled(!cwd.isEmpty());
    }
    void navigate(QString path, bool record = true)
    {
        if (!directoryIndexes.contains("d:" + path))
            return;
        remember();
        if (record && cwd != path)
        {
            past << cwd;
            future.clear();
        }
        changing = true;
        cwd = path;
        {
            QSignalBlocker guard(p.searchEdit_);
            p.searchEdit_->clear();
        }
        query.clear();
        origin = files;
        highlightFolder(true);
        rebuild();
    }
    void history(QStringList &from, QStringList &to)
    {
        while (!from.empty())
        {
            const QString path = from.takeLast();
            if (directoryIndexes.contains("d:" + path))
            {
                to << cwd;
                navigate(path, false);
                return;
            }
        }
        breadcrumbs();
    }
    void search()
    {
        if (changing)
            return;
        remember();
        query = p.searchEdit_->text().trimmed();
        origin = files;
        p.tree_->clearSelection();
        rebuild();
    }
    void size(int n)
    {
        remember();
        tile->scale = n;
        files->setViewMode(n == 20 ? QListView::ListMode : QListView::IconMode);
        files->setMovement(QListView::Static);
        files->setWrapping(n != 20);
        files->setResizeMode(QListView::Adjust);
        files->setSpacing(0);
        files->setGridSize({});
        files->setIconSize(QSize(n, n));
        files->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        files->setDragDropMode(QAbstractItemView::DragDrop);
        files->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        p.tree_->setIconSize({n, n});
        positions.value(location()).restore(files, contentIndexes);
        if (!dual)
        {
            QHash<QString, QModelIndex> indexes;
            for (auto *item : source)
                indexes[id(item)] = p.tree_->indexFromItem(item);
            single.restore(p.tree_, indexes);
        }
    }
    void narrow()
    {
        const bool show = p.width() >= 450;
        if (show != !folders->isHidden())
        {
            folders->setVisible(show);
            if (show)
                split->setSizes({preferredWidth, qMax(200, p.width() - preferredWidth)});
            else if (origin == folders)
            {
                origin = files;
                files->clearSelection();
                status();
            }
        }
        p.importProgressLabel_->setMaximumWidth(qMax(0, p.width() - 390));
    }
    void activate(QModelIndex i)
    {
        if (!i.isValid())
            return;
        if (i.data(AV::Folder).toBool())
            navigate(i.data(AV::Path).toString());
        else if (auto *item = source.value(AV::key(i)))
            p.tree_->itemDoubleClicked(item, 0);
    }
    void install(QAbstractItemView *view)
    {
        view->setMinimumSize(0, 0);
        view->setFrameShape(QFrame::NoFrame);
        view->setEditTriggers(QAbstractItemView::NoEditTriggers);
        view->setDragDropMode(QAbstractItemView::DragDrop);
        view->setDefaultDropAction(Qt::CopyAction);
        view->setMouseTracking(true);
        view->setContextMenuPolicy(Qt::CustomContextMenu);
        view->viewport()->installEventFilter(this);
        view->installEventFilter(this);
        new AV::Wheel(view);
        connect(view->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this, view] {
            if (changing)
                return;
            if (view == files)
                origin = files;
            status();
        });
        connect(view, &QWidget::customContextMenuRequested, this, [this, view](QPoint pos) {
            auto i = view->indexAt(pos);
            origin = view;
            if (!i.isValid())
                view->clearSelection();
            else if (!view->selectionModel()->isSelected(i))
                view->setCurrentIndex(i);
            else
                view->selectionModel()->setCurrentIndex(i, QItemSelectionModel::NoUpdate);
            status();
            p.showAssetMenu(source.value(AV::key(i)), view->viewport()->mapToGlobal(pos),
                            view == folders && i.isValid() && i.data(AV::Path).toString().isEmpty());
        });
    }
    bool eventFilter(QObject *watched, QEvent *event) override;
    Browser(AssetsPanel &panel, QVBoxLayout *layout, QHBoxLayout *bar, QComboBox *preset,
            QToolButton *rebuildButton);
};

AssetsPanel::Browser::Browser(AssetsPanel &panel, QVBoxLayout *layout, QHBoxLayout *bar, QComboBox *preset,
                              QToolButton *rebuildButton)
    : QObject(&panel), p(panel), origin(files)
{
    using namespace Arc::Editor;
    split->setObjectName("AssetsBrowserSplitter");
    folders->setObjectName("AssetsFolderTree");
    files->setObjectName("AssetsContentView");
    folders->setModel(dirs);
    folders->setHeaderHidden(true);
    folders->setIndentation(15);
    folders->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    folders->setSelectionMode(QAbstractItemView::SingleSelection);
    files->setModel(rows);
    files->setItemDelegate(tile);
    files->setSelectionMode(QAbstractItemView::ExtendedSelection);
    files->setUniformItemSizes(true);
    install(files);
    install(folders);
    new AV::Wheel(p.tree_);
    auto *right = new QWidget;
    right->setMinimumWidth(0);
    auto *column = new QVBoxLayout(right);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    auto *nav = new QHBoxLayout;
    nav->setSpacing(2);
    auto button = [](Icons::Id icon, const char *hint, const char *name) {
        auto *b = new QToolButton;
        b->setObjectName(name);
        b->setAutoRaise(true);
        b->setFixedSize(22, 22);
        b->setIcon(Icons::icon(icon, 14, Theme::color(Theme::Colors::textSecondary)));
        b->setToolTip(I18n::translate(hint));
        return b;
    };
    auto *more = button(Icons::Id::MoreDots, "View options", "AssetsViewMode");
    more->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(more);
    more->setMenu(menu);
    auto *mode = menu->addAction(I18n::translate("Single-column tree"));
    mode->setObjectName("AssetsSingleColumn");
    mode->setCheckable(true);
    connect(mode, &QAction::toggled, this, [this](bool one) {
        remember();
        dual = !one;
        origin = files;
        p.tree_->clearSelection();
        files->clearSelection();
        pages->setCurrentWidget(dual ? static_cast<QWidget *>(split) : p.tree_);
        if (dual)
        {
            narrow();
            rebuild();
        }
        else
        {
            QHash<QString, QModelIndex> indexes;
            for (auto *w : source)
                indexes[id(w)] = p.tree_->indexFromItem(w);
            single.restore(p.tree_, indexes);
        }
        status();
    });
    scope = menu->addAction(I18n::translate("Search this folder and subfolders"));
    scope->setCheckable(true);
    connect(scope, &QAction::toggled, this, [this](bool value) {
        remember();
        local = value;
        origin = files;
        rebuild();
    });
    menu->addAction(rebuildButton->icon(), rebuildButton->toolTip(), rebuildButton, &QToolButton::click);
    bar->addWidget(more);
    back = button(Icons::Id::ChevronRight, "Back", "AssetsBack");
    back->setIcon(QIcon(back->icon().pixmap(14).transformed(QTransform().scale(-1, 1))));
    forward = button(Icons::Id::ChevronRight, "Forward", "AssetsForward");
    up = button(Icons::Id::ChevronUp, "Parent folder", "AssetsUp");
    nav->addWidget(back);
    nav->addWidget(forward);
    nav->addWidget(up);
    auto *crumbs = new QWidget;
    crumbs->setObjectName("AssetsBreadcrumb");
    crumbs->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    crumbs->setLayout(trail);
    trail->setContentsMargins(2, 0, 0, 0);
    trail->setSpacing(1);
    nav->addWidget(crumbs, 1);
    column->addLayout(nav);
    column->addWidget(files, 1);
    connect(back, &QToolButton::clicked, this, [this] { history(past, future); });
    connect(forward, &QToolButton::clicked, this, [this] { history(future, past); });
    connect(up, &QToolButton::clicked, this, [this] { navigate(parentOf(cwd)); });
    connect(folders, &QTreeView::clicked, this, [this](QModelIndex i) {
        if (i.isValid())
        {
            if (i.data(AV::Path).toString() != cwd || !query.isEmpty())
                navigate(i.data(AV::Path).toString());
            origin = folders;
            status();
        }
    });
    connect(folders->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](QModelIndex i) {
        if (changing || !i.isValid() || !folders->hasFocus())
            return;
        const auto path = i.data(AV::Path).toString();
        if (path != cwd)
        {
            navigate(path);
            origin = folders;
            status();
        }
    });
    connect(files, &QListView::doubleClicked, this, [this](QModelIndex i) { activate(i); });
    connect(p.tree_, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (!dual)
            status();
    });
    split->addWidget(folders);
    split->addWidget(right);
    split->setChildrenCollapsible(false);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({176, 520});
    connect(split, &QSplitter::splitterMoved, this, [this](int x, int) {
        if (x > 0)
            preferredWidth = x;
    });
    pages->addWidget(split);
    pages->addWidget(p.tree_);
    pages->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    layout->addWidget(pages, 1);
    auto *bottom = new QHBoxLayout;
    count->setProperty("muted", true);
    count->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bottom->addWidget(count, 1);
    p.importProgressLabel_->setMinimumWidth(0);
    bottom->addWidget(p.importProgressLabel_);
    slider->setObjectName("AssetsIconScale");
    slider->setFixedWidth(110);
    slider->setRange(20, 64);
    slider->setToolTip(I18n::translate("Thumbnail size"));
    bottom->addWidget(slider);
    layout->addLayout(bottom);
    connect(slider, &QSlider::valueChanged, this, [this, preset](int n) {
        QSignalBlocker guard(preset);
        preset->setCurrentIndex(n == 20 ? 0 : n <= 52 ? 1 : 2);
        size(n);
    });
    connect(preset, &QComboBox::currentIndexChanged, this,
            [this, preset] { slider->setValue(preset->currentData().toInt()); });
    slider->setValue(40);
}

bool AssetsPanel::Browser::eventFilter(QObject *watched, QEvent *event)
{
    auto *view =
        (watched == files || watched == files->viewport()) ? static_cast<QAbstractItemView *>(files) : folders;
    if (!dual || changing)
        return false;
    if (event->type() == QEvent::KeyPress)
    {
        auto *k = static_cast<QKeyEvent *>(event);
        if (k->key() == Qt::Key_Delete)
        {
            if (origin == view)
                p.deleteSelectedAssets();
            return true;
        }
        if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter)
        {
            activate(view->currentIndex());
            return true;
        }
        if (k->key() == Qt::Key_Backspace)
        {
            navigate(parentOf(cwd));
            return true;
        }
        if (view == folders)
            origin = folders;
    }
    if (event->type() == QEvent::MouseButtonPress)
    {
        origin = view;
        if (view == folders)
        {
            files->clearSelection();
            origin = folders;
            status();
        }
    }
    if (event->type() != QEvent::DragEnter && event->type() != QEvent::DragMove && event->type() != QEvent::Drop)
        return false;
    auto *e = static_cast<QDropEvent *>(event);
    auto *data = e->mimeData();
    const bool own = data->hasFormat(AssetUuidsMimeType) || data->hasFormat(AssetFoldersMimeType) ||
                     data->hasFormat(AssetUuidMimeType);
    const bool internal = own && (e->source() == files || e->source() == folders);
    if (!p.writable() || (!internal && (own || !data->hasUrls())))
    {
        e->ignore();
        return true;
    }
    const auto index = view->indexAt(e->position().toPoint());
    const auto dest = index.isValid()
                          ? (index.data(AV::Folder).toBool() ? index.data(AV::Path).toString()
                                                             : Browser::parentOf(index.data(AV::Path).toString()))
                          : cwd;
    if (!directoryIndexes.contains("d:" + dest))
    {
        e->ignore();
        return true;
    }
    e->setDropAction(Qt::CopyAction);
    e->accept();
    if (event->type() != QEvent::Drop)
        return true;
    const auto folder = p.assetRoot_ / dest.toStdWString();
    if (internal)
    {
        QStringList ids;
        for (auto id : QString::fromUtf8(data->data(AssetUuidsMimeType)).split('\n', Qt::SkipEmptyParts))
            ids << "a:" + id;
        for (auto path : QString::fromUtf8(data->data(AssetFoldersMimeType)).split('\n', Qt::SkipEmptyParts))
            ids << "d:" + path;
        ids.sort();
        if (ids != keys() || e->source() != origin)
        {
            e->ignore();
            return true;
        }
        QTimer::singleShot(0, this, [this, ids, folder] { p.moveSelection(ids, folder); });
    }
    else
    {
        std::vector<std::filesystem::path> sources;
        for (auto url : data->urls())
            if (url.isLocalFile() && !url.toLocalFile().isEmpty())
                sources.emplace_back(url.toLocalFile().toStdWString());
        if (sources.empty())
        {
            e->ignore();
            return true;
        }
        QTimer::singleShot(0, this, [this, sources, folder] { p.openImportDialog(sources, folder); });
    }
    return true;
}

void AssetsPanel::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    if (browser_)
        browser_->narrow();
}
bool AssetsPanel::writable() const
{
    return editingEnabled_ && !importBusy_ && !assetRoot_.empty() &&
           (!sessionCheckHandler_ || sessionCheckHandler_());
}
std::filesystem::path AssetsPanel::currentDirectory() const
{
    return browser_ && browser_->dual && !browser_->cwd.isEmpty() ? assetRoot_ / browser_->cwd.toStdWString()
                                                                  : assetRoot_;
}
void AssetsPanel::moveSelection(const QStringList &keys, const std::filesystem::path &folder)
{
    using namespace Arc::Editor;
    namespace fs = std::filesystem;
    if (keys.empty() || !writable() || keys != browser_->keys())
        return;
    std::error_code ec;
    if (!isPathWithin(assetRoot_, folder) || !fs::is_directory(folder, ec))
        return;
    struct Move
    {
        Arc::Core::Uuid id;
        fs::path from, to;
    };
    std::vector<Move> moves;
    QSet<QString> targets;
    for (auto k : keys)
    {
        auto id = Arc::Core::Uuid::parse(k.mid(2).toStdString());
        auto *record = k.startsWith("a:") && id ? registry_.find(*id) : nullptr;
        if (!record)
        {
            QMessageBox::warning(this, I18n::translate("Move Asset"),
                                 I18n::translate("Only registered files can be moved."));
            return;
        }
        auto target = (folder / record->relativePath.filename()).lexically_relative(assetRoot_);
        if (target == record->relativePath)
            continue;
        auto key = AV::relative(target).toCaseFolded();
        if (target.empty() || targets.contains(key) || fs::exists(assetRoot_ / target, ec) || ec)
        {
            QMessageBox::warning(this, I18n::translate("Move Asset"), I18n::translate("Destination exists"));
            return;
        }
        targets.insert(key);
        moves.push_back({*id, record->relativePath, target});
    }
    if (moves.empty())
        return;
    if (scanPauseHandler_)
        scanPauseHandler_(true);
    Arc::Assets::AssetFileOperations ops(assetRoot_, registry_);
    QString error;
    for (auto &m : moves)
    {
        auto *rec = registry_.find(m.id);
        if (!writable() || !rec || rec->relativePath != m.from)
        {
            error = I18n::translate("Selection changed");
            break;
        }
        auto result = ops.move(m.id, m.to);
        if (!result)
        {
            error = QString::fromStdString(result.message);
            break;
        }
    }
    if (scanPauseHandler_)
        scanPauseHandler_(false);
    if (assetChangedHandler_)
        assetChangedHandler_();
    else
        refresh();
    if (!error.isEmpty())
        QMessageBox::warning(this, I18n::translate("Move Asset Failed"), error);
}
