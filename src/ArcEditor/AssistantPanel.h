#pragma once

#include <QWidget>

#include <functional>

namespace Arc::Project
{
class ProjectContext;
}
namespace Arc::Editor
{
class EditorServices;
namespace Assistant
{
struct FailureDetail;
}
}
namespace Arc::Assets
{
class AssetRegistry;
}

// Thin public wrapper; implementation is compiled in ConsolePanel.cpp
// (via AssistantPanelImpl.inl) to keep MainWindow.cpp well under MSVC COFF
// section limits without modifying CMakeLists.txt.
class AssistantPanel final : public QWidget
{
public:
    AssistantPanel(
        const Arc::Project::ProjectContext& project,
        Arc::Editor::EditorServices& services,
        Arc::Assets::AssetRegistry& assets,
        QWidget* parent = nullptr,
        std::function<void()> filesChanged = {});
    ~AssistantPanel() override;

    void shutdown();
    void openSettings();
    [[nodiscard]] const Arc::Editor::Assistant::FailureDetail* currentFailure() const;
    bool beginPendingCloseSmoke();
    bool smoke();

private:
    QWidget* core_ = nullptr;
};
