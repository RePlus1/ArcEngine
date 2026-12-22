#include "DockTitleBar.h"
#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QRubberBand>
#include <QSizeGrip>
#include <QStyle>
#include <QTabBar>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
QString stripMnemonic(QString text)
{
    text.remove(QLatin1Char('&'));
    return text.trimmed();
}
}

DockTitleBar::DockTitleBar(
    QDockWidget* dock,
    QMainWindow* mainWindow,
    const std::optional<Arc::Editor::Icons::Id> iconId,
    const QColor iconColor)
    : QWidget(dock)
    , dock_(dock)
    , mainWindow_(mainWindow)
{
    using namespace Arc::Editor;

    setObjectName("SceneDockTitleBar");
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(Theme::Metrics::dockTitleHeightPx);
    setCursor(Qt::ArrowCursor);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(8, 0, 4, 0);
    layout->setSpacing(6);

    if (iconId.has_value())
    {
        iconLabel_ = new QLabel(this);
        iconLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
        iconLabel_->setFixedSize(14, 14);
        iconLabel_->setPixmap(Icons::pixmap(*iconId, 14, iconColor));
        layout->addWidget(iconLabel_);
    }

    titleLabel_ = new QLabel(dock_->windowTitle(), this);
    titleLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    titleLabel_->setProperty("dockTitle", true);
    layout->addWidget(titleLabel_, 1);

    floatButton_ = new QToolButton(this);
    floatButton_->setProperty("dockAction", true);
    floatButton_->setIcon(Icons::icon(Icons::Id::DockFloat, 14, Theme::color(Theme::Colors::textSecondary)));
    floatButton_->setIconSize(QSize(14, 14));
    floatButton_->setFixedSize(22, 22);
    floatButton_->setToolTip(I18n::translate("Float or restore %1").arg(dock_->windowTitle()));
    floatButton_->setAutoRaise(true);
    layout->addWidget(floatButton_);

    closeButton_ = new QToolButton(this);
    closeButton_->setProperty("dockAction", true);
    closeButton_->setProperty("dockClose", true);
    closeButton_->setIcon(Icons::icon(Icons::Id::DockClose, 14, Theme::color(Theme::Colors::textSecondary), Theme::color(Theme::Colors::textOnAccent)));
    closeButton_->setIconSize(QSize(14, 14));
    closeButton_->setFixedSize(22, 22);
    closeButton_->setToolTip(I18n::translate("Close %1").arg(dock_->windowTitle()));
    closeButton_->setAutoRaise(true);
    layout->addWidget(closeButton_);

    connect(floatButton_, &QToolButton::clicked, this, [this]() { toggleFloating(); });
    connect(closeButton_, &QToolButton::clicked, this, [this]() {
        if (dock_ != nullptr)
            dock_->hide();
    });
    connect(dock_, &QDockWidget::windowTitleChanged, this, [this](const QString&) {
        updateFloatingUi(dock_->isFloating());
    });

    dockPreview_ = new QRubberBand(QRubberBand::Rectangle, mainWindow_);
    dockPreview_->setObjectName("SceneDockPreview");
    dockPreview_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    dockPreview_->setStyleSheet(QStringLiteral(
        "QRubberBand { background: %1; border: 1px solid %2; }")
        .arg(QLatin1String(Theme::Colors::dockPreviewBg),
             QLatin1String(Theme::Colors::dockPreviewBorder)));

    resizeGrip_ = new QSizeGrip(dock_);
    resizeGrip_->setObjectName("SceneFloatingResizeGrip");
    resizeGrip_->setAttribute(Qt::WA_NativeWindow);
    resizeGrip_->setFixedSize(18, 18);
    resizeGrip_->setToolTip(I18n::translate("Drag to resize %1").arg(dock_->windowTitle()));
    resizeGrip_->setStyleSheet(QStringLiteral(
        "QSizeGrip { background: %1; border: 1px solid %2; border-radius: 2px; }"
        "QSizeGrip:hover { background: %3; }")
        .arg(QLatin1String(Theme::Colors::accentPrimary),
             QLatin1String(Theme::Colors::textBright),
             QLatin1String(Theme::Colors::accentPrimaryHover)));

    dock_->installEventFilter(this);
    connect(dock_, &QDockWidget::topLevelChanged,
        this, &DockTitleBar::updateFloatingUi);
    updateFloatingUi(dock_->isFloating());
}

bool DockTitleBar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == dock_
        && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
    {
        positionResizeGrip();
    }
    return QWidget::eventFilter(watched, event);
}

