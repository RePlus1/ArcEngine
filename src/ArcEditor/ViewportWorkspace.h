#pragma once

#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QSplitter>
#include <QStackedLayout>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>

namespace Arc::Editor
{
class ViewportWorkspace final : public QWidget
{
public:
    enum class SplitMode
    {
        Tabs,
        SplitRight,
        SplitDown,
    };

    ViewportWorkspace(
        QTabWidget* workspaceTabs,
        QWidget* sceneViewport,
        QWidget* gameViewport,
        QWidget* parent = nullptr)
        : QWidget(parent)
        , workspaceTabs_(workspaceTabs)
        , sceneViewport_(sceneViewport)
        , gameViewport_(gameViewport)
    {
        setObjectName("ArcViewportWorkspace");

        stack_ = new QStackedLayout(this);
        stack_->setContentsMargins(0, 0, 0, 0);

        // Configure standard tab widget (preserves WorkspaceTabs + "Scene"/"Game" contract)
        workspaceTabs_->setParent(this);
        workspaceTabs_->setObjectName("WorkspaceTabs");
        workspaceTabs_->setDocumentMode(true);
        workspaceTabs_->setMovable(false);
        workspaceTabs_->setTabsClosable(false);
        workspaceTabs_->addTab(
            sceneViewport_,
            Icons::icon(Icons::Id::SceneView, 14),
            I18n::translate("Scene"));
        workspaceTabs_->addTab(
            gameViewport_,
            Icons::icon(Icons::Id::GameView, 14),
            I18n::translate("Game"));

        // Corner split controls + 3D spatial view preset bar on tab bar
        auto* cornerBar = new QWidget(workspaceTabs_);
        auto* cornerLayout = new QHBoxLayout(cornerBar);
        cornerLayout->setContentsMargins(4, 0, 6, 0);
        cornerLayout->setSpacing(4);

        spatialPresetBar_ = new QWidget(cornerBar);
        spatialPresetBar_->setObjectName("ViewportPresetGroup");
        spatialPresetBar_->setAttribute(Qt::WA_StyledBackground, true);
        spatialPresetBar_->setFixedHeight(24);
        auto* presetLayout = new QHBoxLayout(spatialPresetBar_);
        presetLayout->setContentsMargins(1, 1, 1, 1);
        presetLayout->setSpacing(0);

        auto makePresetButton = [&](const QString& label, const char* objName, const QString& tip, int presetIdx) {
            auto* btn = new QToolButton(spatialPresetBar_);
            btn->setObjectName(objName);
            btn->setProperty("segmentedItem", true);
            btn->setText(label);
            btn->setAutoRaise(false);
            btn->setCheckable(true);
            btn->setFixedHeight(22);
            btn->setToolTip(tip);
            connect(btn, &QToolButton::clicked, this, [this, presetIdx]() {
                setSpatialPresetIndex(presetIdx);
                if (spatialPresetHandler_)
                    spatialPresetHandler_(presetIdx);
            });
            presetLayout->addWidget(btn);
            return btn;
        };

        presetButtons_[0] = makePresetButton(
            I18n::translate("Persp"), "ViewportPresetPersp", I18n::translate("Perspective View (Numpad 5)"), 0);
        presetButtons_[1] = makePresetButton(
            I18n::translate("Front"), "ViewportPresetFront", I18n::translate("Front Orthographic View (Numpad 1)"), 1);
        presetButtons_[2] = makePresetButton(
            I18n::translate("Right"), "ViewportPresetRight", I18n::translate("Right Orthographic View (Numpad 3)"), 2);
        presetButtons_[3] = makePresetButton(
            I18n::translate("Top"), "ViewportPresetTop", I18n::translate("Top Orthographic View (Numpad 7)"), 3);
        presetButtons_[0]->setChecked(true);
        spatialPresetBar_->setVisible(false);
        cornerLayout->addWidget(spatialPresetBar_, 0, Qt::AlignVCenter);

        presetDivider_ = new QFrame(cornerBar);
        presetDivider_->setObjectName("ViewportCornerDivider");
        presetDivider_->setFixedSize(1, 14);
        presetDivider_->setVisible(false);
        cornerLayout->addWidget(presetDivider_, 0, Qt::AlignVCenter);

        auto makeSplitButton = [](QWidget* p, Icons::Id iconId, const QString& tip) {
            auto* btn = new QToolButton(p);
            btn->setIcon(Icons::icon(iconId, 16, Theme::color(Theme::Colors::textPrimary)));
            btn->setIconSize(QSize(16, 16));
            btn->setFixedSize(26, 24);
            btn->setAutoRaise(true);
            btn->setToolTip(tip);
            return btn;
        };

        auto onToolClick = [this](QToolButton* b, SplitMode target) {
            connect(b, &QToolButton::clicked, this, [this, target]() { setSplitMode(target); });
        };

        helperButton_ = makeSplitButton(cornerBar,Icons::Id::Filter,I18n::translate("Scene Helpers"));
        helperButton_->setObjectName("SceneHelpersButton");
        helperButton_->hide();
        cornerLayout->addWidget(helperButton_,0,Qt::AlignVCenter);
        auto* splitRightBtn = makeSplitButton(
            cornerBar, Icons::Id::SplitRight, I18n::translate("Split Scene & Game Side by Side"));
        auto* splitDownBtn = makeSplitButton(
            cornerBar, Icons::Id::SplitDown, I18n::translate("Split Scene & Game Top and Bottom"));
        cornerLayout->addWidget(splitRightBtn, 0, Qt::AlignVCenter);
        cornerLayout->addWidget(splitDownBtn, 0, Qt::AlignVCenter);
        workspaceTabs_->setCornerWidget(cornerBar, Qt::TopRightCorner);

        onToolClick(splitRightBtn, SplitMode::SplitRight);
        onToolClick(splitDownBtn, SplitMode::SplitDown);

        // Build split-view container
        splitContainer_ = new QWidget(this);
        auto* splitRoot = new QVBoxLayout(splitContainer_);
        splitRoot->setContentsMargins(0, 0, 0, 0);
        splitRoot->setSpacing(0);

        splitter_ = new QSplitter(Qt::Horizontal, splitContainer_);
        splitter_->setChildrenCollapsible(false);
        splitter_->setHandleWidth(3);

        auto makeSlot = [&](const QString& title, Icons::Id iconId, bool withControls,
                            QWidget*& headerOut, QVBoxLayout*& bodyOut) -> QWidget* {
            auto* slot = new QWidget(splitter_);
            auto* slotLayout = new QVBoxLayout(slot);
            slotLayout->setContentsMargins(0, 0, 0, 0);
            slotLayout->setSpacing(0);

            headerOut = new QWidget(slot);
            headerOut->setObjectName("ArcViewportSplitHeader");
            headerOut->setAttribute(Qt::WA_StyledBackground, true);
            headerOut->setFixedHeight(26);
            headerOut->setProperty("activeViewport", false);

            auto* hLayout = new QHBoxLayout(headerOut);
            hLayout->setContentsMargins(8, 0, 4, 0);
            hLayout->setSpacing(6);

            auto* iconLabel = new QLabel(headerOut);
            iconLabel->setFixedSize(14, 14);
            iconLabel->setPixmap(Icons::pixmap(iconId, 14, Theme::color(Theme::Colors::textSecondary)));
            hLayout->addWidget(iconLabel);

            auto* titleLabel = new QLabel(title, headerOut);
            hLayout->addWidget(titleLabel, 1);

            if (!withControls)
            {
                splitHelperButton_ = makeSplitButton(headerOut,Icons::Id::Filter,I18n::translate("Scene Helpers"));
                splitHelperButton_->setObjectName("SceneSplitHelpersButton");
                splitHelperButton_->hide();
                hLayout->addWidget(splitHelperButton_);
                headerOut->installEventFilter(this);
            }
            if (withControls)
            {
                auto* rightBtn = makeSplitButton(
                    headerOut, Icons::Id::SplitRight, I18n::translate("Split Side by Side"));
                auto* downBtn = makeSplitButton(
                    headerOut, Icons::Id::SplitDown, I18n::translate("Split Top and Bottom"));
                auto* mergeBtn = makeSplitButton(
                    headerOut, Icons::Id::MergeTabs, I18n::translate("Merge Back to Tabs"));
                hLayout->addWidget(rightBtn);
                hLayout->addWidget(downBtn);
                hLayout->addWidget(mergeBtn);

                onToolClick(rightBtn, SplitMode::SplitRight);
                onToolClick(downBtn, SplitMode::SplitDown);
                onToolClick(mergeBtn, SplitMode::Tabs);
            }

            slotLayout->addWidget(headerOut);

            auto* body = new QWidget(slot);
            bodyOut = new QVBoxLayout(body);
            bodyOut->setContentsMargins(0, 0, 0, 0);
            bodyOut->setSpacing(0);
            slotLayout->addWidget(body, 1);
            return slot;
        };

        splitter_->addWidget(makeSlot(
            I18n::translate("Scene"), Icons::Id::SceneView, false, sceneHeader_, sceneSlotLayout_));
        splitter_->addWidget(makeSlot(
            I18n::translate("Game"), Icons::Id::GameView, true, gameHeader_, gameSlotLayout_));
        splitRoot->addWidget(splitter_, 1);

        stack_->addWidget(workspaceTabs_);
        stack_->addWidget(splitContainer_);
        stack_->setCurrentWidget(workspaceTabs_);
    }

