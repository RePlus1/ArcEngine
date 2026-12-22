#pragma once

#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"

#include <QAbstractButton>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMenuBar>
#include <QMouseEvent>
#include <QToolBar>
#include <QToolButton>
#include <QWidget>
#include <QWindow>

#include <functional>

namespace Arc::Editor
{
class CustomTitleBar final : public QWidget
{
public:
    explicit CustomTitleBar(
        QMainWindow* ownerWindow,
        QMenuBar* embeddedMenuBar,
        QToolBar* playbackToolBar,
        QWidget* parent = nullptr)
        : QWidget(parent ? parent : ownerWindow)
        , ownerWindow_(ownerWindow)
    {
        setObjectName("ArcCustomTitleBar");
        setAttribute(Qt::WA_StyledBackground, true);
        setFixedHeight(Theme::Metrics::titleBarHeightPx);

        auto* root = new QHBoxLayout(this);
        root->setContentsMargins(8, 0, 0, 0);
        root->setSpacing(6);

        // Left: Arc brand mark + embedded menu bar
        brandLabel_ = new QLabel(this);
        brandLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
        brandLabel_->setFixedSize(20, 20);
        brandLabel_->setPixmap(Icons::arcIconMarkPixmap(18));
        brandLabel_->setAlignment(Qt::AlignCenter);
        root->addWidget(brandLabel_);

        if (embeddedMenuBar != nullptr)
        {
            embeddedMenuBar->setParent(this);
            embeddedMenuBar->setNativeMenuBar(false);
            embeddedMenuBar->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
            root->addWidget(embeddedMenuBar);
        }

        root->addStretch(1);

        // Center: Project / Scene title pill + playback controls
        titlePill_ = new QLabel(QStringLiteral("ArcEditor"), this);
        titlePill_->setAttribute(Qt::WA_TransparentForMouseEvents);
        titlePill_->setProperty("titlePill", true);
        titlePill_->setMaximumWidth(300);
        titlePill_->setAlignment(Qt::AlignCenter);
        root->addWidget(titlePill_);

        if (playbackToolBar != nullptr)
        {
            root->addSpacing(8);
            playbackToolBar->setParent(this);
            playbackToolBar->setMovable(false);
            playbackToolBar->setFloatable(false);
            playbackToolBar->setIconSize(QSize(14, 14));
            playbackToolBar->setToolButtonStyle(Qt::ToolButtonIconOnly);
            root->addWidget(playbackToolBar);
        }

        root->addStretch(1);

        // Right: Pure 3-region layout toggles (Left / Bottom / Right) + Windows system buttons
        auto makeLayoutToggle = [this](Icons::Id iconId, const QString& tooltip, const QColor& color) {
            auto* button = new QToolButton(this);
            button->setIcon(Icons::icon(iconId, 15, color, Theme::color(Theme::Colors::textBright)));
            button->setIconSize(QSize(15, 15));
            button->setFixedSize(26, 24);
            button->setCheckable(true);
            button->setAutoRaise(true);
            button->setToolTip(tooltip);
            return button;
        };

        leftSidebarToggle_ = makeLayoutToggle(
            Icons::Id::ToggleLeftSidebar,
            I18n::translate("Toggle Hierarchy Sidebar"),
            Theme::color(Theme::Colors::textSecondary));
        bottomPanelToggle_ = makeLayoutToggle(
            Icons::Id::ToggleBottomPanel,
            I18n::translate("Toggle Bottom Panel"),
            Theme::color(Theme::Colors::textSecondary));
        rightSidebarToggle_ = makeLayoutToggle(
            Icons::Id::ToggleRightSidebar,
            I18n::translate("Toggle Inspector Sidebar"),
            Theme::color(Theme::Colors::textSecondary));

        root->addWidget(leftSidebarToggle_);
        root->addWidget(bottomPanelToggle_);
        root->addWidget(rightSidebarToggle_);

        auto* divider = new QFrame(this);
        divider->setFrameShape(QFrame::VLine);
        divider->setFixedHeight(16);
        root->addWidget(divider);

        auto makeWinButton = [this](Icons::Id iconId, const QString& tooltip, bool isClose) {
            auto* button = new QToolButton(this);
            button->setIcon(Icons::icon(iconId, 12, Theme::color(Theme::Colors::textPrimary), Theme::color(Theme::Colors::textOnAccent)));
            button->setIconSize(QSize(12, 12));
            button->setFixedSize(40, Theme::Metrics::titleBarHeightPx - 1);
            button->setAutoRaise(true);
            button->setToolTip(tooltip);
            button->setProperty(isClose ? "winClose" : "winControl", true);
            return button;
        };

        minimizeButton_ = makeWinButton(Icons::Id::WinMinimize, I18n::translate("Minimize"), false);
        maximizeButton_ = makeWinButton(Icons::Id::WinMaximize, I18n::translate("Maximize"), false);
        closeButton_ = makeWinButton(Icons::Id::WinClose, I18n::translate("Close"), true);

        root->addWidget(minimizeButton_);
        root->addWidget(maximizeButton_);
        root->addWidget(closeButton_);

        auto onWinBtn = [this](QToolButton* b, std::function<void()> fn) {
            connect(b, &QToolButton::clicked, this, [f = std::move(fn)]() { f(); });
        };
        onWinBtn(minimizeButton_, [this]() {
            if (ownerWindow_ != nullptr) ownerWindow_->showMinimized();
        });
        onWinBtn(maximizeButton_, [this]() {
            if (ownerWindow_ == nullptr) return;
            if (ownerWindow_->isMaximized()) ownerWindow_->showNormal();
            else ownerWindow_->showMaximized();
        });
        onWinBtn(closeButton_, [this]() {
            if (ownerWindow_ != nullptr) ownerWindow_->close();
        });
    }

