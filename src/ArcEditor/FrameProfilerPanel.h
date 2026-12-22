#pragma once

#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"

#include <Arc/Core/FrameProfiler.h>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <locale>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Arc::Editor
{
namespace FrameProfilerDetail
{
inline QString stageDisplayName(const std::size_t index)
{
    switch (static_cast<Core::FrameStage>(index))
    {
    case Core::FrameStage::Events: return I18n::translate("Events");
    case Core::FrameStage::FixedUpdate: return I18n::translate("FixedUpdate");
    case Core::FrameStage::Update: return I18n::translate("Update");
    case Core::FrameStage::Snapshot: return I18n::translate("Snapshot");
    case Core::FrameStage::RenderSubmit: return I18n::translate("RenderSubmit");
    case Core::FrameStage::PresentWait: return I18n::translate("PresentWait");
    case Core::FrameStage::JobWait: return I18n::translate("JobWait");
    case Core::FrameStage::Count: break;
    }
    return QStringLiteral("?");
}

inline QString formatMsOptional(const std::optional<double>& value, const int decimals = 2)
{
    if (!value || !std::isfinite(*value))
        return I18n::translate("N/A");
    return QStringLiteral("%1 ms").arg(*value, 0, 'f', decimals);
}

inline QString formatBytesOptional(const std::optional<std::uint64_t>& bytes)
{
    if (!bytes)
        return I18n::translate("N/A");
    const double b = static_cast<double>(*bytes);
    if (b >= 1024.0 * 1024.0 * 1024.0)
        return QStringLiteral("%1 GiB").arg(b / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    if (b >= 1024.0 * 1024.0)
        return QStringLiteral("%1 MiB").arg(b / (1024.0 * 1024.0), 0, 'f', 2);
    if (b >= 1024.0)
        return QStringLiteral("%1 KiB").arg(b / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 B").arg(*bytes);
}

inline QString formatHitchCause(const Core::FrameProfileSample& sample, const double thresholdMs)
{
    std::size_t maxIdx = 0;
    double maxMs = -1.0;
    for (std::size_t i = 0; i < sample.stages.size(); ++i)
    {
        if (sample.stages[i] > maxMs)
        {
            maxMs = sample.stages[i];
            maxIdx = i;
        }
    }
    if (sample.wallMs >= thresholdMs && maxMs > 0.0)
    {
        return QStringLiteral("%1 (%2 ms)")
            .arg(stageDisplayName(maxIdx))
            .arg(maxMs, 0, 'f', 2);
    }
    if (sample.intervalMs && *sample.intervalMs >= thresholdMs)
    {
        return I18n::translate("Host / Interval");
    }
    if (maxMs > 0.0)
    {
        return QStringLiteral("%1 (%2 ms)")
            .arg(stageDisplayName(maxIdx))
            .arg(maxMs, 0, 'f', 2);
    }
    return I18n::translate("N/A");
}

inline bool writeSnapshotCsv(std::ostream& out, const Core::FrameProfileSnapshot& data)
{
    const auto previousLocale = out.getloc();
    out.imbue(std::locale::classic());
    out << "session,sequence,wall_ms,interval_ms,hitch";
    for (const auto* name : Core::frameStageNames)
        out << ',' << name;
    out << ",job_items,job_batches,job_workers,job_grain,gpu_frame,cpu_submit_ms,gpu_ms,gpu_memory_bytes,gpu_budget_bytes,texture_estimate_bytes,render_target_estimate_bytes,draw_calls,triangles\n";
    const auto writeOptional = [&out](const auto& value) {
        out << ',';
        if (value)
            out << *value;
    };
    for (const auto& frame : data.frames)
    {
        out << frame.session << ',' << frame.sequence << ',' << frame.wallMs;
        writeOptional(frame.intervalMs);
        out << ',' << frame.hitch;
        for (const auto ms : frame.stages)
            out << ',' << ms;
        out << ',' << frame.jobItems
            << ',' << frame.jobBatches
            << ',' << frame.jobWorkers
            << ',' << frame.jobGrain;
        writeOptional(frame.backend.gpuFrame);
        writeOptional(frame.backend.cpuSubmitMs);
        writeOptional(frame.backend.gpuMs);
        writeOptional(frame.backend.gpuMemoryBytes);
        writeOptional(frame.backend.gpuBudgetBytes);
        writeOptional(frame.backend.textureEstimateBytes);
        writeOptional(frame.backend.renderTargetEstimateBytes);
        out << ',' << frame.backend.drawCalls
            << ',' << frame.backend.triangles << '\n';
    }
    out.imbue(previousLocale);
    return static_cast<bool>(out);
}
} // namespace FrameProfilerDetail

// Custom histogram widget (no Q_OBJECT) rendering recent 240 frames of wallMs + hitch threshold line.
class FrameProfilerHistoryWidget final : public QWidget
{
public:
    explicit FrameProfilerHistoryWidget(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setObjectName("FrameProfilerHistory");
        setMinimumSize(0, 88);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMouseTracking(true);
        setToolTip(I18n::translate(
            "Frame interval includes host scheduling, window interaction, and pause time (not equal to CPU work)."));
    }

    void setSelectionHandler(std::function<void(std::optional<std::uint64_t>)> handler)
    {
        onSelectionChanged_ = std::move(handler);
    }

    void setSnapshot(
        Core::FrameProfileSnapshot snapshot,
        std::optional<std::uint64_t> selectedSequence,
        bool followLatest)
    {
        snapshot_ = std::move(snapshot);
        selectedSequence_ = selectedSequence;
        followLatest_ = followLatest;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, false);

        const QRect bounds = rect();
        painter.fillRect(bounds, Theme::color(Theme::Colors::bgCanvas));
        painter.setPen(Theme::color(Theme::Colors::borderSubtle));
        painter.drawRect(bounds.adjusted(0, 0, -1, -1));

        const int headerH = 20;
        const QRect headerRect(bounds.left() + 6, bounds.top() + 2, std::max(0, bounds.width() - 12), headerH);
        const QRect chartRect(
            bounds.left() + 6,
            bounds.top() + headerH + 4,
            std::max(0, bounds.width() - 12),
            std::max(0, bounds.height() - headerH - 10));

        // Top summary strip
        painter.setFont(Theme::uiFont(Theme::Metrics::fontSizeSmallPx));
        const QString leftSummary = I18n::translate("Frames: %1  |  Overwritten: %2  |  Session #%3  |  Threads: %4")
            .arg(snapshot_.totalFrames)
            .arg(snapshot_.overwrittenFrames)
            .arg(snapshot_.session)
            .arg(snapshot_.hardwareThreads);

        const Core::FrameProfileSample* activeSample = findActiveSample();
        QString rightSummary;
        if (activeSample != nullptr)
        {
            const QString intervalStr = FrameProfilerDetail::formatMsOptional(activeSample->intervalMs, 2);
            rightSummary = I18n::translate("Wall: %1 ms  |  Interval: %2")
                .arg(activeSample->wallMs, 0, 'f', 2)
                .arg(intervalStr);
        }

        const QFontMetrics fm(painter.font());
        const int rightWidth = rightSummary.isEmpty() ? 0 : fm.horizontalAdvance(rightSummary) + 12;
        const int leftMaxW = std::max(0, headerRect.width() - rightWidth);
        painter.setPen(Theme::color(Theme::Colors::textSecondary));
        painter.drawText(
            QRect(headerRect.left(), headerRect.top(), leftMaxW, headerRect.height()),
            Qt::AlignLeft | Qt::AlignVCenter,
            fm.elidedText(leftSummary, Qt::ElideRight, leftMaxW));
        if (!rightSummary.isEmpty() && rightWidth <= headerRect.width())
        {
            painter.setPen(Theme::color(Theme::Colors::textPrimary));
            painter.drawText(headerRect, Qt::AlignRight | Qt::AlignVCenter, rightSummary);
        }

        if (chartRect.width() < 16 || chartRect.height() < 16)
            return;

        if (snapshot_.frames.empty())
        {
            painter.setPen(Theme::color(Theme::Colors::textMuted));
            const QString emptyText = snapshot_.enabled
                ? I18n::translate("Waiting for frame samples...")
                : I18n::translate("Profiling disabled. Enable Collect to capture frame samples.");
            painter.drawText(chartRect, Qt::AlignCenter | Qt::TextWordWrap, emptyText);
            return;
        }

        const double threshold = (std::isfinite(snapshot_.hitchThresholdMs) && snapshot_.hitchThresholdMs > 0.0)
            ? snapshot_.hitchThresholdMs
            : 33.333333;
        double maxWall = 16.67;
        for (const auto& f : snapshot_.frames)
            maxWall = std::max(maxWall, f.wallMs);
        const double maxY = std::max({threshold * 1.25, maxWall * 1.12, 16.67});

        const auto yForMs = [&](const double ms) -> int {
            const double norm = std::clamp(ms / maxY, 0.0, 1.0);
            return chartRect.bottom() - static_cast<int>(std::round(norm * static_cast<double>(chartRect.height())));
        };

        // Subtle baseline & 16.67 ms reference
        painter.setPen(Theme::color(Theme::Colors::borderSubtle));
        painter.drawLine(chartRect.left(), chartRect.bottom(), chartRect.right(), chartRect.bottom());
        if (maxY > 20.0)
        {
            const int y60 = yForMs(16.6667);
            QPen refPen(Theme::color(Theme::Colors::borderControl));
            refPen.setStyle(Qt::DotLine);
            painter.setPen(refPen);
            painter.drawLine(chartRect.left(), y60, chartRect.right(), y60);
        }

        // Draw up to 240 frame bars aligned to the right edge
        const std::size_t capacity = Core::FrameProfiler::historyCapacity;
        const std::size_t count = snapshot_.frames.size();
        const double slotW = static_cast<double>(chartRect.width()) / static_cast<double>(capacity);
        const std::size_t startSlot = count < capacity ? (capacity - count) : 0;

        const QColor normalColor = Theme::color(Theme::Colors::accentPrimary);
        const QColor hitchWallColor = Theme::color(Theme::Colors::statusError);
        const QColor hitchIntervalColor = Theme::color(Theme::Colors::accentPlayMode);
        const QColor selectedOutline = Theme::color(Theme::Colors::textBright);
        const QColor selectedBg = Theme::color(Theme::Colors::bgSelection);

        const std::optional<std::uint64_t> activeSeq = activeSample != nullptr
            ? std::optional<std::uint64_t>(activeSample->sequence)
            : std::nullopt;

        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& f = snapshot_.frames[i];
            const std::size_t slot = startSlot + i;
            const int x0 = chartRect.left() + static_cast<int>(std::floor(static_cast<double>(slot) * slotW));
            const int x1 = chartRect.left() + static_cast<int>(std::floor(static_cast<double>(slot + 1) * slotW));
            const int barW = std::max(1, x1 - x0 - (slotW >= 3.0 ? 1 : 0));
            const int barTop = yForMs(f.wallMs);
            const int barH = std::max(1, chartRect.bottom() - barTop + 1);
            const QRect barRect(x0, barTop, barW, barH);

            const bool isSelected = activeSeq && (*activeSeq == f.sequence);
            if (isSelected)
                painter.fillRect(QRect(x0, chartRect.top(), std::max(2, barW), chartRect.height()), selectedBg);

            QColor fill = normalColor;
            if (f.hitch)
                fill = (f.wallMs >= threshold) ? hitchWallColor : hitchIntervalColor;
            painter.fillRect(barRect, fill);

            if (isSelected)
            {
                painter.setPen(selectedOutline);
                painter.drawRect(barRect.adjusted(0, 0, -1, -1));
            }
        }

        // Hitch threshold dashed line on top
        const int yThresh = yForMs(threshold);
        QPen threshPen(Theme::color(Theme::Colors::statusWarn));
        threshPen.setStyle(Qt::DashLine);
        painter.setPen(threshPen);
        painter.drawLine(chartRect.left(), yThresh, chartRect.right(), yThresh);

        const QString threshLabel = QStringLiteral("%1 ms").arg(threshold, 0, 'f', 1);
        const int labelW = fm.horizontalAdvance(threshLabel) + 6;
        const int labelY = std::max(chartRect.top(), yThresh - fm.height() - 1);
        painter.setPen(Theme::color(Theme::Colors::statusWarn));
        painter.drawText(
            QRect(chartRect.left() + 2, labelY, labelW, fm.height()),
            Qt::AlignLeft | Qt::AlignVCenter,
            threshLabel);
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton || snapshot_.frames.empty())
        {
            QWidget::mousePressEvent(event);
            return;
        }
        const QRect chartRect(rect().left() + 6, rect().top() + 24, std::max(0, rect().width() - 12), std::max(0, rect().height() - 30));
        if (chartRect.width() <= 0)
            return;
        const std::size_t capacity = Core::FrameProfiler::historyCapacity;
        const std::size_t count = snapshot_.frames.size();
        const double slotW = static_cast<double>(chartRect.width()) / static_cast<double>(capacity);
        const std::size_t startSlot = count < capacity ? (capacity - count) : 0;
        const double relX = event->position().x() - static_cast<double>(chartRect.left());
        if (relX < 0.0)
            return;
        const std::size_t clickedSlot = static_cast<std::size_t>(std::floor(relX / std::max(0.001, slotW)));
        if (clickedSlot < startSlot || clickedSlot >= startSlot + count)
            return;
        const std::size_t idx = clickedSlot - startSlot;
        followLatest_ = false;
        selectedSequence_ = snapshot_.frames[idx].sequence;
        if (onSelectionChanged_)
            onSelectionChanged_(selectedSequence_);
        update();
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton)
        {
            followLatest_ = true;
            selectedSequence_.reset();
            if (onSelectionChanged_)
                onSelectionChanged_(std::nullopt);
            update();
            return;
        }
        QWidget::mouseDoubleClickEvent(event);
    }

