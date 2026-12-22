#include <Arc/Renderer/Screenshot.h>
#include <Arc/Core/Path.h>
#include "LogicGraphDialog.h"
#include "LogicGraphObservationView.h"
#include <QGraphicsView>

TEST_CASE("Logic graph native editor creates connects moves saves and reopens graph nodes", "[logic-graph][editor]") {
    int argc=1;char name[]="GraphEditor";char* argv[]={name,nullptr};QApplication app(argc,argv);
    const auto path=std::filesystem::temp_directory_path()/("arc-graph-ui-"+Arc::Core::Uuid::generate().toString()+".lua");
    int saved=0;LogicGraphDialog dialog(path,nullptr,[&](){++saved;});dialog.show();QCoreApplication::processEvents();
    auto* types=dialog.findChild<QComboBox*>("LogicGraphNodeType");auto* add=dialog.findChild<QPushButton*>("LogicGraphAdd");auto* save=dialog.findChild<QPushButton*>("LogicGraphSave");
    REQUIRE(types);REQUIRE(add);REQUIRE(save);types->setCurrentText("wait");add->click();
    auto* next=dialog.findChild<QComboBox*>("LogicGraph_next");REQUIRE(next);next->setCurrentText("hello");
    auto* frames=dialog.findChild<QLineEdit*>("LogicGraph_frames");REQUIRE(frames);frames->setText("2");REQUIRE(QMetaObject::invokeMethod(frames,"editingFinished",Qt::DirectConnection));
    auto* view=dialog.findChild<QGraphicsView*>();REQUIRE(view);
    QGraphicsItem* start=nullptr;QGraphicsItem* wait=nullptr;
    for(auto* item:view->scene()->items()){if(item->data(0).toString()=="start")start=item;if(item->data(0).toString()=="node1")wait=item;}
    REQUIRE(start);REQUIRE(wait);wait->setPos(240,180);QCoreApplication::processEvents();
    view->scene()->clearSelection();start->setSelected(true);QCoreApplication::processEvents();
    next=dialog.findChild<QComboBox*>("LogicGraph_next");REQUIRE(next);next->setCurrentText("node1");save->click();CHECK(saved==1);
    QFile file(QString::fromStdWString(path.wstring()));REQUIRE(file.open(QIODevice::ReadOnly));const auto bytes=file.readAll();file.close();
    const auto graph=nlohmann::json::parse(Arc::Scripting::logicGraphDocument(bytes.toStdString()));
    CHECK(graph["nodes"][0]["next"]=="node1");CHECK(graph["nodes"][2]["frames"]==2);CHECK(graph["nodes"][2]["y"]==180);
    REQUIRE(Arc::Scripting::compileLogicGraph(graph.dump()));
    if(const char* directory=std::getenv("ARC_LOGIC_GRAPH_CAPTURE_DIR")) {
        const auto pixels=dialog.grab().toImage().convertToFormat(QImage::Format_ARGB32);
        REQUIRE_FALSE(pixels.isNull());
        const auto saved=Arc::Rendering::Screenshot::save(Arc::Core::pathFromUtf8(directory),
            "logic-graph-editor",pixels.width(),pixels.height(),pixels.bytesPerLine(),
            pixels.constBits(),pixels.sizeInBytes());
        CHECK(Arc::Rendering::Screenshot::finish(saved ? 0 : 1)==0);
    }
    LogicGraphDialog reopened(path);reopened.show();QCoreApplication::processEvents();
    auto* status=reopened.findChild<QLabel*>("LogicGraphStatus");REQUIRE(status);CHECK_FALSE(status->text().contains(QString::fromUtf8("仅支持")));
    // External edits cannot be silently replaced by this dialog.
    REQUIRE(file.open(QIODevice::WriteOnly|QIODevice::Truncate));const QByteArray external="return {}\n";REQUIRE(file.write(external)==external.size());file.close();
    reopened.findChild<QPushButton*>("LogicGraphSave")->click();CHECK(status->text().contains(QString::fromUtf8("外部改变")));
    REQUIRE(file.open(QIODevice::ReadOnly));CHECK(file.readAll()==external);
    CHECK(reopened.close());CHECK(dialog.close());QCoreApplication::processEvents();
}

