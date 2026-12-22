// Opt-in native acceptance in an isolated project; no user project is saved.
#include <QDir>
#include <QImage>
#include <QThread>
#include "AtlasMergeSmoke.h"
#include "SmokeScreenshots.h"
#include <QTreeWidget>
#include <QMenu>
#include <QLineEdit>
#include <QToolButton>
#include <fstream>

void MainWindow::startSceneGridSmokeTest(const std::filesystem::path& report)
{
#include "SpriteProjectionSmoke.inl"
#include "SceneDisplaySmoke.inl"
    if (qEnvironmentVariableIsSet("ARC_ATLAS_MERGE_SMOKE"))
    {
        const bool ok = Arc::Editor::runAtlasMergeSmoke(
            *editorServices_, projectContext_, *assetRegistry_, report, [this](bool paused) {
                if (!paused) scheduleAssetRescan();
                setAssetScanPaused(paused);
            });
        QCoreApplication::exit(ok ? 0 : 3);
        return;
    }
#include "EntityIconSmoke.inl"
    auto* spatial=findChild<QAction*>("SpatialEditingAction");
    auto* grid=findChild<QAction*>("SceneGridToggle");
    const bool initial2D=spatial && !spatial->isChecked() && !renderContext_->spatialEditing();
    const bool defaultGrid=grid && grid->isChecked() && !grid->isEnabled();
    const auto cameraCenter=renderContext_->sceneCameraCenter();
    const auto cameraHeight=renderContext_->sceneCameraHeight();
    const auto original=Arc::Scene::SceneSerializer::serialize(editorServices_->editScene());
    const auto originalUndo=editorServices_->commandHistory().undoCount();
    const auto settle=[](int ms) {QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec(QEventLoop::ExcludeUserInputEvents);};
    const Arc::Editor::SmokeScreenshots captures;
    const auto capture=[&](bool enabled,const QString& name) {
        if(!spatial || !grid || qEnvironmentVariableIsEmpty("ARC_SCREENSHOT_DIR"))return QImage{};
        spatial->setChecked(false);settle(100);
        grid->setChecked(enabled);
        const auto before=captures.names();
        spatial->setChecked(true);viewportWorkspace_->focusScene();
        QElapsedTimer deadline;deadline.start();
        while(deadline.elapsed()<3000) {
            settle(40);
            const auto source=captures.transition(viewport_->viewportId(),before);
            const auto image=captures.image(source);
            if(!image.isNull()) return captures.alias(name,source) ? image : QImage{};
        }
        return QImage{};
    };
    const auto on=capture(true,"grid-on"),off=capture(false,"grid-off");
    std::size_t changed=0,red=0,blue=0;
    const auto differs=[](QColor a,QColor b) {return std::max({std::abs(a.red()-b.red()),std::abs(a.green()-b.green()),std::abs(a.blue()-b.blue())})>8;};
    if(!on.isNull() && on.size()==off.size())for(int y=0;y<on.height();++y)for(int x=0;x<on.width();++x) {
        const auto c=on.pixelColor(x,y);if(!differs(c,off.pixelColor(x,y)))continue;
        ++changed;
        red+=c.red()>c.green()*1.4 && c.red()>c.blue()*1.4;
        blue+=c.blue()>c.red()*1.4 && c.blue()>c.green()*1.2;
    }
    const bool visible=changed>static_cast<std::size_t>(on.width()*on.height())/500 && red>0 && blue>0;
    const bool sceneUnchanged=original==Arc::Scene::SceneSerializer::serialize(editorServices_->editScene())
        && originalUndo==editorServices_->commandHistory().undoCount();

    // A vertical opaque Sprite covers a known point of the blue ground axis.
    auto& scene=editorServices_->editScene();
    const auto blocker=scene.createEntity("Grid occlusion acceptance fixture");
    scene.getComponent<Arc::Scene::TransformComponent>(blocker).translation={0,1,0};
    auto& sprite=scene.addComponent<Arc::Scene::SpriteComponent>(blocker);
    sprite.size={3,2};sprite.tint={.65F,.45F,.2F,1};sprite.depthMode=1;sprite.alphaMode=0;
    static_cast<void>(editorServices_->selectEntity(std::nullopt));
    const auto fixture=Arc::Scene::SceneSerializer::serialize(scene);
    const auto blockedOn=capture(true,"grid-occluded-on"),blockedOff=capture(false,"grid-occluded-off");
    const Arc::Scene::ViewportMetrics metrics{float(on.width()),float(on.height()),1};
    const auto matrices=Arc::Scene::cameraMatrices(renderContext_->spatialCamera(),renderContext_->spatialCameraWorld(),metrics,false);
    const auto point=Arc::Scene::worldToScreen(matrices,metrics,{0,0,-1});
    const auto checkOcclusion=[&](const QImage& foregroundOn,const QImage& foregroundOff) {
        if(!point || on.isNull() || off.size()!=on.size() || foregroundOn.size()!=on.size() || foregroundOff.size()!=on.size())return false;
        int candidates=0,leaks=0;
        for(int dy=-2;dy<=2;++dy)for(int dx=-2;dx<=2;++dx) {
            const int x=qRound(point->x)+dx,y=qRound(point->y)+dy;
            if(x<0 || y<0 || x>=on.width() || y>=on.height())continue;
            if(differs(on.pixelColor(x,y),off.pixelColor(x,y))) {
                ++candidates;
                leaks+=differs(foregroundOn.pixelColor(x,y),foregroundOff.pixelColor(x,y));
            }
        }
        return candidates>0 && leaks==0;
    };
    const bool occluded=checkOcclusion(blockedOn,blockedOff);
    const bool fixtureUnchanged=fixture==Arc::Scene::SceneSerializer::serialize(scene);

    // Exercise the model draw-list path as well as the original Sprite batch path.
    Arc::Assets::ModelAsset model;model.id=Arc::Core::Uuid::generate();
    Arc::Assets::ModelMaterial material;material.id=Arc::Core::Uuid::generate();
    material.doubleSided=true;material.baseColor={.2F,.65F,.4F,1};model.materials.push_back(material);
    Arc::Assets::ModelMesh mesh;mesh.id=Arc::Core::Uuid::generate();
    mesh.bounds={{-1.5F,-1,0},{1.5F,1,0}};
    for(const auto p:{glm::vec3{-1.5F,-1,0},glm::vec3{1.5F,-1,0},glm::vec3{1.5F,1,0},glm::vec3{-1.5F,1,0}})
        mesh.vertices.push_back({p,{0,0,1},{0,0}});
    mesh.indices={0,1,2,0,2,3};mesh.submeshes.push_back({0,6,0,mesh.bounds});
    model.meshes.push_back(mesh);Arc::Assets::ModelNode node;node.name="Occluder";node.mesh=0;model.nodes.push_back(node);
    const bool modelReady=renderContext_->setAssetModel(model);
    scene.removeComponent<Arc::Scene::SpriteComponent>(blocker);
    scene.addComponent<Arc::Scene::MeshRendererComponent>(blocker).meshAsset=mesh.id;
    const auto modelFixture=Arc::Scene::SceneSerializer::serialize(scene);
    const auto modelOn=capture(true,"grid-model-on"),modelOff=capture(false,"grid-model-off");
    const bool meshOccluded=modelReady && checkOcclusion(modelOn,modelOff);
    const bool modelUnchanged=modelFixture==Arc::Scene::SceneSerializer::serialize(scene);
    if(grid)grid->setChecked(true);
    if(spatial)spatial->setChecked(false);
    const bool returned2D=!renderContext_->spatialEditing() && renderContext_->sceneCameraCenter()==cameraCenter
        && renderContext_->sceneCameraHeight()==cameraHeight && grid && !grid->isEnabled();
    const bool passed=initial2D && defaultGrid && visible && sceneUnchanged && fixtureUnchanged && occluded && meshOccluded && modelUnchanged && returned2D;
    const nlohmann::json result{{"passed",passed},{"initial2D",initial2D},{"defaultGrid",defaultGrid},
        {"gridPixelChanges",changed},{"redAxisPixels",red},{"blueAxisPixels",blue},{"visible",visible},
        {"opaqueOcclusion",occluded},{"meshOcclusion",meshOccluded},{"modelUnchanged",modelUnchanged},
        {"sceneUnchanged",sceneUnchanged},{"fixtureUnchanged",fixtureUnchanged},{"returned2D",returned2D}};
    const bool written=Arc::Core::writeTextFileAtomic(report,result.dump(2));
    QApplication::exit(passed && written?0:3);
}