    void setModeChangedHandler(std::function<void(SplitMode)> handler)
    {
        modeChangedHandler_ = std::move(handler);
    }

    void setSpatialPresetHandler(std::function<void(int)> handler)
    {
        spatialPresetHandler_ = std::move(handler);
    }

    void setDocumentTabClosedHandler(std::function<void(QWidget*)> handler)
    {
        documentTabClosedHandler_ = std::move(handler);
    }

    int openDocumentTab(QWidget* widget, const QIcon& icon, const QString& title)
    {
        if (widget == nullptr || workspaceTabs_ == nullptr)
            return -1;
        if (mode_ != SplitMode::Tabs)
            setSplitMode(SplitMode::Tabs);
        if (const int existing = workspaceTabs_->indexOf(widget); existing >= 0)
        {
            workspaceTabs_->setTabIcon(existing, icon);
            workspaceTabs_->setTabText(existing, title);
            workspaceTabs_->setCurrentIndex(existing);
            return existing;
        }
        const int idx = workspaceTabs_->addTab(widget, icon, title);
        if (idx >= 2 && workspaceTabs_->tabBar() != nullptr)
        {
            auto* closeBtn = new QToolButton(workspaceTabs_->tabBar());
            closeBtn->setObjectName("DocumentTabCloseButton");
            closeBtn->setIcon(Icons::icon(Icons::Id::Close, 10, Theme::color(Theme::Colors::textSecondary)));
            closeBtn->setIconSize(QSize(10, 10));
            closeBtn->setFixedSize(16, 16);
            closeBtn->setAutoRaise(true);
            closeBtn->setToolTip(I18n::translate("Close Tab"));
            connect(closeBtn, &QToolButton::clicked, this, [this, widget]() {
                closeDocumentTab(widget);
            });
            workspaceTabs_->tabBar()->setTabButton(idx, QTabBar::RightSide, closeBtn);
        }
        workspaceTabs_->setCurrentIndex(idx);
        return idx;
    }

