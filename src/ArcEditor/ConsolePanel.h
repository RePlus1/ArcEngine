#pragma once

#include <QElapsedTimer>
#include <QString>
#include <QWidget>

#include <Arc/Core/Diagnostics.h>
#include <Arc/Scripting/ScriptEngine.h>

#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace spdlog
{
class logger;
namespace sinks
{
class sink;
}
}

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QTimer;
class LogicGraphObservationView;
class ProblemsPanel;

class ConsolePanel final : public QWidget
{
public:
    explicit ConsolePanel(QWidget* parent = nullptr);
    ~ConsolePanel() override;

    void appendScriptDiagnostic(const Arc::Scripting::ScriptDiagnostic& diagnostic);
    void updateGraphObservations(const std::vector<Arc::Scripting::ScriptDiagnostic>& diagnostics);
    void setSourceOpenHandler(
        std::function<void(const std::filesystem::path&, std::size_t)> handler);
    void setScriptDiagnosticsDropped(std::uint64_t count);
    struct DrainRecord final
    {
        qint64 timestampMs = 0;
        std::size_t count = 0;
        double durationMs = 0.0;
    };

    void drainNow();
    [[nodiscard]] bool verifyResolutionSmoke(ProblemsPanel& problems);
    void startDrainRecording();
    [[nodiscard]] std::vector<DrainRecord> stopDrainRecording();
    [[nodiscard]] double lastDrainMs() const noexcept { return lastDrainMs_; }
    [[nodiscard]] std::size_t lastDrainCount() const noexcept { return lastDrainCount_; }
    [[nodiscard]] std::size_t lineCount() const noexcept { return lines_.size(); }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void appendLogLine(const QString& line);
    void appendLogLinesBatch(const QStringList& batch);
    void rebuildFilteredOutput();
    void updateCountBadge();
    void updateDroppedBadge(const Arc::Core::DiagnosticStats& stats);

    QLineEdit* filterEdit_ = nullptr;
    QLabel* countLabel_ = nullptr;
    QLabel* droppedLabel_ = nullptr;
    QPlainTextEdit* output_ = nullptr;
    LogicGraphObservationView* observations_ = nullptr;
    QTimer* drainTimer_ = nullptr;
    std::deque<QString> lines_;
    std::size_t displayedCount_ = 0;
    std::uint64_t scriptDroppedCount_ = 0;
    double lastDrainMs_ = 0.0;
    std::size_t lastDrainCount_ = 0;
    bool recordingDrains_ = false;
    QElapsedTimer drainRecordClock_;
    std::vector<DrainRecord> drainRecords_;
    int drainFlushCounter_ = 0;
    std::shared_ptr<spdlog::sinks::sink> diagnosticSink_;
    std::unique_ptr<spdlog::logger> fileLogger_;
    std::unique_ptr<Arc::Core::DiagnosticJournal> journal_;
    std::function<void(const std::filesystem::path&, std::size_t)> sourceOpenHandler_;
};
