#include "ConsolePanel.h"
#include "SmokeScreenshots.h"
#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"
#include "LogicGraphObservationView.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSplitter>
#include <QTextBlock>
#include <QSyntaxHighlighter>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <filesystem>
#include <functional>

namespace
{
constexpr std::size_t MaxConsoleLines = 5000;
constexpr std::size_t MaxDrainBatchSize = 128;
constexpr int DrainIntervalMs = 50;
constexpr std::size_t RotatingLogMaxBytes = 512 * 1024;
constexpr std::size_t RotatingLogMaxArchives = 3; // Active Editor.log + up to 3 archives = 4 files total

const char* severityTag(const Arc::Core::DiagnosticSeverity severity)
{
    switch (severity)
    {
    case Arc::Core::DiagnosticSeverity::Info: return "info";
    case Arc::Core::DiagnosticSeverity::Warning: return "warn";
    case Arc::Core::DiagnosticSeverity::Error: return "error";
    case Arc::Core::DiagnosticSeverity::Fatal: return "fatal";
    }
    return "info";
}

Arc::Core::DiagnosticSeverity consoleSeverity(const Arc::Core::Diagnostic& d)
{
    return d.resolved ? Arc::Core::DiagnosticSeverity::Info : d.severity;
}

QString resolvedPrefix()
{
    return QStringLiteral("[info] [%1] ").arg(Arc::Editor::I18n::translate("Resolved"));
}

// Styling only. The hub owns diagnostic identity, recurrence and resolution.
class ConsoleHighlighter final : public QSyntaxHighlighter
{
public:
    explicit ConsoleHighlighter(QTextDocument* document) : QSyntaxHighlighter(document) {}

private:
    void highlightBlock(const QString& text) override
    {
        if (text.startsWith(prefix_))
            setFormat(0, static_cast<int>(text.size()), Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::textSecondary));
    }
    const QString prefix_ = resolvedPrefix();
};

QString formatDiagnosticConsoleLine(const Arc::Core::Diagnostic& d)
{
    QString line = d.resolved ? resolvedPrefix()
                              : QStringLiteral("[%1] ").arg(QLatin1String(severityTag(d.severity)));
    line += QString::fromStdString(d.message);
    if (d.repeats > 1)
        line += QStringLiteral(" [%1]").arg(Arc::Editor::I18n::translate("repeated %1").arg(d.repeats));
    return line;
}
} // namespace

ConsolePanel::ConsolePanel(QWidget* parent)
    : QWidget(parent)
{
    using namespace Arc::Editor;

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 2, 4, 2);
    layout->setSpacing(2);

    // Top filter + log count + dropped/evicted counter + Clear icon toolbar
    auto* topBar = new QHBoxLayout();
    topBar->setContentsMargins(0, 0, 0, 0);
    topBar->setSpacing(4);

    filterEdit_ = new QLineEdit(this);
    filterEdit_->setObjectName("ConsoleFilter");
    filterEdit_->setProperty("compact", true);
    filterEdit_->setFixedHeight(22);
    filterEdit_->setPlaceholderText(I18n::translate("Filter console output..."));
    filterEdit_->setClearButtonEnabled(true);
    filterEdit_->addAction(
        Icons::icon(Icons::Id::Search, 14, Theme::color(Theme::Colors::textSecondary)),
        QLineEdit::LeadingPosition);
    connect(filterEdit_, &QLineEdit::textChanged, this, [this](const QString&) {
        rebuildFilteredOutput();
    });
    topBar->addWidget(filterEdit_, 1);

    countLabel_ = new QLabel(QStringLiteral("0"), this);
    countLabel_->setProperty("badge", "muted");
    countLabel_->setFixedHeight(20);
    topBar->addWidget(countLabel_);

    droppedLabel_ = new QLabel(this);
    droppedLabel_->setObjectName("DiagnosticDroppedCount");
    droppedLabel_->setProperty("badge", "muted");
    droppedLabel_->setFixedHeight(20);
    topBar->addWidget(droppedLabel_);

    auto* clearButton = new QToolButton(this);
    clearButton->setProperty("dockAction", true);
    clearButton->setIcon(Icons::icon(Icons::Id::Clear, 13, Theme::color(Theme::Colors::textSecondary)));
    clearButton->setIconSize(QSize(13, 13));
    clearButton->setFixedSize(22, 22);
    clearButton->setToolTip(I18n::translate("Clear"));
    connect(clearButton, &QToolButton::clicked, this, [this]() {
        lines_.clear();
        displayedCount_ = 0;
        output_->clear();
        updateCountBadge();
    });
    topBar->addWidget(clearButton);

    layout->addLayout(topBar);

    auto* splitter = new QSplitter(Qt::Vertical, this);
    splitter->setChildrenCollapsible(false);

    output_ = new QPlainTextEdit(splitter);
    output_->setFrameShape(QFrame::NoFrame);
    output_->setReadOnly(true);
    new ConsoleHighlighter(output_->document());
    output_->setFont(Theme::monoFont(Theme::Metrics::fontSizePx));
    output_->setMaximumBlockCount(static_cast<int>(MaxConsoleLines));
    output_->viewport()->installEventFilter(this);
    splitter->addWidget(output_);

    observations_ = new LogicGraphObservationView(splitter);
    splitter->addWidget(observations_);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 1);

    layout->addWidget(splitter, 1);

    // Bounded diagnostic log sink (worker threads never touch QWidget or Qt::QueuedConnection)
    diagnosticSink_ = Arc::Core::makeDiagnosticLogSink(Arc::Core::diagnostics());
    spdlog::default_logger()->sinks().push_back(diagnosticSink_);

    // Bounded rotating file log (<exeDir>/Logs/Editor.log, active + 3 archives = 4 files total)
    // Written in batched drainNow() ticks rather than on caller/worker threads.
    try
    {
        const std::filesystem::path logsDir =
            std::filesystem::path(QCoreApplication::applicationDirPath().toStdWString()) / "Logs";
        std::error_code ec;
        std::filesystem::create_directories(logsDir, ec);
        if (!ec)
        {
            auto rotatingSink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
                (logsDir / "Editor.log").string(),
                RotatingLogMaxBytes,
                RotatingLogMaxArchives,
                true);
            fileLogger_ = std::make_unique<spdlog::logger>("arc-editor-file", std::move(rotatingSink));
            fileLogger_->set_pattern("[%Y-%m-%d %H:%M:%S.%e] %v");
            fileLogger_->set_level(spdlog::level::trace);
            journal_ = std::make_unique<Arc::Core::DiagnosticJournal>(
                logsDir / "Diagnostics",
                RotatingLogMaxBytes);
        }
    }
    catch (...)
    {
    }

    drainTimer_ = new QTimer(this);
    drainTimer_->setInterval(DrainIntervalMs);
    connect(drainTimer_, &QTimer::timeout, this, [this]() { drainNow(); });
    drainTimer_->start();

    updateDroppedBadge(Arc::Core::diagnostics().stats());
    spdlog::info("ArcEditor console connected (bounded batched diagnostics)");
}