    std::function<bool(QWidget*)> canCloseDocument;
    bool closeDocumentTab(QWidget* widget, bool alreadyConfirmed=false)
    {
        if (widget == nullptr || workspaceTabs_ == nullptr
            || widget == sceneViewport_ || widget == gameViewport_)
        {
            return false;
        }
        if(!alreadyConfirmed && canCloseDocument && !canCloseDocument(widget))return false;
        const int idx = workspaceTabs_->indexOf(widget);
        if (idx >= 0)
            workspaceTabs_->removeTab(idx);
        if (documentTabClosedHandler_)
            documentTabClosedHandler_(widget);
        widget->deleteLater();
        if (workspaceTabs_->currentIndex() < 0 && workspaceTabs_->count() > 0)
            workspaceTabs_->setCurrentIndex(0);
        return true;
    }

    void closeAllDocumentTabs(bool alreadyConfirmed=false)
    {
        if (workspaceTabs_ == nullptr)
            return;
        while (workspaceTabs_->count() > (mode_==SplitMode::Tabs?2:0))
        {
            QWidget* w = workspaceTabs_->widget(workspaceTabs_->count() - 1);
            if (w == nullptr || w == sceneViewport_ || w == gameViewport_)
                break;
            if(!closeDocumentTab(w,alreadyConfirmed))break;

        }
        if (workspaceTabs_->currentIndex() < 0 && workspaceTabs_->count() > 0)
            workspaceTabs_->setCurrentIndex(0);
    }

    void setSceneHelpersMenu(QMenu* menu)
    {
        for (auto* b : {helperButton_,splitHelperButton_})
        {
            b->setPopupMode(QToolButton::InstantPopup);
            b->setMenu(menu);
        }
        connect(workspaceTabs_,&QTabWidget::currentChanged,this,[this]{ updateHelperButtons(); });
        updateHelperButtons();
    }

    void setSpatialPresetVisible(const bool visible)
    {
        if (spatialPresetBar_ != nullptr)
            spatialPresetBar_->setVisible(visible);
        if (presetDivider_ != nullptr)
            presetDivider_->setVisible(visible);
        updateHelperButtons();
    }

    void setSpatialPresetIndex(const int presetIndex)
    {
        for (int i = 0; i < 4; ++i)
        {
            if (presetButtons_[i] != nullptr)
                presetButtons_[i]->setChecked(i == presetIndex);
        }
    }

