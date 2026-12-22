#pragma once

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QEvent>
#include <QFont>
#include <QFontDatabase>
#include <QPainter>
#include <QPalette>
#include <QProxyStyle>
#include <QSlider>
#include <QString>
#include <QStyleFactory>
#include <QStyleOption>

#include <algorithm>

namespace Arc::Editor::Theme
{
struct Colors
{
    static constexpr const char* bgChrome = "#181818";
    static constexpr const char* bgPanel = "#1f1f1f";
    static constexpr const char* bgCanvas = "#181818";
    static constexpr const char* bgElevated = "#252526";
    static constexpr const char* bgInput = "#2a2d2e";
    static constexpr const char* bgInputAlt = "#313131";

    static constexpr const char* borderSubtle = "#2b2b2b";
    static constexpr const char* borderControl = "#3c3c3c";
    static constexpr const char* borderFocus = "#2EA8FF";

    static constexpr const char* bgHover = "#2a2d2e";
    static constexpr const char* bgPressed = "#37373d";
    static constexpr const char* bgSelection = "#133955";
    static constexpr const char* bgSelectionHover = "#19476a";

    static constexpr const char* accentPrimary = "#2EA8FF";
    static constexpr const char* accentPrimaryHover = "#4bb5ff";
    static constexpr const char* accentPrimaryPressed = "#1d8ce0";
    static constexpr const char* accentSecondary = "#00E5CC";
    static constexpr const char* accentAI = "#00E5CC";
    static constexpr const char* accentPlayMode = "#cc6633";
    static constexpr const char* accentPlayModeHover = "#d97542";

    static constexpr const char* textPrimary = "#cccccc";
    static constexpr const char* textBright = "#ecf2fa";
    static constexpr const char* textSecondary = "#9d9d9d";
    static constexpr const char* textMuted = "#6e7681";
    static constexpr const char* textOnAccent = "#ffffff";

    static constexpr const char* axisX = "#e05252";
    static constexpr const char* axisY = "#56b868";
    static constexpr const char* axisZ = "#2EA8FF";
    static constexpr const char* axisW = "#00E5CC";

    static constexpr const char* statusError = "#f85149";
    static constexpr const char* statusWarn = "#d29922";
    static constexpr const char* statusSuccess = "#2ea043";
    static constexpr const char* closeHoverBg = "#e81123";
    static constexpr const char* dockPreviewBg = "rgba(46, 168, 255, 0.20)";
    static constexpr const char* dockPreviewBorder = "#2EA8FF";

    static constexpr const char* scrollbarThumb = "rgba(121, 121, 121, 0.35)";
    static constexpr const char* scrollbarThumbHover = "rgba(155, 155, 155, 0.55)";
    static constexpr const char* scrollbarThumbPressed = "rgba(46, 168, 255, 0.70)";
};

struct Metrics
{
    static constexpr int fontSizePx = 12;
    static constexpr int fontSizeSmallPx = 11;
    static constexpr int fontSizeTitlePx = 13;
    static constexpr int controlHeightPx = 24;
    static constexpr int borderRadiusPx = 3;
    static constexpr int scrollbarWidthPx = 10;
    static constexpr int titleBarHeightPx = 34;
    static constexpr int activityBarWidthPx = 48;
    static constexpr int dockTitleHeightPx = 24;
    static constexpr int statusBarHeightPx = 22;
    static constexpr int treeRowHeightPx = 22;
};

inline QColor color(const char* hex)
{
    return QColor(QString::fromLatin1(hex));
}

inline QString preferredUiFontFamily()
{
    for (const QString& family : {
             QStringLiteral("Microsoft YaHei UI"),
             QStringLiteral("Microsoft YaHei"),
             QStringLiteral("Noto Sans CJK SC"),
             QStringLiteral("Segoe UI")})
    {
        if (QFontDatabase::hasFamily(family))
            return family;
    }
    return QApplication::font().family();
}

inline QString preferredMonoFontFamily()
{
    for (const QString& family : {
             QStringLiteral("Cascadia Mono"),
             QStringLiteral("Consolas"),
             QStringLiteral("JetBrains Mono"),
             QStringLiteral("Courier New")})
    {
        if (QFontDatabase::hasFamily(family))
            return family;
    }
    return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

inline QFont uiFont(int pixelSize = Metrics::fontSizePx, QFont::Weight weight = QFont::Normal)
{
    QFont font(preferredUiFontFamily());
    font.setPixelSize(pixelSize);
    font.setWeight(weight);
    return font;
}

inline QFont monoFont(int pixelSize = Metrics::fontSizePx)
{
    QFont font(preferredMonoFontFamily());
    font.setPixelSize(pixelSize);
    return font;
}

inline QPalette buildPalette()
{
    QPalette palette;

    const QColor windowBg = color(Colors::bgPanel);
    const QColor chromeBg = color(Colors::bgChrome);
    const QColor elevatedBg = color(Colors::bgElevated);
    const QColor inputBg = color(Colors::bgInput);
    const QColor textPrimary = color(Colors::textPrimary);
    const QColor textSecondary = color(Colors::textSecondary);
    const QColor textMuted = color(Colors::textMuted);
    const QColor textBright = color(Colors::textBright);
    const QColor accentPrimary = color(Colors::accentPrimary);
    const QColor selectionBg = color(Colors::bgSelection);
    const QColor borderSubtle = color(Colors::borderSubtle);
    const QColor borderControl = color(Colors::borderControl);

    palette.setColor(QPalette::Window, windowBg);
    palette.setColor(QPalette::WindowText, textPrimary);
    palette.setColor(QPalette::Base, chromeBg);
    palette.setColor(QPalette::AlternateBase, elevatedBg);
    palette.setColor(QPalette::ToolTipBase, elevatedBg);
    palette.setColor(QPalette::ToolTipText, textPrimary);
    palette.setColor(QPalette::Text, textPrimary);
    palette.setColor(QPalette::PlaceholderText, textMuted);
    palette.setColor(QPalette::Button, inputBg);
    palette.setColor(QPalette::ButtonText, textPrimary);
    palette.setColor(QPalette::BrightText, textBright);
    palette.setColor(QPalette::Link, accentPrimary);
    palette.setColor(QPalette::LinkVisited, color(Colors::accentSecondary));
    palette.setColor(QPalette::Highlight, selectionBg);
    palette.setColor(QPalette::HighlightedText, textBright);
    palette.setColor(QPalette::Light, borderControl);
    palette.setColor(QPalette::Midlight, elevatedBg);
    palette.setColor(QPalette::Mid, borderSubtle);
    palette.setColor(QPalette::Dark, chromeBg);
    palette.setColor(QPalette::Shadow, QColor(0, 0, 0, 140));
    palette.setColor(QPalette::Accent, accentPrimary);

    // Disabled state
    palette.setColor(QPalette::Disabled, QPalette::WindowText, textMuted);
    palette.setColor(QPalette::Disabled, QPalette::Text, textMuted);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, textMuted);
    palette.setColor(QPalette::Disabled, QPalette::Base, windowBg);
    palette.setColor(QPalette::Disabled, QPalette::Button, elevatedBg);
    palette.setColor(QPalette::Disabled, QPalette::Highlight, elevatedBg);
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, textSecondary);