private:
    [[nodiscard]] const Core::FrameProfileSample* findActiveSample() const noexcept
    {
        if (snapshot_.frames.empty())
            return nullptr;
        if (!followLatest_ && selectedSequence_)
        {
            for (const auto& f : snapshot_.frames)
            {
                if (f.sequence == *selectedSequence_)
                    return &f;
            }
        }
        return &snapshot_.frames.back();
    }

    Core::FrameProfileSnapshot snapshot_;
    std::optional<std::uint64_t> selectedSequence_;
    bool followLatest_ = true;
    std::function<void(std::optional<std::uint64_t>)> onSelectionChanged_;
};

// Pure-header, Q_OBJECT-free bottom dock panel for Stage 9N Frame Profiler.
class FrameProfilerPanel final : public QWidget
{
public:
    enum class SourceKind
    {
        Render = 0,
        Runtime = 1
    };

    struct Backend final
    {
        std::function<Core::FrameProfiler*()> runtimeProfiler;
        std::function<bool(bool, double)> configureRender;
        std::function<Core::FrameProfileSnapshot()> renderSnapshot;
        std::function<void()> clearRender;
    };

    explicit FrameProfilerPanel(Backend backend, QWidget* parent = nullptr)
        : QWidget(parent)
        , backend_(std::move(backend))
    {
        setObjectName("FrameProfilerPanel");
        setMinimumSize(0, 120);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

        // Read initial enabled/threshold state from backend (compatible with ARC_FRAME_PROFILING=1).
        bool initialEnabled = false;
        double initialThreshold = 33.333333;
        if (backend_.renderSnapshot)
        {
            const auto snap = backend_.renderSnapshot();
            if (snap.enabled)
                initialEnabled = true;
            if (std::isfinite(snap.hitchThresholdMs) && snap.hitchThresholdMs > 0.0)
                initialThreshold = snap.hitchThresholdMs;
        }
        if (backend_.runtimeProfiler)
        {
            if (auto* rt = backend_.runtimeProfiler(); rt != nullptr && rt->enabled())
            {
                initialEnabled = true;
                const auto rtSnap = rt->snapshot();
                if (std::isfinite(rtSnap.hitchThresholdMs) && rtSnap.hitchThresholdMs > 0.0)
                    initialThreshold = rtSnap.hitchThresholdMs;
            }
        }

        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(6, 4, 6, 4);
        root->setSpacing(4);

        // 1. Compact top control bar
        auto* toolbar = new QHBoxLayout();
        toolbar->setContentsMargins(0, 0, 0, 0);
        toolbar->setSpacing(6);

        enabledCheck_ = new QCheckBox(I18n::translate("Collect"), this);
        enabledCheck_->setObjectName("FrameProfilerEnabled");
        enabledCheck_->setChecked(initialEnabled);
        enabledCheck_->setToolTip(I18n::translate(
            "Enable or disable frame profiling (does not modify scene or Undo)"));
        toolbar->addWidget(enabledCheck_);

        auto* sourceLabel = new QLabel(I18n::translate("Source"), this);
        sourceLabel->setProperty("muted", true);
        toolbar->addWidget(sourceLabel);

        sourceCombo_ = new QComboBox(this);
        sourceCombo_->setObjectName("FrameProfilerSource");
        sourceCombo_->addItem(I18n::translate("Render"), static_cast<int>(SourceKind::Render));
        sourceCombo_->addItem(I18n::translate("Runtime"), static_cast<int>(SourceKind::Runtime));
        sourceCombo_->setMinimumWidth(84);
        Theme::configureComboBox(sourceCombo_);
        toolbar->addWidget(sourceCombo_);

        auto* thresholdLabel = new QLabel(I18n::translate("Hitch"), this);
        thresholdLabel->setProperty("muted", true);
        toolbar->addWidget(thresholdLabel);

        thresholdSpin_ = new QDoubleSpinBox(this);
        thresholdSpin_->setObjectName("FrameProfilerThreshold");
        thresholdSpin_->setRange(1.0, 5000.0);
        thresholdSpin_->setDecimals(2);
        thresholdSpin_->setSingleStep(1.0);
        thresholdSpin_->setSuffix(QStringLiteral(" ms"));
        thresholdSpin_->setValue(std::clamp(initialThreshold, 1.0, 5000.0));
        thresholdSpin_->setMinimumWidth(78);
        thresholdSpin_->setMaximumWidth(96);
        thresholdSpin_->setProperty("noButtons", true);
        thresholdSpin_->setFocusPolicy(Qt::StrongFocus);
        thresholdSpin_->setToolTip(I18n::translate("Hitch threshold in milliseconds (1.0 - 5000.0 ms)"));
        toolbar->addWidget(thresholdSpin_);

        clearButton_ = new QPushButton(I18n::translate("Clear"), this);
        clearButton_->setObjectName("FrameProfilerClear");
        clearButton_->setAutoDefault(false);
        clearButton_->setDefault(false);
        clearButton_->setIcon(Icons::icon(Icons::Id::Clear, 13));
        clearButton_->setIconSize(QSize(13, 13));
        toolbar->addWidget(clearButton_);

        exportButton_ = new QPushButton(I18n::translate("Export CSV..."), this);
        exportButton_->setObjectName("FrameProfilerExport");
        exportButton_->setAutoDefault(false);
        exportButton_->setDefault(false);
        exportButton_->setIcon(Icons::icon(Icons::Id::Save, 13));
        exportButton_->setIconSize(QSize(13, 13));
        toolbar->addWidget(exportButton_);

        toolbar->addStretch(1);
        root->addLayout(toolbar);

        // 2. GPU & Backend status bar
        gpuStatusLabel_ = new QLabel(this);
        gpuStatusLabel_->setObjectName("FrameProfilerGpuStatus");
        gpuStatusLabel_->setMinimumWidth(0);
        gpuStatusLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        gpuStatusLabel_->setFixedHeight(22);
        root->addWidget(gpuStatusLabel_);

        // 3. Main responsive 3-column splitter: History | Stages + Jobs | Hitches
        splitter_ = new QSplitter(Qt::Horizontal, this);
        splitter_->setChildrenCollapsible(false);
        splitter_->setMinimumWidth(0);

        historyWidget_ = new FrameProfilerHistoryWidget(splitter_);
        historyWidget_->setSelectionHandler([this](std::optional<std::uint64_t> seq) {
            selectedHitchSample_.reset();
            if (seq)
            {
                followLatest_ = false;
                selectedSequence_ = seq;
            }
            else
            {
                followLatest_ = true;
                selectedSequence_.reset();
            }
            updateDetailViews();
        });
        splitter_->addWidget(historyWidget_);

        // Stages + Jobs pane
        auto* stagesPane = new QWidget(splitter_);
        stagesPane->setMinimumWidth(0);
        auto* stagesLayout = new QVBoxLayout(stagesPane);
        stagesLayout->setContentsMargins(0, 0, 0, 0);
        stagesLayout->setSpacing(0);

        stagesTable_ = new QTableWidget(static_cast<int>(Core::FrameStage::Count), 3, stagesPane);
        stagesTable_->setObjectName("FrameProfilerStages");
        stagesTable_->setMinimumWidth(0);
        stagesTable_->setHorizontalHeaderLabels({
            I18n::translate("Stage"),
            I18n::translate("Time (ms)"),
            I18n::translate("Calls")});
        stagesTable_->verticalHeader()->setVisible(false);
        stagesTable_->verticalHeader()->setDefaultSectionSize(20);
        stagesTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        stagesTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        stagesTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        stagesTable_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        stagesTable_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        stagesTable_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        stagesTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        stagesTable_->horizontalHeader()->setStretchLastSection(true);
        stagesTable_->setColumnWidth(0, 108);
        stagesTable_->setColumnWidth(1, 76);
        stagesTable_->setColumnWidth(2, 52);
        for (int row = 0; row < static_cast<int>(Core::FrameStage::Count); ++row)
        {
            stagesTable_->setItem(row, 0, new QTableWidgetItem(FrameProfilerDetail::stageDisplayName(static_cast<std::size_t>(row))));
            auto* msItem = new QTableWidgetItem(QStringLiteral("0.000"));
            msItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            stagesTable_->setItem(row, 1, msItem);
            auto* callsItem = new QTableWidgetItem(QStringLiteral("0"));
            callsItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            stagesTable_->setItem(row, 2, callsItem);
        }
        stagesLayout->addWidget(stagesTable_, 1);

        stagesFooterLabel_ = new QLabel(stagesPane);
        stagesFooterLabel_->setObjectName("FrameProfilerStagesFooter");
        stagesFooterLabel_->setMinimumWidth(0);
        stagesFooterLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        stagesFooterLabel_->setFixedHeight(22);
        stagesFooterLabel_->setToolTip(I18n::translate(
            "Frame interval includes host scheduling, window interaction, and pause time (not equal to CPU work)."));
        stagesLayout->addWidget(stagesFooterLabel_);
        splitter_->addWidget(stagesPane);

        // Hitches pane
        auto* hitchesPane = new QWidget(splitter_);
        hitchesPane->setMinimumWidth(0);
        auto* hitchesLayout = new QVBoxLayout(hitchesPane);
        hitchesLayout->setContentsMargins(0, 0, 0, 0);
        hitchesLayout->setSpacing(2);

        hitchesHeaderLabel_ = new QLabel(I18n::translate("Hitches (%1, Overwritten: %2)").arg(0).arg(0), hitchesPane);
        hitchesHeaderLabel_->setProperty("muted", true);
        hitchesHeaderLabel_->setMinimumWidth(0);
        hitchesHeaderLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        hitchesLayout->addWidget(hitchesHeaderLabel_);

        hitchesTable_ = new QTableWidget(0, 4, hitchesPane);
        hitchesTable_->setObjectName("FrameProfilerHitches");
        hitchesTable_->setMinimumWidth(0);
        hitchesTable_->setHorizontalHeaderLabels({
            I18n::translate("Frame #"),
            I18n::translate("Wall (ms)"),
            I18n::translate("Interval (ms)"),
            I18n::translate("Cause / Top Stage")});
        hitchesTable_->verticalHeader()->setVisible(false);
        hitchesTable_->verticalHeader()->setDefaultSectionSize(20);
        hitchesTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        hitchesTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        hitchesTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        hitchesTable_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        hitchesTable_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        hitchesTable_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        hitchesTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        hitchesTable_->horizontalHeader()->setStretchLastSection(true);
        hitchesTable_->setColumnWidth(0, 56);
        hitchesTable_->setColumnWidth(1, 68);
        hitchesTable_->setColumnWidth(2, 74);
        hitchesTable_->setColumnWidth(3, 120);
        hitchesLayout->addWidget(hitchesTable_, 1);
        splitter_->addWidget(hitchesPane);

        splitter_->setStretchFactor(0, 46);
        splitter_->setStretchFactor(1, 28);
        splitter_->setStretchFactor(2, 26);
        root->addWidget(splitter_, 1);

        // 4. Low-frequency refresh timer (250 ms = 4 Hz, only active when visible && enabled)
        refreshTimer_ = new QTimer(this);
        refreshTimer_->setInterval(250);
        QObject::connect(refreshTimer_, &QTimer::timeout, this, [this]() {
            refreshSnapshot();
        });

        // 5. Wire control signals
        QObject::connect(enabledCheck_, &QCheckBox::toggled, this, [this](const bool checked) {
            applyConfiguration(checked, thresholdSpin_->value());
            syncTimerState();
            refreshSnapshot();
        });

        QObject::connect(sourceCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
            selectedSequence_.reset();
            selectedHitchSample_.reset();
            followLatest_ = true;
            refreshSnapshot();
        });

