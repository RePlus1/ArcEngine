#include "SmokeScreenshots.h"
#include <QTabBar>
#include <QTabWidget>
#include <QDir>
#include <QListWidget>
#include <QToolButton>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QMenu>
#include <QToolButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTreeWidget>
#include <QEventLoop>
#include <QLineEdit>
#include <spdlog/spdlog.h>

static bool runInspectorInteractionSmoke(InspectorPanel *panel, Arc::Editor::EditorServices &services,
                                         Arc::Scene::Entity owner, int joints, int nodes)
{
    using namespace Arc::Scene;
    const QDir dir(qEnvironmentVariable("ARC_SCREENSHOT_DIR"));
    const Arc::Editor::SmokeScreenshots captures;
    if (dir.path() == "." || !dir.dirName().startsWith("ui9P-"))
        return false;
    bool ok = true;
    auto check = [&](bool result, const char *label) {
        spdlog::info("9P {} = {}", label, result);
        ok &= result;
        return result;
    };
    auto wait = [](int ms = 120) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    int frame = 0;
    auto shot = [&](QString name) {
        const auto pix = panel->grab();
        check(captures.save(name,pix.toImage()), name.toStdString().c_str());
    };
    QTimer recorder;
    QObject::connect(&recorder, &QTimer::timeout, panel, [&] {
        if (frame < 180)
            ok &= captures.save(QString("inspector-frame%1").arg(frame++, 3, 10, QChar('0')),panel->grab().toImage());
    });
    auto *scroll = panel->findChild<QScrollArea *>();
    auto *bar = scroll->verticalScrollBar();
    auto *combo = panel->findChild<QComboBox *>("InspectorComponentSearch");
    auto *add = panel->findChild<QPushButton *>("InspectorAddComponent");
    QPointer<QTreeWidget> tree = panel->findChild<QTreeWidget *>("SkeletonTree");
    auto *more = panel->findChild<QToolButton *>("InspectorMore");
    if (!check(tree && combo && add && more && combo->findData("Environment") == -1, "toolbar"))
        return false;
    auto card = [&](QString key) -> QGroupBox * {
        for (auto *w : panel->findChildren<QGroupBox *>())
            if (w->property("componentKey").toString() == key)
                return w;
        return nullptr;
    };
    auto insert = [&](QString id) {
        int i = combo->findData(id);
        if (i < 0)
            return false;
        combo->setCurrentIndex(i);
        add->click();
        wait(240);
        return card("builtin:" + id) != nullptr;
    };
    panel->setFixedWidth(290);
    wait();
    spdlog::info("9P size {}x{} dpr {} joints {} nodes {}", panel->width(), panel->height(),
                 panel->devicePixelRatioF(), joints, nodes);
    if (!check(combo->findData("MaterialInstance") < 0 && insert("Sprite"), "renderer material entry"))
        return false;
    auto *expand = panel->findChild<QToolButton *>("SpriteMaterialSlot_0_Expand");
    if (!check(expand && tree, "sprite slot"))
        return false;
    expand->click();
    const QString base = "SpriteMaterialSlot_0_";
    panel->findChild<QCheckBox *>(base + "Override_mode")->click();
    panel->findChild<QComboBox *>(base + "Value_mode")->setCurrentIndex(2);
    panel->findChild<QCheckBox *>(base + "Override_metallic")->click();
    QPointer<QDoubleSpinBox> draft = panel->findChild<QDoubleSpinBox *>(base + "Value_metallic");
    if (!check(draft && draft->isEnabled(), "material fields"))
        return false;
    draft->setValue(.67);
    expand->click();
    auto *all = panel->findChild<QCheckBox *>("SkeletonAllNodes");
    const auto itemCount = [&] {
        int count = 0;
        for (QTreeWidgetItemIterator i(tree); *i; ++i)
            ++count;
        return count;
    };
    check(itemCount() == joints && !all->isChecked() && joints > 20, "joints only");
    std::unordered_set<unsigned> visibleNodes;
    for (QTreeWidgetItemIterator i(tree); *i; ++i)
        visibleNodes.insert((*i)->data(0, Qt::UserRole).toUInt());
    all->click();
    check(itemCount() == nodes, "all nodes");
    std::optional<unsigned> wrapper;
    for (QTreeWidgetItemIterator i(tree); *i; ++i)
    {
        const auto index = (*i)->data(0, Qt::UserRole).toUInt();
        if (!visibleNodes.contains(index))
        {
            wrapper = index;
            break;
        }
    }
    all->click();
    if (wrapper)
    {
        const auto rootIndex = tree->topLevelItem(0)->data(0, Qt::UserRole).toUInt();
        const auto skeleton = panel->activeSkeletonInspector()->activeSkeletonId();
        panel->syncInlineSkeletonJointSelection(owner.id, skeleton, *wrapper);
        check(tree->currentItem() && tree->currentItem()->data(0, Qt::UserRole).toUInt() == *wrapper,
              "filtered viewport node revealed");
        panel->syncInlineSkeletonJointSelection(owner.id, skeleton, rootIndex);
        check(itemCount() == joints && tree->currentItem() &&
                  tree->currentItem()->data(0, Qt::UserRole).toUInt() == rootIndex,
              "root and joint filter restored");
    }
    auto center = [&] {
        bar->setValue(tree->mapTo(scroll->widget(), QPoint()).y() - 105);
        wait();
    };
    center();
    shot("rig290");
    check(panel->width() == 290 && !scroll->horizontalScrollBar()->maximum(), "290 no overflow");
    auto *root = tree->topLevelItem(0);
    if (!root)
        return false;
    root->setExpanded(false);
    auto *filter = panel->findChild<QLineEdit *>("SkeletonFilter");
    if (filter)
    {
        filter->setText("Tip");
        filter->clear();
        check(!root->isExpanded(), "search restores expansion");
    }
    root->setExpanded(true);
    panel->setFixedWidth(360);
    wait();
    center();
    shot("rig360");
    check(panel->width() == 360 && !scroll->horizontalScrollBar()->maximum(), "360 no overflow");
    recorder.start(100);
    auto *inner = tree->verticalScrollBar();
    inner->setValue(0);
    auto wheel = [&](int px, int angle, bool inside) {
        int before = bar->value(), local = inner->value();
        auto *vp = tree->viewport();
        QPoint pos(32, 32);
        QWheelEvent ev(pos, vp->mapToGlobal(pos), QPoint(0, px), QPoint(0, angle), Qt::NoButton, Qt::NoModifier,
                       Qt::NoScrollPhase, false);
        QApplication::sendEvent(vp, &ev);
        spdlog::info("9P wheel px={} angle={} outer {}->{} inner {}->{}", px, angle, before, bar->value(), local,
                     inner->value());
        check(inside ? before == bar->value() && local != inner->value()
                     : before != bar->value() && local == inner->value(),
              inside ? "inner only" : "outer only");
        wait(250);
    };
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(tree, &leave);
    wheel(-18, 0, false);
    auto *vp = tree->viewport();
    QPoint p(50, 12);
    for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease})
    {
        QMouseEvent ev(type, p, vp->mapToGlobal(p), Qt::LeftButton,
                       type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &ev);
    }
    wheel(-20, 0, true);
    wheel(0, -30, true);
    inner->setValue(inner->maximum());
    wheel(0, -120, false);
    QApplication::sendEvent(tree, &leave);
    wheel(18, 0, false);
    shot("wheel");
    auto *clip = panel->findChild<QDoubleSpinBox *>("SkeletonClipTime");
    if (!check(clip && clip->maximum() >= .25, "clip available"))
        return false;
    panel->findChild<QPushButton *>("SkeletonClipPlay")->click();
    wait();
    panel->findChild<QPushButton *>("SkeletonClipPause")->click();
    clip->setValue(.25);
    wait();
    QPointer<QDoubleSpinBox> preview(clip);
    auto *meshes = panel->findChild<QListWidget *>("SkeletonAffectedMeshes");
    if (!check(meshes && meshes->isHidden(), "meshes collapsed"))
        return false;
    auto *expandMeshes = panel->findChild<QPushButton *>("SkeletonMeshesToggle");
    expandMeshes->click();
    wait();
    int outer = bar->value();
    QWheelEvent meshWheel(QPoint(6, 6), meshes->viewport()->mapToGlobal(QPoint(6, 6)), QPoint(0, 14), QPoint(),
                          Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
    QApplication::sendEvent(meshes->viewport(), &meshWheel);
    check(bar->value() == outer - 14, "mesh hover routes once");
    expandMeshes->click();
    wait();
    for (int cycle = 0; cycle < 3; ++cycle)
    {
        if (cycle == 1 && !check(insert("Camera"), "camera"))
            return false;
        center();
        if (!check(insert("Light"), "add light"))
            return false;
        if (!check(preview && std::abs(preview->value() - .25) < .001, "paused clip after add"))
            return false;
        auto *light = card("builtin:Light");
        const int y = light->mapTo(scroll->viewport(), QPoint()).y();
        spdlog::info("9P add {} scroll {} title {} viewport {}", cycle, bar->value(), y,
                     scroll->viewport()->height());
        check(y >= 0 && y + 56 <= scroll->viewport()->height(), "title and first row");
        if (!cycle)
            shot("added");
        if (cycle == 2)
            shot("beforeRemoval");
        int pos = bar->value();
        wait(300);
        check(pos == bar->value() && add->isVisible(), "stable after add");
        auto *dots = light->findChild<QToolButton *>("InspectorComponentMore");
        if (!check(dots && dots->menu(), "remove menu"))
            return false;
        if (!cycle)
        {
            dots->menu()->popup(dots->mapToGlobal(QPoint(-90, 24)));
            wait();
            ok &= captures.save("menu",dots->menu()->grab().toImage());
            dots->menu()->hide();
        }
        auto *next = card("builtin:Skeleton");
        for (auto *other : panel->findChildren<QGroupBox *>())
            if (!other->property("componentKey").toString().isEmpty() && other->y() > light->y() &&
                other->y() < next->y())
                next = other;
        const int before = next->y() - bar->value();
        const int prior = bar->value();
        const int desired = prior - (next->y() - light->y());
        dots->menu()->actions().first()->trigger();
        wait(200);
        if (!check(!tree.isNull(), "tree preserved") ||
            (!check(draft && std::abs(draft->value() - .67) < .001, "draft preserved")))
            return false;
        check(preview && std::abs(preview->value() - .25) < .001, "paused clip after remove");
        spdlog::info("9P remove {} scroll {} neighbor {}->{}", cycle, bar->value(), before,
                     next->y() - bar->value());
        check(!card("builtin:Light") &&
                  (desired < 0 ? bar->value() == prior : std::abs(before - (next->y() - bar->value())) <= 1),
              "anchor retained");
        if (!cycle)
            shot("removed");
        if (cycle == 2)
            shot("afterRemoval");
        bar->setValue(bar->value() + 20);
        const int moved = bar->value();
        wait(220);
        check(bar->value() == moved, "no scroll override");
    }
    if (!check(services.undo(), "undo removal"))
        return false;
    wait(230);
    check(card("builtin:Light") != nullptr && tree && preview, "undo retains skeleton");
    if (!check(services.redo(), "redo removal"))
        return false;
    wait(230);
    check(!card("builtin:Light") && tree && preview, "redo retains skeleton");
    more->menu()->actions().at(1)->trigger();
    wait();
    check(!tree->isVisible(), "collapse all");
    shot("collapsed");
    more->menu()->popup(more->mapToGlobal(QPoint(0, 24)));
    wait();
    auto *jump = more->menu()->actions().first()->menu();
    more->menu()->hide();
    if (!check(jump && jump->actions().size() >= 4, "jump menu"))
        return false;
    jump->actions().last()->trigger();
    wait();
    check(tree->isVisible(), "jump to skeleton");
    more->menu()->actions().at(2)->trigger();
    wait();
    check(card("builtin:Camera")->height() > 24 && tree->isVisible(), "expand all");
    auto* tabs = panel->window()->findChild<QTabWidget*>("WorkspaceTabs");
    auto* entry = panel->window()->findChild<QToolButton*>("SceneSettingsEntry");
    if (!check(tabs && entry && !panel->findChild<QWidget*>("ScenePhysicsSettings"), "independent settings")) return false;
    entry->click();
    wait();
    auto* settings = tabs->currentWidget();
    if (!check(settings && settings->objectName() == "SceneSettingsPage", "central page")) return false;
    auto *toggle = settings->findChild<QComboBox *>("EnvironmentEnabled");
    auto *apply = settings->findChild<QPushButton *>("SceneEnvironmentApply");
    if (!check(toggle && apply, "environment controls")) return false;
    const auto count = services.editScene().entities().size();
    const auto original = services.editScene().environmentSettings();
    using Source = Arc::Scene::EnvironmentSource;
    toggle->setCurrentIndex(toggle->findData(static_cast<int>(original.enabled ? Source::None : Source::Solid)));
    apply->click();
    wait();
    check(services.selectedEntity() == owner && services.editScene().entities().size() == count &&
          services.editScene().environmentSettings().enabled != original.enabled, "ambient selection");
    check(services.undo() && services.editScene().environmentSettings() == original, "atomic undo");
    wait();
    check(services.redo(), "ambient redo");
    wait();
    bar->setValue(bar->maximum());
    wait();
    check(captures.save("ambient",settings->grab().toImage()),"ambient page");
    recorder.stop();
    combo->setEditText("unmatched text");
    add->click();
    wait();
    check(services.editScene().entities().size() == count && !card("builtin:Light"),
          "unmatched input rejected");
    static_cast<void>(services.selectEntity(std::nullopt));
    wait();
    check(combo->currentText().isEmpty() && !add->isEnabled(), "selection clears search");
    auto *form = settings->findChild<QWidget *>("SceneEnvironmentFields");
    form->findChild<QDoubleSpinBox *>("EnvironmentAmbientR")->setValue(3.5);
    form->findChild<QPushButton *>("SceneEnvironmentApply")->click();
    wait();
    const bool edited = services.editScene().environmentSettings().ambientColor.r == 3.5f &&
        services.editScene().entities().size() == count && services.selectedEntities().empty();
    check(edited && services.undo(), "no selection edit undo");
    wait();
    check(tabs->currentWidget()==settings && !panel->findChild<QWidget*>("SceneEnvironmentFields"), "empty Inspector");
    check(captures.save("settings",settings->grab().toImage()),"settings page");
    auto* close = qobject_cast<QToolButton*>(tabs->tabBar()->tabButton(tabs->indexOf(settings),QTabBar::RightSide));
    if (!check(close!=nullptr,"settings close")) return false;
    close->click();
    wait();
    spdlog::info("9P result {} frames {}", ok, frame);
    return ok;
}