TEST_CASE("Logic graph native editor rejects malformed graph without overwriting scripts", "[logic-graph][editor]") {
    int argc=1;char name[]="InvalidGraphEditor";char* argv[]={name,nullptr};QApplication app(argc,argv);
    const auto path=std::filesystem::temp_directory_path()/("arc-graph-invalid-"+Arc::Core::Uuid::generate().toString()+".lua");
    QFile file(QString::fromStdWString(path.wstring()));REQUIRE(file.open(QIODevice::WriteOnly));REQUIRE(file.write("return {}\n")==10);file.close();
    LogicGraphDialog dialog(path);dialog.findChild<QPushButton*>("LogicGraphSave")->click();
    CHECK_FALSE(dialog.findChild<QComboBox*>("LogicGraphNodeType")->isEnabled());
    REQUIRE(file.open(QIODevice::ReadOnly));CHECK(file.readAll()=="return {}\n");
}

TEST_CASE("Logic observation view refreshes values and clears stopped sessions", "[logic-graph][editor]") {
    int argc=1;char name[]="LogicObservation";char* argv[]={name,nullptr};QApplication app(argc,argv);
    LogicGraphObservationView view;Arc::Scripting::ScriptDiagnostic d;d.kind=Arc::Scripting::ScriptDiagnosticKind::GraphObservation;
    d.entity=Arc::Core::Uuid::generate();d.scriptInstance=Arc::Core::Uuid::generate();d.callback="watch";d.message="value=1";
    view.synchronize({d});REQUIRE(view.topLevelItemCount()==1);d.message="value=2";view.synchronize({d});
    CHECK(view.topLevelItemCount()==1);CHECK(view.topLevelItem(0)->text(2)=="value=2");view.synchronize({});CHECK(view.topLevelItemCount()==0);CHECK(view.isHidden());
}

#include <QMouseEvent>
#include <QScrollBar>

