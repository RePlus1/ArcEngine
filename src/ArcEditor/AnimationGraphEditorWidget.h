#pragma once
#include "DocumentDraft.h"

#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"

#include <Arc/Animation/AnimationGraph.h>
#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Assets/Model.h>
#include <Arc/Editor/AnimationGraphEditing.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/SkeletonInspection.h>
#include <Arc/Project/ProjectContext.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QPushButton>
#include <QRectF>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStyle>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Arc::Editor
{

// Header-only (NO Q_OBJECT) interactive state machine graph canvas.
class AnimationGraphCanvasWidget final : public QWidget
{
public:
    std::function<void(Core::Uuid)> onStateSelected;
    std::function<void(int)> onTransitionSelected;
    std::function<void()> onSelectionCleared;
    std::function<void(Core::Uuid, glm::vec2)> onNodeMoved;
    std::function<void(Core::Uuid, Core::Uuid)> onTransitionRequested;

    explicit AnimationGraphCanvasWidget(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setObjectName("AnimationGraphCanvas");
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setMinimumSize(180, 160);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setGraph(const Assets::AnimationGraphAsset* asset)
    {
        asset_ = asset;
        update();
    }

    void setSelectedState(const std::optional<Core::Uuid> id)
    {
        selectedState_ = id;
        if (id.has_value())
            selectedTransition_.reset();
        update();
    }

    void setSelectedTransition(const std::optional<int> idx)
    {
        selectedTransition_ = idx;
        if (idx.has_value())
            selectedState_.reset();
        update();
    }

    void setConnectMode(const bool enabled)
    {
        connectMode_ = enabled;
        connectFrom_.reset();
        setCursor(enabled ? Qt::CrossCursor : Qt::ArrowCursor);
        update();
    }

    [[nodiscard]] bool connectMode() const noexcept { return connectMode_; }

    void setPlaybackHighlight(const std::optional<Animation::GraphPlayback>& playback)
    {
        playback_ = playback;
        update();
    }

    void fitView()
    {
        if (asset_ == nullptr || asset_->graph.states.empty())
        {
            zoom_ = 1.0;
            pan_ = QPointF(40.0, 40.0);
            update();
            return;
        }
        double minX = 1e18, minY = 1e18, maxX = -1e18, maxY = -1e18;
        for (std::size_t i = 0; i < asset_->graph.states.size(); ++i)
        {
            const QPointF p = nodePos(asset_->graph.states[i].id, i);
            minX = std::min(minX, p.x());
            minY = std::min(minY, p.y());
            maxX = std::max(maxX, p.x() + kNodeW);
            maxY = std::max(maxY, p.y() + kNodeH);
        }
        const double spanW = std::max(120.0, maxX - minX + 80.0);
        const double spanH = std::max(90.0, maxY - minY + 80.0);
        const double sx = static_cast<double>(std::max(100, width())) / spanW;
        const double sy = static_cast<double>(std::max(100, height())) / spanH;
        zoom_ = std::clamp(std::min(sx, sy), 0.45, 1.35);
        const double cx = (minX + maxX) * 0.5;
        const double cy = (minY + maxY) * 0.5;
        pan_ = QPointF(width() * 0.5 - cx * zoom_, height() * 0.5 - cy * zoom_);
        update();
    }

    [[nodiscard]] QPointF nodeScreenCenter(const Core::Uuid id) const
    {
        if (asset_ == nullptr)
            return {};
        for (std::size_t i = 0; i < asset_->graph.states.size(); ++i)
        {
            if (asset_->graph.states[i].id == id)
            {
                const QRectF r = nodeScreenRect(id, i);
                return r.center();
            }
        }
        return {};
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.fillRect(rect(), Theme::color(Theme::Colors::bgCanvas));

        // Background dot/line grid
        const double step = std::max(12.0, 28.0 * zoom_);
        QColor gridColor = Theme::color(Theme::Colors::borderSubtle);
        gridColor.setAlpha(150);
        p.setPen(QPen(gridColor, 1.0));
        const double startX = std::fmod(pan_.x(), step);
        const double startY = std::fmod(pan_.y(), step);
        for (double x = startX; x < width(); x += step)
            p.drawLine(QPointF(x, 0.0), QPointF(x, height()));
        for (double y = startY; y < height(); y += step)
            p.drawLine(QPointF(0.0, y), QPointF(width(), y));

        p.setPen(Theme::color(Theme::Colors::borderSubtle));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(0, 0, -1, -1));

        if (asset_ == nullptr)
        {
            p.setPen(Theme::color(Theme::Colors::textMuted));
            p.drawText(rect(), Qt::AlignCenter, I18n::translate("No animation graph loaded"));
            return;
        }

        // Draw transitions
        for (std::size_t i = 0; i < asset_->graph.transitions.size(); ++i)
        {
            const auto& tr = asset_->graph.transitions[i];
            const auto fromRect = findNodeRect(tr.from);
            const auto toRect = findNodeRect(tr.to);
            if (!fromRect.has_value() || !toRect.has_value())
                continue;
            const auto seg = transitionSegment(*fromRect, *toRect, hasReverseTransition(tr.from, tr.to));
            const bool isSel = selectedTransition_.has_value() && *selectedTransition_ == static_cast<int>(i);
            const bool isActive = playback_.has_value() && playback_->transitionIndex.has_value()
                && *playback_->transitionIndex == i;

            QColor lineColor = Theme::color(Theme::Colors::textSecondary);
            double penWidth = 1.6;
            if (isActive)
            {
                lineColor = Theme::color(Theme::Colors::accentSecondary);
                penWidth = 2.8;
            }
            else if (isSel)
            {
                lineColor = Theme::color(Theme::Colors::accentPrimary);
                penWidth = 2.4;
            }
            drawArrow(p, seg.first, seg.second, lineColor, penWidth);
        }

        // Pending connect rubber-band line
        if (connectMode_ && connectFrom_.has_value())
        {
            if (const auto fromRect = findNodeRect(*connectFrom_))
                drawArrow(p, fromRect->center(), hoverPos_, Theme::color(Theme::Colors::accentSecondary), 1.8);
        }

        // Draw state nodes
        QFont titleFont = font();
        titleFont.setBold(true);
        titleFont.setPixelSize(std::max(9, static_cast<int>(std::round(12.0 * zoom_))));
        QFont subFont = font();
        subFont.setPixelSize(std::max(8, static_cast<int>(std::round(10.0 * zoom_))));

        for (std::size_t i = 0; i < asset_->graph.states.size(); ++i)
        {
            const auto& st = asset_->graph.states[i];
            const QRectF r = nodeScreenRect(st.id, i);
            const bool isDefault = (st.id == asset_->graph.defaultState);
            const bool isSel = selectedState_.has_value() && *selectedState_ == st.id;
            const bool isPlaying = playback_.has_value() && playback_->state == st.id;
            const bool isFadingFrom = playback_.has_value() && playback_->fadingFrom == st.id
                && playback_->fadeWeight < 0.999;

            QColor bg = Theme::color(Theme::Colors::bgElevated);
            QColor border = Theme::color(Theme::Colors::borderControl);
            double bw = 1.2;
            if (isPlaying)
            {
                border = Theme::color(Theme::Colors::accentSecondary);
                bw = 2.5;
            }
            else if (isFadingFrom)
            {
                border = Theme::color(Theme::Colors::statusWarn);
                bw = 2.0;
            }
            else if (isSel)
            {
                border = Theme::color(Theme::Colors::accentPrimary);
                bw = 2.2;
            }

            QPainterPath path;
            path.addRoundedRect(r, 6.0 * zoom_, 6.0 * zoom_);
            p.fillPath(path, bg);
            p.setPen(QPen(border, bw));
            p.drawPath(path);

            // Header bar
            const double hdrH = std::max(14.0, 22.0 * zoom_);
            QRectF hdrRect(r.left() + 1.0, r.top() + 1.0, r.width() - 2.0, hdrH);
            QColor hdrBg = isPlaying
                ? Theme::color(Theme::Colors::bgSelection)
                : (isDefault ? Theme::color(Theme::Colors::bgSelectionHover) : Theme::color(Theme::Colors::bgInput));
            p.fillRect(hdrRect, hdrBg);

            p.setFont(titleFont);
            p.setPen(Theme::color(Theme::Colors::textBright));
            const QString stateTitle = st.name.empty() ? QStringLiteral("(Unnamed)") : QString::fromStdString(st.name);
            p.drawText(hdrRect.adjusted(6, 0, isDefault ? -44 : -6, 0), Qt::AlignVCenter | Qt::AlignLeft, stateTitle);

            if (isDefault)
            {
                p.setFont(subFont);
                p.setPen(Theme::color(Theme::Colors::accentPrimary));
                p.drawText(hdrRect.adjusted(4, 0, -6, 0), Qt::AlignVCenter | Qt::AlignRight, I18n::translate("Default"));
            }

            // Subtitle (clip name / skeletal badge)
            QRectF bodyRect(r.left() + 6.0, hdrRect.bottom() + 2.0, r.width() - 12.0, r.height() - hdrH - 8.0);
            p.setFont(subFont);
            p.setPen(Theme::color(Theme::Colors::textSecondary));
            QString sub;
            if (const auto* clipName = std::get_if<std::string>(&st.clip))
                sub = clipName->empty() ? I18n::translate("(No Clip)") : QString::fromStdString(*clipName);
            else if (const auto* skel = std::get_if<Animation::SkeletalState>(&st.clip))
                sub = skel->clip.isValid() ? I18n::translate("3D Clip") : I18n::translate("(No Clip)");
            p.drawText(bodyRect, Qt::AlignTop | Qt::AlignLeft, sub);

            // Fade progress bar when playing & blending
            if (isPlaying && playback_.has_value() && playback_->fadeWeight < 0.999)
            {
                const double barY = r.bottom() - 7.0;
                const QRectF track(r.left() + 6.0, barY, r.width() - 12.0, 4.0);
                p.fillRect(track, Theme::color(Theme::Colors::bgChrome));
                const double w = std::clamp(playback_->fadeWeight, 0.0, 1.0) * track.width();
                p.fillRect(QRectF(track.left(), track.top(), w, track.height()), Theme::color(Theme::Colors::accentSecondary));
            }
        }

        if (connectMode_)
        {
            p.setFont(subFont);
            p.setPen(Theme::color(Theme::Colors::accentSecondary));
            p.drawText(rect().adjusted(8, 6, -8, -6), Qt::AlignTop | Qt::AlignLeft,
                connectFrom_.has_value()
                    ? I18n::translate("Click target state to create transition (Esc to cancel)")
                    : I18n::translate("Click source state to start transition (Esc to cancel)"));
        }
    }

    void wheelEvent(QWheelEvent* event) override
    {
        if (event == nullptr)
            return;
        const double delta = static_cast<double>(event->angleDelta().y());
        if (std::abs(delta) < 1e-6)
            return;
        const double factor = std::pow(1.12, delta / 120.0);
        const double nextZoom = std::clamp(zoom_ * factor, 0.35, 2.5);
        const QPointF cursor = event->position();
        const QPointF world((cursor.x() - pan_.x()) / zoom_, (cursor.y() - pan_.y()) / zoom_);
        zoom_ = nextZoom;
        pan_ = QPointF(cursor.x() - world.x() * zoom_, cursor.y() - world.y() * zoom_);
        update();
        event->accept();
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event == nullptr || asset_ == nullptr)
            return;
        setFocus(Qt::MouseFocusReason);
        const QPointF pos = event->position();

        if (event->button() == Qt::MiddleButton)
        {
            panning_ = true;
            dragStartScreen_ = pos;
            panStart_ = pan_;
            setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
        if (event->button() != Qt::LeftButton)
            return;

        // Hit test nodes (reverse order)
        const auto hitNode = hitTestNode(pos);
        if (connectMode_)
        {
            if (hitNode.has_value())
            {
                if (!connectFrom_.has_value())
                {
                    connectFrom_ = *hitNode;
                    update();
                }
                else if (*connectFrom_ != *hitNode)
                {
                    const Core::Uuid from = *connectFrom_;
                    const Core::Uuid to = *hitNode;
                    connectMode_ = false;
                    connectFrom_.reset();
                    setCursor(Qt::ArrowCursor);
                    if (onTransitionRequested)
                        onTransitionRequested(from, to);
                    update();
                }
            }
            event->accept();
            return;
        }

        if (hitNode.has_value())
        {
            selectedState_ = *hitNode;
            selectedTransition_.reset();
            draggingNode_ = *hitNode;
            dragStartScreen_ = pos;
            const auto posIt = asset_->nodePositions.find(*hitNode);
            dragNodeStartWorld_ = (posIt != asset_->nodePositions.end())
                ? QPointF(posIt->second.x, posIt->second.y)
                : defaultNodePos(*hitNode);
            if (onStateSelected)
                onStateSelected(*hitNode);
            update();
            event->accept();
            return;
        }

        // Hit test transition arrows
        const int hitTr = hitTestTransition(pos);
        if (hitTr >= 0)
        {
            selectedTransition_ = hitTr;
            selectedState_.reset();
            if (onTransitionSelected)
                onTransitionSelected(hitTr);
            update();
            event->accept();
            return;
        }

        // Empty canvas -> pan & clear selection
        panning_ = true;
        dragStartScreen_ = pos;
        panStart_ = pan_;
        selectedState_.reset();
        selectedTransition_.reset();
        if (onSelectionCleared)
            onSelectionCleared();
        update();
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (event == nullptr)
            return;
        hoverPos_ = event->position();
        if (panning_)
        {
            pan_ = panStart_ + (hoverPos_ - dragStartScreen_);
            update();
            event->accept();
            return;
        }
        if (draggingNode_.has_value())
        {
            const QPointF delta = (hoverPos_ - dragStartScreen_) / zoom_;
            const glm::vec2 nextPos(
                static_cast<float>(dragNodeStartWorld_.x() + delta.x()),
                static_cast<float>(dragNodeStartWorld_.y() + delta.y()));
            if (onNodeMoved)
                onNodeMoved(*draggingNode_, nextPos);
            update();
            event->accept();
            return;
        }
        if (connectMode_)
            update();
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event == nullptr)
            return;
        if (panning_)
        {
            panning_ = false;
            setCursor(connectMode_ ? Qt::CrossCursor : Qt::ArrowCursor);
        }
        draggingNode_.reset();
        event->accept();
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event != nullptr && event->key() == Qt::Key_Escape && connectMode_)
        {
            setConnectMode(false);
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }

private:
    static constexpr double kNodeW = 152.0;
    static constexpr double kNodeH = 56.0;

    [[nodiscard]] QPointF defaultNodePos(const Core::Uuid id) const
    {
        if (asset_ == nullptr)
            return {40.0, 40.0};
        for (std::size_t i = 0; i < asset_->graph.states.size(); ++i)
        {
            if (asset_->graph.states[i].id == id)
                return QPointF(40.0 + static_cast<double>(i % 4) * 210.0, 40.0 + static_cast<double>(i / 4) * 110.0);
        }
        return {40.0, 40.0};
    }

    [[nodiscard]] QPointF nodePos(const Core::Uuid id, const std::size_t index) const
    {
        if (asset_ != nullptr)
        {
            if (const auto it = asset_->nodePositions.find(id); it != asset_->nodePositions.end())
                return QPointF(it->second.x, it->second.y);
        }
        return QPointF(40.0 + static_cast<double>(index % 4) * 210.0, 40.0 + static_cast<double>(index / 4) * 110.0);
    }

    [[nodiscard]] QRectF nodeScreenRect(const Core::Uuid id, const std::size_t index) const
    {
        const QPointF p = nodePos(id, index);
        return QRectF(pan_.x() + p.x() * zoom_, pan_.y() + p.y() * zoom_, kNodeW * zoom_, kNodeH * zoom_);
    }

    [[nodiscard]] std::optional<QRectF> findNodeRect(const Core::Uuid id) const
    {
        if (asset_ == nullptr)
            return std::nullopt;
        for (std::size_t i = 0; i < asset_->graph.states.size(); ++i)
        {
            if (asset_->graph.states[i].id == id)
                return nodeScreenRect(id, i);
        }
        return std::nullopt;
    }

    [[nodiscard]] bool hasReverseTransition(const Core::Uuid from, const Core::Uuid to) const
    {
        if (asset_ == nullptr)
            return false;
        for (const auto& tr : asset_->graph.transitions)
        {
            if (tr.from == to && tr.to == from)
                return true;
        }
        return false;
    }

    [[nodiscard]] static std::pair<QPointF, QPointF> transitionSegment(
        const QRectF& a, const QRectF& b, const bool offsetSide)
    {
        QPointF c1 = a.center();
        QPointF c2 = b.center();
        QPointF dir = c2 - c1;
        const double len = std::hypot(dir.x(), dir.y());
        if (len < 1e-3)
            return {c1, c2};
        dir /= len;
        if (offsetSide)
        {
            const QPointF perp(-dir.y(), dir.x());
            c1 += perp * 7.0;
            c2 += perp * 7.0;
        }
        const auto clipToRect = [](const QRectF& r, const QPointF& origin, const QPointF& d) -> QPointF {
            const double hw = std::max(1.0, r.width() * 0.5);
            const double hh = std::max(1.0, r.height() * 0.5);
            const double tx = (std::abs(d.x()) > 1e-5) ? (hw / std::abs(d.x())) : 1e9;
            const double ty = (std::abs(d.y()) > 1e-5) ? (hh / std::abs(d.y())) : 1e9;
            const double t = std::min(tx, ty);
            return origin + d * t;
        };
        return {clipToRect(a, c1, dir), clipToRect(b, c2, -dir)};
    }

    static void drawArrow(QPainter& p, const QPointF& a, const QPointF& b, const QColor& col, const double width)
    {
        p.setPen(QPen(col, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(a, b);
        const QPointF dir = b - a;
        const double len = std::hypot(dir.x(), dir.y());
        if (len < 6.0)
            return;
        const QPointF u = dir / len;
        const QPointF perp(-u.y(), u.x());
        const QPointF tip = b;
        const QPointF p1 = tip - u * 9.0 + perp * 4.5;
        const QPointF p2 = tip - u * 9.0 - perp * 4.5;
        QPainterPath head;
        head.moveTo(tip);
        head.lineTo(p1);
        head.lineTo(p2);
        head.closeSubpath();
        p.fillPath(head, col);
    }

    [[nodiscard]] std::optional<Core::Uuid> hitTestNode(const QPointF& pos) const
    {
        if (asset_ == nullptr)
            return std::nullopt;
        for (int i = static_cast<int>(asset_->graph.states.size()) - 1; i >= 0; --i)
        {
            const auto& st = asset_->graph.states[static_cast<std::size_t>(i)];
            if (nodeScreenRect(st.id, static_cast<std::size_t>(i)).contains(pos))
                return st.id;
        }
        return std::nullopt;
    }

    [[nodiscard]] int hitTestTransition(const QPointF& pos) const
    {
        if (asset_ == nullptr)
            return -1;
        for (int i = static_cast<int>(asset_->graph.transitions.size()) - 1; i >= 0; --i)
        {
            const auto& tr = asset_->graph.transitions[static_cast<std::size_t>(i)];
            const auto r1 = findNodeRect(tr.from);
            const auto r2 = findNodeRect(tr.to);
            if (!r1.has_value() || !r2.has_value())
                continue;
            const auto seg = transitionSegment(*r1, *r2, hasReverseTransition(tr.from, tr.to));
            const QPointF ab = seg.second - seg.first;
            const double ab2 = ab.x() * ab.x() + ab.y() * ab.y();
            if (ab2 < 1e-3)
                continue;
            const double t = std::clamp(((pos.x() - seg.first.x()) * ab.x() + (pos.y() - seg.first.y()) * ab.y()) / ab2, 0.0, 1.0);
            const QPointF proj = seg.first + ab * t;
            if (std::hypot(pos.x() - proj.x(), pos.y() - proj.y()) <= 8.0)
                return i;
        }
        return -1;
    }

    const Assets::AnimationGraphAsset* asset_ = nullptr;
    std::optional<Core::Uuid> selectedState_;
    std::optional<int> selectedTransition_;
    std::optional<Animation::GraphPlayback> playback_;

    double zoom_ = 1.0;
    QPointF pan_{30.0, 30.0};
    bool panning_ = false;
    bool connectMode_ = false;
    std::optional<Core::Uuid> connectFrom_;
    std::optional<Core::Uuid> draggingNode_;
    QPointF dragStartScreen_{0.0, 0.0};
    QPointF panStart_{0.0, 0.0};
    QPointF dragNodeStartWorld_{0.0, 0.0};
    QPointF hoverPos_{0.0, 0.0};
};

// Header-only (NO Q_OBJECT) central document tab workbench for unified 2D/3D Animation Graphs.
class AnimationGraphEditorWidget final : public QWidget, public DocumentDraft
{
    std::string savedDraft_;
public:
    bool modified() const override {
        if(!loaded_)return false;
        try { return savedDraft_!=Assets::serializeAnimationGraph(draft_); }
        catch(const std::exception&){return true;}
    }
    bool saveDraft() override { applyChanges();return !modified(); }
    using ModelSnapshotProvider = std::function<std::shared_ptr<const Assets::ModelAsset>(Core::Uuid)>;
    using PosePreviewCallback = std::function<void(Core::Uuid skeleton, std::shared_ptr<const Assets::ModelAsset>, const Animation::SkeletonPose&)>;
    using PreviewStopCallback = std::function<void()>;

    AnimationGraphEditorWidget(
        EditorServices& services,
        const Project::ProjectContext& project,
        Assets::AssetRegistry& assets,
        const Core::Uuid assetId,
        ModelSnapshotProvider modelProvider,
        std::function<void()> onApplied = {},
        PosePreviewCallback on3DPreviewPose = {},
        PreviewStopCallback onPreviewStopped = {},
        QWidget* parent = nullptr)
        : QWidget(parent)
        , services_(services)
        , project_(project)
        , assets_(assets)
        , assetId_(assetId)
        , capturedSessionId_(project.sessionId())
        , capturedDocId_(services.documentId())
        , capturedDocGen_(services.documentGeneration())
        , modelProvider_(std::move(modelProvider))
        , onApplied_(std::move(onApplied))
        , on3DPreviewPose_(std::move(on3DPreviewPose))
        , onPreviewStopped_(std::move(onPreviewStopped))
    {
        setObjectName("AnimationGraphEditorTab");
        setFocusPolicy(Qt::StrongFocus);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        buildUi();
        loadFromDisk();
        refreshAllUi();
        if (canvas_ != nullptr)
            canvas_->fitView();

        modeListener_ = services_.onModeChanged([this](const EditorMode) {
            if (!services_.isEditing())
                stopPreview();
            updateEditingAvailability();
        });
    }

    ~AnimationGraphEditorWidget() override
    {
        stopPreview();
        if (modeListener_ != 0)
            services_.removeListener(modeListener_);
    }

    [[nodiscard]] QSize minimumSizeHint() const override { return QSize(260, 200); }
    [[nodiscard]] QSize sizeHint() const override { return QSize(720, 500); }

    [[nodiscard]] Core::Uuid assetId() const noexcept { return assetId_; }
    [[nodiscard]] bool loaded() const noexcept { return loaded_; }
    [[nodiscard]] bool isSkeletal() const noexcept { return draft_.skeleton.isValid(); }
    [[nodiscard]] bool isPreviewing() const noexcept { return previewing_; }
    [[nodiscard]] const Assets::AnimationGraphAsset& draft() const noexcept { return draft_; }
    [[nodiscard]] Assets::AnimationGraphAsset& mutableDraftForSmoke() noexcept { return draft_; }
    [[nodiscard]] const Animation::AnimationGraphPlayer& previewPlayer() const noexcept { return previewPlayer_; }
    [[nodiscard]] Animation::AnimationGraphPlayer& mutablePreviewPlayerForSmoke() noexcept { return previewPlayer_; }
    void stepPreviewForSmoke(const double dt) { updatePreviewFrame(dt); }
    [[nodiscard]] AnimationGraphCanvasWidget* canvas() const noexcept { return canvas_; }

    void refreshAssetList()
    {
        loadBindingInputs();
        rebuildInspectorSection();
    }

    void syncUiFromDraft()
    {
        refreshAllUi();
    }

    bool startPreview()
    {
        if (!loaded_)
            return false;
        loadBindingInputs();
        std::string err;
        if (!Animation::AnimationGraphPlayer::validateDefinition(draft_.graph, isSkeletal(), err))
        {
            setStatusMessage(I18n::translate(err.c_str()), true);
            return false;
        }
        bool bound = false;
        if (isSkeletal())
        {
            if (!loadedModel_)
            {
                setStatusMessage(I18n::translate("3D model asset is not loaded yet."), true);
                return false;
            }
            bound = previewPlayer_.bind(draft_.graph, loadedModel_, draft_.skeleton, draft_.motionNode, err);
        }
        else
        {
            if (!loadedFlipbook_)
            {
                setStatusMessage(I18n::translate("2D Flipbook asset is unavailable."), true);
                return false;
            }
            bound = previewPlayer_.bind(draft_.graph, loadedFlipbook_, err);
        }
        if (!bound)
        {
            setStatusMessage(I18n::translate(err.c_str()), true);
            return false;
        }

        previewing_ = true;
        previewPaused_ = false;
        previewClock_.restart();
        previewTimer_->start();
        rebuildParametersTable();
        updatePreviewFrame(0.0);
        setStatusMessage(I18n::translate("Previewing animation graph (isolated from scene and Skeleton clip preview)."), false);
        return true;
    }

    void pausePreview()
    {
        if (!previewing_)
            return;
        previewPaused_ = !previewPaused_;
        previewPlayer_.setPaused(previewPaused_);
        if (!previewPaused_)
            previewClock_.restart();
    }

    void stopPreview()
    {
        const bool was = previewing_;
        previewing_ = false;
        previewPaused_ = false;
        if (previewTimer_ != nullptr)
            previewTimer_->stop();
        if (canvas_ != nullptr)
            canvas_->setPlaybackHighlight(std::nullopt);
        if (previewReadoutLabel_ != nullptr)
            previewReadoutLabel_->setText(I18n::translate("Stopped"));
        if (was)
        {
            rebuildParametersTable();
            if (onPreviewStopped_)
                onPreviewStopped_();
        }
    }

    bool applyChanges()
    {
        if (!loaded_ || !services_.isEditing())
            return false;
        if (services_.projectContext() == nullptr
            || services_.projectContext()->sessionId() != capturedSessionId_
            || !capturedDocId_.isValid()
            || services_.documentId() != capturedDocId_
            || services_.documentGeneration() != capturedDocGen_)
        {
            setStatusMessage(I18n::translate("Animation graph edit context is stale"), true);
            return false;
        }

        loadBindingInputs();
        Assets::AnimationGraphInputs inputs{loadedFlipbook_, loadedModel_};
        std::string validErr;
        if (!Assets::validateAnimationGraphBinding(draft_, inputs, Scene::AnimationGraphComponent{}, validErr))
        {
            setStatusMessage(I18n::translate(validErr.c_str()), true);
            return false;
        }

        auto errorPtr = std::make_shared<std::string>();
        const bool ok = services_.executeCommand(
            std::make_unique<EditAnimationGraphCommand>(
                capturedSessionId_,
                capturedDocId_,
                capturedDocGen_,
                assets_,
                assetId_,
                expectedSourceHash_,
                draft_,
                errorPtr));
        if (!ok)
        {
            const std::string msg = (errorPtr && !errorPtr->empty())
                ? *errorPtr
                : std::string("Failed to save animation graph.");
            setStatusMessage(I18n::translate(msg.c_str()), true);
            return false;
        }

        try
        {
            savedDraft_ = Assets::serializeAnimationGraph(draft_);
            expectedSourceHash_ = Assets::AssetCache::hashText(savedDraft_);
        }
        catch (...)
        {
        }
        setStatusMessage(I18n::translate("Animation graph saved and queued for reimport."), false);
        if (onApplied_)
            onApplied_();
        return true;
    }

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event != nullptr && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter))
        {
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }

private:
    static void disableButtonAutoDefault(QWidget* root)
    {
        if (root == nullptr)
            return;
        for (QPushButton* btn : root->findChildren<QPushButton*>())
        {
            btn->setAutoDefault(false);
            btn->setDefault(false);
        }
    }

    void setStatusMessage(const QString& text, const bool isWarning)
    {
        if (statusLabel_ == nullptr)
            return;
        statusLabel_->setText(text);
        statusLabel_->setProperty("warningBanner", isWarning);
        statusLabel_->setProperty("muted", !isWarning);
        if (statusLabel_->style() != nullptr)
        {
            statusLabel_->style()->unpolish(statusLabel_);
            statusLabel_->style()->polish(statusLabel_);
        }
    }

    void buildUi()
    {
        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);

        auto* scrollArea = new QScrollArea(this);
        scrollArea->setWidgetResizable(true);
        scrollArea->setFrameShape(QFrame::NoFrame);
        scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

        auto* content = new QWidget(scrollArea);
        content->setMinimumWidth(0);
        auto* root = new QVBoxLayout(content);
        root->setContentsMargins(6, 6, 6, 6);
        root->setSpacing(6);

        // ===== 1. Top Control Bar =====
        auto* topRow = new QHBoxLayout();
        topRow->setSpacing(6);
        pathLabel_ = new QLabel(content);
        pathLabel_->setProperty("muted", true);
        pathLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        modeBadge_ = new QLabel(content);
        modeBadge_->setProperty("muted", true);

        addStateBtn_ = new QPushButton(I18n::translate("+ State"), content);
        addStateBtn_->setObjectName("AnimationGraphAddState");
        removeStateBtn_ = new QPushButton(I18n::translate("- State"), content);
        removeStateBtn_->setObjectName("AnimationGraphRemoveState");
        addTransitionBtn_ = new QPushButton(I18n::translate("+ Transition"), content);
        addTransitionBtn_->setObjectName("AnimationGraphAddTransition");
        removeTransitionBtn_ = new QPushButton(I18n::translate("- Transition"), content);
        removeTransitionBtn_->setObjectName("AnimationGraphRemoveTransition");
        fitBtn_ = new QPushButton(I18n::translate("Fit"), content);

        playBtn_ = new QPushButton(I18n::translate("Play"), content);
        playBtn_->setObjectName("AnimationGraphPlay");
        pauseBtn_ = new QPushButton(I18n::translate("Pause"), content);
        pauseBtn_->setObjectName("AnimationGraphPause");
        stopBtn_ = new QPushButton(I18n::translate("Stop"), content);
        stopBtn_->setObjectName("AnimationGraphStop");
        previewReadoutLabel_ = new QLabel(I18n::translate("Stopped"), content);
        previewReadoutLabel_->setProperty("muted", true);

        applyBtn_ = new QPushButton(I18n::translate("Apply Changes"), content);
        applyBtn_->setObjectName("AnimationGraphApply");
        applyBtn_->setProperty("variant", "primary");

        topRow->addWidget(pathLabel_, 1);
        topRow->addWidget(modeBadge_);
        topRow->addWidget(addStateBtn_);
        topRow->addWidget(removeStateBtn_);
        topRow->addWidget(addTransitionBtn_);
        topRow->addWidget(removeTransitionBtn_);
        topRow->addWidget(fitBtn_);
        topRow->addWidget(playBtn_);
        topRow->addWidget(pauseBtn_);
        topRow->addWidget(stopBtn_);
        topRow->addWidget(previewReadoutLabel_);
        topRow->addWidget(applyBtn_);
        root->addLayout(topRow);

        statusLabel_ = new QLabel(content);
        statusLabel_->setObjectName("AnimationGraphStatus");
        statusLabel_->setProperty("muted", true);
        statusLabel_->setWordWrap(true);
        statusLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        root->addWidget(statusLabel_);

        // ===== 2. Main 3-Pane Splitter (Parameters | Canvas | Inspector) =====
        auto* splitter = new QSplitter(Qt::Horizontal, content);
        splitter->setChildrenCollapsible(false);

        // --- Left Pane: AnimationGraphParameters ---
        auto* paramsPane = new QWidget(splitter);
        paramsPane->setObjectName("AnimationGraphParameters");
        paramsPane->setMinimumWidth(0);
        auto* paramsLayout = new QVBoxLayout(paramsPane);
        paramsLayout->setContentsMargins(2, 2, 2, 2);
        paramsLayout->setSpacing(4);

        auto* paramsHeader = new QHBoxLayout();
        auto* paramsTitle = new QLabel(I18n::translate("Parameters"), paramsPane);
        addParamBtn_ = new QPushButton(QStringLiteral("+"), paramsPane);
        addParamBtn_->setFixedWidth(26);
        removeParamBtn_ = new QPushButton(QStringLiteral("-"), paramsPane);
        removeParamBtn_->setFixedWidth(26);
        paramsHeader->addWidget(paramsTitle);
        paramsHeader->addStretch(1);
        paramsHeader->addWidget(addParamBtn_);
        paramsHeader->addWidget(removeParamBtn_);
        paramsLayout->addLayout(paramsHeader);

        paramsTable_ = new QTableWidget(0, 3, paramsPane);
        paramsTable_->setHorizontalHeaderLabels({
            I18n::translate("Name"),
            I18n::translate("Type"),
            I18n::translate("Value")});
        paramsTable_->horizontalHeader()->setMinimumSectionSize(56);
        paramsTable_->horizontalHeader()->setStretchLastSection(true);
        paramsTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
        paramsTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Interactive);
        paramsTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
        paramsTable_->setColumnWidth(0, 108);
        paramsTable_->setColumnWidth(1, 76);
        paramsTable_->setColumnWidth(2, 72);
        paramsTable_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        paramsTable_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        paramsTable_->verticalHeader()->setVisible(false);
        paramsTable_->verticalHeader()->setDefaultSectionSize(28);
        paramsTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        paramsTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        paramsLayout->addWidget(paramsTable_, 1);

        // --- Center Pane: AnimationGraphCanvas ---
        canvas_ = new AnimationGraphCanvasWidget(splitter);

        // --- Right Pane: AnimationGraphTransition (State & Transition Properties) ---
        auto* rightPane = new QWidget(splitter);
        rightPane->setObjectName("AnimationGraphTransition");
        rightPane->setMinimumWidth(0);
        auto* rightLayout = new QVBoxLayout(rightPane);
        rightLayout->setContentsMargins(4, 2, 4, 2);
        rightLayout->setSpacing(6);

        selectionTitleLabel_ = new QLabel(I18n::translate("Selection"), rightPane);
        rightLayout->addWidget(selectionTitleLabel_);

        // State editor group
        stateEditorBox_ = new QWidget(rightPane);
        auto* stateLayout = new QVBoxLayout(stateEditorBox_);
        stateLayout->setContentsMargins(0, 0, 0, 0);
        stateLayout->setSpacing(5);

        stateNameEdit_ = new QLineEdit(stateEditorBox_);
        stateNameEdit_->setPlaceholderText(I18n::translate("State Name"));
        stateDefaultCheck_ = new QCheckBox(I18n::translate("Default State"), stateEditorBox_);

        auto* clipRow = new QHBoxLayout();
        auto* clipLbl = new QLabel(I18n::translate("Clip"), stateEditorBox_);
        clipLbl->setProperty("muted", true);
        stateClipCombo_ = new QComboBox(stateEditorBox_);
        Theme::configureComboBox(stateClipCombo_);
        stateClipCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        stateClipCombo_->setMinimumContentsLength(8);
        clipRow->addWidget(clipLbl);
        clipRow->addWidget(stateClipCombo_, 1);

        auto* loopSpeedRow = new QHBoxLayout();
        auto* loopLbl = new QLabel(I18n::translate("Loop"), stateEditorBox_);
        loopLbl->setProperty("muted", true);
        stateLoopCombo_ = new QComboBox(stateEditorBox_);
        Theme::configureComboBox(stateLoopCombo_);
        stateLoopCombo_->addItem(I18n::translate("Default"), 0);
        stateLoopCombo_->addItem(I18n::translate("Loop"), 1);
        stateLoopCombo_->addItem(I18n::translate("Once"), 2);
        auto* speedLbl = new QLabel(I18n::translate("Speed"), stateEditorBox_);
        speedLbl->setProperty("muted", true);
        stateSpeedSpin_ = new QDoubleSpinBox(stateEditorBox_);
        stateSpeedSpin_->setRange(-10.0, 10.0);
        stateSpeedSpin_->setSingleStep(0.1);
        stateSpeedSpin_->setDecimals(2);
        stateSpeedSpin_->setProperty("noButtons", true);
        stateSpeedSpin_->setFixedWidth(60);
        loopSpeedRow->addWidget(loopLbl);
        loopSpeedRow->addWidget(stateLoopCombo_, 1);
        loopSpeedRow->addWidget(speedLbl);
        loopSpeedRow->addWidget(stateSpeedSpin_);

        // 3D-only Speed Blend sub-box
        speedBlendBox_ = new QWidget(stateEditorBox_);
        auto* sbLayout = new QVBoxLayout(speedBlendBox_);
        sbLayout->setContentsMargins(0, 4, 0, 0);
        sbLayout->setSpacing(4);
        speedBlendCheck_ = new QCheckBox(I18n::translate("Speed Blend (3D)"), speedBlendBox_);
        auto* sbClipRow = new QHBoxLayout();
        auto* sbClipLbl = new QLabel(I18n::translate("Fast Clip"), speedBlendBox_);
        sbClipLbl->setProperty("muted", true);
        speedBlendFastClipCombo_ = new QComboBox(speedBlendBox_);
        Theme::configureComboBox(speedBlendFastClipCombo_);
        sbClipRow->addWidget(sbClipLbl);
        sbClipRow->addWidget(speedBlendFastClipCombo_, 1);
        auto* sbParamRow = new QHBoxLayout();
        auto* sbParamLbl = new QLabel(I18n::translate("Parameter"), speedBlendBox_);
        sbParamLbl->setProperty("muted", true);
        speedBlendParamCombo_ = new QComboBox(speedBlendBox_);
        Theme::configureComboBox(speedBlendParamCombo_);
        sbParamRow->addWidget(sbParamLbl);
        sbParamRow->addWidget(speedBlendParamCombo_, 1);
        auto* sbRangeRow = new QHBoxLayout();
        auto* sbSlowLbl = new QLabel(I18n::translate("Slow"), speedBlendBox_);
        sbSlowLbl->setProperty("muted", true);
        speedBlendSlowSpin_ = new QDoubleSpinBox(speedBlendBox_);
        speedBlendSlowSpin_->setRange(-1000.0, 1000.0);
        speedBlendSlowSpin_->setProperty("noButtons", true);
        auto* sbFastLbl = new QLabel(I18n::translate("Fast"), speedBlendBox_);
        sbFastLbl->setProperty("muted", true);
        speedBlendFastSpin_ = new QDoubleSpinBox(speedBlendBox_);
        speedBlendFastSpin_->setRange(-1000.0, 1000.0);
        speedBlendFastSpin_->setProperty("noButtons", true);
        sbRangeRow->addWidget(sbSlowLbl);
        sbRangeRow->addWidget(speedBlendSlowSpin_, 1);
        sbRangeRow->addWidget(sbFastLbl);
        sbRangeRow->addWidget(speedBlendFastSpin_, 1);
        sbLayout->addWidget(speedBlendCheck_);
        sbLayout->addLayout(sbClipRow);
        sbLayout->addLayout(sbParamRow);
        sbLayout->addLayout(sbRangeRow);

        stateLayout->addWidget(stateNameEdit_);
        stateLayout->addWidget(stateDefaultCheck_);
        stateLayout->addLayout(clipRow);
        stateLayout->addLayout(loopSpeedRow);
        stateLayout->addWidget(speedBlendBox_);
        rightLayout->addWidget(stateEditorBox_);

        // Transition editor group
        transitionEditorBox_ = new QWidget(rightPane);
        auto* trLayout = new QVBoxLayout(transitionEditorBox_);
        trLayout->setContentsMargins(0, 0, 0, 0);
        trLayout->setSpacing(5);

        trEndpointsLabel_ = new QLabel(transitionEditorBox_);
        trEndpointsLabel_->setProperty("muted", true);
        trLayout->addWidget(trEndpointsLabel_);

        auto* prioRow = new QHBoxLayout();
        auto* prioLbl = new QLabel(I18n::translate("Priority"), transitionEditorBox_);
        prioLbl->setProperty("muted", true);
        trPrioritySpin_ = new QSpinBox(transitionEditorBox_);
        trPrioritySpin_->setRange(-1000, 1000);
        trPrioritySpin_->setProperty("noButtons", true);
        prioRow->addWidget(prioLbl);
        prioRow->addWidget(trPrioritySpin_, 1);
        trLayout->addLayout(prioRow);

        auto* exitRow = new QHBoxLayout();
        trExitTimeCheck_ = new QCheckBox(I18n::translate("Exit Time"), transitionEditorBox_);
        trExitTimeSpin_ = new QDoubleSpinBox(transitionEditorBox_);
        trExitTimeSpin_->setRange(0.0, 1.0);
        trExitTimeSpin_->setSingleStep(0.05);
        trExitTimeSpin_->setDecimals(2);
        trExitTimeSpin_->setProperty("noButtons", true);
        exitRow->addWidget(trExitTimeCheck_);
        exitRow->addWidget(trExitTimeSpin_, 1);
        trLayout->addLayout(exitRow);

        // 3D-only Fade Duration row (hidden in 2D)
        trFadeRowWidget_ = new QWidget(transitionEditorBox_);
        auto* fadeRow = new QHBoxLayout(trFadeRowWidget_);
        fadeRow->setContentsMargins(0, 0, 0, 0);
        auto* fadeLbl = new QLabel(I18n::translate("Fade (s)"), trFadeRowWidget_);
        fadeLbl->setProperty("muted", true);
        trFadeSpin_ = new QDoubleSpinBox(trFadeRowWidget_);
        trFadeSpin_->setObjectName("AnimationGraphFadeSeconds");
        trFadeSpin_->setRange(0.0, 10.0);
        trFadeSpin_->setSingleStep(0.05);
        trFadeSpin_->setDecimals(2);
        trFadeSpin_->setProperty("noButtons", true);
        fadeRow->addWidget(fadeLbl);
        fadeRow->addWidget(trFadeSpin_, 1);
        trLayout->addWidget(trFadeRowWidget_);

        auto* condHeader = new QHBoxLayout();
        auto* condLbl = new QLabel(I18n::translate("Conditions"), transitionEditorBox_);
        addCondBtn_ = new QPushButton(QStringLiteral("+"), transitionEditorBox_);
        addCondBtn_->setFixedWidth(26);
        removeCondBtn_ = new QPushButton(QStringLiteral("-"), transitionEditorBox_);
        removeCondBtn_->setFixedWidth(26);
        condHeader->addWidget(condLbl);
        condHeader->addStretch(1);
        condHeader->addWidget(addCondBtn_);
        condHeader->addWidget(removeCondBtn_);
        trLayout->addLayout(condHeader);

        condsTable_ = new QTableWidget(0, 3, transitionEditorBox_);
        condsTable_->setHorizontalHeaderLabels({
            I18n::translate("Parameter"),
            I18n::translate("Op"),
            I18n::translate("Value")});
        condsTable_->horizontalHeader()->setMinimumSectionSize(52);
        condsTable_->horizontalHeader()->setStretchLastSection(true);
        condsTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
        condsTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Interactive);
        condsTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
        condsTable_->setColumnWidth(0, 96);
        condsTable_->setColumnWidth(1, 58);
        condsTable_->setColumnWidth(2, 64);
        condsTable_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        condsTable_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        condsTable_->verticalHeader()->setVisible(false);
        condsTable_->verticalHeader()->setDefaultSectionSize(28);
        condsTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        condsTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        trLayout->addWidget(condsTable_, 1);

        rightLayout->addWidget(transitionEditorBox_, 1);
        rightLayout->addStretch(1);

        splitter->addWidget(paramsPane);
        splitter->addWidget(canvas_);
        splitter->addWidget(rightPane);
        splitter->setStretchFactor(0, 2);
        splitter->setStretchFactor(1, 5);
        splitter->setStretchFactor(2, 3);
        root->addWidget(splitter, 1);

        scrollArea->setWidget(content);
        outer->addWidget(scrollArea, 1);

        previewTimer_ = new QTimer(this);
        previewTimer_->setInterval(16);
        connect(previewTimer_, &QTimer::timeout, this, [this]() {
            if (!previewing_ || previewPaused_)
                return;
            const double dt = static_cast<double>(previewClock_.restart()) / 1000.0;
            updatePreviewFrame(std::clamp(dt, 0.0, 0.1));
        });

        wireSignals();
        disableButtonAutoDefault(this);
    }

    void wireSignals()
    {
        connect(addStateBtn_, &QPushButton::clicked, this, [this]() { addState(); });
        connect(removeStateBtn_, &QPushButton::clicked, this, [this]() { removeSelectedState(); });
        connect(addTransitionBtn_, &QPushButton::clicked, this, [this]() {
            if (canvas_ != nullptr)
                canvas_->setConnectMode(!canvas_->connectMode());
        });
        connect(removeTransitionBtn_, &QPushButton::clicked, this, [this]() { removeSelectedTransition(); });
        connect(fitBtn_, &QPushButton::clicked, this, [this]() {
            if (canvas_ != nullptr)
                canvas_->fitView();
        });
        connect(playBtn_, &QPushButton::clicked, this, [this]() { startPreview(); });
        connect(pauseBtn_, &QPushButton::clicked, this, [this]() { pausePreview(); });
        connect(stopBtn_, &QPushButton::clicked, this, [this]() { stopPreview(); });
        connect(applyBtn_, &QPushButton::clicked, this, [this]() { applyChanges(); });

        connect(addParamBtn_, &QPushButton::clicked, this, [this]() { addParameter(); });
        connect(removeParamBtn_, &QPushButton::clicked, this, [this]() { removeSelectedParameter(); });

        canvas_->onStateSelected = [this](const Core::Uuid id) {
            selectedState_ = id;
            selectedTransition_.reset();
            rebuildInspectorSection();
        };
        canvas_->onTransitionSelected = [this](const int idx) {
            selectedTransition_ = idx;
            selectedState_.reset();
            rebuildInspectorSection();
        };
        canvas_->onSelectionCleared = [this]() {
            selectedState_.reset();
            selectedTransition_.reset();
            rebuildInspectorSection();
        };
        canvas_->onNodeMoved = [this](const Core::Uuid id, const glm::vec2 pos) {
            draft_.nodePositions[id] = pos;
        };
        canvas_->onTransitionRequested = [this](const Core::Uuid from, const Core::Uuid to) {
            Animation::GraphTransition tr;
            tr.from = from;
            tr.to = to;
            tr.priority = 0;
            tr.fadeSeconds = isSkeletal() ? 0.15 : 0.0;
            draft_.graph.transitions.push_back(std::move(tr));
            selectedTransition_ = static_cast<int>(draft_.graph.transitions.size()) - 1;
            selectedState_.reset();
            canvas_->setSelectedTransition(selectedTransition_);
            rebuildInspectorSection();
        };

        connect(stateNameEdit_, &QLineEdit::editingFinished, this, [this]() {
            if (rebuildingUi_)
                return;
            if (auto* st = selectedStatePtr())
            {
                const std::string next = stateNameEdit_->text().trimmed().toStdString();
                if (!next.empty())
                {
                    st->name = next;
                    canvas_->update();
                }
            }
        });
        connect(stateDefaultCheck_, &QCheckBox::toggled, this, [this](const bool checked) {
            if (rebuildingUi_ || !checked || !selectedState_.has_value())
                return;
            draft_.graph.defaultState = *selectedState_;
            canvas_->update();
        });
        connect(stateClipCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (rebuildingUi_)
                return;
            if (auto* st = selectedStatePtr())
            {
                if (isSkeletal())
                {
                    const auto id = Core::Uuid::parse(stateClipCombo_->currentData().toString().toStdString());
                    if (auto* sk = std::get_if<Animation::SkeletalState>(&st->clip); sk != nullptr && id.has_value())
                        sk->clip = *id;
                }
                else
                {
                    st->clip = stateClipCombo_->currentData().toString().toStdString();
                }
                canvas_->update();
            }
        });
        connect(stateLoopCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (rebuildingUi_)
                return;
            if (auto* st = selectedStatePtr())
            {
                const int mode = stateLoopCombo_->currentData().toInt();
                if (mode == 0) st->loop.reset();
                else st->loop = (mode == 1);
            }
        });
        connect(stateSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](const double v) {
            if (rebuildingUi_)
                return;
            if (auto* st = selectedStatePtr())
                st->speed = v;
        });

        auto commitSpeedBlend = [this]() {
            if (rebuildingUi_ || !isSkeletal())
                return;
            auto* st = selectedStatePtr();
            if (st == nullptr)
                return;
            auto* sk = std::get_if<Animation::SkeletalState>(&st->clip);
            if (sk == nullptr)
                return;
            if (!speedBlendCheck_->isChecked())
            {
                sk->speedBlend.reset();
                return;
            }
            Animation::SpeedBlend sb;
            if (const auto id = Core::Uuid::parse(speedBlendFastClipCombo_->currentData().toString().toStdString()))
                sb.fastClip = *id;
            sb.parameter = speedBlendParamCombo_->currentText().toStdString();
            sb.slowSpeed = speedBlendSlowSpin_->value();
            sb.fastSpeed = speedBlendFastSpin_->value();
            sk->speedBlend = sb;
        };
        connect(speedBlendCheck_, &QCheckBox::toggled, this, [commitSpeedBlend](bool) { commitSpeedBlend(); });
        connect(speedBlendFastClipCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [commitSpeedBlend](int) { commitSpeedBlend(); });
        connect(speedBlendParamCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [commitSpeedBlend](int) { commitSpeedBlend(); });
        connect(speedBlendSlowSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [commitSpeedBlend](double) { commitSpeedBlend(); });
        connect(speedBlendFastSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [commitSpeedBlend](double) { commitSpeedBlend(); });

        connect(trPrioritySpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](const int v) {
            if (rebuildingUi_)
                return;
            if (auto* tr = selectedTransitionPtr())
                tr->priority = v;
        });
        connect(trExitTimeCheck_, &QCheckBox::toggled, this, [this](const bool checked) {
            if (rebuildingUi_)
                return;
            trExitTimeSpin_->setEnabled(checked);
            if (auto* tr = selectedTransitionPtr())
            {
                if (checked) tr->exitTime = trExitTimeSpin_->value();
                else tr->exitTime.reset();
            }
        });
        connect(trExitTimeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](const double v) {
            if (rebuildingUi_)
                return;
            if (auto* tr = selectedTransitionPtr(); tr != nullptr && trExitTimeCheck_->isChecked())
                tr->exitTime = v;
        });
        connect(trFadeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](const double v) {
            if (rebuildingUi_ || !isSkeletal())
                return;
            if (auto* tr = selectedTransitionPtr())
                tr->fadeSeconds = v;
        });
        connect(addCondBtn_, &QPushButton::clicked, this, [this]() { addCondition(); });
        connect(removeCondBtn_, &QPushButton::clicked, this, [this]() { removeSelectedCondition(); });
    }

    void loadFromDisk()
    {
        loaded_ = false;
        const auto* rec = assets_.find(assetId_);
        if (rec == nullptr || rec->type != Assets::AssetType::AnimationGraph)
        {
            setStatusMessage(I18n::translate("Animation graph resource is missing"), true);
            return;
        }
        pathLabel_->setText(QString::fromStdWString(rec->relativePath.wstring()));
        const std::filesystem::path absPath = project_.assetsPath() / rec->relativePath;
        std::ifstream input(absPath, std::ios::binary);
        if (!input)
        {
            setStatusMessage(I18n::translate("Cannot read animation graph source"), true);
            return;
        }
        const std::string raw(std::istreambuf_iterator<char>{input}, {});
        std::string parseError;
        auto parsed = Assets::parseAnimationGraph(raw, parseError);
        if (!parsed.has_value())
        {
            setStatusMessage(QString(I18n::translate("Failed to parse animation graph: %1")).arg(QString::fromStdString(parseError)), true);
            return;
        }
        expectedSourceHash_ = Assets::AssetCache::hashText(raw);
        draft_ = std::move(*parsed);
        savedDraft_ = Assets::serializeAnimationGraph(draft_);
        loaded_ = true;
        modeBadge_->setText(isSkeletal() ? I18n::translate("3D Skeletal") : I18n::translate("2D Flipbook"));
        loadBindingInputs();
        setStatusMessage(I18n::translate("Editing local copy. Click Apply Changes to save and record undo history."), false);
    }

    void loadBindingInputs()
    {
        loadedFlipbook_.reset();
        loadedModel_.reset();
        if (!loaded_ || !draft_.source.isValid())
            return;
        if (isSkeletal())
        {
            if (modelProvider_)
                loadedModel_ = modelProvider_(draft_.source);
            if (!loadedModel_)
            {
                std::string err;
                if (auto inspected = inspectSkeletalModel(project_, assets_, draft_.source, err))
                    loadedModel_ = std::move(inspected);
            }
        }
        else
        {
            if (const auto* rec = assets_.find(draft_.source); rec != nullptr && rec->type == Assets::AssetType::Flipbook)
            {
                std::ifstream in(project_.assetsPath() / rec->relativePath, std::ios::binary);
                if (in)
                {
                    const std::string txt(std::istreambuf_iterator<char>{in}, {});
                    std::string err;
                    if (auto fb = Assets::parseFlipbook(txt, err); fb.has_value())
                        loadedFlipbook_ = std::make_shared<const Animation::Flipbook>(std::move(*fb));
                }
            }
        }
    }

    void refreshAllUi()
    {
        canvas_->setGraph(loaded_ ? &draft_ : nullptr);
        if (loaded_ && !selectedState_.has_value() && !selectedTransition_.has_value() && !draft_.graph.states.empty())
            selectedState_ = draft_.graph.defaultState.isValid() ? draft_.graph.defaultState : draft_.graph.states.front().id;
        canvas_->setSelectedState(selectedState_);
        canvas_->setSelectedTransition(selectedTransition_);
        rebuildParametersTable();
        rebuildInspectorSection();
        updateEditingAvailability();
    }

    void updateEditingAvailability()
    {
        const bool canEdit = loaded_ && services_.isEditing();
        applyBtn_->setEnabled(canEdit);
        addStateBtn_->setEnabled(canEdit);
        removeStateBtn_->setEnabled(canEdit);
        addTransitionBtn_->setEnabled(canEdit);
        removeTransitionBtn_->setEnabled(canEdit);
        addParamBtn_->setEnabled(canEdit);
        removeParamBtn_->setEnabled(canEdit);
    }

    [[nodiscard]] Animation::GraphState* selectedStatePtr()
    {
        if (!selectedState_.has_value())
            return nullptr;
        for (auto& s : draft_.graph.states)
        {
            if (s.id == *selectedState_)
                return &s;
        }
        return nullptr;
    }

    [[nodiscard]] Animation::GraphTransition* selectedTransitionPtr()
    {
        if (!selectedTransition_.has_value())
            return nullptr;
        const int idx = *selectedTransition_;
        if (idx < 0 || static_cast<std::size_t>(idx) >= draft_.graph.transitions.size())
            return nullptr;
        return &draft_.graph.transitions[static_cast<std::size_t>(idx)];
    }

    void addState()
    {
        if (!loaded_ || !services_.isEditing())
            return;
        Animation::GraphState st;
        st.id = Core::Uuid::generate();
        st.name = "State_" + std::to_string(draft_.graph.states.size() + 1);
        if (isSkeletal())
        {
            Animation::SkeletalState sk;
            if (loadedModel_)
            {
                for (const auto& c : loadedModel_->animations)
                {
                    if (std::find(c.skeletons.begin(), c.skeletons.end(), draft_.skeleton) != c.skeletons.end())
                    {
                        sk.clip = c.id;
                        break;
                    }
                }
            }
            st.clip = std::move(sk);
        }
        else
        {
            std::string firstClip;
            if (loadedFlipbook_ && !loadedFlipbook_->clips.empty())
                firstClip = loadedFlipbook_->clips.front().name;
            st.clip = std::move(firstClip);
        }
        const std::size_t idx = draft_.graph.states.size();
        draft_.nodePositions[st.id] = glm::vec2(60.0F + static_cast<float>(idx % 4) * 200.0F, 60.0F + static_cast<float>(idx / 4) * 100.0F);
        if (!draft_.graph.defaultState.isValid())
            draft_.graph.defaultState = st.id;
        draft_.graph.states.push_back(std::move(st));
        selectedState_ = draft_.graph.states.back().id;
        selectedTransition_.reset();
        canvas_->setSelectedState(selectedState_);
        rebuildInspectorSection();
    }

    void removeSelectedState()
    {
        if (!loaded_ || !services_.isEditing() || !selectedState_.has_value() || draft_.graph.states.size() <= 1)
            return;
        const Core::Uuid victim = *selectedState_;
        std::erase_if(draft_.graph.states, [victim](const auto& s) { return s.id == victim; });
        std::erase_if(draft_.graph.transitions, [victim](const auto& t) { return t.from == victim || t.to == victim; });
        draft_.nodePositions.erase(victim);
        if (draft_.graph.defaultState == victim && !draft_.graph.states.empty())
            draft_.graph.defaultState = draft_.graph.states.front().id;
        selectedState_ = draft_.graph.states.empty() ? std::nullopt : std::optional(draft_.graph.states.front().id);
        canvas_->setSelectedState(selectedState_);
        rebuildInspectorSection();
    }

    void removeSelectedTransition()
    {
        if (!loaded_ || !services_.isEditing() || !selectedTransition_.has_value())
            return;
        const int idx = *selectedTransition_;
        if (idx >= 0 && static_cast<std::size_t>(idx) < draft_.graph.transitions.size())
            draft_.graph.transitions.erase(draft_.graph.transitions.begin() + idx);
        selectedTransition_.reset();
        canvas_->setSelectedTransition(std::nullopt);
        rebuildInspectorSection();
    }

    void addParameter()
    {
        if (!loaded_ || !services_.isEditing())
            return;
        std::string base = "param_" + std::to_string(draft_.graph.parameters.size() + 1);
        Animation::GraphParameter p;
        p.name = base;
        p.type = Animation::ParameterType::Boolean;
        p.initial = false;
        draft_.graph.parameters.push_back(std::move(p));
        rebuildParametersTable();
        rebuildInspectorSection();
    }

    void removeSelectedParameter()
    {
        if (!loaded_ || !services_.isEditing())
            return;
        const int row = paramsTable_->currentRow();
        if (row < 0 || static_cast<std::size_t>(row) >= draft_.graph.parameters.size())
            return;
        draft_.graph.parameters.erase(draft_.graph.parameters.begin() + row);
        rebuildParametersTable();
        rebuildInspectorSection();
    }

    void rebuildParametersTable()
    {
        if (paramsTable_ == nullptr)
            return;
        rebuildingUi_ = true;
        paramsTable_->clearContents();
        paramsTable_->setRowCount(static_cast<int>(draft_.graph.parameters.size()));
        for (std::size_t i = 0; i < draft_.graph.parameters.size(); ++i)
        {
            const auto& param = draft_.graph.parameters[i];
            const int row = static_cast<int>(i);

            auto* nameEdit = new QLineEdit(QString::fromStdString(param.name), paramsTable_);
            nameEdit->setMinimumWidth(60);
            nameEdit->setEnabled(!previewing_ && services_.isEditing());
            connect(nameEdit, &QLineEdit::editingFinished, this, [this, i, nameEdit]() {
                if (rebuildingUi_ || i >= draft_.graph.parameters.size())
                    return;
                const std::string next = nameEdit->text().trimmed().toStdString();
                if (!next.empty())
                    draft_.graph.parameters[i].name = next;
            });
            paramsTable_->setCellWidget(row, 0, nameEdit);

            auto* typeCombo = new QComboBox(paramsTable_);
            Theme::configureComboBox(typeCombo);
            typeCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            typeCombo->setMinimumContentsLength(3);
            typeCombo->setMinimumWidth(56);
            typeCombo->addItem(I18n::translate("Bool"), static_cast<int>(Animation::ParameterType::Boolean));
            typeCombo->addItem(I18n::translate("Number"), static_cast<int>(Animation::ParameterType::Number));
            typeCombo->addItem(I18n::translate("Trigger"), static_cast<int>(Animation::ParameterType::Trigger));
            typeCombo->setCurrentIndex(static_cast<int>(param.type));
            typeCombo->setEnabled(!previewing_ && services_.isEditing());
            connect(typeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, i, typeCombo](int) {
                if (rebuildingUi_ || i >= draft_.graph.parameters.size())
                    return;
                const auto nextType = static_cast<Animation::ParameterType>(typeCombo->currentData().toInt());
                draft_.graph.parameters[i].type = nextType;
                if (nextType == Animation::ParameterType::Number)
                    draft_.graph.parameters[i].initial = 0.0;
                else
                    draft_.graph.parameters[i].initial = false;
                rebuildParametersTable();
                rebuildInspectorSection();
            });
            paramsTable_->setCellWidget(row, 1, typeCombo);

            if (param.type == Animation::ParameterType::Boolean)
            {
                auto* cb = new QCheckBox(paramsTable_);
                cb->setChecked(std::holds_alternative<bool>(param.initial) && std::get<bool>(param.initial));
                connect(cb, &QCheckBox::toggled, this, [this, i](const bool checked) {
                    if (rebuildingUi_ || i >= draft_.graph.parameters.size())
                        return;
                    if (previewing_)
                        static_cast<void>(previewPlayer_.setBoolean(draft_.graph.parameters[i].name, checked));
                    else
                        draft_.graph.parameters[i].initial = checked;
                });
                paramsTable_->setCellWidget(row, 2, cb);
            }
            else if (param.type == Animation::ParameterType::Number)
            {
                auto* sp = new QDoubleSpinBox(paramsTable_);
                sp->setMinimumWidth(52);
                sp->setRange(-10000.0, 10000.0);
                sp->setSingleStep(0.1);
                sp->setDecimals(2);
                sp->setProperty("noButtons", true);
                sp->setValue(std::holds_alternative<double>(param.initial) ? std::get<double>(param.initial) : 0.0);
                connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, i](const double v) {
                    if (rebuildingUi_ || i >= draft_.graph.parameters.size())
                        return;
                    if (previewing_)
                        static_cast<void>(previewPlayer_.setNumber(draft_.graph.parameters[i].name, v));
                    else
                        draft_.graph.parameters[i].initial = v;
                });
                paramsTable_->setCellWidget(row, 2, sp);
            }
            else
            {
                auto* fireBtn = new QPushButton(I18n::translate("Fire"), paramsTable_);
                fireBtn->setMinimumWidth(48);
                fireBtn->setAutoDefault(false);
                fireBtn->setDefault(false);
                fireBtn->setEnabled(previewing_);
                connect(fireBtn, &QPushButton::clicked, this, [this, i]() {
                    if (previewing_ && i < draft_.graph.parameters.size())
                        static_cast<void>(previewPlayer_.trigger(draft_.graph.parameters[i].name));
                });
                paramsTable_->setCellWidget(row, 2, fireBtn);
            }
        }
        rebuildingUi_ = false;
    }

    void rebuildInspectorSection()
    {
        rebuildingUi_ = true;
        auto* st = selectedStatePtr();
        auto* tr = selectedTransitionPtr();

        stateEditorBox_->setVisible(st != nullptr);
        transitionEditorBox_->setVisible(tr != nullptr);

        if (st != nullptr)
        {
            selectionTitleLabel_->setText(I18n::translate("State Properties"));
            stateNameEdit_->setText(QString::fromStdString(st->name));
            stateDefaultCheck_->setChecked(st->id == draft_.graph.defaultState);
            stateDefaultCheck_->setEnabled(st->id != draft_.graph.defaultState && services_.isEditing());
            stateSpeedSpin_->setValue(st->speed);
            if (!st->loop.has_value()) stateLoopCombo_->setCurrentIndex(0);
            else stateLoopCombo_->setCurrentIndex(*st->loop ? 1 : 2);

            stateClipCombo_->clear();
            if (isSkeletal())
            {
                const auto* sk = std::get_if<Animation::SkeletalState>(&st->clip);
                const Core::Uuid curClip = sk != nullptr ? sk->clip : Core::Uuid{};
                if (loadedModel_)
                {
                    for (const auto& c : loadedModel_->animations)
                    {
                        if (std::find(c.skeletons.begin(), c.skeletons.end(), draft_.skeleton) != c.skeletons.end())
                        {
                            stateClipCombo_->addItem(
                                QString::fromStdString(c.name.empty() ? c.id.toString() : c.name),
                                QString::fromStdString(c.id.toString()));
                        }
                    }
                }
                if (const int idx = stateClipCombo_->findData(QString::fromStdString(curClip.toString())); idx >= 0)
                    stateClipCombo_->setCurrentIndex(idx);

                // 3D Speed Blend
                speedBlendBox_->setVisible(true);
                speedBlendFastClipCombo_->clear();
                if (loadedModel_)
                {
                    for (const auto& c : loadedModel_->animations)
                    {
                        if (std::find(c.skeletons.begin(), c.skeletons.end(), draft_.skeleton) != c.skeletons.end())
                        {
                            speedBlendFastClipCombo_->addItem(
                                QString::fromStdString(c.name.empty() ? c.id.toString() : c.name),
                                QString::fromStdString(c.id.toString()));
                        }
                    }
                }
                speedBlendParamCombo_->clear();
                for (const auto& p : draft_.graph.parameters)
                {
                    if (p.type == Animation::ParameterType::Number)
                        speedBlendParamCombo_->addItem(QString::fromStdString(p.name));
                }
                const bool hasSb = (sk != nullptr && sk->speedBlend.has_value());
                speedBlendCheck_->setChecked(hasSb);
                if (hasSb)
                {
                    if (const int idx = speedBlendFastClipCombo_->findData(QString::fromStdString(sk->speedBlend->fastClip.toString())); idx >= 0)
                        speedBlendFastClipCombo_->setCurrentIndex(idx);
                    if (const int pidx = speedBlendParamCombo_->findText(QString::fromStdString(sk->speedBlend->parameter)); pidx >= 0)
                        speedBlendParamCombo_->setCurrentIndex(pidx);
                    speedBlendSlowSpin_->setValue(sk->speedBlend->slowSpeed);
                    speedBlendFastSpin_->setValue(sk->speedBlend->fastSpeed);
                }
            }
            else
            {
                speedBlendBox_->setVisible(false);
                const auto* curClip = std::get_if<std::string>(&st->clip);
                if (loadedFlipbook_)
                {
                    for (const auto& c : loadedFlipbook_->clips)
                        stateClipCombo_->addItem(QString::fromStdString(c.name), QString::fromStdString(c.name));
                }
                if (curClip != nullptr)
                {
                    const int idx = stateClipCombo_->findData(QString::fromStdString(*curClip));
                    if (idx >= 0)
                        stateClipCombo_->setCurrentIndex(idx);
                }
            }
        }
        else if (tr != nullptr)
        {
            selectionTitleLabel_->setText(I18n::translate("Transition Properties"));
            auto stateNameFor = [this](const Core::Uuid id) -> QString {
                for (const auto& s : draft_.graph.states)
                    if (s.id == id) return QString::fromStdString(s.name);
                return QStringLiteral("?");
            };
            trEndpointsLabel_->setText(QStringLiteral("%1 -> %2").arg(stateNameFor(tr->from), stateNameFor(tr->to)));
            trPrioritySpin_->setValue(tr->priority);
            trExitTimeCheck_->setChecked(tr->exitTime.has_value());
            trExitTimeSpin_->setEnabled(tr->exitTime.has_value());
            trExitTimeSpin_->setValue(tr->exitTime.value_or(0.9));
            // 2D hides fade duration; 3D shows fade duration
            trFadeRowWidget_->setVisible(isSkeletal());
            trFadeSpin_->setValue(tr->fadeSeconds);
            rebuildConditionsTable(*tr);
        }
        else
        {
            selectionTitleLabel_->setText(I18n::translate("Select a state or transition on the canvas"));
        }
        rebuildingUi_ = false;
    }

    void addCondition()
    {
        auto* tr = selectedTransitionPtr();
        if (tr == nullptr || !services_.isEditing() || draft_.graph.parameters.empty())
            return;
        const auto& firstP = draft_.graph.parameters.front();
        Animation::GraphCondition c;
        c.parameter = firstP.name;
        c.comparison = Animation::Comparison::Equal;
        c.value = (firstP.type == Animation::ParameterType::Number)
            ? Animation::ParameterValue(0.0)
            : Animation::ParameterValue(true);
        tr->conditions.push_back(std::move(c));
        rebuildInspectorSection();
    }

    void removeSelectedCondition()
    {
        auto* tr = selectedTransitionPtr();
        if (tr == nullptr || !services_.isEditing())
            return;
        const int row = condsTable_->currentRow();
        if (row >= 0 && static_cast<std::size_t>(row) < tr->conditions.size())
            tr->conditions.erase(tr->conditions.begin() + row);
        rebuildInspectorSection();
    }

    void rebuildConditionsTable(Animation::GraphTransition& tr)
    {
        condsTable_->clearContents();
        condsTable_->setRowCount(static_cast<int>(tr.conditions.size()));
        for (std::size_t i = 0; i < tr.conditions.size(); ++i)
        {
            const auto& cond = tr.conditions[i];
            const int row = static_cast<int>(i);

            auto* pCombo = new QComboBox(condsTable_);
            Theme::configureComboBox(pCombo);
            pCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            pCombo->setMinimumContentsLength(2);
            pCombo->setMinimumWidth(52);
            Animation::ParameterType pType = Animation::ParameterType::Boolean;
            for (const auto& p : draft_.graph.parameters)
            {
                pCombo->addItem(QString::fromStdString(p.name));
                if (p.name == cond.parameter)
                    pType = p.type;
            }
            if (const int idx = pCombo->findText(QString::fromStdString(cond.parameter)); idx >= 0)
                pCombo->setCurrentIndex(idx);
            connect(pCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, i, pCombo](int) {
                if (rebuildingUi_)
                    return;
                if (auto* t = selectedTransitionPtr(); t != nullptr && i < t->conditions.size())
                {
                    t->conditions[i].parameter = pCombo->currentText().toStdString();
                    for (const auto& p : draft_.graph.parameters)
                    {
                        if (p.name == t->conditions[i].parameter)
                        {
                            t->conditions[i].value = (p.type == Animation::ParameterType::Number)
                                ? Animation::ParameterValue(0.0)
                                : Animation::ParameterValue(true);
                            break;
                        }
                    }
                    rebuildInspectorSection();
                }
            });
            condsTable_->setCellWidget(row, 0, pCombo);

            auto* opCombo = new QComboBox(condsTable_);
            Theme::configureComboBox(opCombo);
            opCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            opCombo->setMinimumContentsLength(2);
            opCombo->setMinimumWidth(48);
            opCombo->addItem(QStringLiteral("=="), static_cast<int>(Animation::Comparison::Equal));
            opCombo->addItem(QStringLiteral("!="), static_cast<int>(Animation::Comparison::NotEqual));
            opCombo->addItem(QStringLiteral("<"), static_cast<int>(Animation::Comparison::Less));
            opCombo->addItem(QStringLiteral("<="), static_cast<int>(Animation::Comparison::LessEqual));
            opCombo->addItem(QStringLiteral(">"), static_cast<int>(Animation::Comparison::Greater));
            opCombo->addItem(QStringLiteral(">="), static_cast<int>(Animation::Comparison::GreaterEqual));
            opCombo->setCurrentIndex(static_cast<int>(cond.comparison));
            opCombo->setEnabled(pType == Animation::ParameterType::Number);
            connect(opCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, i, opCombo](int) {
                if (rebuildingUi_)
                    return;
                if (auto* t = selectedTransitionPtr(); t != nullptr && i < t->conditions.size())
                    t->conditions[i].comparison = static_cast<Animation::Comparison>(opCombo->currentData().toInt());
            });
            condsTable_->setCellWidget(row, 1, opCombo);

            if (pType == Animation::ParameterType::Number)
            {
                auto* sp = new QDoubleSpinBox(condsTable_);
                sp->setMinimumWidth(52);
                sp->setRange(-10000.0, 10000.0);
                sp->setProperty("noButtons", true);
                sp->setValue(std::holds_alternative<double>(cond.value) ? std::get<double>(cond.value) : 0.0);
                connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, i](const double v) {
                    if (rebuildingUi_)
                        return;
                    if (auto* t = selectedTransitionPtr(); t != nullptr && i < t->conditions.size())
                        t->conditions[i].value = v;
                });
                condsTable_->setCellWidget(row, 2, sp);
            }
            else if (pType == Animation::ParameterType::Boolean)
            {
                auto* cb = new QCheckBox(condsTable_);
                cb->setChecked(std::holds_alternative<bool>(cond.value) && std::get<bool>(cond.value));
                connect(cb, &QCheckBox::toggled, this, [this, i](const bool checked) {
                    if (rebuildingUi_)
                        return;
                    if (auto* t = selectedTransitionPtr(); t != nullptr && i < t->conditions.size())
                        t->conditions[i].value = checked;
                });
                condsTable_->setCellWidget(row, 2, cb);
            }
            else
            {
                auto* lbl = new QLabel(I18n::translate("Fired"), condsTable_);
                lbl->setProperty("muted", true);
                condsTable_->setCellWidget(row, 2, lbl);
            }
        }
    }

    void updatePreviewFrame(const double dt)
    {
        if (!previewing_)
            return;
        if (dt > 0.0)
            static_cast<void>(previewPlayer_.advance(dt));
        const Animation::GraphPlayback pb = previewPlayer_.playback();
        canvas_->setPlaybackHighlight(pb);
        if (previewReadoutLabel_ != nullptr)
        {
            previewReadoutLabel_->setText(
                QStringLiteral("%1 (%2s)").arg(QString::fromStdString(pb.name)).arg(pb.time, 0, 'f', 2));
        }
        if (isSkeletal() && on3DPreviewPose_ && loadedModel_)
        {
            std::string err;
            if (const auto pose = previewPlayer_.pose(err); pose.has_value())
                on3DPreviewPose_(draft_.skeleton, loadedModel_, *pose);
        }
    }

    EditorServices& services_;
    const Project::ProjectContext& project_;
    Assets::AssetRegistry& assets_;
    Core::Uuid assetId_;
    Core::Uuid capturedSessionId_;
    Core::Uuid capturedDocId_;
    std::size_t capturedDocGen_ = 0;
    ModelSnapshotProvider modelProvider_;
    std::function<void()> onApplied_;
    PosePreviewCallback on3DPreviewPose_;
    PreviewStopCallback onPreviewStopped_;

    Assets::AnimationGraphAsset draft_;
    std::string expectedSourceHash_;
    std::shared_ptr<const Animation::Flipbook> loadedFlipbook_;
    std::shared_ptr<const Assets::ModelAsset> loadedModel_;
    bool loaded_ = false;
    bool rebuildingUi_ = false;
    bool previewing_ = false;
    bool previewPaused_ = false;
    std::optional<Core::Uuid> selectedState_;
    std::optional<int> selectedTransition_;

    Animation::AnimationGraphPlayer previewPlayer_;
    QTimer* previewTimer_ = nullptr;
    QElapsedTimer previewClock_;
    EditorServices::ListenerId modeListener_ = 0;

    QLabel* pathLabel_ = nullptr;
    QLabel* modeBadge_ = nullptr;
    QPushButton* addStateBtn_ = nullptr;
    QPushButton* removeStateBtn_ = nullptr;
    QPushButton* addTransitionBtn_ = nullptr;
    QPushButton* removeTransitionBtn_ = nullptr;
    QPushButton* fitBtn_ = nullptr;
    QPushButton* playBtn_ = nullptr;
    QPushButton* pauseBtn_ = nullptr;
    QPushButton* stopBtn_ = nullptr;
    QLabel* previewReadoutLabel_ = nullptr;
    QPushButton* applyBtn_ = nullptr;
    QLabel* statusLabel_ = nullptr;

    QPushButton* addParamBtn_ = nullptr;
    QPushButton* removeParamBtn_ = nullptr;
    QTableWidget* paramsTable_ = nullptr;

    AnimationGraphCanvasWidget* canvas_ = nullptr;

    QLabel* selectionTitleLabel_ = nullptr;
    QWidget* stateEditorBox_ = nullptr;
    QLineEdit* stateNameEdit_ = nullptr;
    QCheckBox* stateDefaultCheck_ = nullptr;
    QComboBox* stateClipCombo_ = nullptr;
    QComboBox* stateLoopCombo_ = nullptr;
    QDoubleSpinBox* stateSpeedSpin_ = nullptr;
    QWidget* speedBlendBox_ = nullptr;
    QCheckBox* speedBlendCheck_ = nullptr;
    QComboBox* speedBlendFastClipCombo_ = nullptr;
    QComboBox* speedBlendParamCombo_ = nullptr;
    QDoubleSpinBox* speedBlendSlowSpin_ = nullptr;
    QDoubleSpinBox* speedBlendFastSpin_ = nullptr;

    QWidget* transitionEditorBox_ = nullptr;
    QLabel* trEndpointsLabel_ = nullptr;
    QSpinBox* trPrioritySpin_ = nullptr;
    QCheckBox* trExitTimeCheck_ = nullptr;
    QDoubleSpinBox* trExitTimeSpin_ = nullptr;
    QWidget* trFadeRowWidget_ = nullptr;
    QDoubleSpinBox* trFadeSpin_ = nullptr;
    QPushButton* addCondBtn_ = nullptr;
    QPushButton* removeCondBtn_ = nullptr;
    QTableWidget* condsTable_ = nullptr;
};

} // namespace Arc::Editor
