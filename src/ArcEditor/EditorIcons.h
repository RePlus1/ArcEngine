#pragma once

#include "EditorTheme.h"

#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QIcon>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRadialGradient>
#include <QRectF>
#include <QScreen>

#include <algorithm>
#include <cmath>

namespace Arc::Editor::Icons
{
enum class Id
{
    ArcMark,
    AiSparkle,

    // Panels & Activity Bar
    Hierarchy,
    Assets,
    Inspector,
    LevelBuilder,
    Console,
    Profiler,
    LogicGraph,
    Language,
    Settings,

    // Window & Layout Controls
    WinMinimize,
    WinMaximize,
    WinRestore,
    WinClose,
    ToggleLeftSidebar,
    ToggleBottomPanel,
    ToggleRightSidebar,
    SplitRight,
    SplitDown,
    MergeTabs,
    DockFloat,
    DockClose,
    ChevronUp,
    ChevronDown,
    ChevronRight,

    // File, Edit & Common Actions
    NewFile,
    OpenFolder,
    Save,
    Undo,
    Redo,
    Search,
    Refresh,
    Rebuild,
    Clear,
    Plus,
    Minus,
    Trash,
    MoreDots,
    Send,
    Check,
    Close,
    Filter,

    // Playback
    Play,
    Pause,
    Step,
    Stop,
    Replay,

    // Viewport & Gizmos
    SceneView,
    GameView,
    Move,
    Rotate,
    Scale,
    SpaceWorld,
    SpaceLocal,
    Cube3D,
    PrimitiveSphere,
    PrimitiveCylinder,
    PrimitiveCapsule,
    PrimitivePlane,
    PhysicsWireframe,

