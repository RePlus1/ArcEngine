#pragma once

#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"
#include "LogicGraphValueEditor.h"

#include <Arc/Core/Diagnostics.h>
#include <Arc/Scripting/Diagnostics.h>
#include <Arc/Scripting/LogicGraph.h>
#include <nlohmann/json.hpp>

#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QFormLayout>
#include <QFrame>
#include <QGraphicsItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsTextItem>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QSplitter>
#include <QStyleOptionGraphicsItem>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Small first-edition graph authoring surface. All connections use node IDs;
// positions are authoring metadata and never affect execution order.
class LogicGraphDialog final : public QDialog
{
public:
    struct GraphDiagnosticContext
    {
        Arc::Core::DiagnosticScope scope;
        Arc::Core::Uuid scriptAsset;
        std::string sourceRevision;
        std::function<void()> onDiagnosticsChanged;
    };

    ~LogicGraphDialog() override
    {
        // QObject destroys child scenes after derived members have been freed.
        // Selection signals emitted by that destruction must not access graph_.
        if (scene_)
            QObject::disconnect(scene_, nullptr, this, nullptr);
    }

    LogicGraphDialog(
        std::filesystem::path path,
        QWidget* parent = nullptr,
        std::function<void()> saved = {},
        std::optional<GraphDiagnosticContext> diagnosticContext = std::nullopt)
        : QDialog(parent)
        , path_(std::move(path))
        , saved_(std::move(saved))
        , diagnosticContext_(std::move(diagnosticContext))
    {
        using namespace Arc::Editor;
        setWindowTitle(
            QString::fromUtf8("逻辑图 / Logic Graph — ")
            + QString::fromStdWString(path_.filename().wstring()));
        setObjectName("LogicGraphDialog");
        resize(1160, 740);

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        // Integrated top toolbar: node actions on left, execution budgets on right
        auto* topFrame = new QFrame(this);
        topFrame->setObjectName("LogicGraphTopBar");
        topFrame->setStyleSheet(QStringLiteral(
            "QFrame#LogicGraphTopBar { background-color: %1; border-bottom: 1px solid %2; }")
                                    .arg(Theme::Colors::bgPanel, Theme::Colors::borderSubtle));
        auto* topRow = new QHBoxLayout(topFrame);
        topRow->setContentsMargins(10, 6, 10, 6);
        topRow->setSpacing(6);

        types_ = new QComboBox(topFrame);
        types_->setObjectName("LogicGraphNodeType");
        types_->setMinimumWidth(116);
        types_->addItems({"event", "branch", "read", "write", "call", "raycast", "overlap", "debug", "wait", "cancel"});
        topRow->addWidget(types_);

        auto* add = new QPushButton(QString::fromUtf8("添加节点 / Add"), topFrame);
        add->setObjectName("LogicGraphAdd");
        add->setIcon(Icons::icon(Icons::Id::Plus, 13, Theme::color(Theme::Colors::accentPrimary)));
        topRow->addWidget(add);

        auto* remove = new QPushButton(QString::fromUtf8("删除节点 / Remove"), topFrame);
        remove->setIcon(Icons::icon(Icons::Id::Trash, 13, Theme::color(Theme::Colors::statusError)));
        remove->setProperty("variant", "ghost");
        topRow->addWidget(remove);

        auto* save = new QPushButton(QString::fromUtf8("保存 / Save"), topFrame);
        save->setObjectName("LogicGraphSave");
        save->setIcon(Icons::icon(Icons::Id::Save, 13, Theme::color(Theme::Colors::textOnAccent)));
        save->setProperty("variant", "primary");
        topRow->addWidget(save);

        topRow->addStretch(1);

        budgetLayout_ = new QHBoxLayout;
        budgetLayout_->setContentsMargins(0, 0, 0, 0);
        budgetLayout_->setSpacing(6);
        topRow->addLayout(budgetLayout_);

        layout->addWidget(topFrame);

        auto* split = new QSplitter(Qt::Horizontal, this);
        split->setHandleWidth(1);
        layout->addWidget(split, 1);

        scene_ = new QGraphicsScene(this);
        scene_->setSceneRect(-1200, -900, 3600, 2400);
        view_ = new DotGridGraphicsView(scene_, split);
        view_->setObjectName("LogicGraphCanvas");
        view_->setRenderHint(QPainter::Antialiasing, true);
        view_->setRenderHint(QPainter::TextAntialiasing, true);
#ifdef Q_OS_WIN
        // ScrollHandDrag asks Qt for bitmap hands. With no PNG decoder the
        // Windows plugin receives a null cursor mask. Use native shapes here.
        view_->viewport()->setCursor(Qt::PointingHandCursor);
#else
        view_->setDragMode(QGraphicsView::ScrollHandDrag);
#endif
        view_->setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
        view_->setFrameShape(QFrame::NoFrame);

        auto* sidePanel = new QFrame(split);
        sidePanel->setMinimumWidth(330);
        sidePanel->setStyleSheet(QStringLiteral(
            "QFrame { background-color: %1; border-left: 1px solid %2; }")
                                     .arg(Theme::Colors::bgPanel, Theme::Colors::borderSubtle));
        auto* sideLayout = new QVBoxLayout(sidePanel);
        sideLayout->setContentsMargins(0, 0, 0, 0);
        sideLayout->setSpacing(0);

        auto* propHeader = new QLabel(I18n::translate("Node Properties"), sidePanel);
        propHeader->setProperty("sectionHeader", true);
        propHeader->setContentsMargins(10, 6, 10, 6);
        sideLayout->addWidget(propHeader);

        auto* scroll = new QScrollArea(sidePanel);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        properties_ = new QWidget(scroll);
        form_ = new QFormLayout(properties_);
        form_->setContentsMargins(10, 8, 10, 10);
        form_->setSpacing(6);
        form_->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        scroll->setWidget(properties_);
        sideLayout->addWidget(scroll, 1);

        split->setStretchFactor(0, 1);
        split->setStretchFactor(1, 0);

        auto* statusBar = new QFrame(this);
        statusBar->setObjectName("LogicGraphStatusBar");
        statusBar->setStyleSheet(QStringLiteral(
            "QFrame#LogicGraphStatusBar { background-color: %1; border-top: 1px solid %2; }")
                                     .arg(Theme::Colors::bgPanel, Theme::Colors::borderSubtle));
        auto* statusLayout = new QHBoxLayout(statusBar);
        statusLayout->setContentsMargins(10, 4, 10, 4);
        status_ = new QLabel(statusBar);
        status_->setWordWrap(true);
        status_->setObjectName("LogicGraphStatus");
        status_->setProperty("muted", true);
        statusLayout->addWidget(status_, 1);
        layout->addWidget(statusBar);

        connect(scene_, &QGraphicsScene::selectionChanged, this, [this]() {
            if (rebuilding_)
                return;
            const auto items = scene_->selectedItems();
            selected_ = items.empty() ? std::string{} : items.front()->data(0).toString().toStdString();
            showProperties();
        });
        connect(scene_, &QGraphicsScene::changed, this, [this]() {
            if (!rebuilding_)
                capturePositions();
        });
        connect(add, &QPushButton::clicked, this, [this]() { addNode(); });
        connect(remove, &QPushButton::clicked, this, [this]() {
            if (selected_.empty())
                return;
            auto& nodes = graph_["nodes"];
            const auto id = selected_;
            nodes.erase(
                std::remove_if(nodes.begin(), nodes.end(), [&](const auto& n) { return n["id"] == id; }),
                nodes.end());
            for (auto& n : nodes)
                for (const auto* key : {"next", "yes", "no", "error"})
                    if (n.value(key, std::string{}) == id)
                        n[key] = "";
            dirty_ = true;
            selected_.clear();
            redraw();
            showProperties();
        });
        connect(save, &QPushButton::clicked, this, [this]() { saveGraph(); });

        QFile file(QString::fromStdWString(path_.wstring()));
        if (file.exists())
        {
            if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024)
            {
                fail(QString::fromUtf8("无法读取逻辑图或文件过大"));
                return;
            }
            original_ = file.readAll();
            const auto document = Arc::Scripting::logicGraphDocument(original_.toStdString());
            const auto compiled = Arc::Scripting::compileLogicGraph(document);
            if (document.empty() || !compiled)
            {
                fail(QString::fromUtf8("仅支持逻辑图脚本。") + QString::fromStdString(compiled.error));
                return;
            }
            graph_ = nlohmann::json::parse(document);
        }
        else
        {
            graph_ = nlohmann::json::parse(Arc::Scripting::defaultLogicGraph());
            dirty_ = true;
        }

