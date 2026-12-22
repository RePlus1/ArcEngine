#pragma once
#include "EditorIcons.h"
#include "EditorTheme.h"
#include <QTreeView>
#include <QMouseEvent>
#include <QPainter>

namespace Arc::Editor
{
template <class Tree> class EditorBranches : public Tree
{
  public:
    explicit EditorBranches(QWidget *parent = nullptr) : Tree(parent)
    {
        this->setMouseTracking(true);
        this->viewport()->setAttribute(Qt::WA_Hover);
    }

  protected:
    QPoint pointer{-1, -1};
    bool viewportEvent(QEvent *event) override
    {
        if (event->type() == QEvent::MouseMove || event->type() == QEvent::Leave)
        {
            const auto previous = this->indexAt(pointer);
            pointer = event->type() == QEvent::Leave ? QPoint(-1, -1)
                                                     : static_cast<QMouseEvent *>(event)->position().toPoint();
            if (previous != this->indexAt(pointer))
                this->viewport()->update();
        }
        return Tree::viewportEvent(event);
    }
    void drawBranches(QPainter *p, const QRect &r, const QModelIndex &index) const override
    {
        if (!index.isValid() || r.isEmpty())
            return;
        const bool selected = this->selectionModel()->isSelected(index);
        const bool hover = pointer.y() >= 0 && pointer.y() >= r.top() && pointer.y() <= r.bottom();
        p->save();
        if (selected || hover)
            p->fillRect(r, Theme::color(selected ? Theme::Colors::bgSelection : Theme::Colors::bgHover));
        if (this->model()->hasChildren(index))
        {
            const int x = r.right() + 1 - this->indentation() / 2;
            p->setRenderHint(QPainter::Antialiasing);
            Icons::paintIcon(
                *p, this->isExpanded(index) ? Icons::Id::ChevronDown : Icons::Id::ChevronRight,
                QRectF(x - 6, r.center().y() - 5, 12, 12),
                Theme::color(selected || hover ? Theme::Colors::textBright : Theme::Colors::textSecondary));
        }
        p->restore();
    }
};
} // namespace Arc::Editor
