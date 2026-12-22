#pragma once
#include "EditorTreeBranches.h"
#include <QListView>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QScrollBar>
#include <QWheelEvent>
#include <QMimeData>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QShortcut>
#include <QMenu>
#include <QLabel>
#include <QLineEdit>
#include <QComboBox>
#include <QVBoxLayout>
#include <QDir>
#include <QDrag>
#include <QPointer>

namespace Arc::Editor::AssetViews
{
constexpr int Path = Qt::UserRole + 1, Uuid = Qt::UserRole + 2, Folder = Qt::UserRole + 3, Kind = Qt::UserRole + 4,
              State = Qt::UserRole + 5, Parent = Qt::UserRole + 6, Alert = Qt::UserRole + 7,
              Physical = Qt::UserRole + 8;
inline QString key(const QModelIndex &i)
{
    if (!i.isValid())
        return {};
    return i.data(Folder).toBool() ? "d:" + i.data(Path).toString() : "a:" + i.data(Uuid).toString();
}
inline QString relative(const std::filesystem::path &path)
{
    return path.empty() || path == "." ? QString{}
                                       : QString::fromStdWString(path.lexically_normal().generic_wstring());
}
class Projection final : public QStandardItemModel
{
  public:
    using QStandardItemModel::QStandardItemModel;
    QMimeData *mimeData(const QModelIndexList &indexes) const override
    {
        auto *data = new QMimeData;
        data->setProperty("arcAssetProjection", QVariant::fromValue(QPointer<QObject>(parent())));
        QStringList assets, dirs;
        for (auto i : indexes)
        {
            if (i.data(Folder).toBool())
            {
                auto path = i.data(Path).toString();
                if (!path.isEmpty())
                    dirs << path;
            }
            else
                assets << i.data(Uuid).toString();
        }
        if (!assets.empty())
        {
            data->setData("application/x-arc-asset-uuid", assets.front().toUtf8());
            data->setData("application/x-arc-asset-uuids", assets.join('\n').toUtf8());
        }
        if (!dirs.empty())
            data->setData("application/x-arc-asset-folders", dirs.join('\n').toUtf8());
        return data;
    }
    Qt::DropActions supportedDragActions() const override
    {
        return Qt::CopyAction | Qt::MoveAction;
    }
};

class Tile final : public QStyledItemDelegate
{
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    int scale = 40;
    bool search = false;
    QSize sizeHint(const QStyleOptionViewItem &o, const QModelIndex &) const override
    {
        return scale == 20 ? QSize(1, search ? 42 : 25)
                           : QSize(qMax(122, scale + 60), scale + 32 + (search ? 17 : 0));
    }
    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override
    {
        p->save();
        const auto box = o.rect.adjusted(1, 1, -1, -1);
        p->setClipRect(box);
        const bool selected = o.state.testFlag(QStyle::State_Selected);
        if (selected || o.state.testFlag(QStyle::State_MouseOver))
            p->fillRect(box, Theme::color(selected ? Theme::Colors::bgSelection : Theme::Colors::bgHover));
        const auto text = [&](QRect rect, QString str, const char *token, Qt::Alignment align = Qt::AlignLeft) {
            p->setPen(Theme::color(token));
            p->drawText(rect, align | Qt::AlignVCenter,
                        o.fontMetrics.elidedText(str, Qt::ElideMiddle, qMax(0, rect.width())));
        };
        const auto status = i.data(State).toString();
        auto *color = i.data(Alert).toBool() ? Theme::Colors::statusError : Theme::Colors::accentPrimary;
        auto icon = qvariant_cast<QIcon>(i.data(Qt::DecorationRole));
        const auto x = box.x(), y = box.y(), w = box.width();
        if (scale == 20)
        {
            icon.paint(p, QRect(x + 5, y + 2, 19, 19));
            int sw = qMin(106, w / 4), tw = qMin(146, w / 4);
            text({x + 31, y, w - tw - sw - 38, 23}, i.data().toString(), Theme::Colors::textPrimary);
            text({x + w - sw - tw, y, tw - 5, 23}, i.data(Kind).toString(), Theme::Colors::textSecondary);
            text({x + w - sw, y, sw - 4, 23}, status, color);
            if (search)
                text({x + 31, y + 21, w - 34, 18}, i.data(Parent).toString(), Theme::Colors::textMuted);
        }
        else
        {
            icon.paint(p, QRect(x + (w - scale) / 2, y + 4, scale, scale));
            if (!status.isEmpty())
            {
                QRect badge(x + 3, y + 3, w - 6, 18);
                p->fillRect(badge, Theme::color(Theme::Colors::bgElevated));
                text(badge, status, color, Qt::AlignHCenter);
            }
            text({x + 3, y + scale + 6, w - 6, 21}, i.data().toString(), Theme::Colors::textPrimary,
                 Qt::AlignHCenter);
            if (search)
                text({x + 3, y + scale + 26, w - 6, 18}, i.data(Parent).toString(), Theme::Colors::textMuted,
                     Qt::AlignHCenter);
        }
        p->restore();
    }
};

// A single source event moves only its own pane. Keep the fractional angle remainder.
class Wheel final : public QObject
{
    QAbstractItemView *view;
    double carry{};

  public:
    explicit Wheel(QAbstractItemView *v) : QObject(v), view(v)
    {
        v->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        v->viewport()->installEventFilter(this);
        v->verticalScrollBar()->installEventFilter(this);
    }
    bool eventFilter(QObject *, QEvent *e) override
    {
        if (e->type() != QEvent::Wheel)
            return false;
        auto *w = static_cast<QWheelEvent *>(e);
        if (w->modifiers().testFlag(Qt::ShiftModifier) || (!w->pixelDelta().isNull() && !w->pixelDelta().y()))
            return false;
        const int pixels = w->pixelDelta().y(), angle = w->angleDelta().y();
        if (!pixels && !angle)
            return false;
        carry += pixels ? pixels : angle / 5.0;
        int step = int(carry);
        carry -= step;
        auto *bar = view->verticalScrollBar();
        bar->setValue(bar->value() - step);
        e->accept();
        return true;
    }
};

struct Anchor
{
    QString id, neighbor;
    int y{}, neighborY{}, scroll{};
    static Anchor capture(QAbstractItemView *v)
    {
        Anchor a;
        a.scroll = v->verticalScrollBar()->value();
        for (int y = 0; y < v->viewport()->height(); y += 4)
        {
            const auto i = v->indexAt({6, y});
            if (!i.isValid())
                continue;
            a.id = key(i);
            a.y = v->visualRect(i).top();
            auto n = i.siblingAtRow(i.row() + 1);
            if (!n.isValid())
                n = i.siblingAtRow(i.row() - 1);
            a.neighbor = key(n);
            a.neighborY = v->visualRect(n).top();
            break;
        }
        return a;
    }
    void restore(QAbstractItemView *v, const QHash<QString, QModelIndex> &indexes) const
    {
        v->doItemsLayout();
        auto *bar = v->verticalScrollBar();
        const bool found = indexes.contains(id);
        auto index = indexes.value(found ? id : neighbor);
        const auto rect = v->visualRect(index);
        bar->setValue(index.isValid() && rect.isValid() ? bar->value() + rect.top() - (found ? y : neighborY)
                                                        : scroll);
    }
};
} // namespace Arc::Editor::AssetViews
