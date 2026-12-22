#pragma once
#include <QAbstractItemView>
#include <QApplication>
#include <QScrollArea>
#include <QScrollBar>
#include <QWheelEvent>

namespace Arc::Editor
{
// One router per embedded view. Consume the source event even when a fractional
// angle has not accumulated a complete pixel, so Qt cannot also bubble it.
class SkeletonWheel final : public QObject
{
    QAbstractItemView *view_;
    bool active_ = false;
    double outerRemainder_ = 0, innerRemainder_ = 0;

  public:
    explicit SkeletonWheel(QAbstractItemView *view) : QObject(view), view_(view)
    {
        view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        view->installEventFilter(this);
        view->viewport()->installEventFilter(this);
        view->verticalScrollBar()->installEventFilter(this);
        view->horizontalScrollBar()->installEventFilter(this);
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        switch (event->type())
        {
        case QEvent::MouseButtonPress:
            active_ = true;
            break;
        case QEvent::FocusIn: {
            auto reason = static_cast<QFocusEvent *>(event)->reason();
            if (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason)
                active_ = true;
            break;
        }
        case QEvent::Hide:
        case QEvent::Leave:
        case QEvent::FocusOut:
            if (watched == view_)
                active_ = false;
            break;
        case QEvent::Wheel: {
            auto *wheel = static_cast<QWheelEvent *>(event);
            const int pixels = wheel->pixelDelta().y();
            const int delta = pixels ? pixels : wheel->angleDelta().y();
            if (!delta)
                return false;
            auto *bar = view_->verticalScrollBar();
            const bool inner =
                active_ && (delta > 0 ? bar->value() > bar->minimum() : bar->value() < bar->maximum());
            if (!inner)
            {
                auto *parent = view_->parentWidget();
                while (parent && !qobject_cast<QScrollArea *>(parent))
                    parent = parent->parentWidget();
                if (!parent)
                    return false;
                bar = static_cast<QScrollArea *>(parent)->verticalScrollBar();
            }
            auto &fraction = inner ? innerRemainder_ : outerRemainder_;
            fraction += pixels ? pixels : delta / 120.0 * QApplication::wheelScrollLines() * bar->singleStep();
            const int step = static_cast<int>(fraction);
            fraction -= step;
            bar->setValue(bar->value() - step);
            wheel->accept();
            return true;
        }
        default:
            break;
        }
        return false;
    }
};
} // namespace Arc::Editor
