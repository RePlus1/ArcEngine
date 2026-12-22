// Included at the bottom of ConsolePanel.cpp to keep MainWindow.cpp under MSVC COFF limits.
#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"
#include "ProblemsPanel.h"

#include <Arc/Core/CrashCapture.h>
#include <Arc/Core/Diagnostics.h>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace
{
QString diagnosticSeverityLabel(const Arc::Core::DiagnosticSeverity severity)
{
    using namespace Arc::Editor;
    switch (severity)
    {
    case Arc::Core::DiagnosticSeverity::Info: return I18n::translate("Info");
    case Arc::Core::DiagnosticSeverity::Warning: return I18n::translate("Warning");
    case Arc::Core::DiagnosticSeverity::Error: return I18n::translate("Error");
    case Arc::Core::DiagnosticSeverity::Fatal: return I18n::translate("Fatal");
    }
    return I18n::translate("Info");
}

QColor diagnosticSeverityColor(const Arc::Core::DiagnosticSeverity severity)
{
    using namespace Arc::Editor::Theme;
    switch (severity)
    {
    case Arc::Core::DiagnosticSeverity::Info: return color(Colors::accentPrimary);
    case Arc::Core::DiagnosticSeverity::Warning: return color(Colors::statusWarn);
    case Arc::Core::DiagnosticSeverity::Error:
    case Arc::Core::DiagnosticSeverity::Fatal: return color(Colors::statusError);
    }
    return color(Colors::textSecondary);
}

QString diagnosticSystemLabel(const Arc::Core::DiagnosticSystem system)
{
    using namespace Arc::Editor;
    switch (system)
    {
    case Arc::Core::DiagnosticSystem::Core: return I18n::translate("Core");
    case Arc::Core::DiagnosticSystem::Project: return I18n::translate("Project");
    case Arc::Core::DiagnosticSystem::Assets: return I18n::translate("Assets");
    case Arc::Core::DiagnosticSystem::Scripting: return I18n::translate("Scripting");
    case Arc::Core::DiagnosticSystem::Physics: return I18n::translate("Physics");
    case Arc::Core::DiagnosticSystem::Assistant: return I18n::translate("Assistant");
    case Arc::Core::DiagnosticSystem::Export: return I18n::translate("Export");
    case Arc::Core::DiagnosticSystem::Recovery: return I18n::translate("Recovery");
    case Arc::Core::DiagnosticSystem::Graph: return I18n::translate("Graph");
    }
    return I18n::translate("Core");
}

QString formatDiagnosticTarget(const Arc::Core::DiagnosticLocation& loc)
{
    if (!loc.graphNode.empty())
        return QStringLiteral("node:%1").arg(QString::fromStdString(loc.graphNode));
    if (!loc.source.empty())
    {
        QString s = QString::fromStdString(loc.source);
        if (loc.line > 0)
            s += QStringLiteral(":%1").arg(loc.line);
        return s;
    }
    if (loc.entity.isValid())
        return QStringLiteral("entity:%1").arg(QString::fromStdString(loc.entity.toString()).left(8));
    if (loc.asset.isValid())
        return QStringLiteral("asset:%1").arg(QString::fromStdString(loc.asset.toString()).left(8));
    return QStringLiteral("—");
}

std::filesystem::path findLatestCrashDump()
{
    const std::filesystem::path crashDir =
        std::filesystem::path(QCoreApplication::applicationDirPath().toStdWString()) / "Logs" / "Crashes";
    std::error_code ec;
    if (!std::filesystem::is_directory(crashDir, ec))
        return {};
    std::filesystem::path latest;
    std::filesystem::file_time_type latestTime{};
    for (const auto& entry : std::filesystem::directory_iterator(crashDir, ec))
    {
        if (ec || !entry.is_regular_file(ec))
            continue;
        if (entry.path().extension() != ".dmp")
            continue;
        const auto sz = entry.file_size(ec);
        if (ec || sz == 0)
            continue;
        const auto writeTime = entry.last_write_time(ec);
        if (ec)
            continue;
        if (latest.empty() || writeTime > latestTime)
        {
            latest = entry.path();
            latestTime = writeTime;
        }
    }
    return latest;
}

class ProblemsPanelCore final : public QWidget
{
public:
    explicit ProblemsPanelCore(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        using namespace Arc::Editor;

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(4, 2, 4, 2);
        layout->setSpacing(2);

        auto* topBar = new QHBoxLayout;
        topBar->setContentsMargins(0, 0, 0, 0);
        topBar->setSpacing(4);

        severityFilter_ = new QComboBox(this);
        severityFilter_->setObjectName("ProblemsSeverityFilter");
        Theme::configureComboBox(severityFilter_, 12, 220);
        severityFilter_->setProperty("compact", true);
        severityFilter_->setFixedHeight(22);
        severityFilter_->addItem(I18n::translate("All Severities"), static_cast<int>(Arc::Core::DiagnosticSeverity::Info));
        severityFilter_->addItem(I18n::translate("Warning+"), static_cast<int>(Arc::Core::DiagnosticSeverity::Warning));
        severityFilter_->addItem(I18n::translate("Error+"), static_cast<int>(Arc::Core::DiagnosticSeverity::Error));
        severityFilter_->addItem(I18n::translate("Fatal"), static_cast<int>(Arc::Core::DiagnosticSeverity::Fatal));
        topBar->addWidget(severityFilter_);

        systemFilter_ = new QComboBox(this);
        systemFilter_->setObjectName("ProblemsSystemFilter");
        Theme::configureComboBox(systemFilter_, 12, 220);
        systemFilter_->setProperty("compact", true);
        systemFilter_->setFixedHeight(22);
        systemFilter_->addItem(I18n::translate("All Systems"), -1);
        for (int sys = 0; sys <= static_cast<int>(Arc::Core::DiagnosticSystem::Graph); ++sys)
        {
            systemFilter_->addItem(
                diagnosticSystemLabel(static_cast<Arc::Core::DiagnosticSystem>(sys)),
                sys);
        }
        topBar->addWidget(systemFilter_);

        showResolved_ = new QCheckBox(I18n::translate("Show Resolved"), this);
        showResolved_->setObjectName("ProblemsShowResolved");
        showResolved_->setChecked(false);
        topBar->addWidget(showResolved_);

        topBar->addStretch(1);

        countBadge_ = new QLabel(QStringLiteral("0"), this);
        countBadge_->setObjectName("ProblemsActiveCount");
        countBadge_->setProperty("badge", "muted");
        countBadge_->setFixedHeight(20);
        topBar->addWidget(countBadge_);

        auto* exportBtn = new QToolButton(this);
        exportBtn->setProperty("dockAction", true);
        exportBtn->setIcon(Icons::icon(Icons::Id::Save, 13, Theme::color(Theme::Colors::accentPrimary)));
        exportBtn->setIconSize(QSize(13, 13));
        exportBtn->setFixedSize(22, 22);
        exportBtn->setToolTip(I18n::translate("Export Diagnostic Bundle..."));
        connect(exportBtn, &QToolButton::clicked, this, [this]() {
            if (exportHandler_)
                exportHandler_();
            else
                Arc::Editor::DiagnosticsUi::showDiagnosticBundleExportDialog(this);
        });
        topBar->addWidget(exportBtn);

        layout->addLayout(topBar);

        tree_ = new QTreeWidget(this);
        tree_->setObjectName("ProblemsTree");
        tree_->setFrameShape(QFrame::NoFrame);
        tree_->setRootIsDecorated(false);
        tree_->setAlternatingRowColors(true);
        tree_->setSelectionMode(QAbstractItemView::SingleSelection);
        tree_->setHeaderLabels({
            I18n::translate("Severity"),
            I18n::translate("System"),
            I18n::translate("Message"),
            I18n::translate("Target"),
            I18n::translate("Count"),
            I18n::translate("State"),
        });
        tree_->header()->setStretchLastSection(false);
        tree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        tree_->header()->setSectionResizeMode(2, QHeaderView::Stretch);
        tree_->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        tree_->header()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
        tree_->header()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
        layout->addWidget(tree_, 1);

        statusLabel_ = new QLabel(this);
        statusLabel_->setObjectName("ProblemsStatus");
        statusLabel_->setProperty("muted", true);
        statusLabel_->hide();
        layout->addWidget(statusLabel_);

        connect(severityFilter_, &QComboBox::currentIndexChanged, this, [this](int) { refreshFromHub(); });
        connect(systemFilter_, &QComboBox::currentIndexChanged, this, [this](int) { refreshFromHub(); });
        connect(showResolved_, &QCheckBox::toggled, this, [this](bool) { refreshFromHub(); });
        connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
            if (item == nullptr || !navigateHandler_)
                return;
            const int row = item->data(0, Qt::UserRole).toInt();
            if (row >= 0 && row < static_cast<int>(items_.size()))
                navigateHandler_(items_[static_cast<std::size_t>(row)]);
        });

        refreshFromHub();
    }

    void refreshFromHub()
    {
        Arc::Core::DiagnosticFilter filter;
        filter.minimum = static_cast<Arc::Core::DiagnosticSeverity>(severityFilter_->currentData().toInt());
        const int sysVal = systemFilter_->currentData().toInt();
        if (sysVal >= 0)
            filter.system = static_cast<Arc::Core::DiagnosticSystem>(sysVal);
        filter.includeResolved = showResolved_->isChecked();

        const auto next = Arc::Core::diagnostics().problems(filter);
        if (sameSnapshot(items_, next))
            return;

        items_ = next;
        std::size_t active = 0;
        tree_->setUpdatesEnabled(false);
        tree_->clear();
        for (std::size_t i = 0; i < items_.size(); ++i)
        {
            const auto& d = items_[i];
            auto* row = new QTreeWidgetItem(tree_);
            row->setData(0, Qt::UserRole, static_cast<int>(i));
            row->setText(0, diagnosticSeverityLabel(d.severity));
            row->setForeground(0, QBrush(diagnosticSeverityColor(d.severity)));
            row->setText(1, diagnosticSystemLabel(d.system));
            row->setText(2, QString::fromStdString(d.message));
            row->setToolTip(2, QString::fromStdString(d.message + (d.recommendation.empty() ? "" : ("\n" + d.recommendation))));
            row->setText(3, formatDiagnosticTarget(d.location));
            row->setText(4, QString::number(d.repeats));
            row->setText(5, d.resolved
                ? Arc::Editor::I18n::translate("Resolved")
                : Arc::Editor::I18n::translate("Active"));
            if (d.resolved)
            {
                const QBrush muted(Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::textSecondary));
                for (int col = 0; col < 6; ++col)
                    row->setForeground(col, muted);
                row->setForeground(5, QBrush(Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::statusSuccess)));
            }
            else
                ++active;
        }
        tree_->setUpdatesEnabled(true);
        countBadge_->setText(QString::number(active));
        countBadge_->setToolTip(Arc::Editor::I18n::translate("%1 active out of %2 shown")
            .arg(active).arg(items_.size()));
    }

    void setNavigateHandler(std::function<void(const Arc::Core::Diagnostic&)> handler)
    {
        navigateHandler_ = std::move(handler);
    }

    void setExportHandler(std::function<void()> handler)
    {
        exportHandler_ = std::move(handler);
    }

    void setStatusMessage(const QString& message)
    {
        if (message.isEmpty())
        {
            statusLabel_->hide();
            statusLabel_->clear();
            return;
        }
        statusLabel_->setText(message);
        statusLabel_->show();
    }

    [[nodiscard]] std::size_t visibleProblemCount() const { return items_.size(); }

    bool activateProblemAt(const int index)
    {
        if (index < 0 || index >= static_cast<int>(items_.size()) || !navigateHandler_)
            return false;
        navigateHandler_(items_[static_cast<std::size_t>(index)]);
        return true;
    }