    return palette;
}

inline QString buildStyleSheet()
{
    QString qss = QStringLiteral(R"QSS(
/* ===== Global Base ===== */
QWidget {
    background-color: @bgPanel;
    color: @textPrimary;
    font-size: 12px;
    selection-background-color: @bgSelection;
    selection-color: @textBright;
}

QMainWindow, QDialog, QMessageBox {
    background-color: @bgChrome;
    color: @textPrimary;
}

QMainWindow::separator {
    background-color: @borderSubtle;
    width: 4px;
    height: 4px;
}
QMainWindow::separator:hover {
    background-color: @accentPrimary;
}

QLabel {
    background-color: transparent;
    color: @textPrimary;
}
QLabel[muted="true"] {
    color: @textSecondary;
}
QLabel[subtle="true"] {
    color: @textMuted;
}
QLabel[accent="primary"] {
    color: @accentPrimary;
}
QLabel[accent="ai"] {
    color: @accentAI;
}

QFrame[frameShape="4"], QFrame[frameShape="5"] {
    color: @borderSubtle;
}

/* ===== Menus & MenuBar ===== */
QMenuBar {
    background-color: @bgChrome;
    color: @textPrimary;
    border-bottom: 1px solid @borderSubtle;
    spacing: 2px;
    padding: 2px 4px;
}
QMenuBar::item {
    background-color: transparent;
    padding: 4px 8px;
    border-radius: 3px;
}
QMenuBar::item:selected, QMenuBar::item:pressed {
    background-color: @bgHover;
    color: @textBright;
}

QMenu {
    background-color: @bgElevated;
    color: @textPrimary;
    border: 1px solid @borderControl;
    padding: 4px 0px;
}
QMenu::item {
    padding: 5px 26px 5px 14px;
    background-color: transparent;
}
QMenu::item:selected {
    background-color: @bgSelection;
    color: @textBright;
}
QMenu::item:disabled {
    color: @textMuted;
}
QMenu::separator {
    height: 1px;
    background-color: @borderSubtle;
    margin: 4px 8px;
}
QMenu::indicator {
    width: 14px;
    height: 14px;
    margin-left: 6px;
}

/* ===== ToolBars & ToolButtons ===== */
QToolBar {
    background-color: @bgChrome;
    border: none;
    border-bottom: 1px solid @borderSubtle;
    spacing: 4px;
    padding: 3px 6px;
}
QToolBar::separator {
    background-color: @borderSubtle;
    width: 1px;
    height: 16px;
    margin: 2px 4px;
}

QToolButton {
    background-color: transparent;
    color: @textPrimary;
    border: 1px solid transparent;
    border-radius: 3px;
    padding: 3px 6px;
    min-height: 20px;
}
QToolButton:hover {
    background-color: @bgHover;
    color: @textBright;
}
QToolButton:pressed {
    background-color: @bgPressed;
}
QToolButton:checked {
    background-color: @bgSelection;
    border: 1px solid @accentPrimary;
    color: @textBright;
}
QToolButton:disabled {
    color: @textMuted;
}
QToolButton::menu-indicator {
    image: none;
    width: 0px;
}

/* ===== Custom Title Bar & Activity Bar Hooks ===== */
#ArcCustomTitleBar {
    background-color: @bgChrome;
    border-bottom: 1px solid @borderSubtle;
}
#ArcCustomTitleBar QMenuBar {
    background-color: transparent;
    border-bottom: none;
    padding: 0px;
}
#ArcCustomTitleBar QToolBar {
    background-color: transparent;
    border: none;
    padding: 0px;
    spacing: 2px;
}
#ArcCustomTitleBar QLabel[titlePill="true"] {
    background-color: @bgInput;
    color: @textPrimary;
    border: 1px solid @borderSubtle;
    border-radius: 5px;
    padding: 2px 10px;
    font-size: 11px;
}
#ArcCustomTitleBar QToolBar#PlaybackToolBar QToolButton {
    min-width: 24px;
    min-height: 22px;
    padding: 2px 4px;
    border: none;
    background-color: transparent;
    border-radius: 4px;
}
#ArcCustomTitleBar QToolBar#PlaybackToolBar QToolButton:hover {
    background-color: @bgHover;
}
#ArcCustomTitleBar QToolButton#ReplayMenuButton::menu-indicator {
    image: none;
    width: 0px;
}
#ArcCustomTitleBar QToolButton[winControl="true"] {
    border: none;
    border-radius: 0px;
    padding: 0px;
}
#ArcCustomTitleBar QToolButton[winControl="true"]:hover {
    background-color: @bgHover;
}
#ArcCustomTitleBar QToolButton[winClose="true"] {
    border: none;
    border-radius: 0px;
    padding: 0px;
}
#ArcCustomTitleBar QToolButton[winClose="true"]:hover {
    background-color: @closeHoverBg;
    color: @textOnAccent;
}
#ArcCustomTitleBar QToolButton[aiToggle="true"]:checked {
    background-color: #103b38;
    border: 1px solid @accentAI;
    color: @accentAI;
}