        QObject::connect(thresholdSpin_, &QDoubleSpinBox::editingFinished, this, [this]() {
            const double val = thresholdSpin_->value();
            if (!std::isfinite(val) || val <= 0.0)
                return;
            if (enabledCheck_->isChecked())
                applyConfiguration(true, val);
            refreshSnapshot();
        });

        QObject::connect(clearButton_, &QPushButton::clicked, this, [this]() {
            clearAllProfiles();
        });

        QObject::connect(exportButton_, &QPushButton::clicked, this, [this]() {
            exportCsvInteractive();
        });

        QObject::connect(hitchesTable_, &QTableWidget::cellClicked, this, [this](const int row, int) {
            if (row < 0 || static_cast<std::size_t>(row) >= displayedHitches_.size())
                return;
            selectedHitchSample_ = displayedHitches_[static_cast<std::size_t>(row)];
            selectedSequence_ = selectedHitchSample_->sequence;
            followLatest_ = false;
            historyWidget_->setSnapshot(lastSnapshot_, selectedSequence_, followLatest_);
            updateDetailViews();
        });

        refreshSnapshot();
    }

    ~FrameProfilerPanel() override
    {
        shutdown();
    }

    void shutdown()
    {
        if (refreshTimer_ != nullptr)
            refreshTimer_->stop();
        backend_ = {};
    }

    [[nodiscard]] SourceKind currentSource() const noexcept
    {
        return (sourceCombo_ != nullptr && sourceCombo_->currentData().toInt() == static_cast<int>(SourceKind::Runtime))
            ? SourceKind::Runtime
            : SourceKind::Render;
    }

    void setSource(const SourceKind kind)
    {
        if (sourceCombo_ == nullptr)
            return;
        const int idx = sourceCombo_->findData(static_cast<int>(kind));
        if (idx >= 0)
            sourceCombo_->setCurrentIndex(idx);
    }

    void onContextChanged(const bool clearRender = true)
    {
        if (clearRender && backend_.clearRender)
            backend_.clearRender();
        selectedSequence_.reset();
        selectedHitchSample_.reset();
        followLatest_ = true;
        refreshSnapshot();
    }

    void refreshNow()
    {
        refreshSnapshot();
    }

    void clearAllProfiles()
    {
        if (backend_.runtimeProfiler)
        {
            if (auto* rt = backend_.runtimeProfiler(); rt != nullptr)
                rt->clear();
        }
        if (backend_.clearRender)
            backend_.clearRender();
        selectedSequence_.reset();
        selectedHitchSample_.reset();
        followLatest_ = true;
        refreshSnapshot();
    }

    [[nodiscard]] bool exportCsvToPath(const std::filesystem::path& path, QString* errorOut = nullptr) const
    {
        std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open())
        {
            if (errorOut != nullptr)
                *errorOut = I18n::translate("Failed to write CSV file.");
            return false;
        }
        bool ok = false;
        if (currentSource() == SourceKind::Runtime)
        {
            if (backend_.runtimeProfiler)
            {
                if (const auto* rt = backend_.runtimeProfiler(); rt != nullptr)
                    ok = rt->writeCsv(ofs);
            }
        }
        else
        {
            const Core::FrameProfileSnapshot snap = backend_.renderSnapshot
                ? backend_.renderSnapshot()
                : Core::FrameProfileSnapshot{};
            ok = FrameProfilerDetail::writeSnapshotCsv(ofs, snap);
        }
        ofs.flush();
        if (!ok || !ofs.good())
        {
            if (errorOut != nullptr)
                *errorOut = I18n::translate("Failed to write CSV file.");
            return false;
        }
        return true;
    }