private:
    static bool sameSnapshot(
        const std::vector<Arc::Core::Diagnostic>& a,
        const std::vector<Arc::Core::Diagnostic>& b)
    {
        if (a.size() != b.size())
            return false;
        for (std::size_t i = 0; i < a.size(); ++i)
        {
            if (a[i].sequence != b[i].sequence
                || a[i].repeats != b[i].repeats
                || a[i].resolved != b[i].resolved
                || a[i].message != b[i].message)
            {
                return false;
            }
        }
        return true;
    }

    QComboBox* severityFilter_ = nullptr;
    QComboBox* systemFilter_ = nullptr;
    QCheckBox* showResolved_ = nullptr;
    QLabel* countBadge_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    std::vector<Arc::Core::Diagnostic> items_;
    std::function<void(const Arc::Core::Diagnostic&)> navigateHandler_;
    std::function<void()> exportHandler_;
};
} // namespace

ProblemsPanel::ProblemsPanel(QWidget* parent)
    : QWidget(parent)
{
    setObjectName("ProblemsPanel");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    core_ = new ProblemsPanelCore(this);
    layout->addWidget(core_);
}

ProblemsPanel::~ProblemsPanel() = default;

void ProblemsPanel::refreshFromHub()
{
    if (auto* core = static_cast<ProblemsPanelCore*>(core_))
        core->refreshFromHub();
}

