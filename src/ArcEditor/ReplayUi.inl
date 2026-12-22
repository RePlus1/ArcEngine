#include "EditorLanguage.h"
#include "EditorTheme.h"
#include "MainWindow.h"
#include "ViewportWorkspace.h"

#include <Arc/Editor/EditorServices.h>
#include <Arc/Runtime/ReplayTape.h>

#include <QAction>
#include <QDialog>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QStyle>
#include <QVBoxLayout>

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <spdlog/spdlog.h>
#include <string>

std::string MainWindow::editorReplayConfiguration()
{
#ifdef NDEBUG
    return "windows-release-x64";
#else
    return "windows-debug-x64";
#endif
}

void MainWindow::recordReplay()
{
    if (projectClosing_ || !editorServices_ || !editorServices_->isEditing())
        return;

    using namespace Arc::Editor;
    QDialog dialog(this);
    dialog.setObjectName("ReplaySeedDialog");
    dialog.setWindowTitle(I18n::translate("Record Replay"));
    dialog.setMinimumWidth(340);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    auto* form = new QFormLayout();
    auto* seedEdit = new QLineEdit(QStringLiteral("1"), &dialog);
    seedEdit->setObjectName("ReplaySeedInput");
    seedEdit->setPlaceholderText(I18n::translate("Unsigned 64-bit integer seed"));
    form->addRow(I18n::translate("Random Seed"), seedEdit);
    layout->addLayout(form);

    auto* errLabel = new QLabel(&dialog);
    errLabel->setProperty("warningBanner", true);
    errLabel->setWordWrap(true);
    errLabel->setVisible(false);
    layout->addWidget(errLabel);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto* okBtn = new QPushButton(I18n::translate("Start Recording"), &dialog);
    okBtn->setProperty("variant", "primary");
    okBtn->setAutoDefault(false);
    okBtn->setDefault(false);
    auto* cancelBtn = new QPushButton(I18n::translate("Cancel"), &dialog);
    cancelBtn->setAutoDefault(false);
    cancelBtn->setDefault(false);
    btnRow->addWidget(okBtn);
    btnRow->addWidget(cancelBtn);
    layout->addLayout(btnRow);

    std::uint64_t chosenSeed = 1;
    connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, &dialog, [&]() {
        const std::string raw = seedEdit->text().trimmed().toStdString();
        std::uint64_t parsed = 0;
        const auto res = std::from_chars(raw.data(), raw.data() + raw.size(), parsed);
        if (raw.empty() || res.ec != std::errc{} || res.ptr != raw.data() + raw.size())
        {
            errLabel->setText(I18n::translate("Please enter a valid unsigned 64-bit integer seed."));
            errLabel->setVisible(true);
            return;
        }
        chosenSeed = parsed;
        dialog.accept();
    });

    if (dialog.exec() != QDialog::Accepted)
        return;
    if (projectClosing_ || !editorServices_ || !editorServices_->isEditing())
        return;

    std::string error;
    if (!editorServices_->enterRecordReplayMode(chosenSeed, editorReplayConfiguration(), &error))
    {
        QMessageBox::warning(
            this,
            I18n::translate("Record Replay Failed"),
            error.empty() ? I18n::translate("Unable to start deterministic replay recording.") : QString::fromStdString(error));
        return;
    }

    replayDivergenceLogged_ = false;
    if (viewportWorkspace_ != nullptr)
        viewportWorkspace_->focusGame();
    refreshPlaybackActions();
    refreshReplayUi();
}

void MainWindow::openReplay()
{
    if (projectClosing_ || !editorServices_ || !editorServices_->isEditing())
        return;

    using namespace Arc::Editor;
    const QString filePath = QFileDialog::getOpenFileName(
        this,
        I18n::translate("Open Replay Tape"),
        QString::fromStdWString(projectContext_.root().wstring()),
        I18n::translate("Replay Tapes (*.arcreplay);;All Files (*.*)"));
    if (filePath.isEmpty())
        return;
    if (projectClosing_ || !editorServices_ || !editorServices_->isEditing())
        return;

    std::string error;
    auto tape = Arc::Runtime::ReplayTape::load(std::filesystem::path(filePath.toStdWString()), error);
    if (!tape.has_value())
    {
        QMessageBox::warning(
            this,
            I18n::translate("Open Replay Failed"),
            error.empty() ? I18n::translate("Failed to load replay tape.") : QString::fromStdString(error));
        return;
    }

    if (!editorServices_->enterReplayMode(std::move(*tape), editorReplayConfiguration(), &error))
    {
        QMessageBox::warning(
            this,
            I18n::translate("Open Replay Failed"),
            error.empty() ? I18n::translate("Failed to start deterministic replay.") : QString::fromStdString(error));
        return;
    }

    replayDivergenceLogged_ = false;
    if (viewportWorkspace_ != nullptr)
        viewportWorkspace_->focusGame();
    refreshPlaybackActions();
    refreshReplayUi();
}