void DockTitleBar::recordDockedContext()
{
    if (dock_->isFloating())
        return;

    const Qt::DockWidgetArea area = mainWindow_->dockWidgetArea(dock_);
    if (area != Qt::NoDockWidgetArea)
        previousArea_ = area;

    previousTabPeer_.clear();
    const QList<QDockWidget*> peers = mainWindow_->tabifiedDockWidgets(dock_);
    for (QDockWidget* peer : peers)
    {
        if (peer != nullptr && peer != dock_ && !peer->isFloating() && peer->isVisible())
        {
            previousTabPeer_ = peer;
            return;
        }
    }
    for (QDockWidget* peer : peers)
    {
        if (peer != nullptr && peer != dock_ && !peer->isFloating())
        {
            previousTabPeer_ = peer;
            return;
        }
    }
}

void DockTitleBar::startFloatingDragAt(const QPoint globalPosition)
{
    if (!dock_->isFloating())
    {
        recordDockedContext();
        const int targetW = std::clamp(dock_->width(), 320, 640);
        const int targetH = std::clamp(dock_->height(), 220, 460);
        dock_->setFloating(true);
        dock_->resize(targetW, targetH);
    }
    dock_->show();
    dock_->raise();
    moveFloatingToCursor(globalPosition);
    updateDockPreview(globalPosition);
}

void DockTitleBar::moveFloatingToCursor(const QPoint globalPosition)
{
    const QPoint frameDelta = dock_->geometry().topLeft() - dock_->frameGeometry().topLeft();
    const int frameX = std::clamp(frameDelta.x(), 0, 8);
    const int frameY = std::clamp(frameDelta.y(), 0, 8);
    const int effectiveW = std::max(1, dock_->width());
    const int anchorX = qRound(grabRatioX_ * effectiveW);
    const int anchorY = std::clamp(grabLocalY_, 2, std::max(2, height() - 2));
    dock_->move(
        globalPosition.x() - anchorX - frameX,
        globalPosition.y() - anchorY - frameY);
}

void DockTitleBar::setLocked(const bool locked)
{
    locked_ = locked;
    if (floatButton_ != nullptr)
        floatButton_->setVisible(!locked_ && !collapsed_);
    refreshCollapsedState();
}

void DockTitleBar::beginExternalDrag(const QPoint globalPosition)
{
    if (locked_)
        return;
    pressGlobalPos_ = globalPosition;
    grabRatioX_ = 0.35;
    grabLocalY_ = std::clamp(height() / 2, 2, std::max(2, height() - 2));
    dragging_ = true;
    dragStarted_ = true;
    externalDragging_ = true;
    startFloatingDragAt(globalPosition);
}

void DockTitleBar::updateExternalDrag(const QPoint globalPosition)
{
    if (!externalDragging_)
        return;
    moveFloatingToCursor(globalPosition);
    updateDockPreview(globalPosition);
}

void DockTitleBar::finishExternalDrag(const QPoint globalPosition)
{
    if (!externalDragging_)
        return;
    externalDragging_ = false;
    dragging_ = false;
    dragStarted_ = false;
    dockPreview_->hide();
    dockAtCursor(globalPosition);
}

void DockTitleBar::mousePressEvent(QMouseEvent* event)
{
    if (locked_)
    {
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton)
    {
        QWidget::mousePressEvent(event);
        return;
    }

    pressGlobalPos_ = QCursor::pos();
    grabRatioX_ = std::clamp(
        event->position().x() / std::max(1.0, static_cast<double>(width())),
        0.15,
        0.85);
    grabLocalY_ = std::clamp(
        static_cast<int>(std::round(event->position().y())),
        2,
        std::max(2, height() - 2));
    dragging_ = true;
    dragStarted_ = false;
    event->accept();
}

void DockTitleBar::mouseMoveEvent(QMouseEvent* event)
{
    if (locked_)
    {
        event->accept();
        return;
    }
    if (!dragging_ || !(event->buttons() & Qt::LeftButton))
    {
        QWidget::mouseMoveEvent(event);
        return;
    }

    const QPoint globalPosition = QCursor::pos();
    if (!dragStarted_)
    {
        if ((globalPosition - pressGlobalPos_).manhattanLength() < QApplication::startDragDistance())
        {
            event->accept();
            return;
        }
        dragStarted_ = true;
        startFloatingDragAt(globalPosition);
        event->accept();
        return;
    }

    moveFloatingToCursor(globalPosition);
    updateDockPreview(globalPosition);
    event->accept();
}

void DockTitleBar::mouseReleaseEvent(QMouseEvent* event)
{
    if (locked_)
    {
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton || !dragging_)
    {
        QWidget::mouseReleaseEvent(event);
        return;
    }

    const bool wasStarted = dragStarted_;
    dragging_ = false;
    dragStarted_ = false;
    dockPreview_->hide();
    if (wasStarted)
        dockAtCursor(QCursor::pos());
    event->accept();
}