    void setSplitMode(const SplitMode mode)
    {
        if (mode_ == mode)
            return;

        if (mode == SplitMode::Tabs)
        {
            sceneSlotLayout_->removeWidget(sceneViewport_);
            gameSlotLayout_->removeWidget(gameViewport_);
            workspaceTabs_->insertTab(
                0, sceneViewport_, Icons::icon(Icons::Id::SceneView, 14), I18n::translate("Scene"));
            workspaceTabs_->insertTab(
                1, gameViewport_, Icons::icon(Icons::Id::GameView, 14), I18n::translate("Game"));
            workspaceTabs_->setCurrentWidget(sceneViewport_);
            stack_->setCurrentWidget(workspaceTabs_);
        }
        else
        {
            if (mode_ == SplitMode::Tabs)
            {
                const int gameIdx = workspaceTabs_->indexOf(gameViewport_);
                if (gameIdx >= 0)
                    workspaceTabs_->removeTab(gameIdx);
                const int sceneIdx = workspaceTabs_->indexOf(sceneViewport_);
                if (sceneIdx >= 0)
                    workspaceTabs_->removeTab(sceneIdx);

                sceneSlotLayout_->addWidget(sceneViewport_);
                gameSlotLayout_->addWidget(gameViewport_);
            }
            splitter_->setOrientation(mode == SplitMode::SplitRight ? Qt::Horizontal : Qt::Vertical);
            stack_->setCurrentWidget(splitContainer_);
            sceneViewport_->show();
            gameViewport_->show();
            const int total = mode == SplitMode::SplitRight ? std::max(width(), 200) : std::max(height(), 200);
            splitter_->setSizes({total / 2, total - total / 2});
        }

        mode_ = mode;
        updateHelperButtons();
        if (modeChangedHandler_)
            modeChangedHandler_(mode_);
    }

    void focusScene()
    {
        if (mode_ == SplitMode::Tabs)
            workspaceTabs_->setCurrentWidget(sceneViewport_);
        sceneViewport_->setFocus(Qt::OtherFocusReason);
    }

    void focusGame()
    {
        if (mode_ == SplitMode::Tabs)
            workspaceTabs_->setCurrentWidget(gameViewport_);
        gameViewport_->setFocus(Qt::OtherFocusReason);
    }

    void setViewportFocusIndicators(const bool sceneFocused, const bool gameFocused)
    {
        auto updateHeader = [](QWidget* header, const bool active) {
            if (header == nullptr || header->property("activeViewport").toBool() == active)
                return;
            header->setProperty("activeViewport", active);
            header->style()->unpolish(header);
            header->style()->polish(header);
        };
        updateHeader(sceneHeader_, sceneFocused);
        updateHeader(gameHeader_, gameFocused);
    }

    [[nodiscard]] SplitMode splitMode() const { return mode_; }
    [[nodiscard]] bool isSplit() const { return mode_ != SplitMode::Tabs; }

    [[nodiscard]] QString activeWorkspaceLabel() const
    {
        if (mode_ == SplitMode::SplitRight)
            return I18n::translate("Scene | Game");
        if (mode_ == SplitMode::SplitDown)
            return I18n::translate("Scene / Game");
        if (workspaceTabs_->currentIndex() >= 0)
            return workspaceTabs_->tabText(workspaceTabs_->currentIndex());
        return I18n::translate("Scene");
    }

private:
    void updateHelperButtons()
    {
        if (!helperButton_ || !helperButton_->menu()) return;
        const auto* bar=workspaceTabs_->tabBar();
        const int controls=90+(spatialPresetBar_->isHidden()?0:spatialPresetBar_->sizeHint().width()+12);
        helperButton_->setVisible(mode_==SplitMode::Tabs && workspaceTabs_->currentWidget()==sceneViewport_
                                  && width()>=bar->sizeHint().width()+controls);
        splitHelperButton_->setVisible(mode_!=SplitMode::Tabs && sceneHeader_->width()>=125);
    }
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        updateHelperButtons();
    }
    bool eventFilter(QObject* obj,QEvent* event) override
    {
        if (obj==sceneHeader_ && event->type()==QEvent::Resize) updateHelperButtons();
        return QWidget::eventFilter(obj,event);
    }
    QToolButton* helperButton_ = nullptr;
    QToolButton* splitHelperButton_ = nullptr;
    QTabWidget* workspaceTabs_ = nullptr;
    QWidget* sceneViewport_ = nullptr;
    QWidget* gameViewport_ = nullptr;
    QStackedLayout* stack_ = nullptr;
    QWidget* splitContainer_ = nullptr;
    QSplitter* splitter_ = nullptr;
    QWidget* sceneHeader_ = nullptr;
    QWidget* gameHeader_ = nullptr;
    QVBoxLayout* sceneSlotLayout_ = nullptr;
    QVBoxLayout* gameSlotLayout_ = nullptr;
    SplitMode mode_ = SplitMode::Tabs;
    std::function<void(SplitMode)> modeChangedHandler_;
    QWidget* spatialPresetBar_ = nullptr;
    QFrame* presetDivider_ = nullptr;
    QToolButton* presetButtons_[4] = {nullptr, nullptr, nullptr, nullptr};
    std::function<void(int)> spatialPresetHandler_;
    std::function<void(QWidget*)> documentTabClosedHandler_;
};
} // namespace Arc::Editor