#SceneDockTitleBar {
    background-color: @bgChrome;
    border-bottom: 1px solid @borderSubtle;
}
#SceneDockTitleBar[collapsed="true"] {
    border: none;
    min-height: 0px;
    max-height: 0px;
    padding: 0px;
}
#SceneDockTitleBar QLabel[dockTitle="true"] {
    color: @textSecondary;
    font-size: 11px;
    font-weight: 600;
}
QToolButton[dockAction="true"] {
    padding: 0px;
    margin: 0px;
    min-width: 22px;
    min-height: 22px;
    border: none;
    border-radius: 3px;
    background-color: transparent;
}
QToolButton[dockAction="true"]:hover {
    background-color: @bgHover;
}
QToolButton[dockClose="true"]:hover {
    background-color: @closeHoverBg;
    color: @textOnAccent;
}
QToolButton#DocumentTabCloseButton {
    padding: 0px;
    margin: 0px;
    min-width: 16px;
    min-height: 16px;
    max-width: 16px;
    max-height: 16px;
    border: none;
    border-radius: 3px;
    background: transparent;
}
QToolButton#DocumentTabCloseButton:hover {
    background-color: @bgHover;
}
QToolButton[assetIconAction="true"] {
    padding: 0px;
    margin: 0px;
    min-width: 24px;
    min-height: 22px;
    max-width: 24px;
    max-height: 22px;
}
QLabel#ReplayStatusBadge {
    padding: 1px 8px;
    border-radius: 3px;
    font-weight: 600;
    background-color: @bgElevated;
    border: 1px solid @borderControl;
    color: @textPrimary;
}
QLabel#ReplayStatusBadge[replayState="recording"] {
    background-color: @accentPlayMode;
    border: 1px solid @accentPlayMode;
    color: @textOnAccent;
}
QLabel#ReplayStatusBadge[replayState="replaying"] {
    background-color: @bgSelection;
    border: 1px solid @accentPrimary;
    color: @textPrimary;
}
QLabel#ReplayStatusBadge[replayState="finished"] {
    background-color: @bgElevated;
    border: 1px solid @accentSecondary;
    color: @accentSecondary;
}
QLabel#ReplayStatusBadge[replayState="diverged"] {
    background-color: @accentPlayMode;
    border: 1px solid @accentPlayMode;
    color: @textOnAccent;
}
QToolButton[spaceModeButton="true"],
QToolButton[spaceModeButton="true"]:checked {
    background-color: @bgInput;
    border: 1px solid @borderSubtle;
    border-radius: 4px;
    color: @textPrimary;
    padding: 2px 8px;
    min-height: 20px;
}
QToolButton[spaceModeButton="true"]:hover,
QToolButton[spaceModeButton="true"]:checked:hover {
    background-color: @bgHover;
    border-color: @borderControl;
}
QToolButton[spaceModeButton="true"]:disabled {
    color: @textMuted;
}
QToolButton[hierarchyAdd="true"] {
    padding: 0px 6px;
    min-height: 22px;
}
QToolButton[hierarchyAdd="true"]::menu-indicator {
    image: none;
    width: 0px;
}

#ArcViewportSplitHeader {
    background-color: @bgChrome;
    border-bottom: 1px solid @borderSubtle;
}
#ArcViewportSplitHeader[activeViewport="true"] {
    border-top: 2px solid @accentPrimary;
}
#ArcViewportSplitHeader[activeViewport="false"] {
    border-top: 2px solid transparent;
}
#ArcViewportSplitHeader QLabel {
    color: @textSecondary;
    font-size: 11px;
    font-weight: 600;
}
#ArcViewportSplitHeader[activeViewport="true"] QLabel {
    color: @textBright;
}
QWidget#ViewportPresetGroup {
    background-color: @bgCanvas;
    border: 1px solid @borderSubtle;
    border-radius: 4px;
}
QToolButton[segmentedItem="true"] {
    background-color: transparent;
    border: none;
    border-radius: 3px;
    color: @textSecondary;
    font-size: 12px;
    padding: 0px 8px;
}
QToolButton[segmentedItem="true"]:hover {
    background-color: @bgHover;
    color: @textPrimary;
}
QToolButton[segmentedItem="true"]:checked {
    background-color: @accentPrimary;
    color: @textOnAccent;
    font-weight: 600;
}
QFrame#ViewportCornerDivider {
    background-color: @borderSubtle;
    border: none;
}

#ArcActivityBar {
    background-color: @bgChrome;
    border: none;
    border-right: 1px solid @borderSubtle;
    padding: 4px 0px;
    spacing: 2px;
}
#ArcActivityBar QToolButton {
    border: none;
    border-left: 2px solid transparent;
    border-radius: 0px;
    padding: 0px;
}
#ArcActivityBar QToolButton:hover {
    background-color: @bgHover;
}
#ArcActivityBar QToolButton:checked {
    background-color: transparent;
    border-left: 2px solid @accentPrimary;
    color: @textBright;
}
#ArcActivityBar QToolButton[aiToggle="true"]:checked {
    border-left: 2px solid @accentAI;
}

/* ===== Dock Widgets ===== */
QDockWidget {
    background-color: @bgPanel;
    color: @textPrimary;
    titlebar-close-icon: none;
    titlebar-normal-icon: none;
}
QDockWidget::title {
    background-color: @bgChrome;
    color: @textSecondary;
    padding: 5px 8px;
    border-bottom: 1px solid @borderSubtle;
    text-align: left;
}
QDockWidget > QWidget {
    background-color: @bgPanel;
}

/* ===== Tab Widgets & Tab Bars ===== */
QTabWidget::pane {
    background-color: @bgPanel;
    border: 1px solid @borderSubtle;
    top: -1px;
}
QTabWidget#WorkspaceTabs::pane {
    background-color: @bgCanvas;
    border: none;
    border-top: 1px solid @borderSubtle;
    top: 0px;
}

QTabBar {
    background-color: @bgChrome;
    qproperty-drawBase: 0;
    qproperty-elideMode: 0;
    qproperty-expanding: 0;
    qproperty-usesScrollButtons: 1;
}
QTabBar::tab {
    background-color: @bgChrome;
    color: @textSecondary;
    border: none;
    border-right: 1px solid @borderSubtle;
    border-top: 2px solid transparent;
    padding: 4px 14px;
    min-width: 42px;
    min-height: 18px;
    font-size: 12px;
}
QTabBar::tab:hover {
    background-color: @bgElevated;
    color: @textPrimary;
}
QTabBar::tab:selected {
    background-color: @bgPanel;
    color: @textBright;
    border-top: 2px solid @accentPrimary;
}
QTabBar::tab:bottom {
    border-top: none;
    border-bottom: 2px solid transparent;
    padding: 4px 10px;
}
QTabBar::tab:bottom:selected {
    background-color: @bgPanel;
    color: @textBright;
    border-bottom: 2px solid @accentPrimary;
}

