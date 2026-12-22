#pragma once
#include "EditorLanguage.h"
#include "EditorTheme.h"
#include <QCursor>
#include <QKeyEvent>
#include <QListWidget>
#include <QMouseEvent>
#include <functional>

namespace Arc::Editor
{
class PickList final : public QListWidget
{
public:
    explicit PickList(QWidget* owner) : QListWidget(owner)
    {
        setWindowFlags(Qt::Popup);
        setAttribute(Qt::WA_DeleteOnClose);
        setObjectName("ScenePickList");
        setAccessibleName(I18n::translate("Select Overlapping Object"));
        setMouseTracking(true);
        setUniformItemSizes(true);
        using C = Theme::Colors;
        setStyleSheet(QStringLiteral(
            "QListWidget#ScenePickList {background:%1; color:%2; border:1px solid %3;}"
            "QListWidget#ScenePickList::item {padding:0 8px;}"
            "QListWidget#ScenePickList::item:selected {background:%4; color:%2;}")
            .arg(C::bgPanel, C::textPrimary, C::borderControl, C::bgSelection));
        setEditTriggers(NoEditTriggers);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setTextElideMode(Qt::ElideLeft);
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        QListWidget::mouseMoveEvent(e);
        // Scrolling from the keyboard can put a new row under a stationary cursor.
        if (e->globalPosition().toPoint() == lastPointer_) return;
        lastPointer_ = e->globalPosition().toPoint();
        if (auto* item = itemAt(e->position().toPoint())) setCurrentItem(item);
    }
    std::function<void()> clearPreview;
    void hideEvent(QHideEvent* event) override
    {
        if (clearPreview) clearPreview();
        QListWidget::hideEvent(event);
    }
    bool event(QEvent* e) override
    {
        if (e->type() == QEvent::MouseButtonPress &&
            !rect().contains(static_cast<QMouseEvent*>(e)->position().toPoint()))
        {
            setAttribute(Qt::WA_NoMouseReplay);
            close();
            return true;
        }
        if (e->type() == QEvent::ShortcutOverride)
        {
            e->accept();
            return true;
        }
        return QListWidget::event(e);
    }
    void keyPressEvent(QKeyEvent* e) override
    {
        lastPointer_ = QCursor::pos();
        if (e->key() == Qt::Key_Escape) close();
        else if (e->key() == Qt::Key_Enter || e->key() == Qt::Key_Return) emit itemClicked(currentItem());
        else QListWidget::keyPressEvent(e);
    }
private:
    QPoint lastPointer_ = QCursor::pos();
};
}