    // Entities & Asset Categories
    Entity,
    Folder,
    FolderOpen,
    SceneAsset,
    PrefabAsset,
    ScriptAsset,
    LogicGraphAsset,
    ModelAsset,
    TextureAsset,
    AudioAsset,
    MaterialAsset,
    SkeletonAsset,
    SkinnedMeshAsset,
    AnimationClipAsset,
    AnimationGraphAsset,
    FileGeneric,
};

inline qreal resolveDevicePixelRatio(qreal dpr = 0.0)
{
    if (dpr > 0.0)
        return dpr;
    if (QApplication::instance() != nullptr)
    {
        const qreal appDpr = qApp->devicePixelRatio();
        if (appDpr >= 1.0)
            return appDpr;
        if (QScreen* screen = QApplication::primaryScreen())
            return std::max<qreal>(1.0, screen->devicePixelRatio());
    }
    return 1.0;
}

inline QPainterPath makeFourPointStar(qreal cx, qreal cy, qreal outerR, qreal innerR)
{
    QPainterPath path;
    path.moveTo(cx, cy - outerR);
    path.lineTo(cx + innerR, cy - innerR);
    path.lineTo(cx + outerR, cy);
    path.lineTo(cx + innerR, cy + innerR);
    path.lineTo(cx, cy + outerR);
    path.lineTo(cx - innerR, cy + innerR);
    path.lineTo(cx - outerR, cy);
    path.lineTo(cx - innerR, cy - innerR);
    path.closeSubpath();
    return path;
}

// Reproduces packaging/icons/arc_icon_mark.svg (viewBox 0 0 64 64)
inline void paintArcIconMark(QPainter& painter, const QRectF& targetRect)
{
    if (targetRect.isEmpty())
        return;

    const qreal side = std::min(targetRect.width(), targetRect.height());
    const qreal offsetX = targetRect.left() + (targetRect.width() - side) * 0.5;
    const qreal offsetY = targetRect.top() + (targetRect.height() - side) * 0.5;
    const qreal dpr = painter.device() ? std::max<qreal>(1.0, painter.device()->devicePixelRatioF()) : 1.0;
    const int px = std::max(16, static_cast<int>(std::ceil(side * dpr)));

    // Render A-frame with orbital cutout into offscreen transparent image
    QImage layer(px, px, QImage::Format_ARGB32_Premultiplied);
    layer.fill(Qt::transparent);
    {
        QPainter lp(&layer);
        lp.setRenderHint(QPainter::Antialiasing, true);
        const qreal scale = static_cast<qreal>(px) / 64.0;
        lp.scale(scale, scale);

        QLinearGradient aGrad(12.0, 54.0, 52.0, 10.0);
        aGrad.setColorAt(0.0, Theme::color(Theme::Colors::accentPrimary));
        aGrad.setColorAt(1.0, Theme::color(Theme::Colors::accentSecondary));

        QPainterPath aFrame;
        aFrame.moveTo(32.0, 9.0);
        aFrame.lineTo(12.0, 53.0);
        aFrame.lineTo(21.5, 53.0);
        aFrame.lineTo(32.0, 28.5);
        aFrame.lineTo(42.5, 53.0);
        aFrame.lineTo(52.0, 53.0);
        aFrame.closeSubpath();
        lp.fillPath(aFrame, aGrad);

        QPainterPath highlight;
        highlight.moveTo(32.0, 9.0);
        highlight.lineTo(12.0, 53.0);
        highlight.lineTo(16.8, 53.0);
        highlight.lineTo(32.0, 19.2);
        highlight.closeSubpath();
        lp.fillPath(highlight, QColor(255, 255, 255, 46));

        // Orbital cutout mask
        QPainterPath arcPath;
        arcPath.moveTo(9.0, 41.0);
        arcPath.cubicTo(17.0, 26.0, 35.0, 21.0, 53.0, 26.0);
        lp.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        QPen cutoutPen(Qt::black, 6.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        lp.strokePath(arcPath, cutoutPen);
    }

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(QRectF(offsetX, offsetY, side, side), layer);

    painter.translate(offsetX, offsetY);
    painter.scale(side / 64.0, side / 64.0);

    // Electric arc stroke
    QLinearGradient arcGrad(9.0, 41.0, 53.0, 26.0);
    arcGrad.setColorAt(0.0, Theme::color(Theme::Colors::accentPrimary));
    arcGrad.setColorAt(0.65, Theme::color(Theme::Colors::accentSecondary));
    arcGrad.setColorAt(1.0, Theme::color(Theme::Colors::accentPrimary));
    QPainterPath arcPath;
    arcPath.moveTo(9.0, 41.0);
    arcPath.cubicTo(17.0, 26.0, 35.0, 21.0, 53.0, 26.0);
    painter.strokePath(arcPath, QPen(QBrush(arcGrad), 4.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));

    // AI spark node
    painter.fillPath(makeFourPointStar(53.0, 26.0, 8.8, 2.2), Theme::color(Theme::Colors::accentSecondary));
    painter.fillPath(makeFourPointStar(53.0, 26.0, 4.8, 1.1), Qt::white);
    painter.restore();
}

// Reproduces packaging/icons/arc_app_icon.svg (viewBox 0 0 64 64)
inline void paintArcAppIcon(QPainter& painter, const QRectF& targetRect)
{
    if (targetRect.isEmpty())
        return;

    const qreal side = std::min(targetRect.width(), targetRect.height());
    const qreal offsetX = targetRect.left() + (targetRect.width() - side) * 0.5;
    const qreal offsetY = targetRect.top() + (targetRect.height() - side) * 0.5;

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(offsetX, offsetY);
    painter.scale(side / 64.0, side / 64.0);

    // Rounded app tile background
    QRadialGradient bgGlow(32.0, 18.0, 46.0);
    bgGlow.setColorAt(0.0, QColor("#1E293B"));
    bgGlow.setColorAt(1.0, QColor("#11151D"));

    QLinearGradient bgBorder(6.0, 4.0, 58.0, 60.0);
    bgBorder.setColorAt(0.0, QColor("#384963"));
    bgBorder.setColorAt(1.0, QColor("#202836"));

    QPainterPath tile;
    tile.addRoundedRect(QRectF(3.0, 3.0, 58.0, 58.0), 14.0, 14.0);
    painter.fillPath(tile, bgGlow);
    painter.strokePath(tile, QPen(QBrush(bgBorder), 1.5));

    // Subtle ambient cyan glow
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(46, 168, 255, 23));
    painter.drawEllipse(QPointF(34.0, 30.0), 18.0, 18.0);

    // Geometric Engine 'A' frame
    QLinearGradient aGrad(15.0, 51.0, 49.0, 13.0);
    aGrad.setColorAt(0.0, Theme::color(Theme::Colors::accentPrimary));
    aGrad.setColorAt(1.0, Theme::color(Theme::Colors::accentSecondary));

    QPainterPath aFrame;
    aFrame.moveTo(31.5, 12.5);
    aFrame.lineTo(14.5, 50.5);
    aFrame.lineTo(22.8, 50.5);
    aFrame.lineTo(31.5, 30.0);
    aFrame.lineTo(40.2, 50.5);
    aFrame.lineTo(48.5, 50.5);
    aFrame.closeSubpath();
    painter.fillPath(aFrame, aGrad);

    QPainterPath highlight;
    highlight.moveTo(31.5, 12.5);
    highlight.lineTo(14.5, 50.5);
    highlight.lineTo(18.5, 50.5);
    highlight.lineTo(31.5, 21.5);
    highlight.closeSubpath();
    painter.fillPath(highlight, QColor(255, 255, 255, 41));

    // Orbital cutout shadow + electric arc
    QPainterPath arcPath;
    arcPath.moveTo(12.0, 40.5);
    arcPath.cubicTo(19.2, 27.5, 34.8, 23.2, 50.5, 27.5);
    painter.strokePath(arcPath, QPen(QColor("#11151D"), 6.6, Qt::SolidLine, Qt::RoundCap));

    QLinearGradient arcGrad(12.0, 40.0, 51.0, 27.0);
    arcGrad.setColorAt(0.0, Theme::color(Theme::Colors::accentPrimary));
    arcGrad.setColorAt(0.55, Theme::color(Theme::Colors::accentSecondary));
    arcGrad.setColorAt(1.0, QColor("#A5FFF5"));
    painter.strokePath(arcPath, QPen(QBrush(arcGrad), 4.2, Qt::SolidLine, Qt::RoundCap));

    // AI spark node
    painter.fillPath(makeFourPointStar(50.5, 27.5, 7.7, 1.9), Qt::white);
    painter.restore();
}

// Reproduces packaging/icons/arc_logo_horizontal.svg (viewBox 0 0 280 64)
inline void paintArcLogoHorizontal(QPainter& painter, const QRectF& targetRect)
{
    if (targetRect.isEmpty())
        return;

    const qreal scale = std::min(targetRect.width() / 280.0, targetRect.height() / 64.0);
    const qreal drawW = 280.0 * scale;
    const qreal drawH = 64.0 * scale;
    const qreal offsetX = targetRect.left() + (targetRect.width() - drawW) * 0.5;
    const qreal offsetY = targetRect.top() + (targetRect.height() - drawH) * 0.5;

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    paintArcIconMark(painter, QRectF(offsetX + 4.0 * scale, offsetY, 64.0 * scale, 64.0 * scale));

    painter.translate(offsetX, offsetY);
    painter.scale(scale, scale);

    QFont arcFont(QStringLiteral("Segoe UI"));
    arcFont.setPixelSize(32);
    arcFont.setWeight(QFont::ExtraBold);
    arcFont.setLetterSpacing(QFont::AbsoluteSpacing, -0.6);

    QFont engineFont(QStringLiteral("Segoe UI"));
    engineFont.setPixelSize(32);
    engineFont.setWeight(QFont::Normal);
    engineFont.setLetterSpacing(QFont::AbsoluteSpacing, -0.6);

    const QString arcText = QStringLiteral("Arc");
    const QString engineText = QStringLiteral("Engine");
    const qreal baselineY = 43.0;
    const qreal startX = 76.0;

    painter.setFont(arcFont);
    painter.setPen(Theme::color(Theme::Colors::accentPrimary));
    painter.drawText(QPointF(startX, baselineY), arcText);

    const qreal arcWidth = QFontMetricsF(arcFont).horizontalAdvance(arcText);
    painter.setFont(engineFont);
    painter.setPen(Theme::color(Theme::Colors::textBright));
    painter.drawText(QPointF(startX + arcWidth, baselineY), engineText);
    painter.restore();
}

inline QPixmap arcIconMarkPixmap(int logicalSize, qreal dpr = 0.0)
{
    const qreal ratio = resolveDevicePixelRatio(dpr);
    const int px = std::max(1, static_cast<int>(std::round(logicalSize * ratio)));
    QPixmap pm(px, px);
    pm.setDevicePixelRatio(ratio);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paintArcIconMark(p, QRectF(0, 0, logicalSize, logicalSize));
    return pm;
}

inline QPixmap arcAppIconPixmap(int logicalSize, qreal dpr = 0.0)
{
    const qreal ratio = resolveDevicePixelRatio(dpr);
    const int px = std::max(1, static_cast<int>(std::round(logicalSize * ratio)));
    QPixmap pm(px, px);
    pm.setDevicePixelRatio(ratio);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paintArcAppIcon(p, QRectF(0, 0, logicalSize, logicalSize));
    return pm;
}

inline QPixmap arcLogoHorizontalPixmap(int logicalHeight, qreal dpr = 0.0)
{
    const qreal ratio = resolveDevicePixelRatio(dpr);
    const int logicalWidth = static_cast<int>(std::round(logicalHeight * (280.0 / 64.0)));
    const int pxW = std::max(1, static_cast<int>(std::round(logicalWidth * ratio)));
    const int pxH = std::max(1, static_cast<int>(std::round(logicalHeight * ratio)));
    QPixmap pm(pxW, pxH);
    pm.setDevicePixelRatio(ratio);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paintArcLogoHorizontal(p, QRectF(0, 0, logicalWidth, logicalHeight));
    return pm;
}

inline QIcon appWindowIcon()
{
    // Read-only reuse of packaged ArcEngine.ico when discoverable, otherwise crisp vector fallback.
    if (QCoreApplication::instance() != nullptr)
    {
        QDir dir(QCoreApplication::applicationDirPath());
        for (int depth = 0; depth < 6; ++depth)
        {
            const QString icoPath = dir.filePath(QStringLiteral("packaging/icons/ArcEngine.ico"));
            if (QFileInfo::exists(icoPath))
            {
                QIcon packaged(icoPath);
                if (!packaged.isNull())
                    return packaged;
            }
            if (!dir.cdUp())
                break;
        }
    }

    QIcon icon;
    for (int size : {16, 24, 32, 48, 64, 128, 256})
        icon.addPixmap(arcAppIconPixmap(size, 1.0));
    return icon;
}

// Draws a 24x24 normalized crisp linear vector icon
inline void paintIcon(QPainter& painter, Id id, const QRectF& rect, const QColor& color)
{
    if (rect.isEmpty())
        return;

    if (id == Id::ArcMark)
    {
        paintArcIconMark(painter, rect);
        return;
    }

    const qreal side = std::min(rect.width(), rect.height());
    const qreal offsetX = rect.left() + (rect.width() - side) * 0.5;
    const qreal offsetY = rect.top() + (rect.height() - side) * 0.5;

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(offsetX, offsetY);
    painter.scale(side / 24.0, side / 24.0);

    QPen strokePen(color, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(strokePen);
    painter.setBrush(Qt::NoBrush);

    auto strokePath = [&](const QPainterPath& path) {
        painter.strokePath(path, strokePen);
    };

    switch (id)
    {
    case Id::AiSparkle:
    {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawPath(makeFourPointStar(12.0, 12.0, 8.5, 2.3));
        painter.drawPath(makeFourPointStar(18.8, 5.2, 3.0, 0.8));
        break;
    }
    case Id::Hierarchy:
    {
        painter.drawRoundedRect(QRectF(3.5, 3.5, 6.0, 4.5), 1.0, 1.0);
        painter.drawRoundedRect(QRectF(12.5, 9.8, 8.0, 4.4), 1.0, 1.0);
        painter.drawRoundedRect(QRectF(12.5, 16.5, 8.0, 4.4), 1.0, 1.0);
        QPainterPath lines;
        lines.moveTo(6.5, 8.0);
        lines.lineTo(6.5, 18.7);
        lines.lineTo(12.5, 18.7);
        lines.moveTo(6.5, 12.0);
        lines.lineTo(12.5, 12.0);
        strokePath(lines);
        break;
    }
    case Id::Assets:
    case Id::Folder:
    {
        QPainterPath p;
        p.moveTo(3.0, 6.5);
        p.lineTo(9.0, 6.5);
        p.lineTo(11.0, 8.8);
        p.lineTo(20.5, 8.8);
        p.lineTo(20.5, 18.8);
        p.lineTo(3.0, 18.8);
        p.closeSubpath();
        strokePath(p);
        break;
    }
    case Id::FolderOpen:
    {
        QPainterPath p;
        p.moveTo(3.0, 6.5);
        p.lineTo(8.8, 6.5);
        p.lineTo(10.8, 8.8);
        p.lineTo(19.5, 8.8);
        p.lineTo(19.5, 11.2);
        p.moveTo(3.0, 6.5);
        p.lineTo(3.0, 18.5);
        p.lineTo(18.8, 18.5);
        p.lineTo(21.2, 11.2);
        p.lineTo(6.2, 11.2);
        p.lineTo(3.0, 18.5);
        strokePath(p);
        break;
    }
    case Id::Inspector:
    {
        painter.drawLine(QPointF(4.0, 7.0), QPointF(20.0, 7.0));
        painter.drawLine(QPointF(4.0, 12.0), QPointF(20.0, 12.0));
        painter.drawLine(QPointF(4.0, 17.0), QPointF(20.0, 17.0));
        painter.setBrush(Theme::color(Theme::Colors::bgChrome));
        painter.drawEllipse(QPointF(9.0, 7.0), 2.1, 2.1);
        painter.drawEllipse(QPointF(15.5, 12.0), 2.1, 2.1);
        painter.drawEllipse(QPointF(10.5, 17.0), 2.1, 2.1);
        break;
    }
    case Id::LevelBuilder:
    {
        // Isometric cube / block builder
        QPainterPath p;
        p.moveTo(12.0, 3.2);
        p.lineTo(20.0, 7.5);
        p.lineTo(20.0, 16.5);
        p.lineTo(12.0, 20.8);
        p.lineTo(4.0, 16.5);
        p.lineTo(4.0, 7.5);
        p.closeSubpath();
        p.moveTo(12.0, 12.0);
        p.lineTo(12.0, 20.8);
        p.moveTo(12.0, 12.0);
        p.lineTo(4.0, 7.5);
        p.moveTo(12.0, 12.0);
        p.lineTo(20.0, 7.5);
        strokePath(p);
        break;
    }
    case Id::Console:
    {
        painter.drawRoundedRect(QRectF(3.0, 4.5, 18.0, 15.0), 2.0, 2.0);
        QPainterPath prompt;
        prompt.moveTo(6.8, 9.2);
        prompt.lineTo(10.2, 12.0);
        prompt.lineTo(6.8, 14.8);
        prompt.moveTo(12.2, 14.8);
        prompt.lineTo(16.8, 14.8);
        strokePath(prompt);
        break;
    }
    case Id::LogicGraph:
    case Id::LogicGraphAsset:
    {
        painter.drawRoundedRect(QRectF(3.0, 4.5, 6.2, 5.2), 1.4, 1.4);
        painter.drawRoundedRect(QRectF(14.8, 4.5, 6.2, 5.2), 1.4, 1.4);
        painter.drawRoundedRect(QRectF(14.8, 14.3, 6.2, 5.2), 1.4, 1.4);
        QPainterPath wire;
        wire.moveTo(9.2, 7.1);
        wire.lineTo(14.8, 7.1);
        wire.moveTo(9.2, 7.1);
        wire.cubicTo(12.0, 7.1, 11.5, 16.9, 14.8, 16.9);
        strokePath(wire);
        break;
    }
    case Id::Language:
    case Id::SpaceWorld:
    {
        painter.drawEllipse(QPointF(12.0, 12.0), 8.2, 8.2);
        painter.drawEllipse(QPointF(12.0, 12.0), 3.8, 8.2);
        painter.drawLine(QPointF(4.0, 9.2), QPointF(20.0, 9.2));
        painter.drawLine(QPointF(4.0, 14.8), QPointF(20.0, 14.8));
        break;
    }
    case Id::SpaceLocal:
    {
        // Compact cube outline with local X/Y/Z axis arrows
        painter.drawRoundedRect(QRectF(4.5, 11.5, 8.0, 8.0), 1.2, 1.2);
        QPainterPath axes;
        // Y axis (up)
        axes.moveTo(8.5, 11.5);
        axes.lineTo(8.5, 4.2);
        axes.moveTo(6.3, 6.4);
        axes.lineTo(8.5, 4.2);
        axes.lineTo(10.7, 6.4);
        // X axis (right)
        axes.moveTo(12.5, 15.5);
        axes.lineTo(19.8, 15.5);
        axes.moveTo(17.6, 13.3);
        axes.lineTo(19.8, 15.5);
        axes.lineTo(17.6, 17.7);
        // Z axis (diagonal)
        axes.moveTo(12.5, 11.5);
        axes.lineTo(17.8, 6.8);
        strokePath(axes);
        break;
    }
    case Id::Settings:
    {
        painter.drawEllipse(QPointF(12.0, 12.0), 3.2, 3.2);
        painter.drawEllipse(QPointF(12.0, 12.0), 6.6, 6.6);
        for (int i = 0; i < 8; ++i)
        {
            const qreal angle = i * 3.14159265358979323846 / 4.0;
            const qreal c = std::cos(angle);
            const qreal s = std::sin(angle);
            painter.drawLine(QPointF(12.0 + c * 6.8, 12.0 + s * 6.8),
                             QPointF(12.0 + c * 9.0, 12.0 + s * 9.0));
        }
        break;
    }
    case Id::WinMinimize:
    {
        painter.drawLine(QPointF(5.5, 12.0), QPointF(18.5, 12.0));
        break;
    }
    case Id::WinMaximize:
    {
        painter.drawRect(QRectF(5.5, 5.5, 13.0, 13.0));
        break;
    }
    case Id::WinRestore:
    {
        painter.drawRect(QRectF(5.0, 8.0, 10.5, 10.5));
        QPainterPath back;
        back.moveTo(8.5, 8.0);
        back.lineTo(8.5, 5.0);
        back.lineTo(19.0, 5.0);
        back.lineTo(19.0, 15.5);
        back.lineTo(15.5, 15.5);
        strokePath(back);
        break;
    }
    case Id::WinClose:
    case Id::DockClose:
    case Id::Close:
    {
        painter.drawLine(QPointF(6.5, 6.5), QPointF(17.5, 17.5));
        painter.drawLine(QPointF(17.5, 6.5), QPointF(6.5, 17.5));
        break;
    }
    case Id::ToggleLeftSidebar:
    {
        painter.drawRoundedRect(QRectF(3.5, 4.5, 17.0, 15.0), 1.8, 1.8);
        painter.drawLine(QPointF(9.0, 4.5), QPointF(9.0, 19.5));
        painter.fillRect(QRectF(4.3, 5.3, 4.0, 13.4), QColor(color.red(), color.green(), color.blue(), 90));
        break;
    }
    case Id::ToggleBottomPanel:
    {
        painter.drawRoundedRect(QRectF(3.5, 4.5, 17.0, 15.0), 1.8, 1.8);
        painter.drawLine(QPointF(3.5, 14.2), QPointF(20.5, 14.2));
        painter.fillRect(QRectF(4.3, 14.8, 15.4, 3.9), QColor(color.red(), color.green(), color.blue(), 90));
        break;
    }
    case Id::ToggleRightSidebar:
    {
        painter.drawRoundedRect(QRectF(3.5, 4.5, 17.0, 15.0), 1.8, 1.8);
        painter.drawLine(QPointF(15.0, 4.5), QPointF(15.0, 19.5));
        painter.fillRect(QRectF(15.7, 5.3, 4.0, 13.4), QColor(color.red(), color.green(), color.blue(), 90));
        break;
    }
    case Id::SplitRight:
    {
        painter.drawRoundedRect(QRectF(3.5, 4.5, 17.0, 15.0), 1.8, 1.8);
        painter.drawLine(QPointF(12.0, 4.5), QPointF(12.0, 19.5));
        break;
    }
    case Id::SplitDown:
    {
        painter.drawRoundedRect(QRectF(3.5, 4.5, 17.0, 15.0), 1.8, 1.8);
        painter.drawLine(QPointF(3.5, 12.0), QPointF(20.5, 12.0));
        break;
    }
    case Id::MergeTabs:
    {
        painter.drawRoundedRect(QRectF(3.5, 4.5, 17.0, 15.0), 1.8, 1.8);
        painter.drawLine(QPointF(3.5, 9.0), QPointF(20.5, 9.0));
        painter.drawLine(QPointF(11.0, 4.5), QPointF(11.0, 9.0));
        break;
    }
    case Id::DockFloat:
    {
        painter.drawRect(QRectF(4.5, 8.5, 11.0, 10.5));
        QPainterPath p;
        p.moveTo(9.0, 8.5);
        p.lineTo(9.0, 5.0);
        p.lineTo(19.5, 5.0);
        p.lineTo(19.5, 15.0);
        p.lineTo(15.5, 15.0);
        strokePath(p);
        break;
    }
    case Id::ChevronUp:
    {
        QPainterPath p;
        p.moveTo(6.5, 15.0);
        p.lineTo(12.0, 9.0);
        p.lineTo(17.5, 15.0);
        strokePath(p);
        break;
    }
    case Id::ChevronDown:
    {
        QPainterPath p;
        p.moveTo(6.5, 9.0);
        p.lineTo(12.0, 15.0);
        p.lineTo(17.5, 9.0);
        strokePath(p);
        break;
    }
    case Id::ChevronRight:
    {
        QPainterPath p;
        p.moveTo(9.0, 6.5);
        p.lineTo(15.0, 12.0);
        p.lineTo(9.0, 17.5);
        strokePath(p);
        break;
    }
    case Id::NewFile:
    case Id::FileGeneric:
    {
        QPainterPath p;
        p.moveTo(6.0, 3.5);
        p.lineTo(14.0, 3.5);
        p.lineTo(18.5, 8.0);
        p.lineTo(18.5, 20.5);
        p.lineTo(6.0, 20.5);
        p.closeSubpath();
        p.moveTo(14.0, 3.5);
        p.lineTo(14.0, 8.0);
        p.lineTo(18.5, 8.0);
        strokePath(p);
        break;
    }
    case Id::OpenFolder:
    {
        QPainterPath p;
        p.moveTo(3.5, 7.0);
        p.lineTo(9.2, 7.0);
        p.lineTo(11.0, 9.2);
        p.lineTo(19.0, 9.2);
        p.lineTo(19.0, 11.5);
        p.moveTo(3.5, 7.0);
        p.lineTo(3.5, 18.5);
        p.lineTo(18.5, 18.5);
        p.lineTo(21.0, 11.5);
        p.lineTo(6.5, 11.5);
        p.lineTo(3.5, 18.5);
        strokePath(p);
        break;
    }
    case Id::Save:
    {
        QPainterPath p;
        p.moveTo(4.5, 4.0);
        p.lineTo(16.5, 4.0);
        p.lineTo(20.0, 7.5);
        p.lineTo(20.0, 20.0);
        p.lineTo(4.5, 20.0);
        p.closeSubpath();
        strokePath(p);
        painter.drawRect(QRectF(8.0, 4.0, 7.0, 5.2));
        painter.drawRect(QRectF(7.5, 13.0, 9.5, 7.0));
        break;
    }
    case Id::Undo:
    {
        QPainterPath p;
        p.moveTo(8.5, 6.5);
        p.lineTo(4.5, 10.5);
        p.lineTo(8.5, 14.5);
        p.moveTo(5.0, 10.5);
        p.lineTo(14.5, 10.5);
        p.cubicTo(18.0, 10.5, 19.5, 12.8, 19.5, 15.2);
        p.cubicTo(19.5, 17.5, 17.8, 19.0, 15.0, 19.0);
        p.lineTo(11.0, 19.0);
        strokePath(p);
        break;
    }
    case Id::Redo:
    {
        QPainterPath p;
        p.moveTo(15.5, 6.5);
        p.lineTo(19.5, 10.5);
        p.lineTo(15.5, 14.5);
        p.moveTo(19.0, 10.5);
        p.lineTo(9.5, 10.5);
        p.cubicTo(6.0, 10.5, 4.5, 12.8, 4.5, 15.2);
        p.cubicTo(4.5, 17.5, 6.2, 19.0, 9.0, 19.0);
        p.lineTo(13.0, 19.0);
        strokePath(p);
        break;
    }
    case Id::Search:
    {
        painter.drawEllipse(QPointF(10.0, 10.0), 6.5, 6.5);
        painter.drawLine(QPointF(14.8, 14.8), QPointF(20.5, 20.5));
        break;
    }
    case Id::Refresh:
    {
        QPainterPath p;
        p.arcMoveTo(QRectF(5.0, 5.0, 14.0, 14.0), 35.0);
        p.arcTo(QRectF(5.0, 5.0, 14.0, 14.0), 35.0, 290.0);
        strokePath(p);
        QPainterPath arrow;
        arrow.moveTo(17.5, 4.5);
        arrow.lineTo(19.0, 8.8);
        arrow.lineTo(14.5, 9.0);
        strokePath(arrow);
        break;
    }
    case Id::Rebuild:
    {
        // Stacked cache layers + rebuild lightning badge
        QPainterPath topLayer;
        topLayer.moveTo(11.0, 4.0);
        topLayer.lineTo(19.0, 7.5);
        topLayer.lineTo(11.0, 11.0);
        topLayer.lineTo(3.0, 7.5);
        topLayer.closeSubpath();
        strokePath(topLayer);

        QPainterPath midLayer;
        midLayer.moveTo(3.0, 11.5);
        midLayer.lineTo(11.0, 15.0);
        midLayer.lineTo(13.5, 13.9);
        strokePath(midLayer);

        QPainterPath botLayer;
        botLayer.moveTo(3.0, 15.5);
        botLayer.lineTo(11.0, 19.0);
        botLayer.lineTo(12.8, 18.2);
        strokePath(botLayer);

        QPainterPath bolt;
        bolt.moveTo(18.5, 11.5);
        bolt.lineTo(15.2, 16.0);
        bolt.lineTo(18.0, 16.0);
        bolt.lineTo(15.8, 20.8);
        strokePath(bolt);
        break;
    }
    case Id::Clear:
    case Id::Trash:
    {
        painter.drawLine(QPointF(4.5, 6.5), QPointF(19.5, 6.5));
        painter.drawLine(QPointF(9.5, 4.0), QPointF(14.5, 4.0));
        QPainterPath body;
        body.moveTo(6.5, 6.5);
        body.lineTo(7.5, 19.5);
        body.lineTo(16.5, 19.5);
        body.lineTo(17.5, 6.5);
        strokePath(body);
        painter.drawLine(QPointF(10.0, 10.0), QPointF(10.0, 16.5));
        painter.drawLine(QPointF(14.0, 10.0), QPointF(14.0, 16.5));
        break;
    }
    case Id::Plus:
    {
        painter.drawLine(QPointF(12.0, 5.0), QPointF(12.0, 19.0));
        painter.drawLine(QPointF(5.0, 12.0), QPointF(19.0, 12.0));
        break;
    }
    case Id::Minus:
    {
        painter.drawLine(QPointF(5.0, 12.0), QPointF(19.0, 12.0));
        break;
    }
    case Id::MoreDots:
    {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawEllipse(QPointF(6.0, 12.0), 1.6, 1.6);
        painter.drawEllipse(QPointF(12.0, 12.0), 1.6, 1.6);
        painter.drawEllipse(QPointF(18.0, 12.0), 1.6, 1.6);
        break;
    }
    case Id::Send:
    {
        QPainterPath p;
        p.moveTo(4.0, 11.5);
        p.lineTo(19.8, 4.5);
        p.lineTo(14.5, 19.8);
        p.lineTo(11.5, 13.5);
        p.closeSubpath();
        strokePath(p);
        painter.drawLine(QPointF(11.5, 13.5), QPointF(19.5, 4.8));
        break;
    }
    case Id::Check:
    {
        QPainterPath p;
        p.moveTo(5.0, 12.5);
        p.lineTo(10.0, 17.5);
        p.lineTo(19.5, 7.0);
        strokePath(p);
        break;
    }
    case Id::Filter:
    {
        QPainterPath p;
        p.moveTo(4.0, 5.5);
        p.lineTo(20.0, 5.5);
        p.lineTo(14.0, 12.5);
        p.lineTo(14.0, 18.8);
        p.lineTo(10.0, 16.8);
        p.lineTo(10.0, 12.5);
        p.closeSubpath();
        strokePath(p);
        break;
    }
    case Id::Play:
    {
        QPainterPath p;
        p.moveTo(7.0, 5.0);
        p.lineTo(19.0, 12.0);
        p.lineTo(7.0, 19.0);
        p.closeSubpath();
        painter.setBrush(color);
        painter.drawPath(p);
        break;
    }
    case Id::Pause:
    {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRoundedRect(QRectF(6.2, 5.2, 4.0, 13.6), 1.0, 1.0);
        painter.drawRoundedRect(QRectF(13.8, 5.2, 4.0, 13.6), 1.0, 1.0);
        break;
    }
    case Id::Step:
    {
        QPainterPath p;
        p.moveTo(5.5, 5.5);
        p.lineTo(14.5, 12.0);
        p.lineTo(5.5, 18.5);
        p.closeSubpath();
        painter.setBrush(color);
        painter.drawPath(p);
        painter.setPen(Qt::NoPen);
        painter.drawRoundedRect(QRectF(16.2, 5.5, 2.6, 13.0), 0.8, 0.8);
        break;
    }
    case Id::Stop:
    {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRoundedRect(QRectF(6.0, 6.0, 12.0, 12.0), 1.8, 1.8);
        break;
    }
    case Id::SceneView:
    {
        painter.drawRoundedRect(QRectF(3.5, 4.5, 17.0, 15.0), 2.0, 2.0);
        painter.drawLine(QPointF(3.5, 15.0), QPointF(20.5, 15.0));
        painter.drawLine(QPointF(12.0, 4.5), QPointF(12.0, 15.0));
        break;
    }
    case Id::GameView:
    {
        painter.drawRoundedRect(QRectF(3.0, 7.0, 18.0, 10.5), 4.5, 4.5);
        painter.drawLine(QPointF(7.0, 12.2), QPointF(10.5, 12.2));
        painter.drawLine(QPointF(8.75, 10.5), QPointF(8.75, 14.0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawEllipse(QPointF(15.2, 11.2), 1.1, 1.1);
        painter.drawEllipse(QPointF(17.5, 13.2), 1.1, 1.1);
        break;
    }
    case Id::Move:
    {
        painter.drawLine(QPointF(12.0, 3.8), QPointF(12.0, 20.2));
        painter.drawLine(QPointF(3.8, 12.0), QPointF(20.2, 12.0));
        QPainterPath arrows;
        arrows.moveTo(9.5, 6.3);
        arrows.lineTo(12.0, 3.8);
        arrows.lineTo(14.5, 6.3);
        arrows.moveTo(9.5, 17.7);
        arrows.lineTo(12.0, 20.2);
        arrows.lineTo(14.5, 17.7);
        arrows.moveTo(6.3, 9.5);
        arrows.lineTo(3.8, 12.0);
        arrows.lineTo(6.3, 14.5);
        arrows.moveTo(17.7, 9.5);
        arrows.lineTo(20.2, 12.0);
        arrows.lineTo(17.7, 14.5);
        strokePath(arrows);
        break;
    }
    case Id::Rotate:
    {
        QPainterPath p;
        p.arcMoveTo(QRectF(4.8, 4.8, 14.4, 14.4), 25.0);
        p.arcTo(QRectF(4.8, 4.8, 14.4, 14.4), 25.0, 275.0);
        strokePath(p);
        QPainterPath arrow;
        arrow.moveTo(18.0, 5.2);
        arrow.lineTo(19.2, 9.6);
        arrow.lineTo(14.8, 9.2);
        strokePath(arrow);
        break;
    }
    case Id::Scale:
    {
        painter.drawRect(QRectF(4.5, 11.5, 8.0, 8.0));
        QPainterPath p;
        p.moveTo(12.5, 11.5);
        p.lineTo(19.2, 4.8);
        p.moveTo(14.8, 4.8);
        p.lineTo(19.2, 4.8);
        p.lineTo(19.2, 9.2);
        strokePath(p);
        break;
    }
    case Id::Cube3D:
    case Id::ModelAsset:
    case Id::Entity:
    {
        QPainterPath p;
        p.moveTo(12.0, 3.5);
        p.lineTo(19.5, 7.7);
        p.lineTo(19.5, 16.3);
        p.lineTo(12.0, 20.5);
        p.lineTo(4.5, 16.3);
        p.lineTo(4.5, 7.7);
        p.closeSubpath();
        p.moveTo(12.0, 12.0);
        p.lineTo(12.0, 20.5);
        p.moveTo(12.0, 12.0);
        p.lineTo(4.5, 7.7);
        p.moveTo(12.0, 12.0);
        p.lineTo(19.5, 7.7);
        strokePath(p);
        break;
    }
    case Id::PhysicsWireframe:
    {
        QPen dashed = strokePen;
        dashed.setStyle(Qt::DashLine);
        painter.setPen(dashed);
        painter.drawRoundedRect(QRectF(4.5, 4.5, 15.0, 15.0), 2.0, 2.0);
        painter.setPen(strokePen);
        painter.drawEllipse(QPointF(12.0, 12.0), 3.6, 3.6);
        break;
    }
    case Id::SceneAsset:
    {
        painter.drawRoundedRect(QRectF(3.5, 5.0, 17.0, 14.0), 2.0, 2.0);
        QPainterPath mountain;
        mountain.moveTo(5.5, 16.0);
        mountain.lineTo(10.0, 10.5);
        mountain.lineTo(13.5, 14.0);
        mountain.lineTo(16.0, 11.5);
        mountain.lineTo(18.5, 16.0);
        strokePath(mountain);
        break;
    }
    case Id::PrefabAsset:
    {
        QPainterPath p;
        p.moveTo(12.0, 3.5);
        p.lineTo(19.5, 7.7);
        p.lineTo(19.5, 16.3);
        p.lineTo(12.0, 20.5);
        p.lineTo(4.5, 16.3);
        p.lineTo(4.5, 7.7);
        p.closeSubpath();
        painter.setBrush(QColor(color.red(), color.green(), color.blue(), 45));
        painter.drawPath(p);
        painter.drawLine(QPointF(12.0, 12.0), QPointF(12.0, 20.5));
        painter.drawLine(QPointF(12.0, 12.0), QPointF(4.5, 7.7));
        painter.drawLine(QPointF(12.0, 12.0), QPointF(19.5, 7.7));
        break;
    }
    case Id::ScriptAsset:
    {
        QPainterPath p;
        p.moveTo(8.5, 7.0);
        p.lineTo(4.0, 12.0);
        p.lineTo(8.5, 17.0);
        p.moveTo(15.5, 7.0);
        p.lineTo(20.0, 12.0);
        p.lineTo(15.5, 17.0);
        p.moveTo(13.2, 5.5);
        p.lineTo(10.8, 18.5);
        strokePath(p);
        break;
    }
    case Id::TextureAsset:
    {
        painter.drawRoundedRect(QRectF(4.0, 4.5, 16.0, 15.0), 2.0, 2.0);
        painter.drawEllipse(QPointF(9.0, 9.2), 1.6, 1.6);
        QPainterPath hills;
        hills.moveTo(5.0, 17.0);
        hills.lineTo(10.5, 12.0);
        hills.lineTo(13.8, 15.0);
        hills.lineTo(16.5, 12.5);
        hills.lineTo(19.0, 17.0);
        strokePath(hills);
        break;
    }
    case Id::AudioAsset:
    {
        QPainterPath speaker;
        speaker.moveTo(4.5, 9.5);
        speaker.lineTo(8.5, 9.5);
        speaker.lineTo(13.0, 5.5);
        speaker.lineTo(13.0, 18.5);
        speaker.lineTo(8.5, 14.5);
        speaker.lineTo(4.5, 14.5);
        speaker.closeSubpath();
        strokePath(speaker);
        QPainterPath waves;
        waves.arcMoveTo(QRectF(12.5, 8.5, 6.0, 7.0), -50.0);
        waves.arcTo(QRectF(12.5, 8.5, 6.0, 7.0), -50.0, 100.0);
        waves.arcMoveTo(QRectF(13.5, 6.0, 8.0, 12.0), -50.0);
        waves.arcTo(QRectF(13.5, 6.0, 8.0, 12.0), -50.0, 100.0);
        strokePath(waves);
        break;
    }
    case Id::MaterialAsset:
    {
        painter.drawEllipse(QPointF(12.0, 12.0), 7.8, 7.8);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(color.red(), color.green(), color.blue(), 60));
        painter.drawPie(QRectF(4.2, 4.2, 15.6, 15.6), 90 * 16, 180 * 16);
        break;
    }
    case Id::SkeletonAsset:
    {
        // Jointed bone silhouette
        painter.drawEllipse(QPointF(6.5, 6.5), 2.2, 2.2);
        painter.drawEllipse(QPointF(17.5, 17.5), 2.2, 2.2);
        painter.drawLine(QPointF(8.2, 8.2), QPointF(15.8, 15.8));
        painter.drawEllipse(QPointF(16.5, 7.5), 1.6, 1.6);
        painter.drawLine(QPointF(12.0, 12.0), QPointF(15.3, 8.7));
        break;
    }
    case Id::SkinnedMeshAsset:
    {
        // Mesh diamond with inner bone joint
        QPainterPath mesh;
        mesh.moveTo(12.0, 3.5);
        mesh.lineTo(20.0, 12.0);
        mesh.lineTo(12.0, 20.5);
        mesh.lineTo(4.0, 12.0);
        mesh.closeSubpath();
        strokePath(mesh);
        painter.drawEllipse(QPointF(12.0, 9.0), 1.5, 1.5);
        painter.drawEllipse(QPointF(12.0, 15.0), 1.5, 1.5);
        painter.drawLine(QPointF(12.0, 10.5), QPointF(12.0, 13.5));
        break;
    }
    case Id::AnimationClipAsset:
    {
        // Timeline wave with keyframes
        painter.drawLine(QPointF(3.5, 16.5), QPointF(20.5, 16.5));
        QPainterPath curve;
        curve.moveTo(4.5, 14.5);
        curve.cubicTo(8.5, 5.5, 15.5, 18.5, 19.5, 8.5);
        strokePath(curve);
        painter.drawEllipse(QPointF(4.5, 14.5), 1.4, 1.4);
        painter.drawEllipse(QPointF(12.0, 12.0), 1.4, 1.4);
        painter.drawEllipse(QPointF(19.5, 8.5), 1.4, 1.4);
        break;
    }
    case Id::AnimationGraphAsset:
    {
        // State machine nodes connected by directed arrows
        painter.drawRoundedRect(QRectF(3.0, 4.5, 7.0, 5.0), 1.4, 1.4);
        painter.drawRoundedRect(QRectF(14.0, 4.5, 7.0, 5.0), 1.4, 1.4);
        painter.drawRoundedRect(QRectF(8.5, 14.5, 7.0, 5.0), 1.4, 1.4);
        painter.drawLine(QPointF(10.0, 7.0), QPointF(14.0, 7.0));
        painter.drawLine(QPointF(7.0, 9.5), QPointF(10.5, 14.5));
        painter.drawLine(QPointF(17.0, 9.5), QPointF(13.5, 14.5));
        break;
    }
    case Id::PrimitiveSphere:
    {
        // Outer circle + horizontal equatorial ellipse
        painter.drawEllipse(QPointF(12.0, 12.0), 8.2, 8.2);
        painter.drawEllipse(QRectF(3.8, 8.8, 16.4, 6.4));
        break;
    }
    case Id::PrimitiveCylinder:
    {
        // Top/bottom ellipses + left/right vertical edges
        painter.drawEllipse(QRectF(5.0, 3.6, 14.0, 4.8));
        painter.drawLine(QPointF(5.0, 6.0), QPointF(5.0, 18.0));
        painter.drawLine(QPointF(19.0, 6.0), QPointF(19.0, 18.0));
        painter.drawArc(QRectF(5.0, 15.6, 14.0, 4.8), 180 * 16, 180 * 16);
        break;
    }
    case Id::PrimitiveCapsule:
    {
        // Top/bottom semicircles + left/right vertical edges + waist line
        painter.drawArc(QRectF(6.5, 3.0, 11.0, 9.0), 0, 180 * 16);
        painter.drawLine(QPointF(6.5, 7.5), QPointF(6.5, 16.5));
        painter.drawLine(QPointF(17.5, 7.5), QPointF(17.5, 16.5));
        painter.drawArc(QRectF(6.5, 12.0, 11.0, 9.0), 180 * 16, 180 * 16);
        painter.drawLine(QPointF(6.8, 12.0), QPointF(17.2, 12.0));
        break;
    }
    case Id::PrimitivePlane:
    {
        // Perspective parallelogram + center cross lines
        QPainterPath p;
        p.moveTo(6.5, 6.5);
        p.lineTo(20.5, 6.5);
        p.lineTo(17.5, 17.5);
        p.lineTo(3.5, 17.5);
        p.closeSubpath();
        p.moveTo(5.0, 12.0);
        p.lineTo(19.0, 12.0);
        p.moveTo(13.5, 6.5);
        p.lineTo(10.5, 17.5);
        strokePath(p);
        break;
    }
    case Id::Profiler:
    {
        // Compact frame pulse waveform inside subtle baseline
        QPainterPath p;
        p.moveTo(3.5, 14.5);
        p.lineTo(7.5, 14.5);
        p.lineTo(10.0, 6.5);
        p.lineTo(13.5, 17.5);
        p.lineTo(16.0, 11.0);
        p.lineTo(18.0, 14.5);
        p.lineTo(20.5, 14.5);
        strokePath(p);
        break;
    }
    case Id::Replay:
    {
        // Compact circular replay arrow
        painter.drawArc(QRectF(4.5, 4.5, 15.0, 15.0), 40 * 16, 285 * 16);
        QPainterPath head;
        head.moveTo(15.2, 4.2);
        head.lineTo(19.2, 5.2);
        head.lineTo(17.6, 8.8);
        strokePath(head);
        break;
    }
    case Id::ArcMark:
        break;
    }

    painter.restore();
}

inline QPixmap pixmap(
    Id id,
    int logicalSize = 16,
    const QColor& color = Theme::color(Theme::Colors::textPrimary),
    qreal dpr = 0.0)
{
    const qreal ratio = resolveDevicePixelRatio(dpr);
    const int px = std::max(1, static_cast<int>(std::round(logicalSize * ratio)));
    QPixmap pm(px, px);
    pm.setDevicePixelRatio(ratio);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paintIcon(p, id, QRectF(0, 0, logicalSize, logicalSize), color);
    return pm;
}

inline QIcon icon(
    Id id,
    int logicalSize = 16,
    const QColor& normalColor = Theme::color(Theme::Colors::textPrimary),
    const QColor& activeColor = Theme::color(Theme::Colors::textBright))
{
    QIcon result;
    const QColor disabledColor = Theme::color(Theme::Colors::textMuted);
    for (qreal ratio : {1.0, 2.0})
    {
        result.addPixmap(pixmap(id, logicalSize, normalColor, ratio), QIcon::Normal, QIcon::Off);
        result.addPixmap(pixmap(id, logicalSize, activeColor, ratio), QIcon::Active, QIcon::Off);
        result.addPixmap(pixmap(id, logicalSize, activeColor, ratio), QIcon::Normal, QIcon::On);
        result.addPixmap(pixmap(id, logicalSize, disabledColor, ratio), QIcon::Disabled, QIcon::Off);
    }
    return result;
}
} // namespace Arc::Editor::Icons