void ProblemsPanel::setNavigateHandler(std::function<void(const Arc::Core::Diagnostic&)> handler)
{
    if (auto* core = static_cast<ProblemsPanelCore*>(core_))
        core->setNavigateHandler(std::move(handler));
}

void ProblemsPanel::setExportHandler(std::function<void()> handler)
{
    if (auto* core = static_cast<ProblemsPanelCore*>(core_))
        core->setExportHandler(std::move(handler));
}

void ProblemsPanel::setStatusMessage(const QString& message)
{
    if (auto* core = static_cast<ProblemsPanelCore*>(core_))
        core->setStatusMessage(message);
}

std::size_t ProblemsPanel::visibleProblemCount() const
{
    if (auto* core = static_cast<ProblemsPanelCore*>(core_))
        return core->visibleProblemCount();
    return 0;
}

bool ProblemsPanel::activateProblemAt(const int index)
{
    if (auto* core = static_cast<ProblemsPanelCore*>(core_))
        return core->activateProblemAt(index);
    return false;
}

namespace Arc::Editor::DiagnosticsUi
{
void showDiagnosticBundleExportDialog(QWidget* parent)
{
    QDialog dialog(parent);
    dialog.setObjectName("DiagnosticBundleDialog");
    dialog.setWindowTitle(I18n::translate("Export Diagnostic Bundle"));
    dialog.resize(640, 480);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(14, 14, 14, 12);
    layout->setSpacing(10);

    auto* intro = new QLabel(
        I18n::translate("Default diagnostic bundles contain sanitized metadata only (versions, stable codes, UUIDs, timestamps, repeat/drop counts). No source paths, scripts, credentials, or model context are included."),
        &dialog);
    intro->setProperty("muted", true);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* preview = new QPlainTextEdit(&dialog);
    preview->setObjectName("DiagnosticBundlePreview");
    preview->setReadOnly(true);
    preview->setFont(Theme::monoFont(Theme::Metrics::fontSizePx));
    preview->setPlainText(QString::fromStdString(Arc::Core::diagnostics().bundlePreview()));
    layout->addWidget(preview, 1);

    const std::filesystem::path latestDump = findLatestCrashDump();
    auto* includeDump = new QCheckBox(
        I18n::translate("Attach latest crash dump (.dmp) — contains raw process memory and is never uploaded automatically"),
        &dialog);
    includeDump->setObjectName("DiagnosticIncludeDump");
    includeDump->setChecked(false);
    includeDump->setEnabled(!latestDump.empty());
    if (latestDump.empty())
        includeDump->setToolTip(I18n::translate("No native crash dump (.dmp) is currently available."));
    else
        includeDump->setToolTip(QString::fromStdWString(latestDump.wstring()));
    layout->addWidget(includeDump);

    auto* statusLbl = new QLabel(&dialog);
    statusLbl->setProperty("muted", true);
    statusLbl->setWordWrap(true);
    layout->addWidget(statusLbl);

    auto* btnRow = new QHBoxLayout;
    btnRow->addStretch(1);
    auto* closeBtn = new QPushButton(I18n::translate("Close"), &dialog);
    auto* exportBtn = new QPushButton(I18n::translate("Export Bundle..."), &dialog);
    exportBtn->setObjectName("DiagnosticExport");
    exportBtn->setProperty("variant", "primary");
    exportBtn->setIcon(Icons::icon(Icons::Id::Save, 13, Theme::color(Theme::Colors::textOnAccent)));
    btnRow->addWidget(closeBtn);
    btnRow->addWidget(exportBtn);
    layout->addLayout(btnRow);

    QObject::connect(closeBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(exportBtn, &QPushButton::clicked, &dialog, [&dialog, includeDump, latestDump, statusLbl]() {
        const QString defaultName = QCoreApplication::applicationDirPath()
            + QStringLiteral("/Logs/ArcDiagnostics-%1.json")
                  .arg(QString::fromStdString(Arc::Core::Uuid::generate().toString().substr(0, 8)));
        QString selected = QFileDialog::getSaveFileName(
            &dialog,
            I18n::translate("Export Diagnostic Bundle"),
            defaultName,
            QStringLiteral("JSON (*.json)"));
        if (selected.isEmpty())
            return;
        if (!selected.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive))
            selected += QStringLiteral(".json");
        const std::filesystem::path dest(selected.toStdWString());
        std::error_code ec;
        if (std::filesystem::exists(dest, ec))
        {
            QMessageBox::warning(
                &dialog,
                I18n::translate("Export Diagnostic Bundle"),
                I18n::translate("Destination file already exists. Choose a new file name."));
            return;
        }
        std::string error;
        if (!Arc::Core::diagnostics().exportBundle(dest, error))
        {
            QMessageBox::critical(
                &dialog,
                I18n::translate("Export Diagnostic Bundle"),
                QString::fromStdString(error));
            return;
        }

        QString summary = I18n::translate("Diagnostic bundle exported to: %1")
            .arg(QDir::toNativeSeparators(selected));

        if (includeDump->isChecked() && !latestDump.empty())
        {
            const auto confirm = QMessageBox::warning(
                &dialog,
                I18n::translate("Confirm Crash Dump Attachment"),
                I18n::translate("A crash dump (.dmp) contains raw process memory and may include sensitive data. It is never uploaded automatically. Copy this dump alongside the bundle?"),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No);
            if (confirm == QMessageBox::Yes)
            {
                std::filesystem::path dumpDest = dest;
                dumpDest.replace_extension(".dmp");
                std::string dumpError;
                if (Arc::Core::copyCrashAttachment(latestDump, dumpDest, true, dumpError))
                {
                    summary += QStringLiteral("\n") + I18n::translate("Crash dump attached: %1")
                        .arg(QDir::toNativeSeparators(QString::fromStdWString(dumpDest.wstring())));
                }
                else
                {
                    QMessageBox::warning(
                        &dialog,
                        I18n::translate("Confirm Crash Dump Attachment"),
                        QString::fromStdString(dumpError));
                }
            }
        }
        statusLbl->setText(summary);
    });

    dialog.exec();
}
} // namespace Arc::Editor::DiagnosticsUi
