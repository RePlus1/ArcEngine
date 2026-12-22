#include <Arc/Scene/Prefab.h>
#include <fstream>
#include <QKeyEvent>
#include <Arc/Scene/SceneSerializer.h>
#include <QMimeData>
#include <QListView>
#include <QDragEnterEvent>
#include <spdlog/spdlog.h>
#include "BgfxViewport.h"
#include "SmokeScreenshots.h"
#include "EditorRenderContext.h"
#include <Arc/Assets/BuiltinPrimitives.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Renderer/LightingFrame.h>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QLineEdit>
#include <QScreen>
#include <QScrollBar>
#include <QEventLoop>
#include <QMenu>
#include "LightingInspector.h"

bool MainWindow::runLightingSmoke()
{
    using namespace Arc;
    using namespace Arc::Editor;
    using namespace Arc::Scene;
    using Bits = Arc::Scene::MaterialOverrides;
    using Light = Arc::Scene::LightComponent;
    auto &s = *editorServices_;
    auto &scene = s.editScene();
    const auto dir = projectContext_.root();
    const auto stem = QStringLiteral("Copper");
    const auto file = projectContext_.assetsPath() / "Materials/Copper.arcmaterial";
    if (!dir.filename().string().starts_with("ui9O-") || std::filesystem::exists(file))
        return false;
    bool ok = true;
    auto check = [&](bool result, const char *label) {
        spdlog::info("Lighting check {} = {}", label, result);
        ok = ok && result;
        return result;
    };
    auto pump = [](int ms = 160) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    const Arc::Editor::SmokeScreenshots captures;
    auto shot = [&](QWidget *widget, const char *name) {
        pump(260);
        auto pix = widget->grab();
        check(!pix.isNull() && captures.save(QString::fromLatin1(name),pix.toImage()), name);
    };
    auto select = [&](Arc::Scene::Entity e) {
        static_cast<void>(s.selectEntity(e));
        pump();
    };
    if (qEnvironmentVariableIsSet("ARC_LIGHT_PRESET_SMOKE"))
    {
#include "LightPresetSmoke.inl"
    }
    auto waitReady = [&] {
        QElapsedTimer timer;
        timer.start();
        do
        {
            pump(60);
            processCompletedAssetImports();
            auto *rec = assetRegistry_->find("Materials/Copper.arcmaterial");
            if (rec && rec->status == Assets::AssetImportStatus::Ready && syncLighting())
                return true;
        } while (timer.elapsed() < 4500);
        return false;
    };
    auto* entry = findChild<QToolButton*>("SceneSettingsEntry");
    if (!check(entry && workspaceTabs_->count()==2 && !sceneSettingsPage_, "9T startup pair")) return false;
    auto *action = assetsPanel_->findChild<QAction *>("AssetsNewMaterial");
    if (!check(action != nullptr, "create action"))
        return false;
    showMaximized();
    inspectorDock_->show();
    inspectorDock_->raise();
    assetsDock_->show();
    assetsDock_->raise();
    pump();
    QTimer::singleShot(100, this, [this, stem] {
        auto *dialog = findChild<QDialog *>("NewMaterialDialog");
        if (!dialog)
            return;
        dialog->findChild<QLineEdit *>()->setText(stem);
        dialog->findChild<QPushButton *>("CreateMaterial")->click();
        if (dialog->isVisible())
            dialog->reject();
    });
    action->trigger();
    pump(350);
    if (!check(waitReady() && !materialTabs_.empty(), "create and import"))
        return false;
    const auto id = assetRegistry_->find("Materials/Copper.arcmaterial")->id;
    auto *page = dynamic_cast<MaterialEditorWidget *>(materialTabs_.at(id).data());
    if (!page)
        return false;
    openMaterial(id);
    check(materialTabs_.size() == 1 && workspaceTabs_->currentWidget() == page, "reuse");
    auto *mode = page->findChild<QComboBox *>("MaterialMode");
    auto *rough = page->findChild<QDoubleSpinBox *>("MaterialRoughness");
    auto *metal = page->findChild<QDoubleSpinBox *>("MaterialMetallic");
    auto *apply = page->findChild<QPushButton *>("MaterialApply");
    if (!mode || !rough || !metal || !apply)
        return false;
    mode->setCurrentIndex(2);
    rough->setValue(.29);
    metal->setValue(.65);
    mode->setCurrentIndex(3);
    check(rough->isHidden() && !page->findChild<QSpinBox *>("MaterialToonBands")->isHidden(), "toon");
    mode->setCurrentIndex(1);
    mode->setCurrentIndex(0);
    mode->setCurrentIndex(2);
    check(!rough->isHidden() && rough->value() == .29 && rough->minimum() == .045, "preserve");
    page->findChild<QDoubleSpinBox *>("MaterialBaseColorG")->setValue(.29);
    page->findChild<QDoubleSpinBox *>("MaterialBaseColorB")->setValue(.08);
    page->findChild<QCheckBox *>("MaterialDoubleSided")->click();
    page->findChild<QComboBox *>("MaterialAlphaMode")->setCurrentIndex(1);
    page->findChild<QDoubleSpinBox *>("MaterialEmissiveR")->setValue(.035);
    const char *channels[] = {"MaterialBaseTexture", "MaterialNormalTexture", "MaterialMetallicRoughnessTexture",
                              "MaterialOcclusionTexture", "MaterialEmissiveTexture"};
    for (int i = 0; i < 5; ++i)
    {
        QImage pixel(4, 4, QImage::Format_RGBA8888);
        pixel.fill(i == 1 ? QColor::fromRgbF(.5, .5, 1) : QColor::fromRgbF(1, 1, 1));
        const auto path = projectContext_.assetsPath() / ("Test" + std::to_string(i) + ".bmp");
        if (std::filesystem::exists(path) || !pixel.save(QString::fromStdWString(path.wstring())))
            return false;
    }
    scanAssets();
    pump(550);
    processCompletedAssetImports();
    page->reload();
    for (int i = 0; i < 5; ++i)
    {
        auto *combo = page->findChild<QComboBox *>(channels[i]);
        auto *rec = assetRegistry_->find(std::filesystem::path("Test" + std::to_string(i) + ".bmp"));
        if (!rec || !combo)
            return false;
        combo->setCurrentIndex(combo->findData(QString::fromStdString(rec->id.toString())));
        check(combo->currentIndex() > 0, channels[i]);
    }
    shot(page, "material.bmp");
    apply->click();
    std::string error;
    if (!check(!page->modified() && waitReady(), "file apply"))
        return false;
    const auto surface = Assets::loadMaterial(file, error);
    if (!check(surface && surface->mode == 2 && surface->doubleSided && surface->alphaMode == 1 &&
                   surface->emissive.r > 0,
               "surface"))
        return false;
    const bool undone = s.undo();
    const auto previous = Assets::loadMaterial(file, error);
    check(undone && previous && previous->mode == 0 && s.redo() && Assets::loadMaterial(file, error) == surface,
          "file undo redo");
    rough->setValue(.8);
    auto external = *surface;
    external.roughness = .42F;
    check(Core::writeTextFileAtomic(file, Core::serializeSurfaceMaterial(external), &error) &&
              !page->saveDraft() && page->modified() && Assets::loadMaterial(file, error) == external,
          "conflict");
    QTimer::singleShot(20, this, [this] {
        if (auto *q = findChild<QMessageBox *>())
            q->reject();
    });
    check(!viewportWorkspace_->closeDocumentTab(page) && page->modified(), "cancel close");
    page->reload(true);
    viewportWorkspace_->closeDocumentTab(page);
    openMaterial(id);
    check(materialTabs_.at(id)->findChild<QDoubleSpinBox *>("MaterialRoughness")->value() == .42, "reopen");
    viewportWorkspace_->closeDocumentTab(materialTabs_.at(id));
    scanAssets();
    if (!check(waitReady(), "external import"))
        return false;
    Animation::Flipbook flip;
    flip.clips.push_back(Animation::Clip{"Idle", true, {{external.baseTexture, .1}}, {}});
    auto writeAsset = [&](const std::filesystem::path &rel, const std::string &data) {
        if (!Core::writeNewTextFileAtomic(projectContext_.assetsPath() / rel, data, &error))
            return Core::Uuid{};
        scanAssets();
        const auto *rec = assetRegistry_->find(rel);
        return rec ? rec->id : Core::Uuid{};
    };
    auto flipId = writeAsset("Copper.arcflipbook", Assets::serializeFlipbook(flip));
    Assets::AnimationGraphAsset graph;
    graph.source = flipId;
    Animation::GraphState state;
    state.id = Core::Uuid::generate();
    state.name = "Idle";
    state.clip = state.name;
    graph.graph.defaultState = state.id;
    graph.graph.states.push_back(state);
    graph.nodePositions[state.id] = {60, 80};
    auto graphId = writeAsset("Copper.arcanimgraph", Assets::serializeAnimationGraph(graph));
    pump(450);
    openAnimationGraphEditor(graphId);
    openFlipbookEditor(flipId);
    openMaterial(id);
    pump();
    check(workspaceTabs_->count() == 5, "three documents");
    entry->click();
    if (!check(sceneSettingsPage_ && workspaceTabs_->count()==6 && workspaceTabs_->currentWidget()==sceneSettingsPage_ &&
        viewportWorkspace_->closeDocumentTab(sceneSettingsPage_) && !sceneSettingsPage_, "9T four documents")) return false;
    check(viewportWorkspace_->closeDocumentTab(animationGraphEditorTab_) && !animationGraphEditorTab_ &&
              flipbookEditorDialog_ && viewportWorkspace_->closeDocumentTab(materialTabs_.at(id)) &&
              materialTabs_.empty() && viewportWorkspace_->closeDocumentTab(flipbookEditorDialog_) &&
              !flipbookEditorDialog_ && workspaceTabs_->count() == 2,
          "document cleanup");
    auto sun = scene.createEntity("Studio light");
    auto parent = scene.createEntity("Light rig");
    scene.getComponent<TransformComponent>(parent).translation = {1, 2, 4};
    static_cast<void>(scene.setParent(sun, parent));
    scene.addComponent<Light>(sun, Light{});
    select(parent);
    inspectorDock_->hide();
    entry->click();
    pump();
    auto* settings = workspaceTabs_->currentWidget();
    if (!check(settings && settings == sceneSettingsPage_ && settings->objectName()=="SceneSettingsPage" &&
               inspectorDock_->isHidden() && !inspectorPanel_->findChild<QWidget*>("ScenePhysicsSettings"),
               "9T single selection without Inspector")) return false;
    auto* ambient = settings->findChild<QDoubleSpinBox*>("EnvironmentAmbientR");
    if (!check(ambient && ambient->isVisible() && ambient->maximum()==1000,"9T HDR range")) return false;
    const auto countBefore = scene.entities().size();
    auto *lightingSource = settings->findChild<QComboBox*>("EnvironmentEnabled");
    lightingSource->setCurrentIndex(lightingSource->findData(static_cast<int>(EnvironmentSource::Solid)));
    ambient->setValue(8);
    settings->findChild<QPushButton*>("SceneEnvironmentApply")->click();
    check(scene.environmentSettings().ambientColor.r == 8 && scene.environmentSettings().enabled &&
          scene.entities().size()==countBefore && s.selectedEntity()==parent && s.undo(), "9T ambient edit undo");
    check(viewportWorkspace_->closeDocumentTab(settings),"9T single close");
    inspectorDock_->show();
    inspectorDock_->raise();
    pump();
    auto reject = std::make_shared<std::string>();
    std::vector<Arc::Scene::Entity> extra;
    for (int i = 0; i < 8; ++i)
    {
        auto lamp = scene.createEntity("Budget light");
        extra.push_back(lamp);
        bool added = s.executeCommand(std::make_unique<SetLightingComponentCommand<Light>>(lamp, Light{}, reject));
        check(i == 7 ? (!added && reject->starts_with("LIGHTING_BUDGET_EXCEEDED")) : added, "light limit");
    }
    for (auto lamp : extra)
        static_cast<void>(scene.destroyEntity(lamp));
    auto sphere = scene.createEntity("Copper sphere");
    scene.addComponent<MeshRendererComponent>(
        sphere, MeshRendererComponent{Assets::builtinPrimitiveId(Assets::BuiltinPrimitive::Sphere), {id}});
    scene.getComponent<TransformComponent>(sphere).scale = glm::vec3(2.7F);
    auto cube = scene.createEntity("Ceramic");
    scene.addComponent<MeshRendererComponent>(
        cube, MeshRendererComponent{Assets::builtinPrimitiveId(Assets::BuiltinPrimitive::Cube), {}});
    scene.getComponent<TransformComponent>(cube).translation = {-2, 0, 1};
    auto sprite = scene.createEntity("Lit sprite");
    scene.getComponent<TransformComponent>(sprite).translation = {2, 0, -1};
    scene.addComponent<SpriteComponent>(sprite, SpriteComponent{});
    auto setLambert = [&](Arc::Scene::Entity target, QString key) {
        select(target);
        auto *expand = inspectorPanel_->findChild<QToolButton *>(key + "_Expand");
        if (!check(expand != nullptr, "renderer slot"))
            return false;
        expand->click();
        inspectorPanel_->findChild<QCheckBox *>(key + "_Override_mode")->click();
        inspectorPanel_->findChild<QComboBox *>(key + "_Value_mode")->setCurrentIndex(1);
        inspectorPanel_->findChild<QCheckBox *>(key + "_Override_baseColor")->click();
        for (int i = 0; i < 3; ++i)
            inspectorPanel_->findChild<QDoubleSpinBox *>(key + "_Value_baseColor" + QString("RGB").mid(i, 1))
                ->setValue(std::array{.09, .5, .85}[i]);
        inspectorPanel_->findChild<QPushButton *>(key + "_Apply")->click();
        pump();
        if (key.startsWith("Sprite"))
        {
            auto b = scene.getComponent<SpriteComponent>(target).material;
            return check(!b.materialAsset.isValid() && b.parameters.mask == (Bits::Mode | Bits::BaseColor) &&
                             b.parameters.values.mode == 1,
                         "sprite Lambert");
        }
        return check(scene.getComponent<MeshRendererComponent>(target).binding(0).parameters.values.mode == 1,
                     "primitive Lambert");
    };
    if (!setLambert(cube, "MeshMaterialSlot_0") || !setLambert(sprite, "SpriteMaterialSlot_0"))
        return false;
    if (auto *scroll = inspectorPanel_->findChild<QScrollArea *>())
        scroll->verticalScrollBar()->setValue(inspectorPanel_->findChild<QWidget *>("SpriteMaterialSlot_0_Editor")
                                                  ->mapTo(scroll->widget(), QPoint())
                                                  .y() -
                                              26);
    shot(inspectorDock_, "sprite.bmp");
    viewportWorkspace_->focusScene();
    viewport_->setSpatialEditing(true);
    select(sphere);
    static_cast<void>(viewport_->focusSelection());
    select(sun);
    auto *type = inspectorPanel_->findChild<QComboBox *>("LightingType");
    if (!check(type != nullptr, "light card"))
        return false;
    auto *range = inspectorPanel_->findChild<QDoubleSpinBox *>("LightingRange");
    auto *inner = inspectorPanel_->findChild<QDoubleSpinBox *>("LightingInnerAngle");
    auto *outer = inspectorPanel_->findChild<QDoubleSpinBox *>("LightingOuterAngle");
    auto *save = inspectorPanel_->findChild<QWidget *>("LightEditor")->findChild<QPushButton *>("MaterialApply");
    check(range->isHidden(), "directional");
    type->setCurrentIndex(1);
    check(!range->isHidden() && inner->isHidden(), "point");
    type->setCurrentIndex(2);
    inner->setValue(35);
    outer->setValue(35);
    save->click();
    check(scene.getComponent<Light>(sun).type == 0 && save->isEnabled(), "reject equal cones");
    outer->setValue(55);
    inspectorPanel_->findChild<QDoubleSpinBox *>("LightingIntensity")->setValue(36);
    save->click();
    pump();
    auto frame = Rendering::captureLighting(scene, error);
    check(frame && frame->count == 1 && frame->lights[0].position == glm::vec3(1, 2, 4) &&
              frame->lights[0].type == 2,
          "spot parent");
    if (auto *scroll = inspectorPanel_->findChild<QScrollArea *>())
        scroll->ensureWidgetVisible(outer);
    shot(inspectorDock_, "light.bmp");
    check(s.undo() && scene.getComponent<Light>(sun).type == 0 && s.redo(), "component undo redo");
    select(sphere);
    const QString sphereKey = "MeshMaterialSlot_0_";
    auto *card = inspectorPanel_->findChild<QWidget *>(sphereKey + "Editor");
    if (!check(
            card && !inspectorPanel_->findChild<QWidget *>("MaterialInstanceEditor") &&
                inspectorPanel_->findChild<QComboBox *>("InspectorComponentSearch")->findData("MaterialInstance") <
                    0,
            "inline only"))
        return false;
    card->findChild<QToolButton *>(sphereKey + "Expand")->click();
    auto *toggle = card->findChild<QCheckBox *>(sphereKey + "Override_metallic");
    auto *amount = card->findChild<QDoubleSpinBox *>(sphereKey + "Value_metallic");
    check(!amount->isEnabled() && amount->value() == .65, "inherit");
    toggle->click();
    amount->setValue(.32);
    card->findChild<QPushButton *>(sphereKey + "Apply")->click();
    pump();
    const auto value = scene.getComponent<MeshRendererComponent>(sphere).binding(0);
    check(value.materialAsset == id && value.parameters.mask == Bits::Metallic &&
              value.parameters.values.metallic == .32F && value.parameters.apply(external).roughness == .42F &&
              Assets::loadMaterial(file, error) == external,
          "override");
    resizeDocks({inspectorDock_}, {240}, Qt::Horizontal);
    pump();
    if (auto *scroll = inspectorPanel_->findChild<QScrollArea *>())
    {
        check(scroll->horizontalScrollBar()->maximum() == 0, "narrow");
        for (auto *channel : card->findChildren<QDoubleSpinBox *>())
        {
            if (!channel->isVisible())
                continue;
            check(channel->width() <= 112 && channel->parentWidget()->rect().contains(channel->geometry()),
                  "numeric field bounds");
        }
        const auto *rgba = card->findChild<QWidget *>(sphereKey + "Value_baseColor");
        check(rgba && rgba->mapTo(card, QPoint(0, rgba->height())).y() <= amount->mapTo(card, QPoint()).y(),
              "RGBA does not overlap metallic");
        QPointer<QWidget> stable = card;
        amount->setFocus();
        pump();
        const auto offset = scroll->verticalScrollBar()->value();
        const bool focused = amount->hasFocus();
        inspectorPanel_->refreshAssets();
        pump();
        check(stable && scroll->verticalScrollBar()->value() == offset &&
                  inspectorPanel_->findChild<QWidget *>(sphereKey + "Editor") == stable &&
                  (!focused || amount->hasFocus()),
              "refresh preserves widget scroll and focus");
        scroll->verticalScrollBar()->setValue(card->mapTo(scroll->widget(), QPoint()).y() - 30);
    }
    shot(inspectorDock_, "slot.bmp");
#include "MaterialBindingSmoke.inl"
    static_cast<void>(s.selectEntity(std::nullopt));
    check(syncLighting(), "residency");
    check(materialTextures_.size() == 5, "five textures resident");
    // Temporarily move only files created by this isolated smoke. Keep their sidecars intact.
    for (const auto &source : {file, projectContext_.assetsPath() / "Test1.bmp"})
    {
        const auto hidden = dir / source.filename();
        if (std::filesystem::exists(hidden))
            return false;
        std::error_code ec;
        std::filesystem::rename(source, hidden, ec);
        if (ec)
            return false;
        scanAssets();
        const bool blocked = !syncLighting();
        std::filesystem::rename(hidden, source, ec);
        if (ec)
            return false;
        scanAssets();
        check(blocked && waitReady(), "missing then restored");
    }
    renderContext_->setSpatialViewPreset(SpatialViewPreset::Front);
    pump();
    const auto before = captures.names();
    auto camera = renderContext_->viewportCameraSnapshot();
    camera.spatialAngles = {.36F, -.22F};
    camera.spatialDistance = 6.5F;
    camera.spatialOrthographic = false;
    camera.spatialViewPreset = SpatialViewPreset::Perspective;
    renderContext_->restoreViewportCameraSnapshot(camera);
    pump(400);
    const auto litFrame = captures.transition(viewport_->viewportId(),before);
    check(!captures.image(litFrame).isNull() && captures.alias("lit",litFrame), "GPU view");
    const auto target = [this] {
        const auto *r = assetRegistry_->find(std::filesystem::path("Scenes/skinned.arcscene"));
        return r ? r->id : Core::Uuid{};
    }();
    if (target.isValid())
    {
        const auto next = target;
        const auto code = "return { on_create=function() assert(Scene.environment.set_ambient_intensity(5)) end, update=function() assert(Scene.load('" + next.toString() + "')) end }";
        auto lua = writeAsset("Scripts/Switch.lua", code);
        pump(600);
        ScriptComponent script;
        script.scriptAsset = lua;
        scene.addComponent<ScriptComponent>(parent, script);
    }
    viewportWorkspace_->setSplitMode(ViewportWorkspace::SplitMode::SplitRight);
    pump();
    bool play = s.enterPlayMode();
    pump(550);
    check(play && s.runtimeScene() && syncLighting(), "split play");
    if (play && target.isValid())
    {
        entry->click();
        pump();
        check(s.runtimeSceneGeneration() > 0 && workspaceTabs_->currentWidget()==sceneSettingsPage_ && sceneSettingsPage_->findChild<QDoubleSpinBox*>("EnvironmentAmbientIntensity")->value()
            == s.runtimeScene()->environmentSettings().ambientIntensity, "9T split runtime scene switch");
        const auto runtimeEnvironment = s.runtimeScene()->environmentSettings();
        check(sceneSettingsPage_->findChild<QCheckBox *>("SceneSkyboxEnabled")->isChecked() == runtimeEnvironment.sky.enabled &&
              sceneSettingsPage_->findChild<QCheckBox *>("SceneShadowEnabled")->isChecked() == runtimeEnvironment.shadows.enabled,
              "9V split level outdoor settings");
        bool skin = false;
        for (auto e : s.runtimeScene()->query<MeshRendererComponent>())
        {
            auto mesh = s.runtimeScene()->getComponent<MeshRendererComponent>(e);
            if (mesh.skeletonOwner.isValid())
                skin = mesh.binding(0).materialAsset.isValid() && mesh.binding(0).materialAsset != id;
        }
        check(skin && scene.isAlive(sphere) && materialTextures_.size() == 5, "skinned level and edit union");
    }
    if (play)
        check(s.stopPlayMode() && syncLighting(), "stop");
    viewportWorkspace_->setSplitMode(ViewportWorkspace::SplitMode::Tabs);
    select(sphere);
    inspectorPanel_->findChild<QToolButton *>(sphereKey + "Expand")->click();
    QPointer<QDoubleSpinBox> stale = inspectorPanel_->findChild<QDoubleSpinBox *>(sphereKey + "Value_metallic");
    if (!check(stale, "draft before document switch"))
        return false;
    stale->setValue(.88);
    const auto generation = s.documentGeneration();
    check(s.newScene("Fresh document"), "new document");
    pump();
    check(!stale && generation != s.documentGeneration(), "document invalidates draft");
#include "SceneSettingsSmoke.inl"
    spdlog::info("Lighting UI smoke: passed={}", ok);
    return ok;
}