        for (const auto* key : {"budget", "frame_budget"})
        {
            auto* lbl = new QLabel(
                key == std::string_view("budget")
                    ? QString::fromUtf8("每条执行链节点预算")
                    : QString::fromUtf8("每帧节点总预算"),
                topFrame);
            lbl->setProperty("muted", true);
            budgetLayout_->addWidget(lbl);
            auto* value = new QSpinBox(topFrame);
            value->setRange(1, 8192);
            value->setValue(graph_.value(key, key == std::string_view("budget") ? 256 : 2048));
            value->setObjectName(QString("LogicGraph_") + key);
            value->setMaximumWidth(76);
            budgetLayout_->addWidget(value);
            connect(value, &QSpinBox::valueChanged, this, [this, key](int amount) {
                graph_[key] = amount;
                dirty_ = true;
            });
        }

        redraw();
        status_->setText(QString::fromUtf8("点击节点编辑属性，拖动节点布局；next / yes / no / error 选择连线。保存后通过检查器作为脚本挂载。"));
    }

    bool selectNodeById(const std::string& nodeId)
    {
        const auto it = items_.find(nodeId);
        if (it == items_.end() || it->second == nullptr || scene_ == nullptr)
            return false;
        rebuilding_ = true;
        scene_->clearSelection();
        it->second->setSelected(true);
        selected_ = nodeId;
        rebuilding_ = false;
        showProperties();
        if (view_ != nullptr)
            view_->centerOn(it->second);
        return true;
    }

    [[nodiscard]] const std::string& selectedNodeId() const noexcept { return selected_; }