/* ===== Trees, Lists & Tables ===== */)QSS")
        + QStringLiteral(R"QSS(
QTreeView, QTreeWidget, QListView, QListWidget, QTableView, QTableWidget {
    background-color: @bgPanel;
    alternate-background-color: @bgElevated;
    color: @textPrimary;
    border: 1px solid @borderSubtle;
    outline: none;
    show-decoration-selected: 1;
}
QTreeView::item, QTreeWidget::item, QListView::item, QListWidget::item {
    min-height: 22px;
    padding: 1px 4px;
    border: none;
}
QTreeView::item:hover, QTreeWidget::item:hover,
QListView::item:hover, QListWidget::item:hover {
    background-color: @bgHover;
    color: @textBright;
}
QTreeView::item:selected, QTreeWidget::item:selected,
QListView::item:selected, QListWidget::item:selected {
    background-color: @bgSelection;
    color: @textBright;
}
QTreeView::item:selected:hover, QTreeWidget::item:selected:hover,
QListView::item:selected:hover, QListWidget::item:selected:hover {
    background-color: @bgSelectionHover;
}
QTreeView::branch:hover, QTreeWidget::branch:hover {
    background-color: @bgHover;
}
QTreeView::branch:selected, QTreeWidget::branch:selected {
    background-color: @bgSelection;
}

QHeaderView {
    background-color: @bgElevated;
    border: none;
}
QHeaderView::section {
    background-color: @bgElevated;
    color: @textSecondary;
    border: none;
    border-right: 1px solid @borderSubtle;
    border-bottom: 1px solid @borderSubtle;
    padding: 1px 6px;
    min-height: 18px;
    max-height: 20px;
    font-size: 11px;
    font-weight: 600;
}
QHeaderView::section:hover {
    background-color: @bgHover;
    color: @textPrimary;
}

/* ===== Inputs, Text Edits, SpinBoxes & ComboBoxes ===== */
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
    background-color: @bgInput;
    color: @textPrimary;
    border: 1px solid @borderControl;
    border-radius: 3px;
    padding: 2px 6px;
    min-height: 18px;
}
QLineEdit[compact="true"], QComboBox[compact="true"] {
    padding: 1px 5px;
    min-height: 16px;
    max-height: 22px;
    font-size: 11px;
}
QLineEdit:hover, QSpinBox:hover, QDoubleSpinBox:hover, QComboBox:hover {
    border-color: #525252;
}
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QComboBox:on {
    border-color: @borderFocus;
    background-color: @bgInputAlt;
}
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled {
    background-color: @bgElevated;
    color: @textMuted;
    border-color: @borderSubtle;
}
QLineEdit QToolButton {
    padding: 0px;
    margin: 0px;
    border: none;
    background: transparent;
    min-width: 16px;
    min-height: 16px;
}

QAbstractSpinBox QLineEdit, QSpinBox QLineEdit, QDoubleSpinBox QLineEdit {
    background-color: transparent;
    color: @textPrimary;
    border: none;
    border-radius: 0px;
    padding: 0px;
    margin: 0px;
    min-height: 0px;
}
QSpinBox::up-button, QDoubleSpinBox::up-button {
    subcontrol-origin: border;
    subcontrol-position: top right;
    width: 16px;
    border-left: 1px solid @borderSubtle;
    background-color: @bgElevated;
}
QSpinBox::down-button, QDoubleSpinBox::down-button {
    subcontrol-origin: border;
    subcontrol-position: bottom right;
    width: 16px;
    border-left: 1px solid @borderSubtle;
    background-color: @bgElevated;
}
QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,
QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover {
    background-color: @bgHover;
}
QSpinBox[noButtons="true"]::up-button, QDoubleSpinBox[noButtons="true"]::up-button {
    subcontrol-origin: border;
    subcontrol-position: top right;
    width: 0px;
    height: 0px;
    border: none;
    background: transparent;
}
QSpinBox[noButtons="true"]::down-button, QDoubleSpinBox[noButtons="true"]::down-button {
    subcontrol-origin: border;
    subcontrol-position: bottom right;
    width: 0px;
    height: 0px;
    border: none;
    background: transparent;
}
QSpinBox[noButtons="true"]::up-arrow, QSpinBox[noButtons="true"]::down-arrow,
QDoubleSpinBox[noButtons="true"]::up-arrow, QDoubleSpinBox[noButtons="true"]::down-arrow {
    image: none;
    width: 0px;
    height: 0px;
}

QTextEdit, QPlainTextEdit {
    background-color: @bgCanvas;
    color: @textPrimary;
    border: 1px solid @borderSubtle;
    border-radius: 3px;
    padding: 4px;
}
QTextEdit:focus, QPlainTextEdit:focus {
    border-color: @borderFocus;
}

QComboBox {
    combobox-popup: 0;
    padding: 2px 22px 2px 6px;
}
QComboBox[compact="true"] {
    padding: 1px 20px 1px 5px;
}
QComboBox QLineEdit {
    background-color: transparent;
    color: @textPrimary;
    border: none;
    border-radius: 0px;
    padding: 0px;
    margin: 0px;
    min-height: 0px;
}
QComboBox::drop-down {
    subcontrol-origin: border;
    subcontrol-position: top right;
    width: 20px;
    border: none;
    background-color: transparent;
}
QComboBox::down-arrow {
    image: none;
    width: 0px;
    height: 0px;
    border: none;
}
QComboBox QAbstractItemView {
    background-color: @bgElevated;
    color: @textPrimary;
    border: 1px solid @borderControl;
    selection-background-color: @bgSelection;
    selection-color: @textBright;
    outline: none;
}
QComboBox QAbstractItemView::item {
    min-height: 22px;
    padding: 2px 8px;
}

/* ===== Buttons ===== */
QPushButton {
    background-color: @bgInput;
    color: @textPrimary;
    border: 1px solid @borderControl;
    border-radius: 3px;
    padding: 3px 10px;
    min-height: 18px;
}
QPushButton:hover {
    background-color: @bgPressed;
    color: @textBright;
    border-color: #525252;
}
QPushButton:pressed {
    background-color: @bgSelection;
    border-color: @accentPrimary;
}
QPushButton:checked {
    background-color: @bgSelection;
    border-color: @accentPrimary;
    color: @textBright;
}
QPushButton:disabled {
    background-color: @bgElevated;
    color: @textMuted;
    border-color: @borderSubtle;
}

QPushButton[variant="primary"] {
    background-color: @accentPrimary;
    color: @textOnAccent;
    border: 1px solid @accentPrimary;
    font-weight: 600;
}
QPushButton[variant="primary"]:hover {
    background-color: @accentPrimaryHover;
    border-color: @accentPrimaryHover;
}
QPushButton[variant="primary"]:pressed {
    background-color: @accentPrimaryPressed;
    border-color: @accentPrimaryPressed;
}
QPushButton[variant="primary"]:disabled {
    background-color: #1f4460;
    border-color: #1f4460;
    color: @textSecondary;
}

QPushButton[variant="ai"] {
    background-color: #103b38;
    color: @accentAI;
    border: 1px solid @accentAI;
    font-weight: 600;
}
QPushButton[variant="ai"]:hover {
    background-color: #15524d;
    color: @textBright;
}

QPushButton[variant="danger"] {
    background-color: #3a1d1f;
    color: @statusError;
    border: 1px solid @statusError;
}
QPushButton[variant="danger"]:hover {
    background-color: @statusError;
    color: @textOnAccent;
}

