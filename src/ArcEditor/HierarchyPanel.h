#pragma once

#include <Arc/Editor/EditorServices.h>

#include <QWidget>

#include <functional>
#include <optional>
#include <memory>
#include <string>

class QPushButton;
class QComboBox;
class QLabel;
class QLineEdit;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QMenu;
namespace Arc::Editor { class SceneDisplay; }
namespace Arc::Scene { class ViewportFilter; }

class HierarchyPanel final : public QWidget
{
public:
    explicit HierarchyPanel(Arc::Editor::EditorServices& services, QWidget* parent = nullptr);
    ~HierarchyPanel() override;
    void installSceneDisplay(QMenu&, const std::filesystem::path&, bool, std::function<Arc::Core::Uuid()>,
                             std::function<void()>, std::function<void(QString)>);
    std::shared_ptr<const Arc::Scene::ViewportFilter> sceneFilter() const;
    void syncSceneDisplay();

    void setEntityDoubleClickHandler(std::function<void(Arc::Scene::Entity)> handler);

private:
    void refresh();
    void scheduleRefresh();
    void applySearchFilter();
    void createEntity(std::optional<Arc::Scene::Entity> explicitParent = std::nullopt);
    void createPresetEntity(
        const std::string& entityName,
        const std::string& componentId,
        const std::string& transactionLabel,
        std::optional<Arc::Scene::Entity> explicitParent = std::nullopt);
    void showContextMenu(const QPoint& localPos);
    void deleteSelectedEntity();
    bool reparentEntity(Arc::Scene::Entity entity, std::optional<Arc::Scene::Entity> parent);
    [[nodiscard]] static std::optional<Arc::Scene::Entity> entityFromItem(
        const QTreeWidgetItem* item);

    Arc::Editor::EditorServices& services_;
    QLineEdit* searchEdit_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    Arc::Editor::SceneDisplay* display_ = nullptr;
    QToolButton* addButton_ = nullptr;
    QToolButton* deleteButton_ = nullptr;
    QComboBox* parentPicker_ = nullptr;
    QComboBox* attachmentPicker_ = nullptr;
    QPushButton* detachButton_ = nullptr;
    QLabel* attachmentStatus_ = nullptr;
    Arc::Editor::EditorServices::ListenerId sceneListener_ = 0;
    Arc::Editor::EditorServices::ListenerId selectionListener_ = 0;
    Arc::Editor::EditorServices::ListenerId modeListener_ = 0;
    bool refreshPending_ = false;
    bool refreshing_ = false;
    std::size_t documentGeneration_ = 0;
    std::function<void(Arc::Scene::Entity)> entityDoubleClickHandler_;
};
