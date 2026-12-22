#pragma once

#include "PlatformColliderEditHandles.h"
#include "SkeletonInspectorWidget.h"

#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/Reflection.h>
#include <Arc/Editor/TransformSpaceCommand.h>

#include <QElapsedTimer>
#include <QPointer>
#include <QWidget>

#include <filesystem>
#include <functional>
#include <string>
#include <unordered_set>
#include <unordered_map>
#include <vector>

namespace Arc::Assets
{
class AssetRegistry;
struct ModelAsset;
}

class QVBoxLayout;
class QFormLayout;
class QScrollArea;
class QTimer;
class QWidget;

class InspectorPanel final : public QWidget
{
public:
    InspectorPanel(
        Arc::Editor::EditorServices& services,
        Arc::Assets::AssetRegistry& assets,
        std::filesystem::path assetRoot,
        QWidget* parent = nullptr);
    ~InspectorPanel() override;

    void refreshAssets();
    void syncLiveValues();
    void setScriptModuleProvider(Arc::Scripting::ScriptModuleProvider provider);
    void setModelCollisionHandler(std::function<void(Arc::Scene::Entity)> handler);
    void setColliderEditTargetHandler(std::function<void(Arc::Editor::ColliderEditTarget)> handler);
    void setColliderEditTarget(Arc::Editor::ColliderEditTarget target);
    void setFlipbookOpenHandler(std::function<void(Arc::Core::Uuid)> handler);
    std::function<void(Arc::Core::Uuid)> materialOpenHandler;
    void setAnimationGraphOpenHandler(std::function<void(Arc::Core::Uuid)> handler);
    void setSpriteSlicePickHandler(std::function<void(Arc::Scene::Entity, Arc::Core::Uuid, glm::vec4)> handler);
    void setSkeletonInspectHandler(std::function<void(Arc::Core::Uuid, Arc::Scene::Entity)> handler);
    void setSkeletonViewportHandlers(
        std::function<bool(Arc::Scene::Entity)> queryVisible,
        std::function<void(Arc::Scene::Entity, bool)> toggleVisible);
    void setModelSnapshotProvider(
        std::function<std::shared_ptr<const Arc::Assets::ModelAsset>(Arc::Core::Uuid)> provider);
    void setSessionCheckHandler(std::function<bool()> handler);
    void setSkeletonInspectorBridge(Arc::Editor::SkeletonInspectorBridge bridge);
    void syncInlineSkeletonJointSelection(
        Arc::Core::Uuid owner,
        Arc::Core::Uuid skeleton,
        std::optional<std::uint32_t> node);
    void syncInlineSkeletonPose(
        Arc::Core::Uuid owner,
        Arc::Core::Uuid skeleton,
        const Arc::Animation::SkeletonPose& pose);
    [[nodiscard]] Arc::Editor::SkeletonInspectorWidget* activeSkeletonInspector() const noexcept;

private:
    void refresh();
    void flushRefreshAssets();
    using Shapes = std::unordered_map<std::string, std::string>;
    struct CardState {
        QWidget* widget{};
        std::string shape;
        std::vector<std::function<void()>> values, assets;
    };
    std::unordered_map<std::string, CardState> cards_;
    int cardIndex_{};
    Shapes shapes_;
    std::size_t valueStart_{}, assetStart_{};
    std::string pendingAdd_;
    std::function<void()> populateComponents_;
    void buildComponentBar(QVBoxLayout*);
    void jumpTo(QWidget*, bool added = false);
    bool reuseCard(const std::string&);
    void finishCard(const std::string&, QWidget*);
    [[nodiscard]] std::string computeLayoutSignature(Shapes* shapes = nullptr) const;
    void addExtensionEditors(Arc::Scene::Entity entity);
    void addScriptComponent(Arc::Scene::Entity entity, Arc::Core::Uuid asset);
    void scheduleRefresh();
    void clearContent();
    void addPhysicsControls(QVBoxLayout& layout);
    void applyProperty(
        Arc::Scene::Entity entity,
        const Arc::Editor::ComponentDescriptor& component,
        const Arc::Editor::PropertyDescriptor& property,
        Arc::Editor::PropertyValue value);
    [[nodiscard]] QWidget* createPropertyEditor(
        Arc::Scene::Entity entity,
        const Arc::Editor::ComponentDescriptor& component,
        const Arc::Editor::PropertyDescriptor& property,
        const Arc::Editor::PropertyValue& value,
        QWidget* editorParent);
    void addScriptParameterEditors(
        Arc::Scene::Entity entity,
        QFormLayout& form, Arc::Core::Uuid scriptId = {});
    void applyScriptParameter(
        Arc::Scene::Entity entity,
        Arc::Core::Uuid scriptId,
        std::string name,
        std::optional<Arc::Scene::ScriptParameterValue> value);

    Arc::Editor::EditorServices& services_;
    Arc::Assets::AssetRegistry& assets_;
    std::filesystem::path assetRoot_;
    Arc::Scripting::ScriptModuleProvider moduleProvider_;
    std::function<void(Arc::Scene::Entity)> modelCollisionHandler_;
    std::function<void(Arc::Editor::ColliderEditTarget)> colliderEditTargetHandler_;
    std::function<void(Arc::Core::Uuid)> flipbookOpenHandler_;
    std::function<void(Arc::Core::Uuid)> animationGraphOpenHandler_;
    std::function<void(Arc::Scene::Entity, Arc::Core::Uuid, glm::vec4)> spriteSlicePickHandler_;
    std::function<void(Arc::Core::Uuid, Arc::Scene::Entity)> skeletonInspectHandler_;
    std::function<bool(Arc::Scene::Entity)> skeletonViewportQuery_;
    std::function<void(Arc::Scene::Entity, bool)> skeletonViewportToggle_;
    std::function<std::shared_ptr<const Arc::Assets::ModelAsset>(Arc::Core::Uuid)> modelSnapshotProvider_;
    std::function<bool()> sessionCheckHandler_;
    Arc::Editor::SkeletonInspectorBridge skeletonInspectorBridge_;
    QPointer<Arc::Editor::SkeletonInspectorWidget> activeSkeletonInspector_;
    QScrollArea* scroll_ = nullptr;
    QWidget* content_ = nullptr;
    QVBoxLayout* contentLayout_ = nullptr;
    Arc::Editor::EditorServices::ListenerId sceneListener_ = 0;
    Arc::Editor::EditorServices::ListenerId selectionListener_ = 0;
    Arc::Editor::EditorServices::ListenerId modeListener_ = 0;
    bool refreshPending_ = false;
    bool suppressNextSceneRefresh_ = false;
    bool shapeSetupDialogOpen_ = false;
    Arc::Editor::ColliderEditTarget colliderEditTarget_ = Arc::Editor::ColliderEditTarget::None;
    Arc::Scene::TransformSpace currentTransformSpace_ = Arc::Scene::TransformSpace::Local;
    QString transformSpaceLastError_;
    QString animatorLastError_;
    std::uint64_t assetsRevision_ = 0;
    QElapsedTimer assetsRefreshClock_;
    QTimer* assetsRefreshTimer_ = nullptr;
    std::string layoutSignature_;
    std::string lastSelectedSignature_;
    std::vector<std::function<void()>> valueSyncers_;
    std::vector<std::function<void()>> assetSyncers_;
    std::unordered_set<std::string> collapsedSections_;
};