void DockTitleBar::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (locked_)
    {
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton)
    {
        dragging_ = false;
        dragStarted_ = false;
        dockPreview_->hide();
        toggleFloating();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void DockTitleBar::contextMenuEvent(QContextMenuEvent* event)
{
    if (dock_ == nullptr || mainWindow_ == nullptr)
    {
        QWidget::contextMenuEvent(event);
        return;
    }

    QMenu menu(this);
    QAction* floatAct = nullptr;
    if (!locked_)
    {
        floatAct = menu.addAction(
            Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::DockFloat, 13),
            Arc::Editor::I18n::translate(dock_->isFloating() ? "Dock" : "Float"));
    }

    QAction* splitUpAct = nullptr;
    QAction* splitDownAct = nullptr;
    QAction* mergeAct = nullptr;
    if (!locked_ && !dock_->isFloating())
    {
        const Qt::DockWidgetArea area = mainWindow_->dockWidgetArea(dock_);
        if (area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea)
        {
            menu.addSeparator();
            splitUpAct = menu.addAction(Arc::Editor::I18n::translate("Split Up"));
            splitUpAct->setEnabled(canSplitInSidebar());
            splitDownAct = menu.addAction(Arc::Editor::I18n::translate("Split Down"));
            splitDownAct->setEnabled(canSplitInSidebar());
            mergeAct = menu.addAction(Arc::Editor::I18n::translate("Merge Tabs"));
            mergeAct->setEnabled(canMergeInSidebar());
        }
    }

    menu.addSeparator();
    QAction* closeAct = menu.addAction(
        Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::DockClose, 13),
        Arc::Editor::I18n::translate("Close"));

    QAction* chosen = menu.exec(event->globalPos());
    if (chosen == nullptr)
        return;
    if (floatAct != nullptr && chosen == floatAct)
        toggleFloating();
    else if (splitUpAct != nullptr && chosen == splitUpAct)
        splitInSidebar(true);
    else if (splitDownAct != nullptr && chosen == splitDownAct)
        splitInSidebar(false);
    else if (mergeAct != nullptr && chosen == mergeAct)
        mergeIntoSidebarTabs();
    else if (chosen == closeAct)
        dock_->hide();
}

QDockWidget* DockTitleBar::findVisibleDockInArea(const Qt::DockWidgetArea area, QDockWidget* exclude) const
{
    if (mainWindow_ == nullptr)
        return nullptr;
    QDockWidget* fallback = nullptr;
    for (QDockWidget* candidate : mainWindow_->findChildren<QDockWidget*>())
    {
        if (candidate == nullptr || candidate == exclude || candidate->isFloating() || candidate->isHidden())
            continue;
        if (mainWindow_->dockWidgetArea(candidate) != area)
            continue;
        if (candidate->widget() != nullptr && candidate->widget()->isVisible())
            return candidate;
        if (fallback == nullptr)
            fallback = candidate;
    }
    return fallback;
}

bool DockTitleBar::canSplitInSidebar() const
{
    if (dock_ == nullptr || mainWindow_ == nullptr || dock_->isFloating())
        return false;
    const Qt::DockWidgetArea area = mainWindow_->dockWidgetArea(dock_);
    if (area != Qt::LeftDockWidgetArea && area != Qt::RightDockWidgetArea)
        return false;
    for (QDockWidget* peer : mainWindow_->tabifiedDockWidgets(dock_))
    {
        if (peer != nullptr && peer != dock_ && !peer->isFloating() && !peer->isHidden())
            return true;
    }
    return false;
}

bool DockTitleBar::canMergeInSidebar() const
{
    if (dock_ == nullptr || mainWindow_ == nullptr || dock_->isFloating())
        return false;
    const Qt::DockWidgetArea area = mainWindow_->dockWidgetArea(dock_);
    if (area != Qt::LeftDockWidgetArea && area != Qt::RightDockWidgetArea)
        return false;
    const QList<QDockWidget*> peers = mainWindow_->tabifiedDockWidgets(dock_);
    for (QDockWidget* candidate : mainWindow_->findChildren<QDockWidget*>())
    {
        if (candidate == nullptr || candidate == dock_ || candidate->isFloating() || candidate->isHidden())
            continue;
        if (mainWindow_->dockWidgetArea(candidate) != area)
            continue;
        if (!peers.contains(candidate))
            return true;
    }
    return false;
}