ConsolePanel::~ConsolePanel()
{
    if (drainTimer_ != nullptr)
        drainTimer_->stop();
    auto& sinks = spdlog::default_logger()->sinks();
    if (diagnosticSink_)
        sinks.erase(std::remove(sinks.begin(), sinks.end(), diagnosticSink_), sinks.end());
    if (fileLogger_)
        fileLogger_->flush();
}

void ConsolePanel::setScriptDiagnosticsDropped(const std::uint64_t count)
{
    if (scriptDroppedCount_ == count)
        return;
    scriptDroppedCount_ = count;
    updateDroppedBadge(Arc::Core::diagnostics().stats());
}

void ConsolePanel::startDrainRecording()
{
    drainRecords_.clear();
    drainRecordClock_.start();
    recordingDrains_ = true;
}

std::vector<ConsolePanel::DrainRecord> ConsolePanel::stopDrainRecording()
{
    recordingDrains_ = false;
    std::vector<DrainRecord> recorded;
    recorded.swap(drainRecords_);
    return recorded;
}

void ConsolePanel::drainNow()
{
    QElapsedTimer timer;
    timer.start();
    const Arc::Core::DiagnosticBatch batch = Arc::Core::diagnostics().drain(MaxDrainBatchSize);
    lastDrainCount_ = batch.events.size();
    if (!batch.events.empty())
    {
        if (journal_)
        {
            std::string journalError;
            static_cast<void>(journal_->append(batch, journalError));
        }
        QStringList formatted;
        formatted.reserve(static_cast<qsizetype>(batch.events.size()));
        bool hasHighSeverity = false;
        for (const Arc::Core::Diagnostic& d : batch.events)
        {
            const QString line = formatDiagnosticConsoleLine(d);
            formatted.push_back(line);
            if (consoleSeverity(d) >= Arc::Core::DiagnosticSeverity::Error)
            {
                hasHighSeverity = true;
            }
            if (fileLogger_)
                fileLogger_->info("{}", line.toUtf8().toStdString());
        }
        if (fileLogger_ && (hasHighSeverity || (++drainFlushCounter_ >= 10)))
        {
            fileLogger_->flush();
            drainFlushCounter_ = 0;
        }
        appendLogLinesBatch(formatted);
    }
    updateDroppedBadge(batch.stats);
    lastDrainMs_ = static_cast<double>(timer.nsecsElapsed()) / 1'000'000.0;
    if (recordingDrains_)
    {
        drainRecords_.push_back(DrainRecord{
            drainRecordClock_.elapsed(),
            lastDrainCount_,
            lastDrainMs_,
        });
    }
}

