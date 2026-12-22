#pragma once

#include <Arc/Core/Diagnostics.h>

#include <QString>
#include <QWidget>

#include <cstddef>
#include <functional>

// Thin public wrapper; implementation is compiled in ConsolePanel.cpp
// (via ProblemsPanelImpl.inl) to keep MainWindow.cpp well under MSVC COFF
// section limits without modifying CMakeLists.txt.
class ProblemsPanel final : public QWidget
{
public:
    explicit ProblemsPanel(QWidget* parent = nullptr);
    ~ProblemsPanel() override;

    void refreshFromHub();
    void setNavigateHandler(std::function<void(const Arc::Core::Diagnostic&)> handler);
    void setExportHandler(std::function<void()> handler);
    void setStatusMessage(const QString& message);
    [[nodiscard]] std::size_t visibleProblemCount() const;
    bool activateProblemAt(int index);

private:
    QWidget* core_ = nullptr;
};

namespace Arc::Editor::DiagnosticsUi
{
void showDiagnosticBundleExportDialog(QWidget* parent);
} // namespace Arc::Editor::DiagnosticsUi