void DockTitleBar::splitInSidebar(const bool above)
{
    if (!canSplitInSidebar())
        return;
    QDockWidget* peerTarget = nullptr;
    for (QDockWidget* peer : mainWindow_->tabifiedDockWidgets(dock_))
    {
        if (peer != nullptr && peer != dock_ && !peer->isFloating() && !peer->isHidden())
        {
            peerTarget = peer;
            break;
        }
    }
    if (peerTarget != nullptr)
        applyVerticalSplit(peerTarget, above);
}

void DockTitleBar::mergeIntoSidebarTabs()
{
    if (!canMergeInSidebar())
        return;
    const Qt::DockWidgetArea area = mainWindow_->dockWidgetArea(dock_);
    QList<QDockWidget*> docks;
    for (QDockWidget* candidate : mainWindow_->findChildren<QDockWidget*>())
    {
        if (candidate == nullptr || candidate->isFloating() || candidate->isHidden())
            continue;
        if (mainWindow_->dockWidgetArea(candidate) == area)
            docks.push_back(candidate);
    }
    if (docks.size() < 2)
        return;
    QDockWidget* lead = docks.front();
    mainWindow_->addDockWidget(area, lead);
    lead->show();
    for (qsizetype i = 1; i < docks.size(); ++i)
    {
        mainWindow_->tabifyDockWidget(lead, docks[i]);
        docks[i]->show();
    }
    dock_->show();
    dock_->raise();
    previousTabPeer_ = (lead == dock_ && docks.size() > 1) ? docks[1] : lead;
}

void DockTitleBar::applyVerticalSplit(QDockWidget* targetDock, const bool placeAbove)
{
    if (dock_ == nullptr || mainWindow_ == nullptr || targetDock == nullptr)
        return;
    const Qt::DockWidgetArea area = mainWindow_->dockWidgetArea(targetDock);
    if (area != Qt::LeftDockWidgetArea && area != Qt::RightDockWidgetArea)
        return;

    struct TabGroup
    {
        int y = 0;
        QList<QDockWidget*> members;
        QDockWidget* active = nullptr;
    };

    std::vector<TabGroup> groups;
    QList<QDockWidget*> visited;
    for (QDockWidget* candidate : mainWindow_->findChildren<QDockWidget*>())
    {
        if (candidate == nullptr || candidate == dock_ || candidate->isFloating() || candidate->isHidden())
            continue;
        if (mainWindow_->dockWidgetArea(candidate) != area)
            continue;
        if (visited.contains(candidate))
            continue;

        TabGroup group;
        group.y = candidate->y();
        group.members.push_back(candidate);
        visited.push_back(candidate);
        if (candidate->widget() != nullptr && candidate->widget()->isVisible())
            group.active = candidate;

        for (QDockWidget* peer : mainWindow_->tabifiedDockWidgets(candidate))
        {
            if (peer == nullptr || peer == dock_ || peer == candidate
                || peer->isFloating() || peer->isHidden() || visited.contains(peer))
            {
                continue;
            }
            if (mainWindow_->dockWidgetArea(peer) != area)
                continue;
            group.members.push_back(peer);
            visited.push_back(peer);
            if (group.active == nullptr && peer->widget() != nullptr && peer->widget()->isVisible())
                group.active = peer;
        }
        if (group.active == nullptr)
            group.active = group.members.front();
        groups.push_back(std::move(group));
    }

    std::stable_sort(groups.begin(), groups.end(), [](const TabGroup& a, const TabGroup& b) {
        return a.y < b.y;
    });

    std::size_t insertIndex = groups.size();
    for (std::size_t i = 0; i < groups.size(); ++i)
    {
        if (groups[i].members.contains(targetDock))
        {
            insertIndex = placeAbove ? i : (i + 1);
            break;
        }
    }

    TabGroup newGroup;
    newGroup.members.push_back(dock_);
    newGroup.active = dock_;
    groups.insert(groups.begin() + static_cast<std::ptrdiff_t>(insertIndex), std::move(newGroup));

    previousArea_ = area;
    previousTabPeer_.clear();
    dock_->setFloating(false);

    QList<QDockWidget*> leads;
    for (const TabGroup& group : groups)
    {
        QDockWidget* lead = group.members.front();
        mainWindow_->addDockWidget(area, lead);
        lead->show();
        for (qsizetype i = 1; i < group.members.size(); ++i)
        {
            mainWindow_->tabifyDockWidget(lead, group.members[i]);
            group.members[i]->show();
        }
        if (group.active != nullptr)
            group.active->raise();
        leads.push_back(lead);
    }

    if (leads.size() > 1)
    {
        const int totalHeight = std::max(240, mainWindow_->height() - 120);
        const int eachHeight = std::max(120, totalHeight / static_cast<int>(leads.size()));
        QList<int> sizes(leads.size(), eachHeight);
        mainWindow_->resizeDocks(leads, sizes, Qt::Vertical);
    }

    dock_->show();
    dock_->raise();
}