protected:
    void showEvent(QShowEvent* event) override
    {
        QWidget::showEvent(event);
        syncTimerState();
        refreshSnapshot();
    }

    void hideEvent(QHideEvent* event) override
    {
        if (refreshTimer_ != nullptr)
            refreshTimer_->stop();
        QWidget::hideEvent(event);
    }

private:
    void applyConfiguration(const bool enabled, const double thresholdMs)
    {
        if (!std::isfinite(thresholdMs) || thresholdMs <= 0.0)
            return;
        if (backend_.runtimeProfiler)
        {
            if (auto* rt = backend_.runtimeProfiler(); rt != nullptr)
                static_cast<void>(rt->configure(enabled, thresholdMs));
        }
        if (backend_.configureRender)
            static_cast<void>(backend_.configureRender(enabled, thresholdMs));
    }

    void syncTimerState()
    {
        if (refreshTimer_ == nullptr || enabledCheck_ == nullptr)
            return;
        if (isVisible() && enabledCheck_->isChecked())
        {
            if (!refreshTimer_->isActive())
                refreshTimer_->start();
        }
        else
        {
            if (refreshTimer_->isActive())
                refreshTimer_->stop();
        }
    }

    void exportCsvInteractive()
    {
        const QString defaultName = currentSource() == SourceKind::Runtime
            ? QStringLiteral("arc_runtime_profile.csv")
            : QStringLiteral("arc_render_profile.csv");
        const QString selected = QFileDialog::getSaveFileName(
            this,
            I18n::translate("Export Frame Profile CSV"),
            defaultName,
            I18n::translate("CSV Files (*.csv);;All Files (*.*)"));
        if (selected.isEmpty())
            return;
        QString error;
        if (!exportCsvToPath(std::filesystem::path(selected.toStdWString()), &error))
        {
            QMessageBox box(QMessageBox::Warning, I18n::translate("Export Failed"), error, QMessageBox::Ok, this);
            for (auto* btn : box.findChildren<QPushButton*>())
            {
                btn->setAutoDefault(false);
                btn->setDefault(false);
            }
            box.exec();
        }
    }

    [[nodiscard]] Core::FrameProfileSnapshot captureCurrentSnapshot() const
    {
        if (currentSource() == SourceKind::Runtime)
        {
            if (backend_.runtimeProfiler)
            {
                if (const auto* rt = backend_.runtimeProfiler(); rt != nullptr)
                    return rt->snapshot();
            }
            return {};
        }
        if (backend_.renderSnapshot)
            return backend_.renderSnapshot();
        return {};
    }

    void refreshSnapshot()
    {
        lastSnapshot_ = captureCurrentSnapshot();

        // If selected frame aged out of the 240-frame ring (and not inspecting a pinned hitch), resume latest.
        if (!followLatest_ && selectedSequence_ && !selectedHitchSample_)
        {
            const bool stillPresent = std::any_of(
                lastSnapshot_.frames.begin(),
                lastSnapshot_.frames.end(),
                [seq = *selectedSequence_](const Core::FrameProfileSample& s) { return s.sequence == seq; });
            if (!stillPresent)
            {
                selectedSequence_.reset();
                followLatest_ = true;
            }
        }

        if (historyWidget_ != nullptr)
            historyWidget_->setSnapshot(lastSnapshot_, selectedSequence_, followLatest_);

        updateHitchesTable();
        updateDetailViews();
    }

    [[nodiscard]] const Core::FrameProfileSample* resolveInspectedSample() const noexcept
    {
        if (selectedHitchSample_)
            return &(*selectedHitchSample_);
        if (!lastSnapshot_.frames.empty())
        {
            if (!followLatest_ && selectedSequence_)
            {
                for (const auto& f : lastSnapshot_.frames)
                {
                    if (f.sequence == *selectedSequence_)
                        return &f;
                }
            }
            return &lastSnapshot_.frames.back();
        }
        return nullptr;
    }

    void updateDetailViews()
    {
        const Core::FrameProfileSample* sample = resolveInspectedSample();

        // Update GPU & Backend status bar
        if (gpuStatusLabel_ != nullptr)
        {
            if (currentSource() == SourceKind::Runtime)
            {
                const QString msg = I18n::translate(
                    "Runtime sampling does not include GPU backend counters. Switch to Render to view.");
                gpuStatusLabel_->setText(msg);
                gpuStatusLabel_->setToolTip(msg);
            }
            else if (sample == nullptr)
            {
                const QString msg = QStringLiteral("%1  |  %2  |  %3  |  %4  |  %5")
                    .arg(I18n::translate("GPU: Unavailable"))
                    .arg(I18n::translate("CPU Submit: %1").arg(I18n::translate("N/A")))
                    .arg(I18n::translate("GPU Time: %1").arg(I18n::translate("N/A")))
                    .arg(I18n::translate("VRAM: %1 / %2").arg(I18n::translate("N/A"), I18n::translate("N/A")))
                    .arg(I18n::translate("Tex/RT Est.: %1 / %2").arg(I18n::translate("N/A"), I18n::translate("N/A")));
                gpuStatusLabel_->setText(msg);
                gpuStatusLabel_->setToolTip(
                    msg + QStringLiteral("\n") + I18n::translate(
                        "Texture and render target bytes are estimates and do not represent full GPU memory budget."));
            }
            else
            {
                const auto& b = sample->backend;
                const QString gpuFrameStr = b.gpuFrame
                    ? I18n::translate("GPU Frame #%1").arg(*b.gpuFrame)
                    : I18n::translate("GPU: Unavailable");
                const QString msg = QStringLiteral("%1  |  %2  |  %3  |  %4  |  %5  |  %6  |  %7")
                    .arg(gpuFrameStr)
                    .arg(I18n::translate("CPU Submit: %1").arg(FrameProfilerDetail::formatMsOptional(b.cpuSubmitMs, 3)))
                    .arg(I18n::translate("GPU Time: %1").arg(FrameProfilerDetail::formatMsOptional(b.gpuMs, 3)))
                    .arg(I18n::translate("Draw Calls: %1").arg(b.drawCalls))
                    .arg(I18n::translate("Triangles: %1").arg(b.triangles))
                    .arg(I18n::translate("VRAM: %1 / %2")
                             .arg(FrameProfilerDetail::formatBytesOptional(b.gpuMemoryBytes),
                                  FrameProfilerDetail::formatBytesOptional(b.gpuBudgetBytes)))
                    .arg(I18n::translate("Tex/RT Est.: %1 / %2")
                             .arg(FrameProfilerDetail::formatBytesOptional(b.textureEstimateBytes),
                                  FrameProfilerDetail::formatBytesOptional(b.renderTargetEstimateBytes)));
                gpuStatusLabel_->setText(msg);
                gpuStatusLabel_->setToolTip(
                    msg + QStringLiteral("\n") + I18n::translate(
                        "Texture and render target bytes are estimates and do not represent full GPU memory budget."));
            }
        }

        // Update 7 CPU stages table (never summing stages as total frame time)
        if (stagesTable_ != nullptr)
        {
            for (std::size_t i = 0; i < static_cast<std::size_t>(Core::FrameStage::Count); ++i)
            {
                const int row = static_cast<int>(i);
                const double ms = sample != nullptr ? sample->stages[i] : 0.0;
                const std::uint32_t calls = sample != nullptr ? sample->calls[i] : 0U;
                if (auto* msItem = stagesTable_->item(row, 1))
                    msItem->setText(sample != nullptr ? QString::number(ms, 'f', 3) : I18n::translate("N/A"));
                if (auto* callsItem = stagesTable_->item(row, 2))
                    callsItem->setText(sample != nullptr ? QString::number(calls) : I18n::translate("N/A"));
            }
        }

        // Update Wall / Interval + Jobs footer (strictly separate from 7 stages)
        if (stagesFooterLabel_ != nullptr)
        {
            if (sample == nullptr)
            {
                stagesFooterLabel_->setText(I18n::translate("No frame selected"));
            }
            else
            {
                const QString footer = I18n::translate(
                    "Wall: %1 ms  |  Interval: %2  |  Jobs: %3 batches, %4 items, grain %5, %6 workers")
                    .arg(sample->wallMs, 0, 'f', 2)
                    .arg(FrameProfilerDetail::formatMsOptional(sample->intervalMs, 2))
                    .arg(sample->jobBatches)
                    .arg(sample->jobItems)
                    .arg(sample->jobGrain)
                    .arg(sample->jobWorkers);
                stagesFooterLabel_->setText(footer);
                stagesFooterLabel_->setToolTip(
                    footer + QStringLiteral("\n") + I18n::translate(
                        "Frame interval includes host scheduling, window interaction, and pause time (not equal to CPU work)."));
            }
        }
    }

    void updateHitchesTable()
    {
        if (hitchesHeaderLabel_ != nullptr)
        {
            hitchesHeaderLabel_->setText(
                I18n::translate("Hitches (%1, Overwritten: %2)")
                    .arg(lastSnapshot_.hitches.size())
                    .arg(lastSnapshot_.overwrittenHitches));
        }
        if (hitchesTable_ == nullptr)
            return;

        // Show newest hitches first for immediate visibility
        displayedHitches_.clear();
        displayedHitches_.reserve(lastSnapshot_.hitches.size());
        for (auto it = lastSnapshot_.hitches.rbegin(); it != lastSnapshot_.hitches.rend(); ++it)
            displayedHitches_.push_back(*it);

        const QSignalBlocker blocker(hitchesTable_);
        hitchesTable_->setRowCount(static_cast<int>(displayedHitches_.size()));
        const double threshold = (std::isfinite(lastSnapshot_.hitchThresholdMs) && lastSnapshot_.hitchThresholdMs > 0.0)
            ? lastSnapshot_.hitchThresholdMs
            : 33.333333;

        for (std::size_t i = 0; i < displayedHitches_.size(); ++i)
        {
            const auto& h = displayedHitches_[i];
            const int row = static_cast<int>(i);
            auto setCell = [&](const int col, const QString& text, const Qt::Alignment align) {
                QTableWidgetItem* item = hitchesTable_->item(row, col);
                if (item == nullptr)
                {
                    item = new QTableWidgetItem();
                    hitchesTable_->setItem(row, col, item);
                }
                item->setText(text);
                item->setTextAlignment(align);
            };
            setCell(0, QStringLiteral("#%1").arg(h.sequence), Qt::AlignRight | Qt::AlignVCenter);
            setCell(1, QString::number(h.wallMs, 'f', 2), Qt::AlignRight | Qt::AlignVCenter);
            setCell(2, h.intervalMs ? QString::number(*h.intervalMs, 'f', 2) : I18n::translate("N/A"), Qt::AlignRight | Qt::AlignVCenter);
            setCell(3, FrameProfilerDetail::formatHitchCause(h, threshold), Qt::AlignLeft | Qt::AlignVCenter);
        }
    }

    Backend backend_;
    QCheckBox* enabledCheck_ = nullptr;
    QComboBox* sourceCombo_ = nullptr;
    QDoubleSpinBox* thresholdSpin_ = nullptr;
    QPushButton* clearButton_ = nullptr;
    QPushButton* exportButton_ = nullptr;
    QLabel* gpuStatusLabel_ = nullptr;
    QSplitter* splitter_ = nullptr;
    FrameProfilerHistoryWidget* historyWidget_ = nullptr;
    QTableWidget* stagesTable_ = nullptr;
    QLabel* stagesFooterLabel_ = nullptr;
    QLabel* hitchesHeaderLabel_ = nullptr;
    QTableWidget* hitchesTable_ = nullptr;
    QTimer* refreshTimer_ = nullptr;

    Core::FrameProfileSnapshot lastSnapshot_;
    std::vector<Core::FrameProfileSample> displayedHitches_;
    std::optional<std::uint64_t> selectedSequence_;
    std::optional<Core::FrameProfileSample> selectedHitchSample_;
    bool followLatest_ = true;
};
} // namespace Arc::Editor