    void setDocumentTitle(const QString& title)
    {
        if (titlePill_ != nullptr)
        {
            titlePill_->setToolTip(title);
            titlePill_->setText(QFontMetrics(titlePill_->font()).elidedText(title, Qt::ElideMiddle, 276));
        }
    }

    void updateWindowState(const bool maximized)
    {
        if (maximizeButton_ == nullptr)
            return;
        maximizeButton_->setIcon(Icons::icon(
            maximized ? Icons::Id::WinRestore : Icons::Id::WinMaximize,
            12,
            Theme::color(Theme::Colors::textPrimary),
            Theme::color(Theme::Colors::textOnAccent)));
        maximizeButton_->setToolTip(I18n::translate(maximized ? "Restore" : "Maximize"));
    }

    [[nodiscard]] bool isDraggableLocalPos(const QPoint& local) const
    {
        if (!isVisible() || !rect().contains(local))
            return false;
        QWidget* child = childAt(local);
        while (child != nullptr && child != this)
        {
            if (qobject_cast<QAbstractButton*>(child) != nullptr
                || qobject_cast<QToolBar*>(child) != nullptr)
            {
                return false;
            }
            if (auto* mb = qobject_cast<QMenuBar*>(child))
            {
                if (mb->actionAt(mb->mapFrom(this, local)) != nullptr)
                    return false;
            }
            child = child->parentWidget();
        }
        return true;
    }

    [[nodiscard]] bool isDraggableGlobalPos(const QPoint& globalPos) const
    {
        return isDraggableLocalPos(mapFromGlobal(globalPos));
    }

    [[nodiscard]] QToolButton* leftSidebarToggle() const { return leftSidebarToggle_; }
    [[nodiscard]] QToolButton* bottomPanelToggle() const { return bottomPanelToggle_; }
    [[nodiscard]] QToolButton* rightSidebarToggle() const { return rightSidebarToggle_; }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event != nullptr
            && event->button() == Qt::LeftButton
            && isDraggableLocalPos(event->position().toPoint()))
        {
            if (ownerWindow_ != nullptr
                && ownerWindow_->windowHandle() != nullptr
                && ownerWindow_->windowHandle()->startSystemMove())
            {
                event->accept();
                return;
            }
        }
        QWidget::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (event != nullptr
            && event->button() == Qt::LeftButton
            && isDraggableLocalPos(event->position().toPoint())
            && ownerWindow_ != nullptr)
        {
            if (ownerWindow_->isMaximized())
                ownerWindow_->showNormal();
            else
                ownerWindow_->showMaximized();
            event->accept();
            return;
        }
        QWidget::mouseDoubleClickEvent(event);
    }

private:
    QMainWindow* ownerWindow_ = nullptr;
    QLabel* brandLabel_ = nullptr;
    QLabel* titlePill_ = nullptr;
    QToolButton* leftSidebarToggle_ = nullptr;
    QToolButton* bottomPanelToggle_ = nullptr;
    QToolButton* rightSidebarToggle_ = nullptr;
    QToolButton* minimizeButton_ = nullptr;
    QToolButton* maximizeButton_ = nullptr;
    QToolButton* closeButton_ = nullptr;
};
} // namespace Arc::Editor