void DockTitleBar::toggleFloating()
{
    if (locked_)
        return;

    if (dock_->isFloating())
    {
        if (previousTabPeer_ != nullptr
            && previousTabPeer_ != dock_
            && !previousTabPeer_->isFloating()
            && !previousTabPeer_->isHidden())
        {
            const Qt::DockWidgetArea peerArea = mainWindow_->dockWidgetArea(previousTabPeer_);
            if (peerArea != Qt::NoDockWidgetArea)
                previousArea_ = peerArea;
            dock_->setFloating(false);
            mainWindow_->tabifyDockWidget(previousTabPeer_, dock_);
        }
        else
        {
            dock_->setFloating(false);
            if (previousArea_ == Qt::BottomDockWidgetArea)
            {
                if (QDockWidget* existing = findVisibleDockInArea(Qt::BottomDockWidgetArea, dock_))
                    mainWindow_->tabifyDockWidget(existing, dock_);
                else
                    mainWindow_->addDockWidget(previousArea_, dock_);
            }
            else
            {
                mainWindow_->addDockWidget(previousArea_, dock_);
            }
        }
    }
    else
    {
        recordDockedContext();
        const int targetW = std::clamp(dock_->width(), 320, 640);
        const int targetH = std::clamp(dock_->height(), 220, 460);
        dock_->setFloating(true);
        dock_->resize(targetW, targetH);
    }
    dock_->show();
    dock_->raise();
}

DockTitleBar::DropTarget DockTitleBar::resolveDropTarget(const QPoint globalPosition) const
{
    const QRect mainRect(mainWindow_->mapToGlobal(QPoint(0, 0)), mainWindow_->size());
    if (!mainRect.contains(globalPosition))
        return {};

    const QList<QDockWidget*> allDocks = mainWindow_->findChildren<QDockWidget*>();

    auto isEligibleTarget = [this](QDockWidget* candidate) -> bool {
        if (candidate == nullptr || candidate == dock_ || candidate->isFloating() || !candidate->isVisible())
            return false;
        if (candidate->width() <= 16 || candidate->height() <= 16)
            return false;
        const Qt::DockWidgetArea area = mainWindow_->dockWidgetArea(candidate);
        return area != Qt::NoDockWidgetArea && dock_->isAreaAllowed(area);
    };

    // 1. Check direct child dock QTabBars (including full horizontal tab strip above the matched dock) -> always Tabify
    const QList<QTabBar*> directTabBars = mainWindow_->findChildren<QTabBar*>(Qt::FindDirectChildrenOnly);
    for (QTabBar* tabBar : directTabBars)
    {
        if (tabBar == nullptr || !tabBar->isVisible() || tabBar->parentWidget() != mainWindow_)
            continue;

        QDockWidget* matchedDock = nullptr;
        const QString activeTabTitle = tabBar->currentIndex() >= 0
            ? stripMnemonic(tabBar->tabText(tabBar->currentIndex()))
            : QString();

        for (QDockWidget* candidate : allDocks)
        {
            if (!isEligibleTarget(candidate))
                continue;
            const QString dockTitle = stripMnemonic(candidate->windowTitle());
            if (!activeTabTitle.isEmpty() && dockTitle == activeTabTitle)
            {
                matchedDock = candidate;
                break;
            }
            for (int i = 0; i < tabBar->count(); ++i)
            {
                if (stripMnemonic(tabBar->tabText(i)) == dockTitle)
                {
                    matchedDock = candidate;
                    break;
                }
            }
        }

        const QRect tabGlobalRect(tabBar->mapToGlobal(QPoint(0, 0)), tabBar->size());
        QRect stripGlobalRect = tabGlobalRect;
        if (matchedDock != nullptr)
        {
            const QRect dockGlobalRect(matchedDock->mapToGlobal(QPoint(0, 0)), matchedDock->size());
            stripGlobalRect.setLeft(std::min(stripGlobalRect.left(), dockGlobalRect.left()));
            stripGlobalRect.setRight(std::max(stripGlobalRect.right(), dockGlobalRect.right()));
        }

        if (!stripGlobalRect.contains(globalPosition))
            continue;

        if (matchedDock != nullptr)
        {
            const QRect dockRectInMain(
                mainWindow_->mapFromGlobal(matchedDock->mapToGlobal(QPoint(0, 0))),
                matchedDock->size());
            const QRect tabRectInMain(
                mainWindow_->mapFromGlobal(stripGlobalRect.topLeft()),
                stripGlobalRect.size());
            return {
                DropMode::Tabify,
                matchedDock,
                mainWindow_->dockWidgetArea(matchedDock),
                dockRectInMain.united(tabRectInMain)};
        }
    }

    // 2. Check docked visible peer panels (NEVER use visibleRegion().isEmpty() due to preview/floating self-occlusion)
    QDockWidget* hitDock = nullptr;
    for (QDockWidget* candidate : allDocks)
    {
        if (!isEligibleTarget(candidate))
            continue;
        const QRect globalRect(candidate->mapToGlobal(QPoint(0, 0)), candidate->size());
        if (!globalRect.contains(globalPosition))
            continue;

        if (hitDock == nullptr)
        {
            hitDock = candidate;
        }
        else
        {
            const bool candidateActive = candidate->widget() != nullptr && candidate->widget()->isVisible();
            const bool hitActive = hitDock->widget() != nullptr && hitDock->widget()->isVisible();
            if (candidateActive && !hitActive)
                hitDock = candidate;
        }
    }

    if (hitDock != nullptr)
    {
        const QPoint topLeftInMain = mainWindow_->mapFromGlobal(hitDock->mapToGlobal(QPoint(0, 0)));
        const QRect targetRect(topLeftInMain, hitDock->size());
        const QPoint local = hitDock->mapFromGlobal(globalPosition);
        const Qt::DockWidgetArea area = mainWindow_->dockWidgetArea(hitDock);

        // Bottom area never splits: always merge into a single tab group
        if (area == Qt::BottomDockWidgetArea)
        {
            return {DropMode::Tabify, hitDock, area, targetRect};
        }

        // Left / Right sidebars: title bar (0..titleHeight) and center (28%..72%) -> Tabify;
        // top 28% (>= 36px) of content -> SplitTop; bottom 28% (>= 36px) -> SplitBottom.
        const int titleHeight = hitDock->titleBarWidget()
            ? hitDock->titleBarWidget()->height()
            : 0;
        if (local.y() <= titleHeight)
        {
            return {DropMode::Tabify, hitDock, area, targetRect};
        }

        if (area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea)
        {
            const int contentHeight = std::max(1, hitDock->height() - titleHeight);
            const int contentY = local.y() - titleHeight;
            const int splitBand = std::max(36, qRound(contentHeight * 0.28));
            const int halfH = std::max(1, targetRect.height() / 2);

            if (contentHeight >= 72)
            {
                if (contentY < splitBand)
                {
                    return {
                        DropMode::SplitTop,
                        hitDock,
                        area,
                        QRect(targetRect.left(), targetRect.top(), targetRect.width(), halfH)};
                }
                if (contentHeight - contentY < splitBand)
                {
                    return {
                        DropMode::SplitBottom,
                        hitDock,
                        area,
                        QRect(targetRect.left(), targetRect.top() + targetRect.height() - halfH, targetRect.width(), halfH)};
                }
            }
        }

        return {DropMode::Tabify, hitDock, area, targetRect};
    }

    // 3. Outer main-window edge docking (<= 24px)
    const Qt::DockWidgetArea area = dockAreaAt(globalPosition);
    if (area != Qt::NoDockWidgetArea)
    {
        return {DropMode::Edge, nullptr, area, previewGeometry(area)};
    }

    return {};
}

