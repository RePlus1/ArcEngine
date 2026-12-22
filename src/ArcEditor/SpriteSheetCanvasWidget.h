#pragma once

#include <Arc/Assets/SpriteSheet.h>

#include "EditorLanguage.h"
#include "EditorTheme.h"

#include <QColor>
#include <QFont>
#include <QHBoxLayout>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QRectF>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSize>
#include <QSpinBox>
#include <QString>
#include <QWheelEvent>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace Arc::Editor
{

// Header-only (no Q_OBJECT) interactive SpriteSheet canvas supporting zoom/pan,
// live grid preview overlay, pixel-snapped marquee creation, 8-handle resizing,
// moving, multi-select, deletion, and double-click frame append.
class SpriteSheetCanvasWidget final : public QWidget
{
public:
    std::function<void(const std::vector<Assets::SpriteSlice>&)> onSlicesChanged;
    std::function<void(const std::vector<int>&)> onSelectionChanged;
    std::function<void(int)> onSliceDoubleClicked;
    std::function<void()> onEditStarted;

    explicit SpriteSheetCanvasWidget(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setObjectName("FlipbookSheetCanvas");
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setMinimumSize(140, 120);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setEditable(const bool editable)
    {
        editable_ = editable;
    }

    void setImage(const QImage& img)
    {
        const bool sizeChanged = (img.size() != image_.size());
        image_ = img;
        cancelActiveDrag();
        if (sizeChanged || !hasFitted_)
        {
            pendingFit_ = true;
            if (width() > 8 && height() > 8)
                fitToView();
        }
        update();
    }

    [[nodiscard]] const QImage& image() const noexcept { return image_; }

    static constexpr int kSnapToGrid = -1;

    void setSlices(const std::vector<Assets::SpriteSlice>& slices)
    {
        slices_ = slices;
        selectedIndices_.clear();
        cancelActiveDrag();
        update();
    }

    void updateSliceAt(const int index, const Assets::SpriteSlice& slice)
    {
        if (index < 0 || static_cast<std::size_t>(index) >= slices_.size())
            return;
        slices_[static_cast<std::size_t>(index)] = slice;
        update();
    }

    void setHighlightUvRect(const std::optional<glm::vec4> uv)
    {
        highlightUvRect_ = uv;
        update();
    }

    [[nodiscard]] const std::vector<Assets::SpriteSlice>& slices() const noexcept { return slices_; }

    void setSelectedIndices(const std::vector<int>& indices)
    {
        selectedIndices_ = indices;
        pruneSelection();
        update();
    }

    [[nodiscard]] const std::vector<int>& selectedIndices() const noexcept { return selectedIndices_; }

    bool canMerge() const
    {
        return editable_ && !image_.isNull() && selectedIndices_.size() >= 2;
    }

    bool mergeSelection()
    {
        if (!canMerge()) return false;
        auto indices = selectedIndices_;
        std::sort(indices.begin(), indices.end());
        std::vector<Assets::SpriteSlice> parts;
        parts.reserve(indices.size());
        for (int i : indices)
            parts.push_back(slices_[static_cast<std::size_t>(i)]);
        const Assets::SpriteSheetImage sheet{static_cast<std::uint32_t>(image_.width()),
            static_cast<std::uint32_t>(image_.height()), {}};
        const auto merged = Assets::mergeSpriteSlices(sheet, parts);
        if (!merged) return false;

        // Compact in one pass so merging thousands of cells stays linear.
        std::vector<Assets::SpriteSlice> result;
        result.reserve(slices_.size() - indices.size() + 1);
        auto next = indices.begin();
        for (int i = 0; i < static_cast<int>(slices_.size()); ++i)
        {
            if (next != indices.end() && *next == i)
            {
                if (next == indices.begin()) result.push_back(*merged);
                ++next;
            }
            else
                result.push_back(std::move(slices_[static_cast<std::size_t>(i)]));
        }
        slices_ = std::move(result);
        selectedIndices_ = {indices.front()};
        cancelActiveDrag();
        notifySlicesChanged();
        notifySelectionChanged();
        update();
        return true;
    }

    void setSnapPixels(const int snap)
    {
        snapPixels_ = (snap < 0) ? kSnapToGrid : snap;
    }

    [[nodiscard]] int snapPixels() const noexcept { return snapPixels_; }

    void setGridPreview(
        const bool enabled,
        const int mode,
        const int cellW,
        const int cellH,
        const int cols,
        const int rows,
        const int margin,
        const int spacing)
    {
        gridPreviewEnabled_ = enabled;
        gridMode_ = mode;
        gridCellW_ = std::max(1, cellW);
        gridCellH_ = std::max(1, cellH);
        gridCols_ = std::max(1, cols);
        gridRows_ = std::max(1, rows);
        gridMargin_ = std::max(0, margin);
        gridSpacing_ = std::max(0, spacing);
        update();
    }

    void fitToView()
    {
        if (image_.isNull() || image_.width() <= 0 || image_.height() <= 0 || width() <= 8 || height() <= 8)
        {
            zoom_ = 1.0;
            panOffset_ = QPointF(0.0, 0.0);
            update();
            return;
        }
        const double availW = static_cast<double>(std::max(1, width() - 24));
        const double availH = static_cast<double>(std::max(1, height() - 24));
        const double sx = availW / static_cast<double>(image_.width());
        const double sy = availH / static_cast<double>(image_.height());
        zoom_ = std::clamp(std::min(sx, sy), kMinZoom, kMaxZoom);
        const double drawW = static_cast<double>(image_.width()) * zoom_;
        const double drawH = static_cast<double>(image_.height()) * zoom_;
        panOffset_ = QPointF(
            (static_cast<double>(width()) - drawW) * 0.5,
            (static_cast<double>(height()) - drawH) * 0.5);
        hasFitted_ = true;
        pendingFit_ = false;
        update();
    }

    void resetZoom100()
    {
        zoom_ = 1.0;
        if (!image_.isNull() && image_.width() > 0 && image_.height() > 0)
        {
            panOffset_ = QPointF(
                (static_cast<double>(width()) - static_cast<double>(image_.width())) * 0.5,
                (static_cast<double>(height()) - static_cast<double>(image_.height())) * 0.5);
        }
        else
        {
            panOffset_ = QPointF(0.0, 0.0);
        }
        hasFitted_ = true;
        pendingFit_ = false;
        update();
    }

    [[nodiscard]] static glm::vec4 computeUvRect(
        const std::uint32_t x,
        const std::uint32_t y,
        const std::uint32_t w,
        const std::uint32_t h,
        const std::uint32_t imgW,
        const std::uint32_t imgH) noexcept
    {
        if (imgW == 0 || imgH == 0)
            return {0.0F, 0.0F, 1.0F, 1.0F};
        const float invW = 1.0F / static_cast<float>(imgW);
        const float invH = 1.0F / static_cast<float>(imgH);
        return {
            static_cast<float>(x) * invW,
            static_cast<float>(y) * invH,
            static_cast<float>(x + w) * invW,
            static_cast<float>(y + h) * invH};
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        if (pendingFit_ && !image_.isNull() && width() > 8 && height() > 8)
            fitToView();
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(rect(), Theme::color(Theme::Colors::bgCanvas));
        p.setPen(Theme::color(Theme::Colors::borderSubtle));
        p.drawRect(rect().adjusted(0, 0, -1, -1));

        if (image_.isNull() || image_.width() <= 0 || image_.height() <= 0)
        {
            p.setPen(Theme::color(Theme::Colors::textMuted));
            p.drawText(rect(), Qt::AlignCenter, I18n::translate("Select a SpriteSheet texture to preview and slice"));
            return;
        }

        const QRectF imgRect = imageScreenRect();

        // Checkerboard clipped to image area
        p.save();
        p.setClipRect(imgRect.intersected(QRectF(rect().adjusted(1, 1, -1, -1))));
        constexpr int kTile = 10;
        const QColor c1 = Theme::color(Theme::Colors::bgCanvas);
        const QColor c2 = Theme::color(Theme::Colors::bgElevated);
        const int x0 = std::max(0, static_cast<int>(std::floor(imgRect.left() / kTile)) * kTile);
        const int y0 = std::max(0, static_cast<int>(std::floor(imgRect.top() / kTile)) * kTile);
        const int x1 = std::min(width(), static_cast<int>(std::ceil(imgRect.right())));
        const int y1 = std::min(height(), static_cast<int>(std::ceil(imgRect.bottom())));
        for (int y = y0; y < y1; y += kTile)
        {
            for (int x = x0; x < x1; x += kTile)
            {
                const bool alt = (((x / kTile) + (y / kTile)) & 1) != 0;
                p.fillRect(QRect(x, y, kTile, kTile), alt ? c2 : c1);
            }
        }
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.drawImage(imgRect, image_);
        p.restore();

        // Image outer frame
        p.setPen(QPen(Theme::color(Theme::Colors::borderControl), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(imgRect);

        // Live grid preview overlay (Grid: Cell Size / Rows x Cols)
        if (gridPreviewEnabled_)
            paintGridPreview(p);

        // Optional current Sprite.uvRect highlight (when no saved slices exist yet)
        if (highlightUvRect_.has_value() && slices_.empty())
        {
            const auto& uv = *highlightUvRect_;
            const QRectF hr(
                panOffset_.x() + static_cast<double>(uv.x) * static_cast<double>(image_.width()) * zoom_,
                panOffset_.y() + static_cast<double>(uv.y) * static_cast<double>(image_.height()) * zoom_,
                static_cast<double>(uv.z - uv.x) * static_cast<double>(image_.width()) * zoom_,
                static_cast<double>(uv.w - uv.y) * static_cast<double>(image_.height()) * zoom_);
            QColor hFill = Theme::color(Theme::Colors::statusWarn);
            hFill.setAlpha(42);
            p.setPen(QPen(Theme::color(Theme::Colors::statusWarn), 2.0, Qt::DashLine));
            p.setBrush(hFill);
            p.drawRect(hr);
        }

        // Existing slices
        paintSlices(p);

        // Active marquee creation preview
        if (dragMode_ == DragMode::CreateMarquee)
            paintMarqueePreview(p);

        // Bottom-right zoom & image dimensions HUD
        const QString hud = QStringLiteral("%1x%2  %3%")
            .arg(image_.width())
            .arg(image_.height())
            .arg(static_cast<int>(std::round(zoom_ * 100.0)));
        QFont hudFont = font();
        hudFont.setPixelSize(11);
        p.setFont(hudFont);
        const QRect textRect = p.fontMetrics().boundingRect(hud);
        const QRect pillRect(
            width() - textRect.width() - 16,
            height() - textRect.height() - 10,
            textRect.width() + 10,
            textRect.height() + 4);
        QColor pillBg = Theme::color(Theme::Colors::bgChrome);
        pillBg.setAlpha(205);
        p.fillRect(pillRect, pillBg);
        p.setPen(Theme::color(Theme::Colors::textSecondary));
        p.drawText(pillRect, Qt::AlignCenter, hud);
    }

    void wheelEvent(QWheelEvent* event) override
    {
        if (image_.isNull() || event == nullptr)
        {
            QWidget::wheelEvent(event);
            return;
        }
        const double delta = static_cast<double>(event->angleDelta().y());
        if (std::abs(delta) < 1e-6)
        {
            event->accept();
            return;
        }
        const double factor = std::pow(1.15, delta / 120.0);
        const double newZoom = std::clamp(zoom_ * factor, kMinZoom, kMaxZoom);
        const QPointF cursor = event->position();
        const QPointF imgPt = screenToImage(cursor);
        zoom_ = newZoom;
        panOffset_ = QPointF(
            cursor.x() - imgPt.x() * zoom_,
            cursor.y() - imgPt.y() * zoom_);
        hasFitted_ = true;
        pendingFit_ = false;
        update();
        event->accept();
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event == nullptr)
            return;
        setFocus(Qt::MouseFocusReason);
        if (image_.isNull())
            return;

        const QPointF pos = event->position();
        if (event->button() == Qt::MiddleButton
            || (event->button() == Qt::LeftButton && spaceHeld_))
        {
            dragMode_ = DragMode::Pan;
            dragStartScreen_ = pos;
            panStart_ = panOffset_;
            setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }

        if (event->button() != Qt::LeftButton)
            return;

        // 1. Check 8 resize handles on primary selected slice (if editable)
        if (editable_ && !selectedIndices_.empty() && !event->modifiers().testFlag(Qt::ControlModifier))
        {
            const int primary = selectedIndices_.back();
            if (primary >= 0 && static_cast<std::size_t>(primary) < slices_.size())
            {
                const HandleKind hk = hitTestHandle(slices_[static_cast<std::size_t>(primary)], pos);
                if (hk != HandleKind::None)
                {
                    dragMode_ = DragMode::Resize;
                    resizeSliceIndex_ = primary;
                    resizeHandle_ = hk;
                    resizeBefore_ = slices_[static_cast<std::size_t>(primary)];
                    dragModified_ = false;
                    event->accept();
                    return;
                }
            }
        }

        // 2. Check existing slice hit
        const int hitIdx = hitTestSlice(pos);
        const bool ctrl = (event->modifiers() & Qt::ControlModifier) != 0;
        if (hitIdx >= 0)
        {
            if (ctrl)
            {
                toggleSelection(hitIdx);
                notifySelectionChanged();
                update();
                event->accept();
                return;
            }
            if (!isSelected(hitIdx))
            {
                selectedIndices_.clear();
                selectedIndices_.push_back(hitIdx);
                notifySelectionChanged();
            }
            if (editable_)
            {
                dragMode_ = DragMode::Move;
                dragStartImage_ = screenToImage(pos);
                moveBefore_.clear();
                moveBefore_.reserve(selectedIndices_.size());
                for (const int idx : selectedIndices_)
                {
                    if (idx >= 0 && static_cast<std::size_t>(idx) < slices_.size())
                        moveBefore_.push_back({idx, slices_[static_cast<std::size_t>(idx)].x, slices_[static_cast<std::size_t>(idx)].y});
                }
                dragModified_ = false;
            }
            update();
            event->accept();
            return;
        }

        // 3. Empty space -> clear selection (unless Ctrl) and start marquee create
        if (!ctrl && !selectedIndices_.empty())
        {
            selectedIndices_.clear();
            notifySelectionChanged();
        }
        if (editable_)
        {
            const QPointF imgPt = screenToImage(pos);
            if (imgPt.x() >= -16.0 / zoom_ && imgPt.y() >= -16.0 / zoom_
                && imgPt.x() <= static_cast<double>(image_.width()) + 16.0 / zoom_
                && imgPt.y() <= static_cast<double>(image_.height()) + 16.0 / zoom_)
            {
                dragMode_ = DragMode::CreateMarquee;
                marqueeStartPx_ = QPoint(
                    snapCoordX(imgPt.x()),
                    snapCoordY(imgPt.y()));
                marqueeEndPx_ = marqueeStartPx_;
                dragModified_ = false;
            }
        }
        update();
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (event == nullptr || image_.isNull())
            return;
        const QPointF pos = event->position();

        if (dragMode_ == DragMode::Pan)
        {
            panOffset_ = panStart_ + (pos - dragStartScreen_);
            update();
            event->accept();
            return;
        }
        if (dragMode_ != DragMode::None && !dragModified_ && onEditStarted)
            onEditStarted();
        if (dragMode_ == DragMode::CreateMarquee)
        {
            const QPointF imgPt = screenToImage(pos);
            marqueeEndPx_ = QPoint(
                snapCoordX(imgPt.x()),
                snapCoordY(imgPt.y()));
            dragModified_ = true;
            update();
            event->accept();
            return;
        }
        if (dragMode_ == DragMode::Move && !moveBefore_.empty())
        {
            const QPointF imgPt = screenToImage(pos);
            const double rawDx = imgPt.x() - dragStartImage_.x();
            const double rawDy = imgPt.y() - dragStartImage_.y();
            int idxDx = static_cast<int>(std::round(rawDx));
            int idxDy = static_cast<int>(std::round(rawDy));
            if (snapPixels_ == kSnapToGrid && gridPreviewEnabled_)
            {
                const auto& anchor = moveBefore_.back();
                const int snappedX = snapCoordX(static_cast<double>(anchor.x) + rawDx);
                const int snappedY = snapCoordY(static_cast<double>(anchor.y) + rawDy);
                idxDx = snappedX - static_cast<int>(anchor.x);
                idxDy = snappedY - static_cast<int>(anchor.y);
            }
            else if (snapPixels_ > 0)
            {
                idxDx = static_cast<int>(std::round(std::round(rawDx / static_cast<double>(snapPixels_)) * static_cast<double>(snapPixels_)));
                idxDy = static_cast<int>(std::round(std::round(rawDy / static_cast<double>(snapPixels_)) * static_cast<double>(snapPixels_)));
            }
            const std::uint32_t imgW = static_cast<std::uint32_t>(image_.width());
            const std::uint32_t imgH = static_cast<std::uint32_t>(image_.height());
            for (const auto& entry : moveBefore_)
            {
                if (entry.index < 0 || static_cast<std::size_t>(entry.index) >= slices_.size())
                    continue;
                auto& s = slices_[static_cast<std::size_t>(entry.index)];
                const int maxX = std::max(0, static_cast<int>(imgW) - static_cast<int>(s.width));
                const int maxY = std::max(0, static_cast<int>(imgH) - static_cast<int>(s.height));
                const std::uint32_t nx = static_cast<std::uint32_t>(std::clamp(static_cast<int>(entry.x) + idxDx, 0, maxX));
                const std::uint32_t ny = static_cast<std::uint32_t>(std::clamp(static_cast<int>(entry.y) + idxDy, 0, maxY));
                if (nx != s.x || ny != s.y)
                {
                    s.x = nx;
                    s.y = ny;
                    s.uvRect = computeUvRect(s.x, s.y, s.width, s.height, imgW, imgH);
                    dragModified_ = true;
                }
            }
            update();
            event->accept();
            return;
        }
        if (dragMode_ == DragMode::Resize
            && resizeSliceIndex_ >= 0
            && static_cast<std::size_t>(resizeSliceIndex_) < slices_.size())
        {
            applyResizeDrag(pos);
            update();
            event->accept();
            return;
        }

        // Hover cursor & tooltip
        updateHoverFeedback(pos);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event == nullptr)
            return;
        if (dragMode_ == DragMode::Pan)
        {
            dragMode_ = DragMode::None;
            setCursor(spaceHeld_ ? Qt::OpenHandCursor : Qt::ArrowCursor);
            event->accept();
            return;
        }
        if (dragMode_ == DragMode::CreateMarquee)
        {
            dragMode_ = DragMode::None;
            const int x0 = std::min(marqueeStartPx_.x(), marqueeEndPx_.x());
            const int y0 = std::min(marqueeStartPx_.y(), marqueeEndPx_.y());
            const int x1 = std::max(marqueeStartPx_.x(), marqueeEndPx_.x());
            const int y1 = std::max(marqueeStartPx_.y(), marqueeEndPx_.y());
            if (x1 > x0 && y1 > y0 && !image_.isNull())
            {
                const std::uint32_t imgW = static_cast<std::uint32_t>(image_.width());
                const std::uint32_t imgH = static_cast<std::uint32_t>(image_.height());
                Assets::SpriteSlice s;
                s.x = static_cast<std::uint32_t>(x0);
                s.y = static_cast<std::uint32_t>(y0);
                s.width = static_cast<std::uint32_t>(x1 - x0);
                s.height = static_cast<std::uint32_t>(y1 - y0);
                s.uvRect = computeUvRect(s.x, s.y, s.width, s.height, imgW, imgH);
                slices_.push_back(s);
                selectedIndices_.clear();
                selectedIndices_.push_back(static_cast<int>(slices_.size()) - 1);
                notifySlicesChanged();
                notifySelectionChanged();
            }
            update();
            event->accept();
            return;
        }
        if (dragMode_ == DragMode::Move || dragMode_ == DragMode::Resize)
        {
            const bool changed = dragModified_;
            dragMode_ = DragMode::None;
            moveBefore_.clear();
            resizeSliceIndex_ = -1;
            resizeHandle_ = HandleKind::None;
            dragModified_ = false;
            if (changed)
                notifySlicesChanged();
            update();
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (event == nullptr || event->button() != Qt::LeftButton || image_.isNull())
            return;
        const int hitIdx = hitTestSlice(event->position());
        if (hitIdx >= 0 && onSliceDoubleClicked && event->modifiers() == Qt::NoModifier)
        {
            onSliceDoubleClicked(hitIdx);
            event->accept();
        }
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event == nullptr)
            return;
        if (event->key() == Qt::Key_Space && !event->isAutoRepeat())
        {
            spaceHeld_ = true;
            if (dragMode_ == DragMode::None)
                setCursor(Qt::OpenHandCursor);
            event->accept();
            return;
        }
        if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)
            && editable_ && !selectedIndices_.empty())
        {
            std::vector<int> sorted = selectedIndices_;
            std::sort(sorted.begin(), sorted.end(), std::greater<int>());
            for (const int idx : sorted)
            {
                if (idx >= 0 && static_cast<std::size_t>(idx) < slices_.size())
                    slices_.erase(slices_.begin() + idx);
            }
            selectedIndices_.clear();
            notifySlicesChanged();
            notifySelectionChanged();
            update();
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }

    void keyReleaseEvent(QKeyEvent* event) override
    {
        if (event != nullptr && event->key() == Qt::Key_Space && !event->isAutoRepeat())
        {
            spaceHeld_ = false;
            if (dragMode_ == DragMode::None)
                setCursor(Qt::ArrowCursor);
            event->accept();
            return;
        }
        QWidget::keyReleaseEvent(event);
    }

private:
    enum class DragMode
    {
        None,
        Pan,
        CreateMarquee,
        Move,
        Resize
    };

    enum class HandleKind
    {
        None,
        TopLeft,
        Top,
        TopRight,
        Right,
        BottomRight,
        Bottom,
        BottomLeft,
        Left
    };

    struct MoveEntry
    {
        int index = -1;
        std::uint32_t x = 0;
        std::uint32_t y = 0;
    };

    static constexpr double kMinZoom = 0.25;
    static constexpr double kMaxZoom = 16.0;

    [[nodiscard]] QRectF imageScreenRect() const
    {
        return QRectF(
            panOffset_.x(),
            panOffset_.y(),
            static_cast<double>(image_.width()) * zoom_,
            static_cast<double>(image_.height()) * zoom_);
    }

    [[nodiscard]] QPointF imageToScreen(const double x, const double y) const
    {
        return QPointF(panOffset_.x() + x * zoom_, panOffset_.y() + y * zoom_);
    }

    [[nodiscard]] QRectF sliceScreenRect(const Assets::SpriteSlice& s) const
    {
        return QRectF(
            panOffset_.x() + static_cast<double>(s.x) * zoom_,
            panOffset_.y() + static_cast<double>(s.y) * zoom_,
            static_cast<double>(s.width) * zoom_,
            static_cast<double>(s.height) * zoom_);
    }

    [[nodiscard]] QPointF screenToImage(const QPointF& p) const
    {
        return QPointF((p.x() - panOffset_.x()) / zoom_, (p.y() - panOffset_.y()) / zoom_);
    }

    [[nodiscard]] bool computeGridParams(int& outCellW, int& outCellH, int& outCols, int& outRows) const
    {
        if (image_.isNull() || image_.width() <= 0 || image_.height() <= 0)
            return false;
        const int imgW = image_.width();
        const int imgH = image_.height();
        int cellW = gridCellW_;
        int cellH = gridCellH_;
        int cols = 0;
        int rows = 0;

        if (gridMode_ == 1)
        {
            cols = gridCols_;
            rows = gridRows_;
            const int availW = imgW - 2 * gridMargin_ - (cols - 1) * gridSpacing_;
            const int availH = imgH - 2 * gridMargin_ - (rows - 1) * gridSpacing_;
            if (availW < cols || availH < rows)
                return false;
            cellW = availW / cols;
            cellH = availH / rows;
        }
        else
        {
            const int availW = imgW - 2 * gridMargin_;
            const int availH = imgH - 2 * gridMargin_;
            if (availW < cellW || availH < cellH)
                return false;
            cols = (availW + gridSpacing_) / (cellW + gridSpacing_);
            rows = (availH + gridSpacing_) / (cellH + gridSpacing_);
        }
        if (cols <= 0 || rows <= 0 || cellW <= 0 || cellH <= 0)
            return false;
        if (static_cast<std::int64_t>(cols) * static_cast<std::int64_t>(rows) > 4096)
            return false;
        outCellW = cellW;
        outCellH = cellH;
        outCols = cols;
        outRows = rows;
        return true;
    }

    [[nodiscard]] int snapToGridAxis(const double v, const int cellSize, const int count, const int maxVal) const
    {
        const int step = cellSize + gridSpacing_;
        double bestDist = 1e18;
        int bestPos = std::clamp(static_cast<int>(std::round(v)), 0, std::max(0, maxVal));
        auto consider = [&](const int pos) {
            const int clamped = std::clamp(pos, 0, std::max(0, maxVal));
            const double d = std::abs(v - static_cast<double>(clamped));
            if (d < bestDist)
            {
                bestDist = d;
                bestPos = clamped;
            }
        };
        for (int i = 0; i < count; ++i)
        {
            const int start = gridMargin_ + i * step;
            consider(start);
            consider(start + cellSize);
        }
        return bestPos;
    }

    [[nodiscard]] int snapCoordX(const double v) const
    {
        const int maxVal = image_.width();
        if (snapPixels_ == kSnapToGrid && gridPreviewEnabled_)
        {
            int cw = 0, ch = 0, cols = 0, rows = 0;
            if (computeGridParams(cw, ch, cols, rows))
                return snapToGridAxis(v, cw, cols, maxVal);
        }
        return snapCoord(v, maxVal);
    }

    [[nodiscard]] int snapCoordY(const double v) const
    {
        const int maxVal = image_.height();
        if (snapPixels_ == kSnapToGrid && gridPreviewEnabled_)
        {
            int cw = 0, ch = 0, cols = 0, rows = 0;
            if (computeGridParams(cw, ch, cols, rows))
                return snapToGridAxis(v, ch, rows, maxVal);
        }
        return snapCoord(v, maxVal);
    }

    [[nodiscard]] int snapCoord(const double v, const int maxVal) const
    {
        double snapped = v;
        if (snapPixels_ > 0)
            snapped = std::round(v / static_cast<double>(snapPixels_)) * static_cast<double>(snapPixels_);
        else
            snapped = std::round(v);
        return std::clamp(static_cast<int>(snapped), 0, std::max(0, maxVal));
    }

    [[nodiscard]] bool isSelected(const int idx) const
    {
        return std::find(selectedIndices_.begin(), selectedIndices_.end(), idx) != selectedIndices_.end();
    }

    void toggleSelection(const int idx)
    {
        const auto it = std::find(selectedIndices_.begin(), selectedIndices_.end(), idx);
        if (it != selectedIndices_.end())
            selectedIndices_.erase(it);
        else
            selectedIndices_.push_back(idx);
    }

    void pruneSelection()
    {
        std::vector<int> cleaned;
        cleaned.reserve(selectedIndices_.size());
        for (const int idx : selectedIndices_)
        {
            if (idx >= 0 && static_cast<std::size_t>(idx) < slices_.size()
                && std::find(cleaned.begin(), cleaned.end(), idx) == cleaned.end())
            {
                cleaned.push_back(idx);
            }
        }
        selectedIndices_ = std::move(cleaned);
    }

    void cancelActiveDrag()
    {
        dragMode_ = DragMode::None;
        moveBefore_.clear();
        resizeSliceIndex_ = -1;
        resizeHandle_ = HandleKind::None;
        dragModified_ = false;
    }

    void notifySlicesChanged()
    {
        if (onSlicesChanged)
            onSlicesChanged(slices_);
    }

    void notifySelectionChanged()
    {
        if (onSelectionChanged)
            onSelectionChanged(selectedIndices_);
    }

    [[nodiscard]] int hitTestSlice(const QPointF& screenPos) const
    {
        for (int i = static_cast<int>(slices_.size()) - 1; i >= 0; --i)
        {
            if (sliceScreenRect(slices_[static_cast<std::size_t>(i)]).contains(screenPos))
                return i;
        }
        return -1;
    }

    [[nodiscard]] QPointF handlePos(const QRectF& r, const HandleKind hk) const
    {
        switch (hk)
        {
        case HandleKind::TopLeft: return r.topLeft();
        case HandleKind::Top: return QPointF(r.center().x(), r.top());
        case HandleKind::TopRight: return r.topRight();
        case HandleKind::Right: return QPointF(r.right(), r.center().y());
        case HandleKind::BottomRight: return r.bottomRight();
        case HandleKind::Bottom: return QPointF(r.center().x(), r.bottom());
        case HandleKind::BottomLeft: return r.bottomLeft();
        case HandleKind::Left: return QPointF(r.left(), r.center().y());
        case HandleKind::None: default: return {};
        }
    }

    [[nodiscard]] HandleKind hitTestHandle(const Assets::SpriteSlice& s, const QPointF& screenPos) const
    {
        const QRectF r = sliceScreenRect(s);
        constexpr double kHitRadius = 6.5;
        static constexpr HandleKind kHandles[] = {
            HandleKind::TopLeft, HandleKind::TopRight, HandleKind::BottomRight, HandleKind::BottomLeft,
            HandleKind::Top, HandleKind::Right, HandleKind::Bottom, HandleKind::Left
        };
        for (const HandleKind hk : kHandles)
        {
            const QPointF hp = handlePos(r, hk);
            if (std::abs(screenPos.x() - hp.x()) <= kHitRadius && std::abs(screenPos.y() - hp.y()) <= kHitRadius)
                return hk;
        }
        return HandleKind::None;
    }

    [[nodiscard]] static Qt::CursorShape cursorForHandle(const HandleKind hk)
    {
        switch (hk)
        {
        case HandleKind::TopLeft:
        case HandleKind::BottomRight:
            return Qt::SizeFDiagCursor;
        case HandleKind::TopRight:
        case HandleKind::BottomLeft:
            return Qt::SizeBDiagCursor;
        case HandleKind::Left:
        case HandleKind::Right:
            return Qt::SizeHorCursor;
        case HandleKind::Top:
        case HandleKind::Bottom:
            return Qt::SizeVerCursor;
        case HandleKind::None:
        default:
            return Qt::ArrowCursor;
        }
    }

    void applyResizeDrag(const QPointF& screenPos)
    {
        const QPointF imgPt = screenToImage(screenPos);
        const int imgW = image_.width();
        const int imgH = image_.height();
        const int px = snapCoordX(imgPt.x());
        const int py = snapCoordY(imgPt.y());

        int x0 = static_cast<int>(resizeBefore_.x);
        int y0 = static_cast<int>(resizeBefore_.y);
        int x1 = static_cast<int>(resizeBefore_.x + resizeBefore_.width);
        int y1 = static_cast<int>(resizeBefore_.y + resizeBefore_.height);

        const bool editLeft = (resizeHandle_ == HandleKind::Left || resizeHandle_ == HandleKind::TopLeft || resizeHandle_ == HandleKind::BottomLeft);
        const bool editRight = (resizeHandle_ == HandleKind::Right || resizeHandle_ == HandleKind::TopRight || resizeHandle_ == HandleKind::BottomRight);
        const bool editTop = (resizeHandle_ == HandleKind::Top || resizeHandle_ == HandleKind::TopLeft || resizeHandle_ == HandleKind::TopRight);
        const bool editBottom = (resizeHandle_ == HandleKind::Bottom || resizeHandle_ == HandleKind::BottomLeft || resizeHandle_ == HandleKind::BottomRight);

        if (editLeft)
            x0 = std::min(px, x1 - 1);
        if (editRight)
            x1 = std::max(px, x0 + 1);
        if (editTop)
            y0 = std::min(py, y1 - 1);
        if (editBottom)
            y1 = std::max(py, y0 + 1);

        x0 = std::clamp(x0, 0, std::max(0, imgW - 1));
        y0 = std::clamp(y0, 0, std::max(0, imgH - 1));
        x1 = std::clamp(x1, x0 + 1, std::max(1, imgW));
        y1 = std::clamp(y1, y0 + 1, std::max(1, imgH));

        auto& s = slices_[static_cast<std::size_t>(resizeSliceIndex_)];
        const std::uint32_t nx = static_cast<std::uint32_t>(x0);
        const std::uint32_t ny = static_cast<std::uint32_t>(y0);
        const std::uint32_t nw = static_cast<std::uint32_t>(x1 - x0);
        const std::uint32_t nh = static_cast<std::uint32_t>(y1 - y0);
        if (nx != s.x || ny != s.y || nw != s.width || nh != s.height)
        {
            s.x = nx;
            s.y = ny;
            s.width = nw;
            s.height = nh;
            s.uvRect = computeUvRect(s.x, s.y, s.width, s.height, static_cast<std::uint32_t>(imgW), static_cast<std::uint32_t>(imgH));
            dragModified_ = true;
        }
    }

    void updateHoverFeedback(const QPointF& pos)
    {
        if (spaceHeld_)
        {
            setCursor(Qt::OpenHandCursor);
            return;
        }
        if (editable_ && !selectedIndices_.empty())
        {
            const int primary = selectedIndices_.back();
            if (primary >= 0 && static_cast<std::size_t>(primary) < slices_.size())
            {
                const HandleKind hk = hitTestHandle(slices_[static_cast<std::size_t>(primary)], pos);
                if (hk != HandleKind::None)
                {
                    setCursor(cursorForHandle(hk));
                    return;
                }
            }
        }
        const int hitIdx = hitTestSlice(pos);
        if (hitIdx >= 0)
        {
            const auto& s = slices_[static_cast<std::size_t>(hitIdx)];
            const QString displayName = !s.name.empty()
                ? QString::fromStdString(s.name)
                : QStringLiteral("#%1").arg(hitIdx);
            setToolTip(QStringLiteral("%1 (%2, %3) %4x%5")
                .arg(displayName)
                .arg(s.x)
                .arg(s.y)
                .arg(s.width)
                .arg(s.height));
            setCursor(isSelected(hitIdx) && editable_ ? Qt::SizeAllCursor : Qt::PointingHandCursor);
        }
        else
        {
            setToolTip(QString{});
            setCursor(imageScreenRect().contains(pos) && editable_ ? Qt::CrossCursor : Qt::ArrowCursor);
        }
    }

    void paintGridPreview(QPainter& p) const
    {
        int cellW = 0, cellH = 0, cols = 0, rows = 0;
        if (!computeGridParams(cellW, cellH, cols, rows))
            return;

        QColor lineColor = Theme::color(Theme::Colors::accentSecondary);
        lineColor.setAlpha(150);
        p.setPen(QPen(lineColor, 1.0, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        const int stepX = cellW + gridSpacing_;
        const int stepY = cellH + gridSpacing_;
        for (int r = 0; r < rows; ++r)
        {
            const int y = gridMargin_ + r * stepY;
            for (int c = 0; c < cols; ++c)
            {
                const int x = gridMargin_ + c * stepX;
                p.drawRect(QRectF(
                    panOffset_.x() + static_cast<double>(x) * zoom_,
                    panOffset_.y() + static_cast<double>(y) * zoom_,
                    static_cast<double>(cellW) * zoom_,
                    static_cast<double>(cellH) * zoom_));
            }
        }
    }

    void paintSlices(QPainter& p) const
    {
        QColor normalBorder = Theme::color(Theme::Colors::accentPrimary);
        normalBorder.setAlpha(200);
        QColor normalFill = Theme::color(Theme::Colors::accentPrimary);
        normalFill.setAlpha(28);

        QColor selBorder = Theme::color(Theme::Colors::accentSecondary);
        QColor selFill = Theme::color(Theme::Colors::accentSecondary);
        selFill.setAlpha(52);

        QFont lblFont = font();
        lblFont.setPixelSize(10);
        p.setFont(lblFont);

        for (std::size_t i = 0; i < slices_.size(); ++i)
        {
            const auto& s = slices_[i];
            const QRectF r = sliceScreenRect(s);
            const bool sel = isSelected(static_cast<int>(i));

            p.setPen(QPen(sel ? selBorder : normalBorder, sel ? 2.0 : 1.0));
            p.setBrush(sel ? selFill : normalFill);
            p.drawRect(r);

            if (r.width() >= 26.0 && r.height() >= 16.0)
            {
                const QString tag = !s.name.empty()
                    ? QString::fromStdString(s.name)
                    : QStringLiteral("#%1").arg(static_cast<qulonglong>(i));
                const QString elided = p.fontMetrics().elidedText(tag, Qt::ElideRight, std::max(12, static_cast<int>(r.width()) - 6));
                QColor tagBg = Theme::color(Theme::Colors::bgChrome);
                tagBg.setAlpha(185);
                const QRectF tagRect(r.left() + 1.0, r.top() + 1.0, std::min(r.width() - 2.0, static_cast<double>(p.fontMetrics().horizontalAdvance(elided) + 6)), 14.0);
                p.fillRect(tagRect, tagBg);
                p.setPen(sel ? Theme::color(Theme::Colors::textBright) : Theme::color(Theme::Colors::textPrimary));
                p.drawText(tagRect.adjusted(3, 0, -2, 0), Qt::AlignVCenter | Qt::AlignLeft, elided);
            }
        }

        // Draw 8 resize handles for primary selected slice
        if (editable_ && !selectedIndices_.empty())
        {
            const int primary = selectedIndices_.back();
            if (primary >= 0 && static_cast<std::size_t>(primary) < slices_.size())
            {
                const QRectF r = sliceScreenRect(slices_[static_cast<std::size_t>(primary)]);
                static constexpr HandleKind kHandles[] = {
                    HandleKind::TopLeft, HandleKind::Top, HandleKind::TopRight, HandleKind::Right,
                    HandleKind::BottomRight, HandleKind::Bottom, HandleKind::BottomLeft, HandleKind::Left
                };
                p.setPen(QPen(Theme::color(Theme::Colors::bgChrome), 1.0));
                p.setBrush(Theme::color(Theme::Colors::textBright));
                for (const HandleKind hk : kHandles)
                {
                    const QPointF hp = handlePos(r, hk);
                    p.drawRect(QRectF(hp.x() - 3.5, hp.y() - 3.5, 7.0, 7.0));
                }
            }
        }
    }

    void paintMarqueePreview(QPainter& p) const
    {
        const int x0 = std::min(marqueeStartPx_.x(), marqueeEndPx_.x());
        const int y0 = std::min(marqueeStartPx_.y(), marqueeEndPx_.y());
        const int x1 = std::max(marqueeStartPx_.x(), marqueeEndPx_.x());
        const int y1 = std::max(marqueeStartPx_.y(), marqueeEndPx_.y());
        const QRectF r(
            panOffset_.x() + static_cast<double>(x0) * zoom_,
            panOffset_.y() + static_cast<double>(y0) * zoom_,
            static_cast<double>(x1 - x0) * zoom_,
            static_cast<double>(y1 - y0) * zoom_);

        QColor fill = Theme::color(Theme::Colors::accentSecondary);
        fill.setAlpha(48);
        p.setPen(QPen(Theme::color(Theme::Colors::accentSecondary), 1.5, Qt::DashLine));
        p.setBrush(fill);
        p.drawRect(r);

        const QString dimText = QStringLiteral("%1 x %2").arg(x1 - x0).arg(y1 - y0);
        QFont f = font();
        f.setPixelSize(11);
        p.setFont(f);
        const QRect tr = p.fontMetrics().boundingRect(dimText);
        const QRectF badge(r.right() + 6.0, std::max(4.0, r.top() - 4.0), tr.width() + 10.0, tr.height() + 4.0);
        QColor bg = Theme::color(Theme::Colors::bgChrome);
        bg.setAlpha(220);
        p.fillRect(badge, bg);
        p.setPen(Theme::color(Theme::Colors::textBright));
        p.drawText(badge, Qt::AlignCenter, dimText);
    }

    QImage image_;
    std::vector<Assets::SpriteSlice> slices_;
    std::vector<int> selectedIndices_;
    double zoom_ = 1.0;
    QPointF panOffset_{0.0, 0.0};
    bool hasFitted_ = false;
    bool pendingFit_ = true;
    bool editable_ = true;
    int snapPixels_ = kSnapToGrid;
    std::optional<glm::vec4> highlightUvRect_;

    bool gridPreviewEnabled_ = false;
    int gridMode_ = 0;
    int gridCellW_ = 32;
    int gridCellH_ = 32;
    int gridCols_ = 4;
    int gridRows_ = 1;
    int gridMargin_ = 0;
    int gridSpacing_ = 0;

    bool spaceHeld_ = false;
    DragMode dragMode_ = DragMode::None;
    QPointF dragStartScreen_{0.0, 0.0};
    QPointF panStart_{0.0, 0.0};
    QPointF dragStartImage_{0.0, 0.0};
    QPoint marqueeStartPx_{0, 0};
    QPoint marqueeEndPx_{0, 0};
    std::vector<MoveEntry> moveBefore_;
    int resizeSliceIndex_ = -1;
    HandleKind resizeHandle_ = HandleKind::None;
    Assets::SpriteSlice resizeBefore_{};
    bool dragModified_ = false;
};

// Compact 1px-precision & naming bar for the currently selected single slice.
class SelectedSliceEditBar final : public QWidget
{
public:
    std::function<void(int, const Assets::SpriteSlice&)> onSliceEdited;

    explicit SelectedSliceEditBar(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setObjectName("SelectedSliceEditBar");
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(6);

        auto* titleLbl = new QLabel(I18n::translate("Selected Slice"), this);
        titleLbl->setProperty("muted", true);
        row->addWidget(titleLbl);

        auto* nameLbl = new QLabel(I18n::translate("Name"), this);
        nameLbl->setProperty("muted", true);
        nameEdit_ = new QLineEdit(this);
        nameEdit_->setObjectName("SliceEditName");
        nameEdit_->setPlaceholderText(I18n::translate("Optional slice name"));
        nameEdit_->setMinimumWidth(96);
        nameEdit_->setMaximumWidth(180);
        row->addWidget(nameLbl);
        row->addWidget(nameEdit_);

        auto makeSpin = [this](const char* objName) {
            auto* sp = new QSpinBox(this);
            sp->setObjectName(objName);
            sp->setRange(0, 16384);
            sp->setSingleStep(1);
            sp->setProperty("noButtons", true);
            sp->setFixedWidth(54);
            return sp;
        };

        auto addField = [&](const QString& lblText, QSpinBox*& spin, const char* objName) {
            auto* lbl = new QLabel(lblText, this);
            lbl->setProperty("muted", true);
            spin = makeSpin(objName);
            row->addWidget(lbl);
            row->addWidget(spin);
        };

        addField(QStringLiteral("X"), xSpin_, "SliceEditX");
        addField(QStringLiteral("Y"), ySpin_, "SliceEditY");
        addField(QStringLiteral("W"), wSpin_, "SliceEditW");
        addField(QStringLiteral("H"), hSpin_, "SliceEditH");
        row->addStretch(1);

        auto emitEdit = [this]() {
            if (syncing_ || boundIndex_ < 0 || imgW_ <= 0 || imgH_ <= 0)
                return;
            const int x = std::clamp(xSpin_->value(), 0, std::max(0, imgW_ - 1));
            const int y = std::clamp(ySpin_->value(), 0, std::max(0, imgH_ - 1));
            const int w = std::clamp(wSpin_->value(), 1, std::max(1, imgW_ - x));
            const int h = std::clamp(hSpin_->value(), 1, std::max(1, imgH_ - y));
            if (x != xSpin_->value() || y != ySpin_->value() || w != wSpin_->value() || h != hSpin_->value())
            {
                const QSignalBlocker bx(xSpin_), by(ySpin_), bw(wSpin_), bh(hSpin_);
                xSpin_->setValue(x);
                ySpin_->setValue(y);
                wSpin_->setValue(w);
                hSpin_->setValue(h);
            }
            Assets::SpriteSlice updated;
            updated.x = static_cast<std::uint32_t>(x);
            updated.y = static_cast<std::uint32_t>(y);
            updated.width = static_cast<std::uint32_t>(w);
            updated.height = static_cast<std::uint32_t>(h);
            updated.uvRect = SpriteSheetCanvasWidget::computeUvRect(
                updated.x, updated.y, updated.width, updated.height,
                static_cast<std::uint32_t>(imgW_), static_cast<std::uint32_t>(imgH_));
            updated.name = nameEdit_->text().trimmed().toStdString();
            if (onSliceEdited)
                onSliceEdited(boundIndex_, updated);
        };

        connect(nameEdit_, &QLineEdit::textEdited, this, [emitEdit](const QString&) { emitEdit(); });
        connect(xSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [emitEdit](int) { emitEdit(); });
        connect(ySpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [emitEdit](int) { emitEdit(); });
        connect(wSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [emitEdit](int) { emitEdit(); });
        connect(hSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [emitEdit](int) { emitEdit(); });

        bindSlice(-1, nullptr, 0, 0);
    }

    void bindSlice(const int index, const Assets::SpriteSlice* slice, const int imgW, const int imgH)
    {
        syncing_ = true;
        boundIndex_ = (slice != nullptr && index >= 0 && imgW > 0 && imgH > 0) ? index : -1;
        imgW_ = imgW;
        imgH_ = imgH;
        const bool active = (boundIndex_ >= 0);

        nameEdit_->setEnabled(active);
        xSpin_->setEnabled(active);
        ySpin_->setEnabled(active);
        wSpin_->setEnabled(active);
        hSpin_->setEnabled(active);

        const QSignalBlocker bn(nameEdit_), bx(xSpin_), by(ySpin_), bw(wSpin_), bh(hSpin_);
        if (active)
        {
            xSpin_->setRange(0, std::max(0, imgW - 1));
            ySpin_->setRange(0, std::max(0, imgH - 1));
            wSpin_->setRange(1, std::max(1, imgW));
            hSpin_->setRange(1, std::max(1, imgH));
            nameEdit_->setText(QString::fromStdString(slice->name));
            xSpin_->setValue(static_cast<int>(slice->x));
            ySpin_->setValue(static_cast<int>(slice->y));
            wSpin_->setValue(static_cast<int>(slice->width));
            hSpin_->setValue(static_cast<int>(slice->height));
        }
        else
        {
            nameEdit_->clear();
            xSpin_->setValue(0);
            ySpin_->setValue(0);
            wSpin_->setValue(0);
            hSpin_->setValue(0);
        }
        syncing_ = false;
    }

private:
    bool syncing_ = false;
    int boundIndex_ = -1;
    int imgW_ = 0;
    int imgH_ = 0;
    QLineEdit* nameEdit_ = nullptr;
    QSpinBox* xSpin_ = nullptr;
    QSpinBox* ySpin_ = nullptr;
    QSpinBox* wSpin_ = nullptr;
    QSpinBox* hSpin_ = nullptr;
};

} // namespace Arc::Editor