QPushButton[variant="ghost"] {
    background-color: transparent;
    border: 1px solid transparent;
    padding: 3px 6px;
}
QPushButton[variant="ghost"]:hover {
    background-color: @bgHover;
    color: @textBright;
}

/* ===== CheckBox & RadioButton ===== */
QCheckBox, QRadioButton {
    background-color: transparent;
    color: @textPrimary;
    spacing: 6px;
}
QCheckBox::indicator, QRadioButton::indicator {
    width: 14px;
    height: 14px;
    background-color: @bgInput;
    border: 1px solid @borderControl;
    border-radius: 3px;
}
QRadioButton::indicator {
    border-radius: 7px;
}
QCheckBox::indicator:hover, QRadioButton::indicator:hover {
    border-color: @accentPrimary;
}
QCheckBox::indicator:checked, QRadioButton::indicator:checked {
    background-color: @accentPrimary;
    border-color: @accentPrimary;
}
QCheckBox::indicator:disabled, QRadioButton::indicator:disabled {
    background-color: @bgElevated;
    border-color: @borderSubtle;
}

/* ===== GroupBox (VS Code Flat Section Header) ===== */
QGroupBox {
    background-color: @bgPanel;
    border: 1px solid @borderSubtle;
    border-radius: 3px;
    margin-top: 22px;
    padding: 8px 6px 6px 6px;
    font-weight: 600;
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 0px;
    right: 0px;
    top: 0px;
    padding: 4px 8px;
    background-color: @bgElevated;
    color: @textBright;
    border: 1px solid @borderSubtle;
    border-top-left-radius: 3px;
    border-top-right-radius: 3px;
}

/* ===== ScrollArea & Narrow Arrowless ScrollBars ===== */
QScrollArea {
    background-color: transparent;
    border: none;
}
QScrollArea > QWidget > QWidget {
    background-color: transparent;
}

QScrollBar:vertical {
    background-color: transparent;
    width: 10px;
    margin: 0px;
    border: none;
}
QScrollBar::handle:vertical {
    background-color: @scrollbarThumb;
    min-height: 24px;
    border-radius: 4px;
    margin: 2px;
}
QScrollBar::handle:vertical:hover {
    background-color: @scrollbarThumbHover;
}
QScrollBar::handle:vertical:pressed {
    background-color: @scrollbarThumbPressed;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
    background: none;
    border: none;
    height: 0px;
}

QScrollBar:horizontal {
    background-color: transparent;
    height: 10px;
    margin: 0px;
    border: none;
}
QScrollBar::handle:horizontal {
    background-color: @scrollbarThumb;
    min-width: 24px;
    border-radius: 4px;
    margin: 2px;
}
QScrollBar::handle:horizontal:hover {
    background-color: @scrollbarThumbHover;
}
QScrollBar::handle:horizontal:pressed {
    background-color: @scrollbarThumbPressed;
}
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal,
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {
    background: none;
    border: none;
    width: 0px;
}

/* ===== Splitters ===== */
QSplitter::handle {
    background-color: @borderSubtle;
}
QSplitter::handle:horizontal {
    width: 3px;
}
QSplitter::handle:vertical {
    height: 3px;
}
QSplitter::handle:hover {
    background-color: @accentPrimary;
}

/* ===== Sliders & ProgressBars ===== */
QSlider::groove:horizontal {
    height: 4px;
    background-color: @bgInput;
    border-radius: 2px;
}
QSlider::sub-page:horizontal {
    background-color: @accentPrimary;
    border-radius: 2px;
}
QSlider::handle:horizontal {
    background-color: @textBright;
    border: 1px solid @accentPrimary;
    width: 12px;
    height: 12px;
    margin: -4px 0;
    border-radius: 6px;
}

QProgressBar {
    background-color: @bgInput;
    border: 1px solid @borderSubtle;
    border-radius: 3px;
    text-align: center;
    color: @textBright;
    min-height: 14px;
}
QProgressBar::chunk {
    background-color: @accentPrimary;
    border-radius: 2px;
}

/* ===== StatusBar (Edit Dark Modern / Play Warm Orange) ===== */
QStatusBar {
    background-color: @bgChrome;
    color: @textSecondary;
    border-top: 1px solid @borderSubtle;
    min-height: 22px;
    font-size: 11px;
}
QStatusBar::item {
    border: none;
}
QStatusBar QLabel {
    color: @textSecondary;
    font-size: 11px;
    padding: 0px 4px;
}
QStatusBar[playMode="true"] {
    background-color: @accentPlayMode;
    color: @textOnAccent;
    border-top: 1px solid @accentPlayModeHover;
}
QStatusBar[playMode="true"] QLabel {
    color: @textOnAccent;
}

/* ===== Badges & Semantic Pills ===== */
QLabel[badge="edit"] {
    background-color: @accentPrimary;
    color: @textOnAccent;
    border-radius: 2px;
    padding: 1px 6px;
    font-weight: 700;
    font-size: 10px;
}
QLabel[badge="play"] {
    background-color: rgba(0, 0, 0, 0.25);
    color: @textOnAccent;
    border-radius: 2px;
    padding: 1px 6px;
    font-weight: 700;
    font-size: 10px;
}
QLabel[badge="ai"] {
    background-color: #103b38;
    color: @accentAI;
    border: 1px solid #1a6660;
    border-radius: 3px;
    padding: 1px 6px;
    font-size: 11px;
}
QLabel[badge="muted"] {
    background-color: @bgElevated;
    color: @textSecondary;
    border: 1px solid @borderSubtle;
    border-radius: 3px;
    padding: 1px 6px;
    font-size: 11px;
}