void DockTitleBar::dockAtCursor(const QPoint globalPosition)
{
    const DropTarget drop = resolveDropTarget(globalPosition);
    if (drop.mode == DropMode::None)
        return;

    if (drop.mode == DropMode::Tabify && drop.targetDock != nullptr)
    {
        previousArea_ = drop.edgeArea;
        previousTabPeer_ = drop.targetDock;
        dock_->setFloating(false);
        mainWindow_->tabifyDockWidget(drop.targetDock, dock_);
        dock_->show();
        dock_->raise();
        return;
    }

    if ((drop.mode == DropMode::SplitTop || drop.mode == DropMode::SplitBottom)
        && drop.targetDock != nullptr)
    {
        applyVerticalSplit(drop.targetDock, drop.mode == DropMode::SplitTop);
        return;
    }

    if (drop.mode == DropMode::Edge && drop.edgeArea != Qt::NoDockWidgetArea)
    {
        previousArea_ = drop.edgeArea;
        previousTabPeer_.clear();
        dock_->setFloating(false);
        if (drop.edgeArea == Qt::BottomDockWidgetArea)
        {
            if (QDockWidget* existing = findVisibleDockInArea(Qt::BottomDockWidgetArea, dock_))
            {
                previousTabPeer_ = existing;
                mainWindow_->tabifyDockWidget(existing, dock_);
            }
            else
            {
                mainWindow_->addDockWidget(drop.edgeArea, dock_);
            }
        }
        else
        {
            mainWindow_->addDockWidget(drop.edgeArea, dock_);
        }
        dock_->show();
        dock_->raise();
    }
}