protected:
    void closeEvent(QCloseEvent* event) override
    {
        if (!discardAllowed())
        {
            event->ignore();
            return;
        }
        dirty_ = false;
        QDialog::closeEvent(event);
    }

    void reject() override
    {
        if (discardAllowed())
            QDialog::reject();
    }

private:
    using Json = nlohmann::json;

    static constexpr qreal NodeWidth = 188.0;
    static constexpr qreal NodeHeight = 68.0;

    static QColor semanticAccentForType(const std::string& type)
    {
        using namespace Arc::Editor::Theme;
        if (type == "event")
            return color(Colors::accentPrimary); // #2EA8FF
        if (type == "branch")
            return color(Colors::statusWarn); // Amber
        if (type == "wait" || type == "cancel")
            return color(Colors::accentAI); // #00E5CC
        if (type == "read" || type == "write" || type == "call")
            return color(Colors::statusSuccess); // Emerald
        return QColor(QStringLiteral("#9B72F2")); // Physics/debug violet
    }

    class DotGridGraphicsView final : public QGraphicsView
    {
    public:
        using QGraphicsView::QGraphicsView;

    protected:
#ifdef Q_OS_WIN
        void mousePressEvent(QMouseEvent* event) override
        {
            QGraphicsView::mousePressEvent(event);
            if (event->button() != Qt::LeftButton)
                return;
            // Give items first refusal so dragging a node never moves the view.
            if (!scene()->mouseGrabberItem())
            {
                panAnchor_ = event->pos();
                event->accept();
            }
            viewport()->setCursor(Qt::SizeAllCursor);
        }

        void mouseMoveEvent(QMouseEvent* event) override
        {
            if (panAnchor_ && event->buttons().testFlag(Qt::LeftButton))
            {
                const QPoint delta = event->pos() - *panAnchor_;
                panAnchor_ = event->pos();
                auto* h = horizontalScrollBar();
                auto* v = verticalScrollBar();
                h->setValue(h->value() + (isRightToLeft() ? delta.x() : -delta.x()));
                v->setValue(v->value() - delta.y());
                event->accept();
                return;
            }
            QGraphicsView::mouseMoveEvent(event);
        }

        void mouseReleaseEvent(QMouseEvent* event) override
        {
            const bool panning = panAnchor_.has_value();
            QGraphicsView::mouseReleaseEvent(event);
            if (event->button() == Qt::LeftButton)
            {
                endDrag();
                if (panning)
                    event->accept();
            }
        }

        bool viewportEvent(QEvent* event) override
        {
            if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::WindowDeactivate)
                endDrag();
            return QGraphicsView::viewportEvent(event);
        }

    private:
        void endDrag()
        {
            panAnchor_.reset();
            viewport()->setCursor(Qt::PointingHandCursor);
        }

        std::optional<QPoint> panAnchor_;
