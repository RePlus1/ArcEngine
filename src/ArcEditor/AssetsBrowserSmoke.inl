#include "SmokeScreenshots.h"
#include <QMainWindow>
#include <spdlog/spdlog.h>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTableWidget>

bool AssetsPanel::runBrowserSmoke(QWidget *viewport, QWidget *inspector)
{
    using namespace Arc::Editor;
    namespace fs = std::filesystem;
    const fs::path root = assetRoot_.parent_path();
    if (!root.filename().string().starts_with("ui9Q-test-") || !fs::exists(root / "fixture.flag"))
        return false;
    bool ok = true;
    auto check = [&](bool pass, const char *label) {
        ok &= pass;
        spdlog::info("9Q {} = {}", label, pass);
        return pass;
    };
    const auto wait = [](int ms = 140) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    const auto shot = [&](QWidget *w, QString name) {
        check(w && SmokeScreenshots{}.save(name,w->grab().toImage()),
              name.toStdString().c_str());
    };
    auto &b = *browser_;
    auto *files = b.files;
    auto *folders = b.folders;
    auto *mode = findChild<QAction *>("AssetsSingleColumn");
    auto *hierarchy = window()->findChild<QTreeWidget *>("HierarchyTree");
    if (!check(hierarchy && mode && b.dual && findChildren<QTreeWidget *>().size() == 1, "one source, two panes"))
        return false;
    if (auto *dock = window()->findChild<QDockWidget *>("AssetsDock"))
        dock->raise();
    wait(500);
    spdlog::info("9Q size={}x{} DPR={} left={}", width(), height(), devicePixelRatioF(), folders->width());
    const auto selectFolder = [&](const QString &path) {
        const auto index = b.directoryIndexes.value("d:" + path);
        if (!index.isValid())
            return false;
        folders->setFocus();
        folders->setCurrentIndex(index);
        folders->clicked(index);
        wait();
        return b.cwd == path;
    };
    if (!check(selectFolder("Gallery"), "select physical directory"))
        return false;
    folders->expand(b.directoryIndexes.value("d:Gallery"));
    auto hover = [&](QTreeView *view, QString tag) {
        auto *vp = view->viewport();
        const QPoint pos = view->visualRect(view->currentIndex()).center();
        QMouseEvent move(QEvent::MouseMove, pos, vp->mapToGlobal(pos), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &move);
        shot(view, tag + "-hover");
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(vp, &leave);
    };
    wait();
    shot(this, "grid");
    hover(folders, "folders");
    searchEdit_->setFocus();
    wait();
    shot(this, "folders-no-focus");
    for (QTreeWidgetItemIterator it(hierarchy); *it; ++it)
    {
        if ((*it)->text(0).contains("Explorer") && (*it)->childCount())
        {
            hierarchy->setCurrentItem(*it);
            (*it)->setExpanded(true);
            hierarchy->scrollToItem(*it);
            break;
        }
    }
    hierarchy->setFocus();
    wait();
    shot(hierarchy, "hierarchy");
    hover(hierarchy, "hierarchy");
    searchEdit_->setFocus();
    wait();
    shot(hierarchy, "hierarchy-no-focus");
    mode->setChecked(true);
    wait();
    auto *source = b.source.value("d:Gallery");
    if (!check(source && tree_->isVisible() && !files->isVisible(), "single column"))
        return false;
    source->setExpanded(true);
    tree_->setCurrentItem(source);
    tree_->scrollToItem(source, QAbstractItemView::PositionAtTop);
    tree_->setFocus();
    wait();
    shot(this, "single");
    hover(tree_, "single");
    searchEdit_->setFocus();
    wait();
    shot(this, "single-no-focus");
    mode->setChecked(false);
    wait();
    auto *bar = files->verticalScrollBar();
    const auto wheel = [&](QAbstractItemView *view, int delta, int px) {
        auto *vp = view->viewport();
        QPoint pos(14, 14);
        QWheelEvent w(pos, vp->mapToGlobal(pos), QPoint(0, px), QPoint(0, delta), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
        QApplication::sendEvent(vp, &w);
    };
    const auto drop = [&](QWidget *target, QPoint pos, QMimeData *mime) {
        QDragEnterEvent enter(pos, Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &enter);
        QDragMoveEvent move(pos, Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &move);
        QDropEvent event(pos, Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &event);
        spdlog::info("9Q drop {} enter={} move={} drop={}", target->metaObject()->className(), enter.isAccepted(),
                     move.isAccepted(), event.isAccepted());
        return enter.isAccepted() && move.isAccepted() && event.isAccepted();
    };
    int frames = 0;
    QTimer capture;
    connect(&capture, &QTimer::timeout, this, [&] {
        if (frames < 140)
            ok &= SmokeScreenshots{}.save(QString("assets-frame%1").arg(frames++, 3, 10, QChar('0')),grab().toImage());
    });
    capture.start(100);
    auto *left = folders->verticalScrollBar();
    left->setValue(0);
    int old = bar->value();
    wheel(folders, -120, 0);
    check(left->value() == 24 && bar->value() == old, "independent left scroll");
    left->setValue(0);
    for (int scale : {20, 40, 64})
    {
        b.slider->setValue(scale);
        wait();
        bar->setValue(0);
        for (int tick = 0; tick < 4; ++tick)
        {
            wheel(files, -120, 0);
            wait(110);
        }
        spdlog::info("9Q wheel size={} displacement={} max={} left={}", scale, bar->value(), bar->maximum(),
                     left->value());
        check(bar->value() == 96 && left->value() == 0, "24px per notch");
        wheel(files, -2, 0);
        wheel(files, -3, 0);
        wheel(files, 0, 7);
        check(bar->value() == 90, "fractional and pixel");
        if (scale == 20)
            shot(this, "list");
        const auto before = AV::Anchor::capture(files);
        refresh();
        wait();
        const auto after = AV::Anchor::capture(files);
        check(!before.id.isEmpty() && before.id == after.id && before.y == after.y, "passive anchor");
    }
    b.slider->setValue(40);
    wait();
    bar->setValue(117);
    wait();
    auto initial = AV::Anchor::capture(files);
    b.navigate("Gallery/Empty");
    wait();
    check(b.rows->rowCount() == 0, "empty directory");
    b.back->click();
    wait();
    check(b.cwd == "Gallery" && bar->value() == 117, "history offset");
    b.forward->click();
    wait();
    check(b.cwd == "Gallery/Empty", "forward");
    b.up->click();
    wait();
    check(b.cwd == "Gallery", "parent");
    searchEdit_->setText("Twins.bmp");
    wait();
    check(b.rows->rowCount() == 2 && b.rows->index(0, 0).data(AV::Parent) != b.rows->index(1, 0).data(AV::Parent),
          "same-name results");
    shot(this, "search");
    searchEdit_->clear();
    wait();
    check(bar->value() == 117 && !selectedAssetId(), "clear search restores offset");
    // Insert a real file ahead of the visible row, then let the normal scanner
    // and thumbnail workers update the same directory.
    auto equalAnchor = [&](AV::Anchor anchor) {
        auto idx = b.contentIndexes.value(anchor.id);
        spdlog::info("9Q refresh id={} before={} after={} scroll={} -> {}", anchor.id.toStdString(), anchor.y,
                     files->visualRect(idx).top(), anchor.scroll, bar->value());
        return idx.isValid() && files->visualRect(idx).top() == anchor.y;
    };
    if (assetChangedHandler_)
    {
        std::error_code ec;
        fs::copy_file(root / "Incoming" / "Twins.bmp", assetRoot_ / "Gallery" / "000-Added.bmp", ec);
        check(!ec, "stage background import");
        assetChangedHandler_();
        wait(740);
        check(equalAnchor(initial), "background import anchor");
    }
    for (int n = 0; n < 6; ++n)
    {
        wheel(files, -120, 0);
        wait(110);
    }
    capture.stop();
    spdlog::info("9Q captured frames={}", frames);
    const auto *twin = registry_.find(fs::path("Gallery/Twins.bmp"));
    if (!check(twin != nullptr, "registered texture"))
        return false;
    const auto twinId = twin->id;
    if (!check(selectAsset(twinId) && selectedAssetId() == twinId && b.cwd == "Gallery", "diagnostic reveal"))
        return false;
    auto mimeForSelection = [&] {
        return std::unique_ptr<QMimeData>(b.rows->mimeData(files->selectionModel()->selectedRows()));
    };
    auto tex = mimeForSelection();
    check(tex->data(AssetUuidMimeType).toStdString() == twinId.toString(), "texture mime");
    if (auto *main = qobject_cast<QMainWindow *>(window()))
        if (auto *dock = main->findChild<QDockWidget *>("AssetsDock"))
            main->resizeDocks({dock}, {360}, Qt::Vertical);
    wait();
    shot(inspector, "inspector");
    bool accepted = false;
    for (auto *combo : inspector->findChildren<QComboBox *>())
    {
        int n = combo->findData(QString::fromStdString(twinId.toString()));
        spdlog::info("9Q combo n={} count={} drops={}", n, combo->count(), combo->acceptDrops());
        if (n < 0 || !combo->acceptDrops())
            continue;
        accepted = drop(combo, {6, 6}, tex.get()) && combo->currentIndex() == n;
        break;
    }
    check(accepted, "Inspector texture drop");
    files->clearSelection();
    check(!selectedAssetId() && b.keys().empty(), "clear visible selection");
    bar->setValue(0);
    wait(350);
    shot(this, "expanded-grid");
    b.slider->setValue(20);
    bar->setValue(0);
    wait();
    shot(this, "expanded-list");
    b.slider->setValue(40);
    wait();
    auto *hidden = b.source.value("a:" + QString::fromStdString(twinId.toString()));
    if (hidden)
        tree_->setCurrentItem(hidden);
    auto selectPair = [&](const char *folder) {
        b.navigate(folder);
        for (auto file : {"Alpha.lua", "Beta.lua"})
        {
            auto *record = registry_.find(fs::path(folder) / file);
            if (!record)
                return false;
            auto i = b.contentIndexes.value("a:" + QString::fromStdString(record->id.toString()));
            files->selectionModel()->select(i, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
        return b.keys().size() == 2;
    };
    if (check(selectPair("Transfer"), "select pair"))
    {
        check(mimeForSelection()->data(AssetUuidsMimeType).split('\n').size() == 2, "multi uuid mime");
        moveSelection(b.keys(), assetRoot_ / "Received");
        wait(350);
        check(fs::exists(assetRoot_ / "Received" / "Alpha.lua") &&
                  fs::exists(assetRoot_ / "Received" / "Beta.lua"),
              "move visible only");
        if (check(selectPair("Received"), "reselect pair"))
        {
            QTimer::singleShot(100, this, [] {
                if (auto *msg = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                    if (auto *yes = msg->button(QMessageBox::Yes))
                        yes->click();
            });
            deleteSelectedAssets();
            wait(250);
            check(!fs::exists(assetRoot_ / "Received" / "Alpha.lua") &&
                      !fs::exists(assetRoot_ / "Received" / "Beta.lua") &&
                      fs::exists(assetRoot_ / "Gallery" / "Twins.bmp"),
                  "delete visible only");
        }
    }
    b.navigate("Gallery/Empty");
    wait();
    const auto target = fs::path(L"中文目录") / L"角色资源" / L"模型和动画";
    const auto dest = assetRoot_ / target;
    QMimeData package;
    package.setUrls({QUrl::fromLocalFile(Destinations::text(root / "Incoming" / "Rig")),
                     QUrl::fromLocalFile(Destinations::text(root / "Incoming" / "Twins.bmp"))});
    // Check a concrete folder drop independently of the blank-area import.
    b.navigate("Gallery");
    wait();
    const auto folderIndex = b.contentIndexes.value("d:Gallery/Props");
    files->scrollTo(folderIndex);
    wait();
    bool folderDestination = false;
    QTimer::singleShot(200, this, [&] {
        if (auto *dialog = dynamic_cast<AssetImportDialog *>(QApplication::activeModalWidget()))
        {
            auto *field = dialog->findChild<QLineEdit *>("AssetsImportDestination");
            folderDestination = field && field->toolTip().endsWith("/Gallery/Props");
            dialog->reject();
        }
    });
    check(folderIndex.isValid() && drop(files->viewport(), files->visualRect(folderIndex).center(), &package),
          "external folder target");
    wait(500);
    check(folderDestination && !fs::exists(assetRoot_ / "Gallery" / "Props" / "Rig"), "folder destination cancel");
    b.navigate("Gallery/Empty");
    wait();
    int stage = 0;
    quint64 generation = 0;
    QTimer driver;
    QElapsedTimer timeout;
    timeout.start();
    connect(&driver, &QTimer::timeout, this, [&] {
        auto *dialog = dynamic_cast<AssetImportDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        if (timeout.elapsed() > 15000)
        {
            driver.stop();
            dialog->reject();
            return;
        }
        auto *field = dialog->findChild<QLineEdit *>("AssetsImportDestination");
        auto *submit = dialog->findChild<QPushButton *>("AssetsImportConfirm");
        auto *table = dialog->findChild<QTableWidget *>("AssetsImportPreview");
        if (!field || !submit || !table)
        {
            driver.stop();
            dialog->reject();
            return;
        }
        if (stage == 0)
        {
            check(field->toolTip().endsWith("/Gallery/Empty"), "blank drop uses breadcrumb");
            generation = dialog->previewGeneration();
            field->setText("../Escape");
            check(!submit->isEnabled(), "escape blocked");
            field->setText("Content/Transfer");
            field->setText("Content/" + Destinations::text(target));
            table->setFocus();
            check(!submit->isEnabled() && dialog->previewGeneration() >= generation + 3,
                  "invalidate stale preview");
            stage = 1;
            return;
        }
        if (stage == 1 && !dialog->isBusy())
        {
            bool path = false;
            for (int i = 0; i < table->rowCount(); ++i)
                path |= table->item(i, 1)->text() == Destinations::text(target / "Rig" / "rig.gltf");
            spdlog::info("9Q preview generation={} destination={} count={}", dialog->previewGeneration(),
                         Destinations::text(target).toStdString(), table->rowCount());
            check(path && submit->isEnabled(), "actual glTF target");
            shot(dialog, "import");
            if (!submit->isEnabled())
            {
                driver.stop();
                dialog->reject();
                return;
            }
            stage = 2;
            submit->click();
            check(!field->isEnabled(), "destination locked");
            return;
        }
        if (stage == 2 && !dialog->isBusy())
        {
            stage = 3;
            check(dialog->lastExecutionSucceeded(), "confirmed import");
            shot(dialog, "results");
            driver.stop();
            dialog->accept();
        }
    });
    driver.start(120);
    check(drop(files->viewport(), {12, 12}, &package), "mixed external drop");
    wait(700);
    driver.stop();
    check(stage == 3 && fs::exists(dest / "Rig" / "rig.gltf") && fs::exists(dest / "Rig" / "rig.bin") &&
              fs::exists(dest / "Rig" / "Textures" / "Twins.png") &&
              fs::exists(dest / "Rig" / "Textures" / "Twins.bmp") && fs::exists(dest / "Twins.bmp") &&
              !fs::exists(assetRoot_ / "Gallery" / "Empty" / "Rig"),
          "package structure and final path");
    auto create = [&](bool scene, bool cancel) {
        QTimer::singleShot(150, this, [&, scene, cancel] {
            auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!d)
                return;
            auto *name = d->findChild<QLineEdit *>("AssetsCreateName");
            auto *path = d->findChild<QLineEdit *>("AssetsCreateDestination");
            auto *apply = d->findChild<QPushButton *>("AssetsCreateConfirm");
            if (!name || !path || !apply)
            {
                d->reject();
                return;
            }
            check(path->toolTip() == Destinations::text(scene ? scenesDir_ : scriptsDir_),
                  "configured creation folder");
            if (cancel)
            {
                path->setText("Content/Unwritten");
                shot(d, "create-cancel");
                d->reject();
            }
            else
            {
                name->setText(scene ? "LibraryScene" : "LibraryCode");
                shot(d, scene ? "scene" : "script");
                apply->click();
            }
        });
        if (scene)
            createNewSceneAsset(scenesDir_);
        else
            createNewLuaScript(scriptsDir_);
    };
    create(true, true);
    check(!fs::exists(assetRoot_ / "Unwritten"), "cancel zero writes");
    create(true, false);
    create(false, false);
    check(fs::exists(scenesDir_ / "LibraryScene.arcscene") && fs::exists(scriptsDir_ / "LibraryCode.lua"),
          "custom project paths");

    for (int i = 0; i < 40; ++i)
    {
        auto *rec = registry_.find(target / "Rig" / "rig.gltf");
        if (rec && rec->status == Arc::Assets::AssetImportStatus::Ready)
            break;
        wait(125);
    }
    const auto *model = registry_.find(target / "Rig" / "rig.gltf");
    bool placed = false;
    if (model && selectAsset(model->id))
    {
        auto data = mimeForSelection();
        spdlog::info("9Q viewport visible={} status={}", viewport->isVisible(), int(model->status));
        placed = drop(viewport, viewport->rect().center(), data.get());
    }
    check(placed, "viewport model drop");

    spdlog::info("9Q browser passed={}", ok);
    return ok;
}