Qt::DockWidgetArea DockTitleBar::dockAreaAt(const QPoint globalPosition) const
{
    const QRect mainRect(mainWindow_->mapToGlobal(QPoint(0, 0)), mainWindow_->size());
    if (!mainRect.contains(globalPosition))
    {
        return Qt::NoDockWidgetArea;
    }

    constexpr int edgeThreshold = 24;
    const int leftDistance = globalPosition.x() - mainRect.left();
    const int rightDistance = mainRect.right() - globalPosition.x();
    const int bottomDistance = mainRect.bottom() - globalPosition.y();

    int nearestDistance = std::numeric_limits<int>::max();
    Qt::DockWidgetArea nearestArea = Qt::NoDockWidgetArea;
    const auto consider = [this, &nearestDistance, &nearestArea](
                              const int distance,
                              const Qt::DockWidgetArea area) {
        if (distance <= edgeThreshold
            && distance < nearestDistance
            && dock_->isAreaAllowed(area))
        {
            nearestDistance = distance;
            nearestArea = area;
        }
    };
    consider(leftDistance, Qt::LeftDockWidgetArea);
    consider(rightDistance, Qt::RightDockWidgetArea);
    consider(bottomDistance, Qt::BottomDockWidgetArea);
    return nearestArea;
}

QRect DockTitleBar::previewGeometry(const Qt::DockWidgetArea area) const
{
    const QRect available = mainWindow_->rect();
    const int previewWidth = std::max(available.width() / 3, 180);
    const int previewHeight = std::max(available.height() / 3, 110);
    switch (area)
    {
    case Qt::LeftDockWidgetArea:
        return {available.left(), available.top(), previewWidth, available.height()};
    case Qt::RightDockWidgetArea:
        return {available.right() - previewWidth + 1, available.top(), previewWidth, available.height()};
    case Qt::BottomDockWidgetArea:
        return {available.left(), available.bottom() - previewHeight + 1, available.width(), previewHeight};
    default:
        return {};
    }
}

void DockTitleBar::updateDockPreview(const QPoint globalPosition)
{
    const DropTarget drop = resolveDropTarget(globalPosition);
    if (drop.mode == DropMode::None || drop.previewRect.isEmpty())
    {
        dockPreview_->hide();
        return;
    }

    dockPreview_->setGeometry(drop.previewRect);
    dockPreview_->show();
    dockPreview_->raise();
}

void DockTitleBar::updateFloatingUi(const bool floating)
{
    resizeGrip_->setVisible(floating);
    titleLabel_->setText(dock_->windowTitle());
    refreshCollapsedState();
    positionResizeGrip();
}

QSize DockTitleBar::sizeHint() const
{
    if (collapsed_)
        return QSize(0, 0);
    return QWidget::sizeHint();
}

QSize DockTitleBar::minimumSizeHint() const
{
    if (collapsed_)
        return QSize(0, 0);
    return QWidget::minimumSizeHint();
}

void DockTitleBar::refreshCollapsedState()
{
    if (dock_ == nullptr || mainWindow_ == nullptr)
        return;

    bool hasTabPeer = false;
    if (!locked_ && !dock_->isFloating())
    {
        const QList<QDockWidget*> peers = mainWindow_->tabifiedDockWidgets(dock_);
        for (QDockWidget* peer : peers)
        {
            if (peer != nullptr && peer != dock_ && !peer->isFloating() && !peer->isHidden())
            {
                hasTabPeer = true;
                break;
            }
        }
    }

    const int desiredHeight = hasTabPeer ? 0 : Arc::Editor::Theme::Metrics::dockTitleHeightPx;
    const bool stateChanged = (collapsed_ != hasTabPeer)
        || (maximumHeight() != desiredHeight)
        || (minimumHeight() != desiredHeight);
    if (!stateChanged)
        return;

    collapsed_ = hasTabPeer;
    if (iconLabel_ != nullptr)
        iconLabel_->setVisible(!collapsed_);
    if (titleLabel_ != nullptr)
        titleLabel_->setVisible(!collapsed_);
    if (floatButton_ != nullptr)
        floatButton_->setVisible(!collapsed_ && !locked_);
    if (closeButton_ != nullptr)
        closeButton_->setVisible(!collapsed_);

    if (QLayout* barLayout = layout())
    {
        if (collapsed_)
            barLayout->setContentsMargins(0, 0, 0, 0);
        else
            barLayout->setContentsMargins(8, 0, 4, 0);
    }

    setFixedHeight(desiredHeight);
    setProperty("collapsed", collapsed_);
    style()->unpolish(this);
    style()->polish(this);
    updateGeometry();

    if (dock_ != nullptr)
    {
        if (QLayout* dockLayout = dock_->layout())
        {
            dockLayout->invalidate();
            dockLayout->activate();
        }
        dock_->updateGeometry();
    }
}

