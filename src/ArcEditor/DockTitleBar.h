#pragma once

#include "EditorIcons.h"

#include <QColor>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QWidget>

#include <optional>

class QDockWidget;
class QMainWindow;
class QMouseEvent;
class QLabel;
class QRubberBand;
class QSizeGrip;
class QToolButton;

class DockTitleBar final : public QWidget
{
public:
    DockTitleBar(
        QDockWidget* dock,
        QMainWindow* mainWindow,
        std::optional<Arc::Editor::Icons::Id> iconId = std::nullopt,
        QColor iconColor = Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::textSecondary));

    void beginExternalDrag(QPoint globalPosition);
    void updateExternalDrag(QPoint globalPosition);
    void finishExternalDrag(QPoint globalPosition);
    void setLocked(bool locked);
    [[nodiscard]] bool isLocked() const { return locked_; }
    void refreshCollapsedState();
    void floatOrRestore() { toggleFloating(); }
    void splitInSidebar(bool above);
    void mergeIntoSidebarTabs();
    [[nodiscard]] bool canSplitInSidebar() const;
    [[nodiscard]] bool canMergeInSidebar() const;
    [[nodiscard]] bool isExternalDragging() const { return externalDragging_; }
    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    enum class DropMode
    {
        None,
        Tabify,
        SplitTop,
        SplitBottom,
        Edge,
    };

    struct DropTarget
    {
        DropMode mode = DropMode::None;
        QDockWidget* targetDock = nullptr;
        Qt::DockWidgetArea edgeArea = Qt::NoDockWidgetArea;
        QRect previewRect;
    };

    void recordDockedContext();
    void startFloatingDragAt(QPoint globalPosition);
    void moveFloatingToCursor(QPoint globalPosition);
    void toggleFloating();
    void dockAtCursor(QPoint globalPosition);
    void applyVerticalSplit(QDockWidget* targetDock, bool placeAbove);
    [[nodiscard]] QDockWidget* findVisibleDockInArea(Qt::DockWidgetArea area, QDockWidget* exclude = nullptr) const;
    [[nodiscard]] DropTarget resolveDropTarget(QPoint globalPosition) const;
    [[nodiscard]] Qt::DockWidgetArea dockAreaAt(QPoint globalPosition) const;
    [[nodiscard]] QRect previewGeometry(Qt::DockWidgetArea area) const;
    void updateDockPreview(QPoint globalPosition);
    void updateFloatingUi(bool floating);
    void positionResizeGrip();

    QDockWidget* dock_ = nullptr;
    QMainWindow* mainWindow_ = nullptr;
    QLabel* iconLabel_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    QToolButton* floatButton_ = nullptr;
    QToolButton* closeButton_ = nullptr;
    QRubberBand* dockPreview_ = nullptr;
    QSizeGrip* resizeGrip_ = nullptr;
    QPoint pressGlobalPos_;
    double grabRatioX_ = 0.35;
    int grabLocalY_ = 12;
    Qt::DockWidgetArea previousArea_ = Qt::LeftDockWidgetArea;
    QPointer<QDockWidget> previousTabPeer_;
    bool locked_ = false;
    bool collapsed_ = false;
    bool dragging_ = false;
    bool dragStarted_ = false;
    bool externalDragging_ = false;
};
