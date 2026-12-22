#pragma once

#include <Arc/Core/Uuid.h>

#include <QImage>
#include <QWidget>
#include <QStringList>

#include <filesystem>
#include <functional>
#include <optional>
#include <unordered_map>
#include <utility>

namespace Arc::Assets
{
class AssetRegistry;
}

class QAction;
class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QLineEdit;
class QMenu;

class AssetsPanel final : public QWidget
{
public:
    AssetsPanel(
        std::filesystem::path assetRoot,
        Arc::Assets::AssetRegistry& registry,
        QWidget* parent = nullptr);

    void refresh();
    bool runBrowserSmoke(QWidget* viewport,QWidget* inspector);
    void setProjectDirectories(std::filesystem::path scenes,std::filesystem::path scripts);
    void newLogicGraph();
    std::filesystem::path chooseSavePath(bool prefab,const std::filesystem::path& suggested,QString title);
    [[nodiscard]] std::filesystem::path currentDirectory() const;
    [[nodiscard]] bool selectAsset(Arc::Core::Uuid id);
    [[nodiscard]] std::optional<Arc::Core::Uuid> selectedAssetId() const;
    void setImportProgress(
        std::size_t queued,
        std::size_t running,
        std::size_t completed);
    void setAssetThumbnail(
        Arc::Core::Uuid id,
        QImage thumbnail);
    void setSceneOpenHandler(
        std::function<void(const std::filesystem::path&)> handler);
    void setPrefabInstantiateHandler(std::function<void(const std::filesystem::path&)> handler);
    void setAssetChangedHandler(std::function<void()> handler);
    void setAssetCacheRebuildHandler(std::function<void()> handler);
    void setStartupScene(std::optional<Arc::Core::Uuid> scene);
    void setStartupSceneHandler(
        std::function<void(std::optional<Arc::Core::Uuid>)> handler);
    void setLogicGraphOpenHandler(
        std::function<void(const std::filesystem::path&)> handler);
    void setFlipbookOpenHandler(
        std::function<void(Arc::Core::Uuid)> handler);
    std::function<void(Arc::Core::Uuid)> materialOpenHandler;
    void setAnimationGraphOpenHandler(
        std::function<void(Arc::Core::Uuid)> handler);
    void setSkeletonInspectHandler(
        std::function<void(Arc::Core::Uuid)> handler);
    void setSpriteAtlasEditHandler(
        std::function<void(Arc::Core::Uuid)> handler);
    void setEditingEnabled(bool enabled);
    void setScanPauseHandler(std::function<void(bool)> handler);
    void setSessionCheckHandler(std::function<bool()> handler);
    void setDocumentContextProvider(
        std::function<std::pair<Arc::Core::Uuid, std::size_t>()> provider);

private:
    struct Browser;
    Browser* browser_{};
    std::filesystem::path scenesDir_,scriptsDir_;
    bool writable() const;
    void showAssetMenu(QTreeWidgetItem*, QPoint, bool root = false);
    void moveSelection(const QStringList& keys,const std::filesystem::path& folder);
    void resizeEvent(QResizeEvent*) override;
    QAction* newMaterialAction_=nullptr;
    void createMaterial(const std::filesystem::path& dir);
    void applySearchFilter();
    [[nodiscard]] std::filesystem::path resolveTargetDirectory(QTreeWidgetItem* item) const;
    void populateNewAssetMenu(QMenu& menu, const std::filesystem::path& targetDir, bool here=false);
    void createNewFolder(const std::filesystem::path& targetDir);
    void createNewSceneAsset(const std::filesystem::path& targetDir);
    void createNewLuaScript(const std::filesystem::path& targetDir);
    void createNewCustomComponent(const std::filesystem::path& targetDir);
    void createNewLogicGraph(const std::filesystem::path& targetDir);
    void createNewFlipbookAsset(const std::filesystem::path& targetDir);
    void createNewAnimationGraphAsset(const std::filesystem::path& targetDir);
    void revealInExplorer(const std::filesystem::path& targetPath, bool isFile);
    void moveAsset(QTreeWidgetItem* item);
    void deleteSelectedAssets();
    void updateImportActionState();
    void openImportFilePicker(const std::filesystem::path& targetDir);
    void openImportFolderPicker(const std::filesystem::path& targetDir);
    void openImportDialog(
        const std::vector<std::filesystem::path>& sources,
        const std::filesystem::path& targetDir);

    std::filesystem::path assetRoot_;
    Arc::Assets::AssetRegistry& registry_;
    QAction* importFilesAction_ = nullptr;
    QAction* importFolderAction_ = nullptr;
    QAction* newFlipbookAction_ = nullptr;
    QAction* newAnimationGraphAction_ = nullptr;
    QLineEdit* searchEdit_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QLabel* importProgressLabel_ = nullptr;
    bool editingEnabled_ = true;
    bool importBusy_ = false;
    bool newFlipbookDialogOpen_ = false;
    bool newAnimationGraphDialogOpen_ = false;
    std::optional<std::filesystem::path> contextImportTargetDir_;
    std::function<void(bool)> scanPauseHandler_;
    std::function<bool()> sessionCheckHandler_;
    std::function<std::pair<Arc::Core::Uuid, std::size_t>()> documentContextProvider_;
    std::unordered_map<Arc::Core::Uuid, QImage> thumbnails_;
    std::unordered_map<Arc::Core::Uuid, QTreeWidgetItem*> assetItems_;
    std::function<void(const std::filesystem::path&)> sceneOpenHandler_;
    std::function<void()> assetChangedHandler_;
    std::function<void(const std::filesystem::path&)> prefabInstantiateHandler_;
    std::function<void()> assetCacheRebuildHandler_;
    std::optional<Arc::Core::Uuid> startupScene_;
    std::function<void(std::optional<Arc::Core::Uuid>)> startupSceneHandler_;
    std::function<void(const std::filesystem::path&)> logicGraphOpenHandler_;
    std::function<void(Arc::Core::Uuid)> flipbookOpenHandler_;
    std::function<void(Arc::Core::Uuid)> animationGraphOpenHandler_;
    std::function<void(Arc::Core::Uuid)> skeletonInspectHandler_;
    std::function<void(Arc::Core::Uuid)> spriteAtlasEditHandler_;
};