/* ===== Inspector & Hierarchy Semantic Cards / Axis Tags ===== */
QFrame[inspectorCard="true"] {
    background-color: @bgElevated;
    border: 1px solid @borderSubtle;
    border-radius: 3px;
}
QLabel[warningBanner="true"] {
    background-color: #2f2516;
    color: @statusWarn;
    border: 1px solid #5c451c;
    border-radius: 3px;
    padding: 4px 6px;
    font-size: 11px;
}
QLabel[axis="x"], QLabel[axis="y"], QLabel[axis="z"], QLabel[axis="w"] {
    color: @textOnAccent;
    font-weight: 700;
    font-size: 10px;
    border-top-left-radius: 3px;
    border-bottom-left-radius: 3px;
    padding: 0px 4px;
    min-width: 14px;
}
QLabel[axis="x"] { background-color: @axisX; }
QLabel[axis="y"] { background-color: @axisY; }
QLabel[axis="z"] { background-color: @axisZ; }
QLabel[axis="w"] { background-color: @axisW; color: #11151d; }

QPushButton[axisToggle="x"], QPushButton[axisToggle="y"], QPushButton[axisToggle="z"] {
    background-color: @bgPanel;
    color: @textMuted;
    border: 1px solid @borderSubtle;
    border-radius: 3px;
    font-weight: 700;
    font-size: 11px;
    min-height: 24px;
    max-height: 24px;
    padding: 0px 4px;
}
QPushButton[axisToggle="x"]:hover, QPushButton[axisToggle="y"]:hover, QPushButton[axisToggle="z"]:hover {
    background-color: @bgHover;
    color: @textPrimary;
}
QPushButton[axisToggle="x"]:checked {
    background-color: @bgInput;
    border: 1px solid @borderControl;
    border-left: 2px solid @axisX;
    color: @axisX;
}
QPushButton[axisToggle="y"]:checked {
    background-color: @bgInput;
    border: 1px solid @borderControl;
    border-left: 2px solid @axisY;
    color: @axisY;
}
QPushButton[axisToggle="z"]:checked {
    background-color: @bgInput;
    border: 1px solid @borderControl;
    border-left: 2px solid @axisZ;
    color: @axisZ;
}
QToolButton[helpIcon="true"] {
    min-width: 18px;
    min-height: 18px;
    max-width: 18px;
    max-height: 18px;
    border-radius: 9px;
    border: 1px solid @borderControl;
    background-color: @bgInput;
    color: @textSecondary;
    font-size: 11px;
    font-weight: 600;
    padding: 0px;
}
QToolButton[helpIcon="true"]:hover {
    background-color: @bgHover;
    color: @textBright;
    border-color: @accentPrimary;
}
QLabel[statusDot="true"] {
    min-width: 7px;
    min-height: 7px;
    max-width: 7px;
    max-height: 7px;
    border-radius: 3px;
    background-color: @statusOk;
}
QPushButton[levelAction="true"] {
    min-height: 26px;
    max-height: 26px;
    padding: 0px 6px;
}

QGroupBox[collapsible="true"] {
    background-color: @bgPanel;
    border: 1px solid @borderSubtle;
    border-radius: 3px;
    margin-top: 0px;
    padding: 0px;
}
QGroupBox[collapsible="true"]::title {
    subcontrol-origin: margin;
    height: 0px;
    width: 0px;
    padding: 0px;
    color: transparent;
}
QFrame[axisCapsule="true"] {
    background-color: @bgInput;
    border: 1px solid @borderControl;
    border-radius: 3px;
}
QFrame[axisCapsule="true"]:hover {
    border-color: #525252;
}
QFrame[axisCapsule="true"] QDoubleSpinBox {
    background-color: transparent;
    color: @textPrimary;
    border: none;
    padding: 0px 2px;
    min-height: 20px;
}
QLabel[axisTag="x"], QLabel[axisTag="y"], QLabel[axisTag="z"], QLabel[axisTag="w"], QLabel[axisTag="a"] {
    background-color: #232627;
    font-weight: 700;
    font-size: 10px;
    padding: 0px 2px;
    border-top-left-radius: 2px;
    border-bottom-left-radius: 2px;
    border-right: 1px solid @borderSubtle;
}
QLabel[axisTag="x"] { color: @axisX; border-left: 2px solid @axisX; }
QLabel[axisTag="y"] { color: @axisY; border-left: 2px solid @axisY; }
QLabel[axisTag="z"] { color: @axisZ; border-left: 2px solid @axisZ; }
QLabel[axisTag="w"] { color: @axisW; border-left: 2px solid @axisW; }
QLabel[axisTag="a"] { color: #c8d0dc; border-left: 2px solid #c8d0dc; }

/* ===== ToolTips ===== */
QToolTip {
    background-color: @bgElevated;
    color: @textBright;
    border: 1px solid @borderControl;
    padding: 4px 6px;
    font-size: 11px;
}
)QSS");
    qss += QString::fromUtf8(R"QSS(
/* ===== Frame Profiler ===== */
QLabel#FrameProfilerGpuStatus {
    background-color: @bgElevated;
    color: @textPrimary;
    border: 1px solid @borderSubtle;
    border-radius: 3px;
    padding: 3px 8px;
    font-size: 11px;
}
QLabel#FrameProfilerStagesFooter {
    background-color: @bgElevated;
    color: @textSecondary;
    border-top: 1px solid @borderSubtle;
    padding: 3px 6px;
    font-size: 11px;
}

#SceneSettingsPage, #SceneSettingsContent, #SceneSettingsPage QScrollArea,
#SceneSettingsPage QScrollArea > QWidget, #SceneSettingsPage QScrollArea > QWidget > QWidget {
    background: @bgPanel; border: none;
}
#SceneSettingsPage QLabel#SceneSettingsTitle {
    font-size: 16px; font-weight: 600; color: @textPrimary;
}
#SceneSettingsPage QLabel[settingsHeading="true"] {
    color: @textPrimary; font-size: 14px; font-weight: 600;
}
QWidget#SceneSettingsNavigation {
    background: @bgChrome; border: none; border-right: 1px solid @borderSubtle;
}
QWidget#SceneSettingsNavigation[compact="true"] {
    border-right: none; border-bottom: 1px solid @borderSubtle;
}
#SceneSettingsNavigation QPushButton {
    background: transparent; color: @textSecondary; border: 1px solid transparent;
    border-left: 2px solid transparent; border-radius: 0; text-align: left; padding: 0 8px; min-height: 26px;
}
#SceneSettingsNavigation QPushButton:hover { background: @bgHover; }
#SceneSettingsNavigation QPushButton:checked {
    background: @bgSelection; color: @textPrimary; border-left-color: @accentPrimary;
}
#SceneSettingsNavigation[compact="true"] QPushButton { border-left: 1px solid transparent; border-bottom: 2px solid transparent; }
#SceneSettingsNavigation[compact="true"] QPushButton:checked { border-bottom-color: @accentPrimary; }
#SceneSettingsNavigation QPushButton:focus, #SceneSettingsNavigation[compact="true"] QPushButton:focus {
    border-color: @accentPrimary;
}
#SceneSettingsPage QCheckBox:focus { color: @accentPrimary; }
#SceneSettingsPage QCheckBox::indicator:disabled:checked { background: @bgSelection; border-color: @accentPrimary; }
#SceneSettingsPage QDoubleSpinBox:disabled, #SceneSettingsPage QComboBox:disabled { color: @textSecondary; }
#SceneEnvironmentActions { background: @bgPanel; border-top: 1px solid @borderSubtle; }
QToolButton#SceneSettingsEntry {
    border: none; border-radius: 0; background: transparent; color: @textPrimary;
    text-align: left; padding: 0 4px;
}
QToolButton#SceneSettingsEntry:hover, QToolButton#SceneSettingsEntry:focus { background: @bgHover; }
QToolButton#InspectorMore, QToolButton#InspectorComponentMore {
    border: none; background: transparent; padding: 0;
}
QToolButton#InspectorMore:hover, QToolButton#InspectorComponentMore:hover { background: @bgHover; }
QToolButton#InspectorMore::menu-indicator, QToolButton#InspectorComponentMore::menu-indicator { image: none; width: 0; }
QPushButton[scriptAction="true"] { padding: 0; min-height: 0; }
QTreeWidget#SkeletonTree::item { height: 22px; padding: 0; }