TEST_CASE("Logic graph viewport separates canvas panning from moving connected nodes", "[editor][logic-graph][canvas-events]")
{
    int argc = 1;
    char name[] = "GraphCanvasEvents";
    char* argv[] = {name, nullptr};
    QApplication app(argc, argv);
    const auto path = std::filesystem::temp_directory_path() /
        ("arc-graph-pan-" + Arc::Core::Uuid::generate().toString() + ".lua");
    LogicGraphDialog dialog(path);
    dialog.show();
    auto* types = dialog.findChild<QComboBox*>("LogicGraphNodeType");
    auto* add = dialog.findChild<QPushButton*>("LogicGraphAdd");
    auto* view = dialog.findChild<QGraphicsView*>("LogicGraphCanvas");
    REQUIRE(types);
    REQUIRE(add);
    REQUIRE(view);
    auto* viewport = view->viewport();
    auto pump = [] { QCoreApplication::processEvents(); QCoreApplication::processEvents(); };
    pump();
    types->setCurrentText("wait");
    add->click();
    auto* next = dialog.findChild<QComboBox*>("LogicGraph_next");
    auto* frames = dialog.findChild<QLineEdit*>("LogicGraph_frames");
    REQUIRE(next);
    REQUIRE(frames);
    next->setCurrentText("hello");
    frames->setText("2");
    REQUIRE(QMetaObject::invokeMethod(frames, "editingFinished", Qt::DirectConnection));
    pump();
    auto node = [](QGraphicsView* canvas, QString id) -> QGraphicsItem* {
        for (auto* item : canvas->scene()->items())
            if (item->data(0).toString() == id) return item;
        return nullptr;
    };
    auto* wait = node(view, "node1");
    REQUIRE(wait);
    view->centerOn(wait);
    pump();
    const auto oldPos = wait->pos();
    const auto bounds = wait->sceneBoundingRect();
    const auto delta = QPoint(qRound(bounds.width()/4), qRound(bounds.height()/3));
    const auto blank = view->mapFromScene(bounds.center()+QPointF(0,bounds.height()));
    REQUIRE(viewport->rect().contains(blank + delta));
    REQUIRE(viewport->rect().contains(blank));
    REQUIRE_FALSE(view->itemAt(blank));
    // A synthetic press doesn't capture the desktop mouse. Dispatch the complete
    // gesture synchronously before processing queued native input and layout.
    auto mouse = [&](QEvent::Type type, QPoint pos, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent event(type, QPointF(pos), QPointF(viewport->mapToGlobal(pos)),button,buttons,Qt::NoModifier);
        QApplication::sendEvent(viewport,&event);
    };
    auto cursor = [&](bool pressed) {
#ifdef Q_OS_WIN
        CHECK(viewport->cursor().shape()==(pressed ? Qt::SizeAllCursor : Qt::PointingHandCursor));
#else
        (void)pressed;
#endif
    };
    auto crossBoundary = [&] {
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(viewport,&leave);
        pump();
        QEnterEvent enter(QPointF(blank), QPointF(viewport->mapTo(viewport->window(),blank)),
                          QPointF(viewport->mapToGlobal(blank)));
        QApplication::sendEvent(viewport,&enter);
        pump();
        cursor(false);
    };
    crossBoundary();
    auto drag = [&](QPoint from, QGraphicsItem* expectedGrabber) {
        mouse(QEvent::MouseButtonPress,from,Qt::LeftButton,Qt::LeftButton);
        REQUIRE(view->scene()->mouseGrabberItem()==expectedGrabber);
        cursor(true);
        mouse(QEvent::MouseMove,from+delta/2,Qt::NoButton,Qt::LeftButton);
        mouse(QEvent::MouseMove,from+delta,Qt::NoButton,Qt::LeftButton);
        REQUIRE(view->scene()->mouseGrabberItem()==expectedGrabber);
        cursor(true);
        mouse(QEvent::MouseButtonRelease,from+delta,Qt::LeftButton,Qt::NoButton);
        REQUIRE_FALSE(view->scene()->mouseGrabberItem());
        pump();
        cursor(false);
    };
    auto offset = [&] {return QPoint(view->horizontalScrollBar()->value(),view->verticalScrollBar()->value());};
    const auto before = offset();
    drag(blank,nullptr);
    CHECK(offset()==before-delta);
    CHECK(wait->pos()==oldPos);
    const auto after = offset();
    const auto centre = view->mapFromScene(wait->sceneBoundingRect().center());
    REQUIRE(view->itemAt(centre)==wait);
    const auto moved = oldPos+view->mapToScene(centre+delta)-view->mapToScene(centre);
    drag(centre,wait);
    CAPTURE(oldPos.x(), oldPos.y(), moved.x(), moved.y(), wait->pos().x(), wait->pos().y());
    CHECK(offset()==after);
    CHECK(wait->pos()==moved);
    crossBoundary();
    REQUIRE(dialog.selectNodeById("start"));
    auto* target = dialog.findChild<QComboBox*>("LogicGraph_next");
    REQUIRE(target);
    target->setCurrentText("node1");
    auto* save = dialog.findChild<QPushButton*>("LogicGraphSave");
    REQUIRE(save);
    save->click();
    pump();
    QFile file(QString::fromStdWString(path.wstring()));
    REQUIRE(file.open(QIODevice::ReadOnly));
    const auto graph = nlohmann::json::parse(Arc::Scripting::logicGraphDocument(file.readAll().toStdString()));
    file.close();
    auto entry = [&](const char* id) {
        for (const auto& n : graph.at("nodes")) if(n.at("id")==id) return n;
        return nlohmann::json{};
    };
    CHECK(entry("start").at("next")=="node1");
    CHECK(entry("node1").at("next")=="hello");
    CHECK(entry("node1").at("frames")==2);
    REQUIRE(Arc::Scripting::compileLogicGraph(graph.dump()));
    REQUIRE(dialog.close());
    LogicGraphDialog reopened(path);
    reopened.show();
    pump();
    auto* canvas = reopened.findChild<QGraphicsView*>("LogicGraphCanvas");
    REQUIRE(canvas);
    auto* restored = node(canvas, "node1");
    REQUIRE(restored);
    CAPTURE(restored->pos().x(), restored->pos().y());
    CHECK(restored->pos()==moved);
    REQUIRE(reopened.selectNodeById("node1"));
    auto* value = reopened.findChild<QLineEdit*>("LogicGraph_frames");
    REQUIRE(value);
    CHECK(value->text()=="2");
    CHECK(reopened.close());
}
