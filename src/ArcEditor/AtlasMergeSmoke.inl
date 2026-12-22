#include "AtlasMergeSmoke.h"
#include "SmokeScreenshots.h"
#include "SpriteAtlasEditorDialog.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

namespace Arc::Editor
{
// This opt-in smoke writes only the explicitly marked fixture, never a normal project.
bool runAtlasMergeSmoke(EditorServices& services, const Project::ProjectContext& project,
                        Assets::AssetRegistry& assets, const std::filesystem::path& report,
                        const std::function<void(bool)>& pauseScan)
{
    const QString mode = qEnvironmentVariable("ARC_ATLAS_MERGE_SMOKE");
    const bool flip = mode == "flip";
    if ((!flip && mode != "atlas") || !std::filesystem::is_regular_file(project.root() / ".ui047-fixture"))
        return false;
    const auto settle = [](int ms = 25) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    };
    const auto ready = [&](const char* path) {
        const auto* rec = assets.find(std::filesystem::path(path));
        return rec && rec->status == Assets::AssetImportStatus::Ready;
    };
    QElapsedTimer clock;
    clock.start();
    while ((!ready("Mixed.bmp") || !ready("Trial.arcflipbook")) && clock.elapsed() < 8000)
        settle();
    if (!ready("Mixed.bmp") || !ready("Trial.arcflipbook"))
        return false;
    const auto tex = assets.find(std::filesystem::path("Mixed.bmp"))->id;
    const auto anim = assets.find(std::filesystem::path("Trial.arcflipbook"))->id;
    const auto metadata = [&]() {
        QFile f(QString::fromStdWString((project.assetsPath() / "Mixed.bmp.meta").wstring()));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
    };
    const auto original = metadata();
    QJsonArray failures, states;
    int checks = 0;
    QString route;
    const auto check = [&](bool ok, const QString& label) {
        ++checks;
        if (!ok)
            failures.append(route + "/" + label);
    };
    const auto mouse = [](QWidget* widget, QPointF pos, QEvent::Type type, Qt::KeyboardModifiers mods) {
        const bool move = type == QEvent::MouseMove;
        QMouseEvent event(type, pos, widget->mapToGlobal(pos), move ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, mods);
        QApplication::sendEvent(widget, &event);
    };
    const auto click = [&](QWidget* widget, QPointF pos, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        mouse(widget, pos, QEvent::MouseButtonPress, mods);
        mouse(widget, pos, QEvent::MouseButtonRelease, mods);
        settle();
    };
    const auto capture = [&](QWidget* widget, const QString& tag) {
        check(SmokeScreenshots{}.save(route + "-" + tag,widget->grab().toImage()), tag + " capture");
    };
    const auto exercise = [&](bool picker) {
        // Keep the simulated importer transition away from the live project registry.
        std::optional<Assets::AssetRegistry> pending;
        if (route == "pending" || route == "unimported")
        {
            pending.emplace(assets);
            using Status = Assets::AssetImportStatus;
            check(pending->setImportStatus(tex, route == "pending" ? Status::Importing : Status::NotImported),
                  "pending fixture");
        }
        std::unique_ptr<QWidget> host;
        FlipbookEditorWidget* tab = nullptr;
        if (flip && !picker)
        {
            tab = new FlipbookEditorWidget(services, project, pending ? *pending : assets, anim);
            host.reset(tab);
            tab->setScanPauseHandler(pauseScan);
            auto* src = tab->findChild<QComboBox*>("FlipbookSheetSource");
            src->setCurrentIndex(src->findData(QString::fromStdString(tex.toString())));
        }
        else
        {
            using Dialog = SpriteAtlasEditorDialog;
            host = std::make_unique<Dialog>(project.assetsPath(), assets, tex,
                picker ? Dialog::Mode::PickForSprite : Dialog::Mode::EditAndSave, std::function<bool()>{}, pauseScan);
        }
        host->resize(1130, 820);
        host->show();
        settle(60);
        auto* canvas = dynamic_cast<SpriteSheetCanvasWidget*>(host->findChild<QWidget*>("FlipbookSheetCanvas"));
        auto* pool = host->findChild<QListWidget*>(tab ? "FlipbookSlicePool" : "SpriteAtlasSlicePool");
        auto* merge = host->findChild<QPushButton*>(tab ? "FlipbookMergeSlices" : "SpriteAtlasMergeBtn");
        auto* save = host->findChild<QPushButton*>(tab ? "FlipbookSaveAtlasSlices" : "SpriteAtlasSaveBtn");
        auto* reslice = host->findChild<QPushButton*>(tab ? "FlipbookSliceApply" : "SpriteAtlasSliceBtn");
        auto* frames = host->findChild<QListWidget*>("FlipbookFrames");
        if (!canvas || !pool || !merge || !save || !reslice || (tab && (!frames || !tab->loaded())))
        {
            check(false, "controls");
            return;
        }
        canvas->resetZoom100();
        settle();
        const auto startDraft = tab ? Assets::serializeFlipbook(tab->draft()) : std::string{};
        const int frameCount = frames ? frames->count() : 0;
        const auto point = [&](int x, int y) {
            return QPointF((canvas->width()-192)*0.5+x, (canvas->height()-128)*0.5+y);
        };
        const auto select = [&](bool list, int index, bool ctrl = true) {
            const auto mods = ctrl ? Qt::ControlModifier : Qt::NoModifier;
            if (list)
            {
                auto* item = pool->item(index);
                if (!item) { check(false, "missing row"); return; }
                pool->scrollToItem(item);
                click(pool->viewport(), pool->visualItemRect(item).center(), mods);
            }
            else
                click(canvas, point(index == 0 ? 16 : 64, 16), mods);
        };
        const auto snapshot = [&](const QString& tag, int count, std::vector<int> expected, bool shot) {
            QJsonArray rects, rows, selected, left;
            const auto& slices = canvas->slices();
            for (const auto& r : slices)
                rects.append(QJsonArray{int(r.x),int(r.y),int(r.width),int(r.height),
                                       r.uvRect.x,r.uvRect.y,r.uvRect.z,r.uvRect.w});
            for (int idx : canvas->selectedIndices()) left.append(idx);
            for (int i=0; i<pool->count(); ++i)
            {
                auto* item = pool->item(i);
                if (item->isSelected()) selected.append(i);
                rows.append(item->toolTip());
                check(item->data(Qt::UserRole).toInt()==i && !item->icon().isNull(), tag+" index/icon");
            }
            states.append(QJsonObject{{"route",route},{"step",tag},{"canvas",rects},{"rows",rows},
                {"left",left},{"right",selected},{"merge",merge->isEnabled()},
                {"frames",frames ? frames->count() : 0},{"dpr",host->devicePixelRatioF()}});
            check(int(slices.size())==count && pool->count()==count, tag+" count");
            check(canvas->selectedIndices()==expected, tag+" canvas");
            QJsonArray want;
            for (int i : expected) want.append(i);
            check(selected==want, tag+" pool");
            check(merge->isEnabled()==(expected.size()>=2), tag+" button");
            check(!tab || startDraft==Assets::serializeFlipbook(tab->draft()), tag+" frames");
            auto* width = host->findChild<QSpinBox*>("SliceEditW");
            check(width && width->isEnabled()==(expected.size()==1), tag+" edit bar");
            if (expected.size()==1 && width && int(slices.size())>expected.front())
                check(width->value()==int(slices[expected.front()].width),tag+" width");
            if (count==2 && pool->count()==2)
            {
                // Check content (not just a non-null fallback icon) against source pixels.
                const auto thumbnail = [&](int i) { return pool->item(i)->icon().pixmap(52,52).toImage(); };
                const auto first = thumbnail(0), last = thumbnail(1);
                check(first.pixelColor(first.width()/6,first.height()/2)==canvas->image().pixelColor(16,16)
                    && first.pixelColor(first.width()*2/3,first.height()/2)==canvas->image().pixelColor(64,16)
                    && last.pixelColor(last.width()/2,last.height()/2)==canvas->image().pixelColor(170,100),
                    tag+" thumbnail colors");
            }
            if (count==2)
                check(rects==QJsonArray{QJsonArray{0,0,96,32,0,0,0.5,0.25},
                                       QJsonArray{150,80,42,48,0.78125,0.625,1,1}},tag+" geometry");
            if (shot) capture(host.get(),tag);
        };
        if (route=="reopen")
        {
            snapshot("saved",2,{},true);
            return;
        }
        if (tab && pending)
        {
            auto* all = tab->findChild<QPushButton*>("FlipbookAddAllSlices");
            check(all && all->isEnabled() && pool->count()==3 && canvas->slices().size()==3, "pending preview");
            if (!all || pool->count()!=3) return;
            const auto doubleClick = [&] {
                click(canvas,point(16,16));
                mouse(canvas,point(16,16),QEvent::MouseButtonDblClick,Qt::NoModifier);
                mouse(canvas,point(16,16),QEvent::MouseButtonRelease,Qt::NoModifier);
            };
            select(true,1,false);
            check(frames->count()==frameCount,"pending single");
            doubleClick();
            check(frames->count()==frameCount,"pending double");
            all->click();
            check(startDraft==Assets::serializeFlipbook(tab->draft()),"pending all");
            capture(host.get(),"blocked");
            check(pending->setImportStatus(tex, Assets::AssetImportStatus::Ready),"ready fixture");
            select(true,1,false);
            check(frames->count()==frameCount+1,"ready single");
            doubleClick();
            check(frames->count()==frameCount+2,"ready double");
            all->click();
            check(frames->count()==frameCount+5,"ready all");
            return;
        }
        const auto chooseGrid = [&](const QString& label) {
            for (auto* b : host->findChildren<QPushButton*>())
                if (b->text()==label && b->isVisible()) { b->click(); return true; }
            return false;
        };
        if (route=="grid")
        {
            auto drag = [&](QPointF a, QPointF b) {
                mouse(canvas,a,QEvent::MouseButtonPress,Qt::NoModifier);
                mouse(canvas,b,QEvent::MouseMove,Qt::NoModifier);
                mouse(canvas,b,QEvent::MouseButtonRelease,Qt::NoModifier);
                settle();
            };
            auto extent = [&](unsigned x,unsigned w,unsigned h) {
                if (canvas->slices().size()!=4 || pool->count()!=4) return false;
                const auto& r=canvas->slices().back();
                return r.x==x && r.y==0 && r.width==w && r.height==h;
            };
            check(chooseGrid("32x32"),"grid 32");
            drag(point(102,4),point(124,29));
            check(extent(96,32,32),"marquee");
            drag(point(128,16),point(156,16));
            check(extent(96,64,32),"edge 32");
            check(chooseGrid("16x16"),"grid 16");
            drag(point(160,32),point(196,46));
            check(extent(96,96,48),"clamp 16");
            auto* snap = host->findChild<QComboBox*>(tab ? "FlipbookSliceSnap" : "SpriteAtlasSnapCombo");
            if (snap) snap->setCurrentIndex(snap->findData(0));
            drag(point(96,24),point(102,24));
            check(snap && extent(102,90,48),"snap off");
            capture(host.get(),"off");
            return;
        }
        if (tab && route=="async")
        {
            const auto* big = assets.find(std::filesystem::path("Large.bmp"));
            auto* src = tab->findChild<QComboBox*>("FlipbookSheetSource");
            if (!big || !src) { check(false,"large fixture"); return; }
            src->setCurrentIndex(src->findData(QString::fromStdString(big->id.toString())));
            settle();
            check(canvas->image().width()==768 && pool->count()==3,"large sheet");
            select(true,0);
            select(true,1);
            check(merge->isEnabled(),"large selected");
            // Do not process events between scheduling the large grid and editing.
            reslice->click();
            merge->click();
            settle(650);
            check(pool->count()==2 && canvas->slices().size()==2 && canvas->slices()[0].width==96,
                "stale grid ignored");
            capture(host.get(),"retained");
            auto* modes = tab->findChild<QComboBox*>("FlipbookSliceMode");
            modes->setCurrentIndex(modes->findData(3));
            check(!canvas->isVisible() && !merge->isVisible() && pool->count()>0,"folder pool");
            modes->setCurrentIndex(modes->findData(0));
            check(canvas->isVisible() && pool->count()==2 && canvas->slices().size()==2,"sheet restored");
            return;
        }
        if (!picker)
        {
            check(chooseGrid("32x32"), "common grid");
            settle();
        }
        snapshot("before",3,{},!picker);
        if (pool->count()!=3 || canvas->slices().size()!=3) return;
        if (picker)
        {
            auto* apply = host->findChild<QPushButton*>("SpriteAtlasApplyBtn");
            select(false,0);
            select(true,1);
            check(apply && !apply->isEnabled(),"multiple blocked");
            select(true,1);
            if (apply) apply->click();
            const auto& picked = static_cast<SpriteAtlasEditorDialog*>(host.get())->pickedSlice();
            check(picked && picked->x==0 && picked->width==32,"single applied");
            return;
        }
        const bool list = route=="list";
        const bool cross = route=="cross";
        select(list,0);
        snapshot("one",3,{0},false);
        select(list || cross,1);
        snapshot("both",3,{0,1},true);
        select(list,1);
        snapshot("remove",3,{0},false);
        select(list || cross,1);
        snapshot("again",3,{0,1},false);
        merge->click();
        settle();
        snapshot("merged",2,{0},true);
        check(metadata()==original,"no implicit save");
        if (pool->count()!=2) return;
        bool cancelled = false;
        QTimer::singleShot(50,host.get(),[&]() {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            {
                capture(dialog,"confirm");
                if (auto* cancel = dialog->findChild<QPushButton*>("CancelReslice"))
                {
                    cancelled = true;
                    cancel->click();
                }
                else dialog->reject();
            }
        });
        reslice->click();
        settle(80);
        check(cancelled,"cancel prompt");
        snapshot("cancel",2,{0},false);
        check(metadata()==original,"cancel retained metadata");
        if (tab)
        {
            select(true,0,false);
            check(frames->count()==frameCount+1,"plain append");
            check(tab->draft().clips.front().frames.back().uvRect==glm::vec4(0,0,0.5F,0.25F),"appended UV");
            select(true,1,false);
            check(frames->count()==frameCount+2 &&
                tab->draft().clips.front().frames.back().uvRect==glm::vec4(0.78125F,0.625F,1,1),"remaining UV");
        }
        if (cross && cancelled && pool->count()==2)
        {
            save->click();
            check(metadata()!=original,"explicit save");
        }
    };
    for (const auto& name : {"picker","grid","async","pending","unimported","canvas","list","cross","reopen"})
    {
        route = QString::fromLatin1(name);
        if ((route=="async" || route=="pending" || route=="unimported") && !flip) continue;
        exercise(route=="picker");
        if (route=="reopen")
        {
            clock.restart();
            while (!ready("Mixed.bmp") && clock.elapsed()<5000) settle();
            check(ready("Mixed.bmp"),"import ready");
        }
    }
    QFile file(QString::fromStdWString(report.wstring()));
    const auto bytes = QJsonDocument(QJsonObject{{"checks",checks},{"failures",failures},{"states",states}}).toJson();
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && failures.isEmpty();
}
}