void DockTitleBar::positionResizeGrip()
{
    if (!resizeGrip_->isVisible())
    {
        return;
    }
    resizeGrip_->move(
        dock_->width() - resizeGrip_->width(),
        dock_->height() - resizeGrip_->height());
    resizeGrip_->raise();
}

#include "MainWindow.h"
#include "PlatformColliderSmoke.inl"
#include "FlipbookSmoke.inl"
#include "SpriteAtlasEditorDialog.h"

void MainWindow::openSpriteAtlasEditor(const Arc::Core::Uuid textureId)
{
    if (spriteAtlasDialogOpen_ || projectClosing_ || !editorServices_ || !assetRegistry_ || !textureId.isValid())
        return;
    const Arc::Core::Uuid capturedSession = projectContext_.sessionId();
    spriteAtlasDialogOpen_ = true;
    Arc::Editor::SpriteAtlasEditorDialog dialog(
        projectContext_.assetsPath(),
        *assetRegistry_,
        textureId,
        Arc::Editor::SpriteAtlasEditorDialog::Mode::EditAndSave,
        [this, capturedSession]() {
            return !projectClosing_
                && editorServices_ != nullptr
                && projectContext_.sessionId() == capturedSession;
        },
        [this](const bool paused) {
            if (!paused) scheduleAssetRescan();
            setAssetScanPaused(paused);
        },
        std::nullopt,
        this);
    dialog.exec();
    spriteAtlasDialogOpen_ = false;
    if (dialog.slicesSaved() && !projectClosing_ && flipbookEditorDialog_ != nullptr)
    {
        if (auto* tab = dynamic_cast<Arc::Editor::FlipbookEditorWidget*>(flipbookEditorDialog_.data()))
            tab->refreshAssetList();
    }
}

void MainWindow::openSpriteSlicePicker(
    const Arc::Scene::Entity entity,
    const Arc::Core::Uuid textureId,
    const glm::vec4 currentUv)
{
    if (spriteAtlasDialogOpen_ || projectClosing_ || !editorServices_ || !assetRegistry_
        || !editorServices_->isEditing() || !textureId.isValid())
    {
        return;
    }
    const Arc::Core::Uuid capturedSession = projectContext_.sessionId();
    const Arc::Core::Uuid capturedDocId = editorServices_->documentId();
    const std::size_t capturedDocGen = editorServices_->documentGeneration();
    spriteAtlasDialogOpen_ = true;
    Arc::Editor::SpriteAtlasEditorDialog dialog(
        projectContext_.assetsPath(),
        *assetRegistry_,
        textureId,
        Arc::Editor::SpriteAtlasEditorDialog::Mode::PickForSprite,
        [this, capturedSession]() {
            return !projectClosing_
                && editorServices_ != nullptr
                && projectContext_.sessionId() == capturedSession;
        },
        [this](const bool paused) {
            if (!paused) scheduleAssetRescan();
            setAssetScanPaused(paused);
        },
        currentUv,
        this);
    const int rc = dialog.exec();
    spriteAtlasDialogOpen_ = false;
    if (rc != QDialog::Accepted || !dialog.pickedSlice().has_value())
        return;
    if (projectClosing_ || !editorServices_ || !editorServices_->isEditing()
        || projectContext_.sessionId() != capturedSession
        || editorServices_->documentId() != capturedDocId
        || editorServices_->documentGeneration() != capturedDocGen
        || !editorServices_->editScene().isAlive(entity)
        || !editorServices_->editScene().hasComponent<Arc::Scene::SpriteComponent>(entity))
    {
        return;
    }
    const auto& slice = *dialog.pickedSlice();
    if (editorServices_->beginTransaction("Set Sprite Slice"))
    {
        bool ok = editorServices_->executeCommand(
            std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(
                entity, "Sprite", "uvRect", slice.uvRect));
        if (ok && dialog.adjustSpriteAspect() && slice.width > 0 && slice.height > 0)
        {
            const auto& curSprite = editorServices_->editScene().getComponent<Arc::Scene::SpriteComponent>(entity);
            const float aspect = static_cast<float>(slice.width) / static_cast<float>(slice.height);
            glm::vec2 newSize = curSprite.size;
            newSize.x = std::max(0.001F, curSprite.size.y * aspect);
            ok = editorServices_->executeCommand(
                std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(
                    entity, "Sprite", "size", newSize));
        }
        if (ok)
            static_cast<void>(editorServices_->commitTransaction());
        else
            static_cast<void>(editorServices_->cancelTransaction());
    }
}