void ConsolePanel::updateDroppedBadge(const Arc::Core::DiagnosticStats& stats)
{
    if (droppedLabel_ == nullptr)
        return;
    const std::uint64_t totalDropped = stats.dropped + scriptDroppedCount_;
    droppedLabel_->setText(
        Arc::Editor::I18n::translate("Dropped: %1 | Evicted: %2")
            .arg(totalDropped)
            .arg(stats.evictedProblems));
    droppedLabel_->setToolTip(
        Arc::Editor::I18n::translate("Diagnostic hub dropped: %1\nScript diagnostics dropped: %2\nEvicted problems: %3\nCoalesced duplicates: %4")
            .arg(stats.dropped)
            .arg(scriptDroppedCount_)
            .arg(stats.evictedProblems)
            .arg(stats.coalesced));
}

void ConsolePanel::appendLogLine(const QString& line)
{
    appendLogLinesBatch(QStringList{line});
}

void ConsolePanel::appendLogLinesBatch(const QStringList& batch)
{
    if (batch.isEmpty())
        return;
    const QString needle = filterEdit_ != nullptr ? filterEdit_->text().trimmed() : QString();
    QStringList visible;
    visible.reserve(batch.size());
    for (const QString& line : batch)
    {
        lines_.push_back(line);
        while (lines_.size() > MaxConsoleLines)
            lines_.pop_front();
        if (needle.isEmpty() || line.contains(needle, Qt::CaseInsensitive))
        {
            visible.push_back(line);
            ++displayedCount_;
        }
    }
    if (!visible.isEmpty())
    {
        output_->appendPlainText(visible.join(QLatin1Char('\n')));
        if (displayedCount_ > MaxConsoleLines)
            displayedCount_ = MaxConsoleLines;
    }
    updateCountBadge();
}

void ConsolePanel::rebuildFilteredOutput()
{
    const QString needle = filterEdit_ != nullptr ? filterEdit_->text().trimmed() : QString();
    QStringList matched;
    matched.reserve(static_cast<qsizetype>(lines_.size()));
    for (const QString& line : lines_)
    {
        if (needle.isEmpty() || line.contains(needle, Qt::CaseInsensitive))
            matched.push_back(line);
    }
    displayedCount_ = static_cast<std::size_t>(matched.size());
    output_->setUpdatesEnabled(false);
    output_->setPlainText(matched.join(QLatin1Char('\n')));
    output_->setUpdatesEnabled(true);
    updateCountBadge();
}

void ConsolePanel::updateCountBadge()
{
    if (countLabel_ == nullptr)
        return;
    const QString needle = filterEdit_ != nullptr ? filterEdit_->text().trimmed() : QString();
    if (needle.isEmpty())
        countLabel_->setText(QString::number(lines_.size()));
    else
        countLabel_->setText(QStringLiteral("%1/%2").arg(displayedCount_).arg(lines_.size()));
}

void ConsolePanel::updateGraphObservations(const std::vector<Arc::Scripting::ScriptDiagnostic>& diagnostics)
{
    if (observations_)
        observations_->synchronize(diagnostics);
}

void ConsolePanel::appendScriptDiagnostic(const Arc::Scripting::ScriptDiagnostic& diagnostic)
{
    const char* severity = "info";
    if (diagnostic.severity == Arc::Scripting::ScriptDiagnosticSeverity::Warning)
        severity = "warning";
    else if (diagnostic.severity == Arc::Scripting::ScriptDiagnosticSeverity::Error)
        severity = "error";
    QString text = QString(
        "[script/%1] project=%2 session=%3 entity=%4 asset=%5 callback=%6 source=[%7] line=%8 count=%9 %10")
        .arg(severity)
        .arg(QString::fromStdString(diagnostic.project.toString()))
        .arg(QString::fromStdString(diagnostic.projectSession.toString()))
        .arg(QString::fromStdString(diagnostic.entity.toString()))
        .arg(QString::fromStdString(diagnostic.scriptAsset.toString()))
        .arg(QString::fromStdString(diagnostic.callback))
        .arg(QString::fromStdString(diagnostic.sourceName))
        .arg(diagnostic.line)
        .arg(diagnostic.repeatCount)
        .arg(QString::fromStdString(diagnostic.message));
    if (diagnostic.scriptInstance.isValid())
        text += " instance=" + QString::fromStdString(diagnostic.scriptInstance.toString());
    appendLogLine(text);
}

void ConsolePanel::setSourceOpenHandler(
    std::function<void(const std::filesystem::path&, std::size_t)> handler)
{
    sourceOpenHandler_ = std::move(handler);
}

bool ConsolePanel::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == output_->viewport()
        && event->type() == QEvent::MouseButtonDblClick && sourceOpenHandler_)
    {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const QString line = output_->cursorForPosition(
            mouse->position().toPoint()).block().text();
        static const QRegularExpression sourcePattern(
            R"(source=\[([^\]]+)\] line=(\d+))");
        const QRegularExpressionMatch match = sourcePattern.match(line);
        if (match.hasMatch())
        {
            sourceOpenHandler_(
                std::filesystem::path(match.captured(1).toStdWString()),
                match.captured(2).toULongLong());
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

#include "AssistantPanelImpl.inl"
#include "EditorSettingsDialog.inl"
#include "FrameProfilerSmoke.inl"
#include "ProblemsPanelImpl.inl"
#include "DiagnosticResolutionSmoke.inl"