#endif

        void drawBackground(QPainter* painter, const QRectF& rect) override
        {
            painter->fillRect(rect, QColor(QStringLiteral("#141414")));
            const qreal step = 20.0;
            const qreal left = std::floor(rect.left() / step) * step;
            const qreal top = std::floor(rect.top() / step) * step;

            painter->setPen(Qt::NoPen);
            const QColor minorDot(QStringLiteral("#262626"));
            const QColor majorDot(QStringLiteral("#363636"));
            for (qreal x = left; x < rect.right(); x += step)
            {
                const bool majorX = std::fmod(std::abs(x), step * 5.0) < 0.5;
                for (qreal y = top; y < rect.bottom(); y += step)
                {
                    const bool major = majorX && std::fmod(std::abs(y), step * 5.0) < 0.5;
                    painter->setBrush(major ? majorDot : minorDot);
                    const qreal r = major ? 1.5 : 1.0;
                    painter->drawEllipse(QPointF(x, y), r, r);
                }
            }
        }
    };

    class LogicNodeCardItem final : public QGraphicsRectItem
    {
    public:
        LogicNodeCardItem(QString nodeId, QString nodeType, QString subtitle, QColor accent)
            : QGraphicsRectItem(0, 0, NodeWidth, NodeHeight)
            , nodeId_(std::move(nodeId))
            , nodeType_(std::move(nodeType))
            , subtitle_(std::move(subtitle))
            , accent_(std::move(accent))
        {
            setFlags(QGraphicsItem::ItemIsSelectable | QGraphicsItem::ItemIsMovable);
        }

        void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override
        {
            using namespace Arc::Editor::Theme;
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);

            const QRectF r = rect();
            const qreal radius = 6.0;

            // Subtle drop shadow
            QPainterPath shadow;
            shadow.addRoundedRect(r.translated(0.0, 2.0), radius, radius);
            painter->fillPath(shadow, QColor(0, 0, 0, 95));

            // Card body
            QPainterPath card;
            card.addRoundedRect(r, radius, radius);
            painter->fillPath(card, QColor(QStringLiteral("#22252B")));

            // Semantic colored top bar clipped to rounded top corners
            painter->save();
            painter->setClipPath(card);
            painter->fillRect(QRectF(r.left(), r.top(), r.width(), 5.0), accent_);
            painter->fillRect(
                QRectF(r.left(), r.top() + 5.0, r.width(), 22.0),
                QColor(accent_.red(), accent_.green(), accent_.blue(), 22));
            painter->restore();

            // Border (bright accent when selected)
            const bool selected = isSelected();
            painter->setPen(QPen(selected ? accent_ : QColor(QStringLiteral("#3A3F4B")), selected ? 1.8 : 1.0));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(card);

            // Node ID + semantic type pill
            QFont idFont = painter->font();
            idFont.setPixelSize(11);
            idFont.setWeight(QFont::DemiBold);
            painter->setFont(idFont);
            painter->setPen(color(Colors::textBright));
            painter->drawText(
                QRectF(r.left() + 10.0, r.top() + 7.0, r.width() - 78.0, 18.0),
                Qt::AlignLeft | Qt::AlignVCenter,
                nodeId_);

            // Type pill on top right
            QFont typeFont = painter->font();
            typeFont.setPixelSize(10);
            typeFont.setWeight(QFont::Medium);
            painter->setFont(typeFont);
            const QRectF badgeRect(r.right() - 66.0, r.top() + 8.0, 58.0, 16.0);
            QPainterPath badgePath;
            badgePath.addRoundedRect(badgeRect, 3.0, 3.0);
            painter->fillPath(badgePath, QColor(accent_.red(), accent_.green(), accent_.blue(), 46));
            painter->setPen(accent_.lighter(120));
            painter->drawText(badgeRect, Qt::AlignCenter, nodeType_);

            // Subtitle / summary line
            QFont subFont = painter->font();
            subFont.setPixelSize(10);
            subFont.setWeight(QFont::Normal);
            painter->setFont(subFont);
            painter->setPen(color(Colors::textSecondary));
            painter->drawText(
                QRectF(r.left() + 10.0, r.top() + 33.0, r.width() - 20.0, 26.0),
                Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                subtitle_);

            // Input & output port dots
            painter->setPen(QPen(QColor(QStringLiteral("#141414")), 1.2));
            painter->setBrush(color(Colors::textMuted));
            painter->drawEllipse(QPointF(r.left(), r.height() * 0.5), 3.6, 3.6);
            painter->setBrush(accent_);
            painter->drawEllipse(QPointF(r.right(), r.height() * 0.5), 3.6, 3.6);

            painter->restore();
        }

    private:
        QString nodeId_;
        QString nodeType_;
        QString subtitle_;
        QColor accent_;
    };

    static QString nodeSubtitle(const Json& n)
    {
        const auto type = n.value("type", std::string{});
        if (type == "event")
            return QString::fromStdString(n.value("event", std::string("on_create")));
        if (type == "read" || type == "write" || type == "call")
        {
            const std::string comp = n.value("component", std::string{});
            const std::string member = n.value(type == "call" ? "method" : "field", std::string{});
            if (!comp.empty() && !member.empty())
                return QString::fromStdString(comp + "." + member);
            return QString::fromStdString(comp);
        }
        if (type == "wait")
        {
            if (n.contains("seconds"))
                return QString("wait %1s").arg(QString::fromStdString(n["seconds"].dump()));
            return QString("wait %1f").arg(QString::fromStdString(n.value("frames", Json(1)).dump()));
        }
        if (type == "cancel")
            return QString::fromStdString("channel: " + n.value("channel", std::string{}));
        if (type == "branch")
            return QString::fromStdString(n.value("input", std::string("condition")));
        if (type == "raycast" || type == "overlap")
            return QString::fromStdString(n.value("world", std::string("Box2D")));
        return QString::fromStdString(type);
    }

    bool discardAllowed()
    {
        return !dirty_
            || QMessageBox::question(
                   this,
                   QString::fromUtf8("未保存的逻辑图"),
                   QString::fromUtf8("放弃未保存的修改？"))
                == QMessageBox::Yes;
    }

    void fail(const QString& message)
    {
        status_->setText(message);
        types_->setEnabled(false);
        valid_ = false;
    }

    Json* selectedNode()
    {
        if (!graph_.contains("nodes"))
            return nullptr;
        for (auto& n : graph_["nodes"])
            if (n["id"] == selected_)
                return &n;
        return nullptr;
    }

    void capturePositions()
    {
        if (!valid_ || !graph_.contains("nodes"))
            return;
        bool moved = false;
        for (auto& n : graph_["nodes"])
        {
            auto it = items_.find(n["id"].get<std::string>());
            if (it == items_.end())
                continue;
            const auto p = it->second->pos();
            if (n.value("x", 0.0) != p.x() || n.value("y", 0.0) != p.y())
            {
                n["x"] = p.x();
                n["y"] = p.y();
                moved = true;
            }
        }
        if (moved)
        {
            dirty_ = true;
            drawEdges();
        }
    }

    void drawEdges()
    {
        using namespace Arc::Editor::Theme;
        rebuilding_ = true;
        for (auto* edge : edges_)
        {
            scene_->removeItem(edge);
            delete edge;
        }
        edges_.clear();

        for (const auto& n : graph_["nodes"])
        {
            for (const auto* key : {"next", "yes", "no", "error"})
            {
                const auto dest = n.value(key, std::string{});
                if (!items_.contains(dest))
                    continue;
                auto* a = items_.at(n["id"].get<std::string>());
                auto* b = items_.at(dest);
                const QColor wireColor = key == std::string_view("error")
                    ? color(Colors::statusError)
                    : key == std::string_view("no")
                        ? color(Colors::statusWarn)
                        : key == std::string_view("yes")
                            ? color(Colors::statusSuccess)
                            : color(Colors::accentPrimary);

                const QPointF origin = a->pos() + QPointF(NodeWidth, NodeHeight * 0.5);
                const QPointF destination = b->pos() + QPointF(0.0, NodeHeight * 0.5);
                const qreal dx = std::max(60.0, std::abs(destination.x() - origin.x()) * 0.45);
                QPainterPath path(origin);
                path.cubicTo(origin + QPointF(dx, 0.0), destination - QPointF(dx, 0.0), destination);

                QPen pen(wireColor, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
                auto* edge = scene_->addPath(path, pen);
                edge->setZValue(-1);
                edges_.push_back(edge);

                QPolygonF arrow;
                arrow << destination << (destination + QPointF(-10.0, 4.5)) << (destination + QPointF(-10.0, -4.5));
                auto* head = scene_->addPolygon(arrow, QPen(wireColor), QBrush(wireColor));
                head->setZValue(-1);
                edges_.push_back(head);

                auto* label = scene_->addText(QString::fromLatin1(key));
                QFont lblFont = label->font();
                lblFont.setPixelSize(10);
                label->setFont(lblFont);
                label->setDefaultTextColor(wireColor.lighter(115));
                const QPointF mid = path.pointAtPercent(0.5);
                label->setPos(mid - QPointF(14.0, 12.0));
                label->setZValue(1);
                edges_.push_back(label);
            }
        }
        rebuilding_ = false;
    }

    void redraw()
    {
        rebuilding_ = true;
        scene_->clear();
        items_.clear();
        edges_.clear();
        int index = 0;
        for (auto& n : graph_["nodes"])
        {
            if (!n.contains("x"))
                n["x"] = (index % 4) * 244;
            if (!n.contains("y"))
                n["y"] = (index / 4) * 124;
            const std::string idStr = n["id"].get<std::string>();
            const std::string typeStr = n["type"].get<std::string>();
            auto* box = new LogicNodeCardItem(
                QString::fromStdString(idStr),
                QString::fromStdString(typeStr),
                nodeSubtitle(n),
                semanticAccentForType(typeStr));
            scene_->addItem(box);
            box->setData(0, QString::fromStdString(idStr));
            box->setPos(n["x"].get<double>(), n["y"].get<double>());
            items_[idStr] = box;
            box->setSelected(idStr == selected_);
            ++index;
        }
        rebuilding_ = false;
        drawEdges();
    }

    void showProperties()
    {
        while (form_->rowCount())
            form_->removeRow(0);
        auto* n = selectedNode();
        if (!n)
            return;
        auto* title = new QLabel(
            QString::fromStdString(selected_ + " / " + (*n)["type"].get<std::string>()),
            properties_);
        title->setProperty("sectionHeader", true);
        form_->addRow(title);

        auto edge = [this, n](const char* key) {
            auto* box = new QComboBox(properties_);
            box->setObjectName(QString("LogicGraph_") + key);
            box->addItem("");
            for (const auto& other : graph_["nodes"])
                box->addItem(QString::fromStdString(other["id"].get<std::string>()));
            box->setCurrentText(QString::fromStdString(n->value(key, std::string{})));
            form_->addRow(QString::fromLatin1(key), box);
            connect(box, &QComboBox::currentTextChanged, this, [this, key](const QString& text) {
                if (auto* current = selectedNode())
                {
                    (*current)[key] = text.toStdString();
                    dirty_ = true;
                    drawEdges();
                }
            });
        };

        const auto type = (*n)["type"].get<std::string>();
        edge("next");
        if (type == "branch")
        {
            edge("yes");
            edge("no");
        }
        edge("error");

        const std::map<std::string, QString> labels{
            {"event", QString::fromUtf8("生命周期事件")},
            {"channel", QString::fromUtf8("任务通道")},
            {"component", QString::fromUtf8("组件类型")},
            {"field", QString::fromUtf8("组件属性")},
            {"method", QString::fromUtf8("脚本方法")},
            {"target", QString::fromUtf8("目标实体 UUID（空为自身）")},
            {"instance", QString::fromUtf8("脚本实例 UUID（可选）")},
            {"input", QString::fromUtf8("输入变量（空用常量）")},
            {"output", QString::fromUtf8("输出变量")},
            {"value", QString::fromUtf8("常量")},
            {"equals", QString::fromUtf8("条件等于")},
            {"frames", QString::fromUtf8("等待帧数")},
            {"seconds", QString::fromUtf8("等待秒数")},
            {"world", QString::fromUtf8("物理世界 Box2D / Jolt")},
            {"origin", QString::fromUtf8("起点")},
            {"delta", QString::fromUtf8("射线位移")},
        };

        std::vector<std::string> keys;
        if (type == "event")
            keys = {"event", "name", "channel"};
        else if (type == "branch")
            keys = {"input", "value", "equals"};
        else if (type == "read" || type == "write" || type == "call")
        {
            keys = {"component", "target", "target_input", "instance"};
            keys.push_back(type == "call" ? "method" : "field");
            if (type != "read")
            {
                keys.push_back("input");
                keys.push_back("value");
            }
            keys.push_back("output");
        }
        else if (type == "wait")
            keys = {"frames", "seconds"};
        else if (type == "cancel")
            keys = {"channel"};
        else if (type == "debug")
            keys = {"input", "value"};
        else
            keys = type == "raycast"
                ? std::vector<std::string>{"world", "origin", "delta", "output"}
                : std::vector<std::string>{"world", "origin", "output"};

        for (const auto& key : keys)
        {
            const auto it = n->find(key);
            const auto label = labels.contains(key)
                ? labels.at(key)
                : key == "name" ? QString::fromUtf8("消息/事件名（可选）")
                                : QString::fromUtf8("目标实体变量（可选）");
            if (key == "value" || key == "equals" || key == "origin" || key == "delta")
            {
                const Json initial = it != n->end()
                    ? *it
                    : (key == "origin" || key == "delta") ? Json{{"x", 0}, {"y", 0}, {"z", 0}} : Json("");
                auto* edit = new LogicGraphValueEditor(
                    initial,
                    [this, key](Json value) {
                        if (auto* current = selectedNode())
                        {
                            (*current)[key] = std::move(value);
                            dirty_ = true;
                        }
                    },
                    properties_,
                    key == "origin" || key == "delta");
                edit->setObjectName(QString::fromStdString("LogicGraph_" + key));
                form_->addRow(label, edit);
                continue;
            }
            if (key == "event" || key == "world")
            {
                auto* edit = new QComboBox(properties_);
                edit->setObjectName(QString::fromStdString("LogicGraph_" + key));
                if (key == "world")
                    edit->addItems({"Box2D", "Jolt"});
                else
                    edit->addItems({
                        "on_create", "on_enable", "update", "fixed_update",
                        "on_disable", "on_destroy", "on_message", "on_event",
                        "on_collision_enter", "on_collision_exit",
                        "on_trigger_enter", "on_trigger_exit"});
                edit->setCurrentText(QString::fromStdString(n->value(key, std::string{})));
                form_->addRow(label, edit);
                connect(edit, &QComboBox::currentTextChanged, this, [this, key](const QString& text) {
                    if (auto* current = selectedNode())
                    {
                        (*current)[key] = text.toStdString();
                        dirty_ = true;
                    }
                });
                continue;
            }
            QString value;
            if (it != n->end())
                value = QString::fromStdString(it->is_string() ? it->get<std::string>() : it->dump());
            auto* edit = new QLineEdit(value, properties_);
            edit->setObjectName(QString::fromStdString("LogicGraph_" + key));
            form_->addRow(label, edit);
            connect(edit, &QLineEdit::editingFinished, this, [this, key, edit]() {
                auto* node = selectedNode();
                if (!node)
                    return;
                const auto text = edit->text().toStdString();
                if (text.empty() && key != "value" && key != "equals")
                    node->erase(key);
                else if (key == "value" || key == "equals" || key == "frames" || key == "seconds"
                    || key == "origin" || key == "delta")
                {
                    auto parsed = Json::parse(text, nullptr, false);
                    (*node)[key] = parsed.is_discarded() ? Json(text) : parsed;
                }
                else
                    (*node)[key] = text;
                dirty_ = true;
            });
        }
    }

    void addNode()
    {
        if (!valid_ || graph_["nodes"].size() >= 256)
            return;
        const auto type = types_->currentText().toStdString();
        std::string id;
        unsigned serial = 1;
        do
        {
            id = "node" + std::to_string(serial++);
        } while (items_.contains(id));

        Json n = {{"id", id}, {"type", type}};
        if (type == "event")
            n["event"] = "on_create";
        if (type == "branch")
        {
            n["value"] = true;
            n["equals"] = true;
            n["yes"] = "";
            n["no"] = "";
        }
        if (type == "read" || type == "write" || type == "call")
            n["component"] = "Transform";
        if (type == "read" || type == "write")
            n["field"] = "translation3D";
        if (type == "write")
            n["value"] = {{"x", 0}, {"y", 0}, {"z", 0}};
        if (type == "call")
        {
            n["component"] = "project.Health";
            n["method"] = "damage";
            n["value"] = 1;
        }
        if (type == "read" || type == "raycast" || type == "overlap")
            n["output"] = "result";
        if (type == "debug")
            n["value"] = "Debug";
        if (type == "wait")
            n["frames"] = 1;
        if (type == "cancel")
            n["channel"] = "start";
        if (type == "raycast" || type == "overlap")
        {
            n["world"] = "Box2D";
            n["origin"] = {{"x", 0}, {"y", 0}, {"z", 0}};
        }
        if (type == "raycast")
            n["delta"] = {{"x", 1}, {"y", 0}, {"z", 0}};

        graph_["nodes"].push_back(n);
        selected_ = id;
        dirty_ = true;
        redraw();
        showProperties();
    }

    void saveGraph()
    {
        if (!valid_)
            return;
        // Commit the current property before validation, including keyboard save.
        if (auto* edit = qobject_cast<QLineEdit*>(focusWidget()))
            QMetaObject::invokeMethod(edit, "editingFinished", Qt::DirectConnection);
        capturePositions();
        const auto result = Arc::Scripting::compileLogicGraph(graph_.dump());
        if (diagnosticContext_.has_value())
        {
            if (!result)
            {
                Arc::Core::diagnostics().reconcile(
                    diagnosticContext_->scope,
                    Arc::Core::DiagnosticSystem::Graph,
                    {Arc::Scripting::diagnosticRecord(
                        result,
                        diagnosticContext_->scope,
                        diagnosticContext_->scriptAsset,
                        diagnosticContext_->sourceRevision)});
            }
            else
            {
                Arc::Core::diagnostics().reconcile(
                    diagnosticContext_->scope,
                    Arc::Core::DiagnosticSystem::Graph,
                    {});
            }
            if (diagnosticContext_->onDiagnosticsChanged)
                diagnosticContext_->onDiagnosticsChanged();
        }
        if (!result)
        {
            status_->setText(QString::fromStdString(result.error));
            return;
        }
        QFile current(QString::fromStdWString(path_.wstring()));
        if (current.exists())
        {
            if (!current.open(QIODevice::ReadOnly) || current.readAll() != original_)
            {
                status_->setText(QString::fromUtf8("文件已在外部改变，请关闭后重新打开。"));
                return;
            }
        }
        else if (!original_.isEmpty())
        {
            status_->setText(QString::fromUtf8("原文件已被移动或删除，请重新打开。"));
            return;
        }
        QSaveFile file(QString::fromStdWString(path_.wstring()));
        const auto bytes = QByteArray::fromStdString(result.source);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        {
            status_->setText(file.errorString());
            return;
        }
        original_ = bytes;
        dirty_ = false;
        status_->setText(QString::fromUtf8("逻辑图已保存；在实体脚本组件中选择此资源后进入 Play。"));
        if (saved_)
            saved_();
    }

    std::filesystem::path path_;
    std::function<void()> saved_;
    std::optional<GraphDiagnosticContext> diagnosticContext_;
    Json graph_;
    QByteArray original_;
    bool valid_ = true, dirty_ = false, rebuilding_ = false;
    std::string selected_;
    QHBoxLayout* budgetLayout_ = nullptr;
    QComboBox* types_ = nullptr;
    QGraphicsScene* scene_ = nullptr;
    QGraphicsView* view_ = nullptr;
    QWidget* properties_ = nullptr;
    QFormLayout* form_ = nullptr;
    QLabel* status_ = nullptr;
    std::map<std::string, QGraphicsRectItem*> items_;
    std::vector<QGraphicsItem*> edges_;
};