#AssetsBrowserSplitter::handle { background: @borderSubtle; width: 1px; }
#AssetsBrowserSplitter::handle:hover { background: @accentPrimary; }
QTreeView#AssetsFolderTree, QListView#AssetsContentView { background: @bgPanel; border: none; padding: 0; }
QTreeView#AssetsFolderTree::item { height: 22px; padding: 0 3px; }
QWidget#AssetsBreadcrumb { background: @bgChrome; }
#AssetsBreadcrumb QToolButton, QToolButton#AssetsViewMode, QToolButton#AssetsBack, QToolButton#AssetsForward, QToolButton#AssetsUp {
    background: transparent; border: none; padding: 1px 3px; color: @textPrimary;
}
#AssetsBreadcrumb QToolButton:hover, QToolButton#AssetsViewMode:hover, QToolButton#AssetsBack:hover, QToolButton#AssetsForward:hover, QToolButton#AssetsUp:hover { background: @bgHover; }
QToolButton#AssetsViewMode::menu-indicator { image: none; width: 0; }
QLineEdit#AssetsImportDestination, QLineEdit#AssetsCreateDestination { color: @textPrimary; background: @bgInput; }
)QSS");

    const struct Replacement
    {
        const char* token;
        const char* value;
    } replacements[] = {
        {"@bgChrome", Colors::bgChrome},
        {"@bgPanel", Colors::bgPanel},
        {"@bgCanvas", Colors::bgCanvas},
        {"@bgElevated", Colors::bgElevated},
        {"@bgInputAlt", Colors::bgInputAlt},
        {"@bgInput", Colors::bgInput},
        {"@borderSubtle", Colors::borderSubtle},
        {"@borderControl", Colors::borderControl},
        {"@borderFocus", Colors::borderFocus},
        {"@bgHover", Colors::bgHover},
        {"@bgPressed", Colors::bgPressed},
        {"@bgSelectionHover", Colors::bgSelectionHover},
        {"@bgSelection", Colors::bgSelection},
        {"@accentPrimaryHover", Colors::accentPrimaryHover},
        {"@accentPrimaryPressed", Colors::accentPrimaryPressed},
        {"@accentPrimary", Colors::accentPrimary},
        {"@accentSecondary", Colors::accentSecondary},
        {"@accentAI", Colors::accentAI},
        {"@accentPlayModeHover", Colors::accentPlayModeHover},
        {"@accentPlayMode", Colors::accentPlayMode},
        {"@textPrimary", Colors::textPrimary},
        {"@textBright", Colors::textBright},
        {"@textSecondary", Colors::textSecondary},
        {"@textMuted", Colors::textMuted},
        {"@textOnAccent", Colors::textOnAccent},
        {"@statusError", Colors::statusError},
        {"@statusWarn", Colors::statusWarn},
        {"@statusSuccess", Colors::statusSuccess},
        {"@closeHoverBg", Colors::closeHoverBg},
        {"@axisX", Colors::axisX},
        {"@axisY", Colors::axisY},
        {"@axisZ", Colors::axisZ},
        {"@axisW", Colors::axisW},
        {"@scrollbarThumbPressed", Colors::scrollbarThumbPressed},
        {"@scrollbarThumbHover", Colors::scrollbarThumbHover},
        {"@scrollbarThumb", Colors::scrollbarThumb},
    };

    for (const Replacement& r : replacements)
        qss.replace(QString::fromLatin1(r.token), QString::fromLatin1(r.value));

    return qss;
}

inline void refreshComboPopupWidth(
    QComboBox* combo,
    const int maxPopupWidth = 420)
{
    if (combo == nullptr)
        return;
    if (QAbstractItemView* popupView = combo->view())
    {
        const int clampedMax = std::clamp(maxPopupWidth, 160, 420);
        const int contentWidth = popupView->sizeHintForColumn(0);
        if (contentWidth > 0)
            popupView->setMinimumWidth(std::min(contentWidth + 28, clampedMax));
    }
}

inline void configureComboBox(
    QComboBox* combo,
    const int maxVisibleItems = 12,
    const int maxPopupWidth = 420)
{
    if (combo == nullptr)
        return;
    combo->setMaxVisibleItems(maxVisibleItems);
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(6);
    combo->setMinimumWidth(0);
    if (QAbstractItemView* popupView = combo->view())
    {
        popupView->setTextElideMode(Qt::ElideRight);
        popupView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }
    refreshComboPopupWidth(combo, maxPopupWidth);
}