void MainWindow::saveLastReplay()
{
    if (projectClosing_ || !editorServices_)
        return;

    using namespace Arc::Editor;
    const Arc::Runtime::ReplayTape* tape = editorServices_->recordedReplay();
    if (tape == nullptr)
        return;

    const QString defaultFile = QString::fromStdWString(
        (projectContext_.root() / L"recording.arcreplay").wstring());
    const QString filePath = QFileDialog::getSaveFileName(
        this,
        I18n::translate("Save Last Recording"),
        defaultFile,
        I18n::translate("Replay Tapes (*.arcreplay);;All Files (*.*)"));
    if (filePath.isEmpty())
        return;
    if (projectClosing_ || !editorServices_)
        return;

    // Always reacquire pointer after modal file dialog
    tape = editorServices_->recordedReplay();
    if (tape == nullptr)
        return;

    std::string error;
    const std::filesystem::path outPath(filePath.toStdWString());
    if (!tape->save(outPath, error))
    {
        QMessageBox::warning(
            this,
            I18n::translate("Save Replay Failed"),
            error.empty() ? I18n::translate("Failed to save replay tape.") : QString::fromStdString(error));
        return;
    }

    spdlog::info("Saved deterministic replay tape ({} ticks) to {}", tape->ticks.size(), outPath.string());
    statusBar()->showMessage(
        QString(I18n::translate("Saved replay tape (%1 ticks)."))
            .arg(static_cast<qulonglong>(tape->ticks.size())),
        4000);
}

void MainWindow::refreshReplayUi()
{
    if (replayStatusBadge_ == nullptr || !editorServices_)
        return;

    using namespace Arc::Editor;
    const auto kind = editorServices_->replaySessionKind();
    if (kind == ReplaySessionKind::None)
    {
        replayStatusBadge_->hide();
        replayStatusBadge_->setToolTip(QString{});
        return;
    }

    const auto step = editorServices_->lastReplayStep();
    const qulonglong tickNum = step.has_value() ? static_cast<qulonglong>(step->tick) : 0ULL;
    QString badgeText;
    QString tooltip;
    const char* stateProp = "replaying";

    if (kind == ReplaySessionKind::Recording)
    {
        badgeText = QString(I18n::translate("REC · Tick #%1")).arg(tickNum);
        tooltip = I18n::translate("Recording deterministic replay session.");
        stateProp = "recording";
    }
    else if (step.has_value() && step->status == Arc::Runtime::ReplayStepStatus::Diverged)
    {
        const QString expHex = QStringLiteral("0x%1").arg(static_cast<qulonglong>(step->expected), 16, 16, QLatin1Char('0')).toUpper();
        const QString actHex = QStringLiteral("0x%1").arg(static_cast<qulonglong>(step->actual), 16, 16, QLatin1Char('0')).toUpper();
        badgeText = QString(I18n::translate("DIVERGED · Tick #%1 (Exp %2 / Act %3)"))
            .arg(tickNum)
            .arg(expHex, actHex);
        tooltip = QString(I18n::translate("Replay diverged at Tick #%1\nExpected: %2\nActual: %3\n%4"))
            .arg(tickNum)
            .arg(expHex, actHex, QString::fromStdString(step->message));
        stateProp = "diverged";

        if (!replayDivergenceLogged_)
        {
            replayDivergenceLogged_ = true;
            spdlog::warn(
                "Deterministic replay diverged at tick {}: expected={} actual={} ({})",
                step->tick,
                expHex.toStdString(),
                actHex.toStdString(),
                step->message);
        }
    }
    else if (step.has_value() && step->status == Arc::Runtime::ReplayStepStatus::Finished)
    {
        badgeText = QString(I18n::translate("REPLAY DONE · Tick #%1")).arg(tickNum);
        tooltip = I18n::translate("Deterministic replay reached end of tape.");
        stateProp = "finished";
    }
    else
    {
        badgeText = QString(I18n::translate("REPLAY · Tick #%1")).arg(tickNum);
        tooltip = I18n::translate("Replaying deterministic tape.");
        stateProp = "replaying";
    }

    replayStatusBadge_->setText(badgeText);
    replayStatusBadge_->setToolTip(tooltip);
    if (replayStatusBadge_->property("replayState").toString() != QLatin1String(stateProp))
    {
        replayStatusBadge_->setProperty("replayState", QString::fromLatin1(stateProp));
        if (replayStatusBadge_->style() != nullptr)
        {
            replayStatusBadge_->style()->unpolish(replayStatusBadge_);
            replayStatusBadge_->style()->polish(replayStatusBadge_);
        }
    }
    replayStatusBadge_->show();
}
