#pragma once
#include "SceneDisplay.h"
#include "EditorIcons.h"
#include "EditorTheme.h"
#include <QHelpEvent>
#include <QKeyEvent>
#include <QPainterPath>
#include <QMouseEvent>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QToolTip>

namespace Arc::Editor
{
class SceneDisplayRows final : public QStyledItemDelegate
{
    QTreeWidget& tree_;
    SceneDisplay& controls_;
    bool pressed_ = false;
    static constexpr int cell = 22;
    bool compact() const { return tree_.viewport()->width() < 205; }
    int reserved() const { return compact() ? cell : 3*cell; }
    static std::optional<Scene::Entity> entity(const QModelIndex& index)
    {
        const auto id = Core::Uuid::parse(index.data(Qt::UserRole).toString().toStdString());
        if (!id || !id->isValid()) return {};
        return Scene::Entity{*id};
    }
    void popup(Scene::Entity e,QPoint point)
    {
        QMenu menu(&tree_);
        controls_.populate(menu,{e},false);
        menu.exec(point);
    }

    static void symbol(QPainter& p,int field,bool on,bool inherited,QColor color)
    {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(color,1.35,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        if (field==0)
        {
            QPainterPath eye;
            eye.moveTo(-6,0);
            eye.quadTo(0,-8,6,0);
            eye.quadTo(0,8,-6,0);
            p.drawPath(eye);
            p.drawEllipse(QPointF(0,0),1.7,1.7);
        }
        else if (field==1)
        {
            p.drawRoundedRect(QRectF(-4,-1,8,7),1,1);
            p.drawArc(QRectF(-3,-6,6,9),0,180*16);
            if (on) p.drawLine(-3,-2,-3,0);
            else { p.drawLine(-3,-2,-3,0); p.drawLine(3,-2,3,0); }
            p.drawLine(0,2,0,3);
        }
        else
        {
            p.drawLine(-6,0,6,0);
            p.drawLine(0,-6,0,6);
            p.drawEllipse(QPointF(0,0),4,4);
        }
        if (!on && field!=1) p.drawLine(-6,6,6,-6);
        if (inherited)
        {
            p.translate(6.5,5.5);
            p.rotate(-45);
            p.drawRoundedRect(QRectF(-4,-1.5,4.5,3),1.4,1.4);
            p.drawRoundedRect(QRectF(-.5,-1.5,4.5,3),1.4,1.4);
        }
        p.restore();
    }

public:
    SceneDisplayRows(QTreeWidget& tree,SceneDisplay& controls)
        : QStyledItemDelegate(&tree),tree_(tree),controls_(controls)
    {
        tree.viewport()->installEventFilter(this);
        tree.installEventFilter(this);
    }

    QSize sizeHint(const QStyleOptionViewItem& option,const QModelIndex& index) const override
    {
        return QStyledItemDelegate::sizeHint(option,index).expandedTo(QSize(0,20));
    }

    void updateEditorGeometry(QWidget* editor,const QStyleOptionViewItem& option,const QModelIndex& index) const override
    {
        auto text = option;
        text.rect.adjust(0,0,-reserved(),0);
        QStyledItemDelegate::updateEditorGeometry(editor,text,index);
    }

    void paint(QPainter* p,const QStyleOptionViewItem& option,const QModelIndex& index) const override
    {
        const auto e = entity(index);
        if (!e) return QStyledItemDelegate::paint(p,option,index);
        const auto state = controls_.snapshot()->state(e->id);
        auto text = option;
        text.rect.adjust(0,0,-reserved(),0);
        QStyledItemDelegate::paint(p,text,index);
        const auto rect = option.rect;
        if (tree_.property("scenePickPreview").toString() == index.data(Qt::UserRole).toString())
        {
            p->save();
            p->setPen(Theme::color(Theme::Colors::accentPrimary));
            p->drawRect(text.rect.adjusted(0,0,-1,-1));
            p->restore();
        }
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const bool hover = option.state.testFlag(QStyle::State_MouseOver);
        const bool active = selected || hover || option.state.testFlag(QStyle::State_HasFocus);
        const auto& f = state.effective;
        const auto& inherited = state.inherited;
        const bool allowed[] = {f.visible,f.pickable,f.helpers};
        const bool linked[] = {!inherited.visible,!inherited.visible || !inherited.pickable,
                               !inherited.visible || !inherited.helpers};
        QRect area(rect.right()+1-reserved(),rect.top(),reserved(),rect.height());
        p->save();
        if (selected || hover)
            p->fillRect(area,Theme::color(selected ? Theme::Colors::bgSelection : Theme::Colors::bgHover));
        if (compact())
        {
            if (active || f!=Scene::ViewportFlags{})
            {
                QRect icon(0,0,14,14);
                icon.moveCenter(area.center());
                Icons::paintIcon(*p, Icons::Id::MoreDots,icon,Theme::color(Theme::Colors::textPrimary));
            }
        }
        else for (int i=0;i<3;++i)
        {
            if (!active && allowed[i]) continue;
            p->save();
            p->translate(area.left()+i*cell+cell/2,area.center().y());
            symbol(*p,i,allowed[i],linked[i],Theme::color(allowed[i] ? Theme::Colors::textSecondary
                                                                    : Theme::Colors::textPrimary));
            p->restore();
        }
        p->restore();
    }

    bool eventFilter(QObject* watched,QEvent* event) override
    {
        if (watched==&tree_ && event->type()==QEvent::KeyPress)
        {
            auto* key=static_cast<QKeyEvent*>(event);
            if (key->key()==Qt::Key_Menu || (key->key()==Qt::Key_F10 && key->modifiers()==Qt::ShiftModifier))
            {
                auto idx=tree_.currentIndex();
                if (entity(idx))
                {
                    const auto point=tree_.visualRect(idx).center();
                    tree_.customContextMenuRequested(point);
                    return true;
                }
            }
        }
        if (watched!=tree_.viewport()) return QStyledItemDelegate::eventFilter(watched,event);
        if (event->type()==QEvent::ToolTip)
        {
            auto* help=static_cast<QHelpEvent*>(event);
            if (auto e=entity(tree_.indexAt(help->pos())))
            {
                QToolTip::showText(help->globalPos(),QStringLiteral("<qt>")+controls_.describe(*e).toHtmlEscaped().replace("\n","<br>")+"</qt>",tree_.viewport());
                return true;
            }
        }
        if (event->type()==QEvent::MouseButtonRelease && pressed_) { pressed_=false; return true; }
        if (event->type()==QEvent::MouseMove && pressed_) return true;
        if (event->type()!=QEvent::MouseButtonPress && event->type()!=QEvent::MouseButtonDblClick) return false;
        pressed_=false;
        auto* mouse=static_cast<QMouseEvent*>(event);
        const QPoint pos=mouse->position().toPoint();
        const auto idx=tree_.indexAt(pos);
        const auto e=entity(idx);
        if (!e) return false;
        if (mouse->button()==Qt::RightButton && tree_.selectionModel()->isSelected(idx)) return true;
        int x=pos.x()-(tree_.visualRect(idx).right()+1-reserved());
        if (mouse->button()!=Qt::LeftButton || x<0 || x>=reserved()) return false;
        if (event->type()==QEvent::MouseButtonDblClick) { pressed_=true; return true; }
        if (compact()) popup(*e,mouse->globalPosition().toPoint());
        else { pressed_=true; controls_.toggle(*e,x/cell); }
        return true;
    }
};
} // namespace Arc::Editor