inline void formatAssetComboLabels(
    QComboBox* combo,
    const int startIndex = 1,
    const int maxPopupWidth = 420)
{
    if (combo == nullptr)
        return;

    const int count = combo->count();
    const int begin = std::clamp(startIndex, 0, count);
    const int n = count - begin;
    if (n > 0)
    {
        QStringList fullPaths;
        QStringList shortNames;
        QStringList shortLowers;
        QStringList parent1s;
        QStringList parent2s;
        fullPaths.reserve(n);
        shortNames.reserve(n);
        shortLowers.reserve(n);
        parent1s.reserve(n);
        parent2s.reserve(n);

        for (int i = begin; i < count; ++i)
        {
            const QString raw = combo->itemText(i);
            const QString dataStr = combo->itemData(i).toString();
            const bool isPlaceholder = dataStr.isEmpty()
                || raw.startsWith(QStringLiteral("[Missing]"))
                || raw.startsWith(QStringLiteral("Missing"))
                || raw.startsWith(QString::fromUtf8("缺失"));
            if (isPlaceholder)
            {
                if (combo->itemData(i, Qt::ToolTipRole).toString().isEmpty())
                    combo->setItemData(i, raw, Qt::ToolTipRole);
                fullPaths.append(QString{});
                shortNames.append(QString{});
                shortLowers.append(QString{});
                parent1s.append(QString{});
                parent2s.append(QString{});
                continue;
            }
            const QString normalized = QString(raw).replace(QLatin1Char('\\'), QLatin1Char('/'));
            const QStringList parts = normalized.split(QLatin1Char('/'), Qt::SkipEmptyParts);
            const QString shortName = parts.isEmpty() ? normalized : parts.last();
            const QString p1 = parts.size() >= 2 ? parts[parts.size() - 2] : QString{};
            const QString p2 = parts.size() >= 3 ? (parts[parts.size() - 3] + QLatin1Char('/') + p1) : QString{};
            fullPaths.append(normalized);
            shortNames.append(shortName);
            shortLowers.append(shortName.toLower());
            parent1s.append(p1);
            parent2s.append(p2);
        }

        for (int k = 0; k < n; ++k)
        {
            if (fullPaths[k].isEmpty())
                continue;
            int sameShort = 0;
            int sameParent1 = 0;
            const QString& key = shortLowers[k];
            const QString p1Lower = parent1s[k].toLower();
            for (int j = 0; j < n; ++j)
            {
                if (fullPaths[j].isEmpty() || shortLowers[j] != key)
                    continue;
                ++sameShort;
                if (!p1Lower.isEmpty() && parent1s[j].toLower() == p1Lower)
                    ++sameParent1;
            }
            QString display = shortNames[k];
            if (sameShort > 1 && !parent1s[k].isEmpty())
            {
                const QString& ctx = (sameParent1 > 1 && !parent2s[k].isEmpty()) ? parent2s[k] : parent1s[k];
                display = QStringLiteral("%1 (%2)").arg(shortNames[k], ctx);
            }
            combo->setItemText(begin + k, display);
            combo->setItemData(begin + k, fullPaths[k], Qt::ToolTipRole);
        }
    }

    const QString initTip = combo->currentData(Qt::ToolTipRole).toString();
    combo->setToolTip(initTip.isEmpty() ? combo->currentText() : initTip);

    if (!combo->property("arcAssetTooltipWired").toBool())
    {
        combo->setProperty("arcAssetTooltipWired", true);
        QObject::connect(combo, &QComboBox::currentIndexChanged, combo, [combo](int) {
            const QString tip = combo->currentData(Qt::ToolTipRole).toString();
            combo->setToolTip(tip.isEmpty() ? combo->currentText() : tip);
        });
    }

    refreshComboPopupWidth(combo, maxPopupWidth);
}

class ComboArrowOverlay final : public QWidget
{
public:
    explicit ComboArrowOverlay(QComboBox* parent)
        : QWidget(parent)
        , combo_(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setStyleSheet(QStringLiteral("background: transparent; border: none;"));
        setFocusPolicy(Qt::NoFocus);
        setFixedSize(18, 18);
        if (combo_ != nullptr)
        {
            combo_->installEventFilter(this);
            reposition();
            show();
            raise();
        }
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == combo_ && event != nullptr)
        {
            switch (event->type())
            {
            case QEvent::Resize:
            case QEvent::Show:
            case QEvent::LayoutRequest:
                reposition();
                raise();
                update();
                break;
            case QEvent::Enter:
            case QEvent::Leave:
            case QEvent::EnabledChange:
            case QEvent::FocusIn:
            case QEvent::FocusOut:
                update();
                break;
            default:
                break;
            }
        }
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent*) override
    {
        if (combo_ == nullptr)
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const bool enabled = combo_->isEnabled();
        const bool popupOpen = combo_->view() != nullptr && combo_->view()->isVisible();
        const bool active = combo_->underMouse() || popupOpen;
        const QColor stroke = !enabled
            ? color(Colors::textMuted)
            : (active ? color(Colors::textBright) : color(Colors::textSecondary));

        QPen pen(stroke, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);

        const QPointF center = QRectF(rect()).center();
        const qreal halfW = 3.8;
        const qreal halfH = 2.0;
        const QPointF pts[3] = {
            {center.x() - halfW, center.y() - halfH},
            {center.x(), center.y() + halfH},
            {center.x() + halfW, center.y() - halfH},
        };
        painter.drawPolyline(pts, 3);
    }

private:
    void reposition()
    {
        if (combo_ == nullptr)
            return;
        const int x = std::max(0, combo_->width() - width() - 2);
        const int y = std::max(0, (combo_->height() - height()) / 2);
        move(x, y);
    }

    QComboBox* combo_ = nullptr;
};

class WheelGuardFilter final : public QObject
{
public:
    explicit WheelGuardFilter(QWidget* target)
        : QObject(target)
        , target_(target)
    {
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == target_ && target_ != nullptr && event != nullptr && event->type() == QEvent::Wheel)
        {
            QWidget* focusWidget = QApplication::focusWidget();
            if (focusWidget == nullptr && !event->spontaneous())
            {
                if (QWidget* win = target_->window())
                    focusWidget = win->focusWidget();
            }
            const bool focused = target_->hasFocus()
                || (focusWidget != nullptr && (focusWidget == target_ || target_->isAncestorOf(focusWidget)));
            if (!focused)
            {
                event->ignore();
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QWidget* target_ = nullptr;
};

class ArcThemeProxyStyle final : public QProxyStyle
{
public:
    explicit ArcThemeProxyStyle(QStyle* baseStyle)
        : QProxyStyle(baseStyle)
    {
    }

    void polish(QWidget* widget) override
    {
        QProxyStyle::polish(widget);
        if (auto* combo = qobject_cast<QComboBox*>(widget))
        {
            if (!combo->property("_arcArrowOverlay").toBool())
            {
                combo->setProperty("_arcArrowOverlay", true);
                new ComboArrowOverlay(combo);
            }
        }
        if (widget != nullptr
            && (qobject_cast<QAbstractSpinBox*>(widget) != nullptr
                || qobject_cast<QComboBox*>(widget) != nullptr
                || qobject_cast<QSlider*>(widget) != nullptr))
        {
            if (widget->focusPolicy() == Qt::WheelFocus)
                widget->setFocusPolicy(Qt::StrongFocus);
            if (!widget->property("_arcWheelGuard").toBool())
            {
                widget->setProperty("_arcWheelGuard", true);
                widget->installEventFilter(new WheelGuardFilter(widget));
            }
        }
    }

    void drawPrimitive(
        const PrimitiveElement element,
        const QStyleOption* option,
        QPainter* painter,
        const QWidget* widget = nullptr) const override
    {
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
};

inline void applyToApplication(QApplication& application)
{
    if (QStyle* fusion = QStyleFactory::create(QStringLiteral("Fusion")))
        application.setStyle(new ArcThemeProxyStyle(fusion));

    application.setFont(uiFont(Metrics::fontSizePx));
    application.setPalette(buildPalette());
    application.setStyleSheet(buildStyleSheet());
}
} // namespace Arc::Editor::Theme
