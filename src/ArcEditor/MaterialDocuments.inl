#include "MainWindow.h"
#include "MaterialEditorWidget.h"
#include "SceneSettingsPage.h"
#include "AssetsPanel.h"
#include "InspectorPanel.h"
#include "ViewportWorkspace.h"
#include <QMessageBox>

void MainWindow::setupMaterialDocuments()
{
    assetsPanel_->materialOpenHandler =
        inspectorPanel_->materialOpenHandler = [this](Arc::Core::Uuid id) { openMaterial(id); };
    static_cast<void>(editorServices_->onEditSceneChanged([this](const Arc::Scene::Scene&){syncSceneSettings();}));
    viewportWorkspace_->canCloseDocument = [this](QWidget *page) {
        return projectClosing_ || confirmDocumentDrafts(page);
    };
    viewportWorkspace_->setDocumentTabClosedHandler([this](QWidget *page) {
        if (page == sceneSettingsPage_.data())
        {
            static_cast<Arc::Editor::SceneSettingsPage*>(page)->retire();
            sceneSettingsPage_.clear();
        }
        if (page == flipbookEditorDialog_.data())
        {
            flipbookEditorDialog_.clear();
            flipbookEditorAssetId_ = {};
        }
        if (page == animationGraphEditorTab_.data())
        {
            animationGraphEditorTab_.clear();
            animationGraphEditorAssetId_ = {};
        }
        std::erase_if(materialTabs_, [page](const auto &item) { return item.second.data() == page; });
    });
}

bool MainWindow::confirmDocumentDrafts(QWidget *only)
{
    using namespace Arc::Editor;
    for (int i = 0; i < workspaceTabs_->count(); ++i)
    {
        auto *page = workspaceTabs_->widget(i);
        if (only && only != page)
            continue;
        auto *draft = dynamic_cast<DocumentDraft *>(page);
        if (!draft || !draft->modified())
            continue;
        QMessageBox prompt(QMessageBox::Question, I18n::translate("Unsaved changes"),
                           I18n::translate("Apply changes to %1?").arg(workspaceTabs_->tabText(i)),
                           QMessageBox::Apply | QMessageBox::Discard | QMessageBox::Cancel, this);
        prompt.setObjectName("DocumentDraftPrompt");
        for (auto *b : prompt.findChildren<QPushButton *>())
        {
            b->setAutoDefault(false);
            b->setDefault(false);
        }
        const auto result = prompt.exec();
        if (result == QMessageBox::Discard)
            continue;
        if (result != QMessageBox::Apply || !draft->saveDraft())
        {
            workspaceTabs_->setCurrentWidget(page);
            return false;
        }
    }
    return true;
}

void MainWindow::refreshMaterialDocuments()
{
    if (sceneSettingsPage_ && !projectClosing_)
        static_cast<Arc::Editor::SceneSettingsPage*>(sceneSettingsPage_.data())->showResourceError(materialError_);
    for (auto &[id, page] : materialTabs_)
        if (auto *editor = dynamic_cast<Arc::Editor::MaterialEditorWidget *>(page.data()))
            editor->reload();
}

void MainWindow::openMaterial(Arc::Core::Uuid id)
{
    using namespace Arc::Editor;
    if (projectClosing_ || !assetRegistry_ || !viewportWorkspace_)
        return;
    const auto *rec = assetRegistry_->find(id);
    if (!rec || rec->type != Arc::Assets::AssetType::Material || rec->importer != "MaterialImporter" ||
        rec->importerVersion != 1)
        return;
    auto &page = materialTabs_[id];
    auto title = [this, id] {
        auto it = materialTabs_.find(id);
        if (it == materialTabs_.end() || !it->second)
            return;
        auto *tab = dynamic_cast<MaterialEditorWidget *>(it->second.data());
        auto *record = assetRegistry_->find(id);
        const int index = workspaceTabs_->indexOf(tab);
        if (index < 0 || !record)
            return;
        workspaceTabs_->setTabText(index, QString::fromStdWString(record->relativePath.filename().wstring()) +
                                              (tab->modified() ? QStringLiteral(" *") : QString{}));
        workspaceTabs_->setTabToolTip(index, QString::fromStdWString(record->relativePath.wstring()));
    };
    if (!page)
        page = new MaterialEditorWidget(
            *editorServices_, projectContext_, *assetRegistry_, id,
            [this] {
                scanAssets();
                inspectorPanel_->refreshAssets();
            },
            title);
    viewportWorkspace_->openDocumentTab(page, Icons::icon(Icons::Id::MaterialAsset, 14), QString{});
    title();
}

void MainWindow::syncSceneSettings(bool assetsChanged)
{
    if (projectClosing_ || !sceneSettingsPage_) return;
    auto* page = static_cast<Arc::Editor::SceneSettingsPage*>(sceneSettingsPage_.data());
    // A successful document replacement invalidates the old context before notifying listeners.
    if (!page->current()) viewportWorkspace_->closeDocumentTab(page, true);
    else
    {
        if (assetsChanged) page->invalidateAssets();
        page->sync();
    }
}

void MainWindow::openSceneSettings()
{
    using namespace Arc::Editor;
    if (projectClosing_ || !viewportWorkspace_) return;
    if (!sceneSettingsPage_)
    {
        auto* page = new SceneSettingsPage(*editorServices_);
        sceneSettingsPage_ = page;
        page->playback = [weak = std::weak_ptr(renderContext_)](bool active) {
            if (auto context = weak.lock()) context->setSettingsPlayback(active);
        };
        page->onDraftChanged([this, page] {
            if (projectClosing_ || sceneSettingsPage_ != page) return;
            const int index = workspaceTabs_->indexOf(page);
            if (index < 0) return;
            const auto title = I18n::translate("Scene settings") + (page->modified() ? QStringLiteral(" *") : QString{});
            if (workspaceTabs_->tabText(index) != title) workspaceTabs_->setTabText(index, title);
        });
    }
    auto* page = static_cast<SceneSettingsPage*>(sceneSettingsPage_.data());
    page->showResourceError(materialError_);
    viewportWorkspace_->openDocumentTab(page, Icons::icon(Icons::Id::Settings, 14),
        I18n::translate("Scene settings") + (page->modified() ? QStringLiteral(" *") : QString{}));
    page->sync();
}
