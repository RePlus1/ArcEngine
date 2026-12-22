// Disposable copies of BE-006 only. Keep both native viewports visible while capturing.
if (qEnvironmentVariableIsSet("ARC_HD2D_SMOKE"))
{
    using namespace Arc::Scene;
    using Sprite = SpriteComponent;
    using Workspace = Arc::Editor::ViewportWorkspace;
    auto& s = *editorServices_;
    auto& ctx = *renderContext_;
    const auto root = projectContext_.root();
    const auto paths = projectContext_.assetsPath() / "Scenes";
    const Arc::Editor::SmokeScreenshots shots;
    if (!root.filename().string().starts_with("ui054-") || !std::filesystem::exists(root / ".ui054-fixture") ||
        !std::filesystem::exists(root / "HD.arcproj") || qEnvironmentVariableIsEmpty("ARC_SCREENSHOT_DIR"))
    {
        QApplication::exit(3);
        return;
    }
    nlohmann::json result;
    bool ok = true;
    auto check = [&](bool value, const std::string& name) {
        result["checks"].push_back({{"name", name}, {"ok", value}});
        if (!value) spdlog::error("UI054 failed: {}", name);
        ok &= value;
        return value;
    };
    auto wait = [](int ms = 90) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    };
    auto run = [&]() -> bool {
        for (auto* dock : findChildren<QDockWidget*>()) dock->hide();
        resize(1520, 730);
        viewportWorkspace_->setSplitMode(Workspace::SplitMode::SplitRight);
        for (auto* v : {viewport_,gameViewport_}) v->setFixedSize(680,432);
        viewport_->setSpatialEditing(true);
        ctx.setSpatialGridVisible(false);
        const bool filterTest=qEnvironmentVariableIsSet("ARC_HD2D_FILTER");
        if (!filterTest) ctx.setEntityIconsVisible(false);
        else if (auto* batch=findChild<QAction*>("showCameraLightIconsAction"); batch && batch->isChecked()) batch->trigger();
        wait(450);
        const auto hero = Arc::Core::Uuid::parse("93845f48-670c-a5e6-52a1-89a7a88a74ea").value();
        const auto ready = [&] {
            auto* record = assetRegistry_->find(hero);
            return record && record->status == Arc::Assets::AssetImportStatus::Ready;
        };
        for (int i = 0; !ready() && i < 100; ++i) { processCompletedAssetImports(); wait(80); }
        if (!check(ready(), "atlas imported")) return false;
        Entity actor{}, camera{};
        auto open = [&](const std::string& name) {
            if (!check(s.openScene(paths / (name + ".arcscene")), "open " + name)) return false;
            actor = {}; camera = {};
            for (auto e : s.editScene().query<Sprite>()) actor = e;
            for (auto e : s.editScene().query<CameraComponent>()) camera = e;
            static_cast<void>(s.selectEntity(std::nullopt));
            refreshSceneTextures();
            for (int n = 0; n < 80 && !ctx.hasAssetTexture(hero); ++n) wait(60);
            wait(120);
            return check(s.editScene().isAlive(actor) && s.editScene().isAlive(camera) &&
                         s.editScene().getComponent<Sprite>(actor).textureAsset == hero && ready() &&
                         syncLighting() && ctx.hasAssetTexture(hero),
                         name + " scene and texture");
        };
        auto sprite = [&]() -> Sprite& { return s.editScene().getComponent<Sprite>(actor); };
        auto active = [&]() -> Arc::Scene::Scene& { return s.runtimeScene() ? *s.runtimeScene() : s.editScene(); };
        auto shot = [&](QWidget* target, const QString& name) {
            check(shots.save(name,target->grab().toImage()), name.toStdString());
        };
        auto pose = ctx.viewportCameraSnapshot();
        auto observer = [&](bool side, bool ortho) {
            pose.spatialEditing = true;
            pose.spatialPivot = {0, 1, 0};
            pose.spatialDistance = side ? 6.f : std::sqrt(45.f);
            pose.spatialAngles = side ? glm::vec2(.785398163f, -std::asin(1.f / 3.f))
                                      : glm::vec2(0, -std::atan(.5f));
            pose.spatialOrthographic = ortho;
            pose.spatialViewPreset = ortho ? SpatialViewPreset::OrthoFree : SpatialViewPreset::Perspective;
            ctx.restoreViewportCameraSnapshot(pose);
        };
        auto gamePose = [&](bool side) {
            auto& t = s.editScene().getComponent<TransformComponent>(camera);
            t.translation = side ? glm::vec3(4,3,4) : glm::vec3(0,4,6);
            t.rotation = glm::quatLookAtRH(glm::normalize(glm::vec3(0,1,0) - t.translation), glm::vec3(0,1,0));
            s.editScene().getComponent<CameraComponent>(camera).projectionMode = side ? 1 : 0;
        };
        // Stable GPU readback. Select an empty entity behind the camera only after settling.
        // The renderer captures the first non-transition frame for each of the three tools.
        if (qEnvironmentVariableIsSet("ARC_HD2D_HOLD"))
        {
            const int mode = qEnvironmentVariableIntValue("ARC_HD2D_HOLD");
            if (!check(mode>=0 && mode<=3 &&
                       (qEnvironmentVariableIsSet("ARC_SCREENSHOT_GIZMOS") ||
                        qEnvironmentVariable("ARC_SCREENSHOT_EVENTS").split(',').contains("gizmo")),
                       "stable setup") || !open("fixed")) return false;
            observer(true,false);
            sprite().billboard=mode!=0;
            sprite().billboardLock=mode ? mode-1 : 0;
            sprite().billboardAxis={.4f,1,0};
            auto env=s.editScene().environmentSettings();
            env.shadows.enabled=!qEnvironmentVariableIsSet("ARC_HD2D_NO_SHADOW");
            if (!check(s.editScene().setEnvironmentSettings(env),"steady environment")) return false;
            const auto marker=s.editScene().createEntity("Capture trigger");
            s.editScene().getComponent<TransformComponent>(marker).translation={40,21,40};
            const auto original=ctx.spatialCameraWorld();
            QImage frames[3];
            for (int tool=0;tool<3;++tool)
            {
                gamePose(tool!=1);
                wait(1200);
                const auto eye=glm::vec3(active().worldTransform(camera)[3]);
                result["stable"].push_back({{"mode",mode},{"shadows",env.shadows.enabled},
                    {"sceneB",original==ctx.spatialCameraWorld()},{"gameEye",{eye.x,eye.y,eye.z}}});
                if (!check(original==ctx.spatialCameraWorld() && ctx.hasAssetTexture(hero) &&
                    viewportWorkspace_->isSplit() && viewport_->isVisible() && gameViewport_->isVisible(),
                    "stable split")) return false;
                ctx.setGizmoAxis(-1,false,tool);
                static_cast<void>(s.selectEntity(marker));
                const auto file=QString("view-%1-gizmo-%2").arg(viewport_->viewportId()).arg(tool);
                for (int n=0;n<30 && frames[tool].isNull();++n)
                {
                    wait(70);
                    frames[tool]=shots.image(file);
                }
                static_cast<void>(s.selectEntity(std::nullopt));
                if (!check(frames[tool].size()==viewport_->pixelSize(),"stable capture "+std::to_string(tool)))
                    return false;
            }
            check(frames[0]==frames[2],"B restored");
            return check(frames[0]==frames[1],"Scene isolation under Game B-A-B");
        }
        auto capture = [&](const std::string& tag) {
            check(ready() && syncLighting() && ctx.hasAssetTexture(hero), tag + " resident");
            const auto view = ctx.viewportCameraSnapshot();
            const int lens = active().getComponent<CameraComponent>(camera).projectionMode;
            const auto original = active().worldTransform(actor);
            const auto& sp = active().getComponent<Sprite>(actor);
            const auto eye = glm::vec3(active().worldTransform(camera)[3]);
            const auto sceneEye = glm::vec3(ctx.spatialCameraWorld()[3]);
            auto& entry = result["pairs"][tag];
            entry = {{"scene", {sceneEye.x,sceneEye.y,sceneEye.z,view.spatialOrthographic}},
                     {"game", {eye.x,eye.y,eye.z,lens}}, {"actor", {original[3].x,original[3].y,original[3].z}},
                     {"uv", {sp.uvRect.x,sp.uvRect.y,sp.uvRect.z,sp.uvRect.w}},
                     {"mode", sp.billboard ? sp.billboardLock + 1 : 0},
                     {"cast", sp.castShadows}, {"receive", sp.receiveShadows}};
            // Use the existing projection transition hook, restoring the requested pose for both images.
            auto warm = view;
            warm.spatialEditing = true;
            warm.spatialOrthographic = view.spatialEditing && !view.spatialOrthographic;
            warm.spatialViewPreset = warm.spatialOrthographic ? SpatialViewPreset::OrthoFree : SpatialViewPreset::Perspective;
            ctx.restoreViewportCameraSnapshot(warm);
            active().getComponent<CameraComponent>(camera).projectionMode = 1 - lens;
            wait(190);
            const auto old = shots.names();
            ctx.restoreViewportCameraSnapshot(view);
            active().getComponent<CameraComponent>(camera).projectionMode = lens;
            wait(230);
            for (auto* viewport : {viewport_,gameViewport_})
            {
                const auto role = viewport == viewport_ ? "Scene" : "Game";
                QString file;
                QImage image;
                for (int n = 0; n < 15 && image.isNull(); ++n)
                {
                    file = shots.transition(viewport->viewportId(),old);
                    image = shots.image(file);
                    if (!image.isNull())
                        entry[role] = {file.toStdString(),image.width(),image.height(),viewport->scaleFactor()};
                    if (image.isNull()) wait(60);
                }
                check(!image.isNull() && image.size() == viewport->pixelSize() &&
                      shots.alias(QString::fromStdString(tag + "-" + role),file), tag + role);
            }
            check(active().worldTransform(actor) == original, tag + " pose unchanged");
        };
        observer(false, true);
        if (!open("fixed")) return false;
        wait(400);
        if (filterTest && qEnvironmentVariableIsSet("ARC_HD2D_FLAT"))
        {
            auto* border=findChild<QAction*>("SceneHelperSpriteBorder");
            auto* gizmo=findChild<QAction*>("SceneHelperTransformGizmo");
            if (!check(border && gizmo,"flat controls")) return false;
            viewport_->setSpatialEditing(false);
            pose.spatialEditing=false;
            pose.sceneCameraCenter={0,1};
            pose.sceneCameraHeight=6;
            ctx.restoreViewportCameraSnapshot(pose);
            wait();
            capture("flat");
            auto hit=[&](int dx,int dy,bool expected){
                (void)s.selectEntity(std::nullopt);
                wait();
                const QPoint p(viewport_->width()/2+dx,viewport_->height()/2+dy);
                for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                    QMouseEvent event(type,p,viewport_->mapToGlobal(p),Qt::LeftButton,
                                      type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                    QApplication::sendEvent(viewport_,&event);
                }
                check((s.selectedEntity()==actor)==expected,"flat body "+std::to_string(dx));
            };
            hit(80,0,false);hit(0,50,true);hit(67,0,true);
            capture("flatSelected");
            gizmo->trigger();capture("flatBorder");
            border->trigger();capture("flatNone");
            hit(67,0,true);
            gizmo->trigger();capture("flatGizmo");
            return ok;
        }
        if (!filterTest)
        {
        capture("A");
        sprite().uvRect = {.5f,0,1,1};
        capture("B");
        sprite().uvRect = {0,0,.5f,1};
        capture("A2");
        // Keep the historical check labels. Screenshot::file normalizes the extension.
        for (const auto role : {"-Scene.bmp", "-Game.bmp"})
        {
            auto image = [&](QString name) { return shots.image(name + role); };
            check(image("A") == image("A2") && image("A") != image("B"), std::string("A/B/A ") + role);
        }
        if (!ok) return false;
        for (const auto* name : {"frame2","off","flip","negative","rotated","legacy"})
        {
            if (!open(name)) return false;
            capture(name);
        }
        for (const auto* name : {"legacy","legacyFacing","legacyUnlit","legacyFacingUnlit"})
        {
            if (!std::filesystem::exists(paths / (std::string(name)+".arcscene")) &&
                std::string_view(name).ends_with("Unlit")) continue;
            if (!open(name)) return false;
            const bool facing = std::string_view(name).starts_with("legacyFacing");
            check(sprite().material.parameters.values.mode == (std::string_view(name).ends_with("Unlit") ? 0 : 1),
                  "legacy material");
            check(!sprite().castShadows && sprite().receiveShadows && sprite().billboard == facing &&
                  !sprite().billboardLock && sprite().billboardAxis == glm::vec3(0,1,0), "v26 defaults");
            const auto saved = paths / (std::string(name) + "27.arcscene");
            const auto old = SceneSerializer::serialize(s.editScene());
            capture(std::string(name) + "Before");
            check(s.saveSceneAs(saved) && s.openScene(saved) && old == SceneSerializer::serialize(s.editScene()),
                  "v26 preserved");
            capture(std::string(name) + "After");
        }
        if (!open("receive")) return false;
        for (int c : {0,1}) for (int r : {0,1})
        {
            sprite().castShadows = c != 0;
            sprite().receiveShadows = r != 0;
            capture("flags" + std::to_string(c) + std::to_string(r));
        }
        sprite().material.parameters.values.mode = 0;
        capture("unlitOn");
        sprite().receiveShadows = false;
        capture("unlitOff");
        auto env = s.editScene().environmentSettings();
        env.shadows.enabled = false;
        check(s.editScene().setEnvironmentSettings(env), "global shadows disabled");
        sprite().material.parameters.values.mode = 1;
        sprite().receiveShadows = true;
        capture("globalOff");
        if (!open("fixed")) return false;
        sprite().textureAsset = {};
        auto binding = sprite().material;
        binding.parameters.values.baseTexture = hero;
        binding.parameters.mask |= MaterialOverrides::BaseTexture;
        check(s.executeCommand(std::make_unique<Arc::Editor::SetMaterialBindingCommand>(
                  actor,Arc::Editor::MaterialTarget::Sprite,0,binding)) && syncLighting() &&
              (sprite().material.parameters.mask & MaterialOverrides::BaseTexture) &&
              sprite().material.parameters.values.baseTexture == hero,"base texture command");
        capture("override");
        sprite().material.parameters.mask &= ~MaterialOverrides::AlphaCutoff;
        sprite().tint.a = .6f;
        sprite().alphaCutoff = .25f;
        capture("cutLow");
        sprite().alphaCutoff = .8f;
        capture("cutHigh");
        }
        if (!open("fixed")) return false;
        auto pick = [&](const std::string& name, float u, float v, bool expected) {
            static_cast<void>(s.selectEntity(std::nullopt));
            wait();
            auto size = viewport_->pixelSize();
            const ViewportMetrics m{float(size.width()),float(size.height()),float(viewport_->scaleFactor())};
            const auto lens = cameraMatrices(ctx.spatialCamera(),ctx.spatialCameraWorld(),m,false);
            const auto model = spriteModel(sprite(),s.editScene().worldTransform(actor),lens.view);
            auto pt = worldToScreen(lens,m,glm::vec3(model * glm::vec4(u,v,0,1)));
            if (!check(bool(pt),name + " projected")) return;
            QPointF p(pt->x,pt->y);
            for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease})
            {
                QMouseEvent event(type,p,viewport_->mapToGlobal(p),Qt::LeftButton,
                                  type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(viewport_,&event);
            }
            wait();
            const bool hit = s.selectedEntity() == actor;
            result["picks"][name] = {u,v,p.x(),p.y(),hit};
            check(hit == expected,name);
        };
        for (int i = 0; i < 4; ++i)
        {
            sprite().billboard = i != 0;
            sprite().billboardLock = i ? i-1 : 0;
            sprite().billboardAxis = {.4f,1,0};
            gamePose(true);
            for (auto side : {false,true})
            {
                const auto tag = std::string(side ? "ba" : "ab") + std::to_string(i);
                observer(side,!side);
                if (side) { capture("bb"+std::to_string(i)); gamePose(false); }
                capture(tag);
                pick(tag+"outside",.57f,0,false);
                pick(tag+"gap",0,-.35f,true);
                pick(tag+"inside",.45f,0,true);
                capture(tag+"Selected");
                if (filterTest)
                {
                    auto* outline=findChild<QAction*>("SceneHelperSpriteBorder");
                    auto* gizmo=findChild<QAction*>("SceneHelperTransformGizmo");
                    if (!check(outline && gizmo && outline->isChecked() && gizmo->isChecked(),"helpers on")) return false;
                    outline->trigger();
                    capture(tag+"Gizmo");
                    gizmo->trigger();
                    capture(tag+"None");
                    pick(tag+"body",.45f,0,true);
                    outline->trigger();
                    capture(tag+"Border");
                    gizmo->trigger();
                    auto* tree=findChild<QTreeWidget*>("HierarchyTree");
                    auto lockActor=[&](bool locked){
                        (void)s.selectEntity(actor);
                        wait();
                        if(!tree) return false;
                        tree->expandAll();
                        for(QTreeWidgetItemIterator it(tree);*it;++it)
                        {
                            if((*it)->data(0,Qt::UserRole).toString().toStdString()!=actor.id.toString()) continue;
                            tree->scrollToItem(*it);
                            QTimer::singleShot(60,tree,[locked]{
                                auto* popup=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                                if(!popup) return;
                                auto* sub=popup->findChild<QMenu*>("SceneViewportSelf");
                                if(sub && sub->isEnabled() && sub->actions().size()>4)
                                    sub->actions()[locked?4:3]->trigger();
                                popup->close();
                            });
                            tree->customContextMenuRequested(tree->visualItemRect(*it).center());
                            return ctx.sceneFilter()->pickable(actor.id)!=locked;
                        }
                        return false;
                    };
                    if(check(lockActor(true),tag+" lock")){
                        pick(tag+"locked",.45f,0,false);
                        if(!check(lockActor(false),tag+" unlock")) return false;
                        pick(tag+"restored",.45f,0,true);
                    }
                }
                static_cast<void>(s.selectEntity(std::nullopt));
                wait();
            }
        }
        if (filterTest)
        {
            observer(true,false);
            sprite().billboard=false;
            (void)s.selectEntity(actor);
            for (int step=0;step<3;++step)
            {
                pose.spatialDistance=step==0 ? 1.f : step==1 ? .25f : 1.f;
                ctx.restoreViewportCameraSnapshot(pose);
                capture("clip"+std::to_string(step));
            }
            return ok;
        }
        observer(false,true);
        for (float x : {0.f,.000001f})
        {
            sprite().billboardAxis = {x,3,6};
            const auto model = spriteModel(sprite(),s.editScene().worldTransform(actor),glm::inverse(ctx.spatialCameraWorld()));
            check(std::abs(glm::length(glm::vec3(model[0]))-2.f)<.001f,"pole finite width");
            capture(x ? "nearPole" : "pole");
        }
        if (!open("oblique")) return false;
        const auto walk = s.editScene().getComponent<AnimatorComponent>(actor);
        for (std::string sample : {"fixed","oblique","side","sideOrtho"})
        {
            if (!open(sample)) return false;
            if (sample == "fixed") s.editScene().addComponent<AnimatorComponent>(actor,walk);
            if (!check(s.enterPlayMode() && s.pausePlayMode(),sample + " play")) return false;
            wait(200);
            for (int step = 1; step <= 80; ++step)
            {
                if (!check(s.stepPlayMode(),sample + " step "+std::to_string(step))) return false;
                if (step == 1 || step == 16 || step == 28 || step == 52 || step == 80)
                    capture(sample+std::to_string(step));
            }
            check(s.stopPlayMode(),sample + " stop");
        }
        if (!open("fixed")) return false;
        const auto parent = s.editScene().createEntity("Rotated mirror");
        s.editScene().getComponent<TransformComponent>(parent).rotation = glm::angleAxis(.4f,glm::vec3(0,1,0));
        s.editScene().getComponent<TransformComponent>(parent).scale = {-1.1f,.9f,1.2f};
        if (!check(s.editScene().setParent(actor,parent),"attach")) return false;
        const auto childLocal = s.editScene().getComponent<TransformComponent>(actor);
        const auto parentLocal = s.editScene().getComponent<TransformComponent>(parent);
        const auto world = s.editScene().worldTransform(actor);
        auto stable = [&]() {
            auto same = [&](Entity e,const TransformComponent& original) {
                if (!s.editScene().isAlive(e)) return false;
                auto t = s.editScene().getComponent<TransformComponent>(e);
                return t.translation == original.translation && t.rotation == original.rotation &&
                       t.scale == original.scale && t.parent == original.parent;
            };
            return same(actor,childLocal) && same(parent,parentLocal) && world == s.editScene().worldTransform(actor);
        };
        capture("parentA");
        observer(true,false);
        capture("parentB");
        check(stable(),"parent unchanged on orbit");
        viewportWorkspace_->setSplitMode(Workspace::SplitMode::Tabs);
        inspectorDock_->show();
        inspectorDock_->raise();
        resizeDocks({inspectorDock_},{305},Qt::Horizontal);
        auto other = s.editScene().createEntity("New sprite");
        if (!check(s.executeCommand(std::make_unique<Arc::Editor::AddComponentCommand>(other,"Sprite")),
                   "new sprite")) return false;
        auto second = [&]() -> Sprite& { return s.editScene().getComponent<Sprite>(other); };
        check(!second().castShadows && second().receiveShadows && !second().billboard &&
              second().billboardAxis == glm::vec3(0,1,0),"new defaults");
        static_cast<void>(s.selectEntity(actor));
        wait(300);
        auto combo = [&] { return inspectorPanel_->findChild<QComboBox*>("Sprite_billboard"); };
        auto cast = [&] { return inspectorPanel_->findChild<QCheckBox*>("Sprite_castShadows"); };
        auto receive = [&] { return inspectorPanel_->findChild<QCheckBox*>("Sprite_receiveShadows"); };
        auto axis = [&] { return inspectorPanel_->findChild<QWidget*>("Sprite_billboardAxis"); };
        auto panel = [&](QString name) {
            if (auto* scroll = inspectorPanel_->findChild<QScrollArea*>(); scroll && combo())
                scroll->verticalScrollBar()->setValue(combo()->mapTo(scroll->widget(),QPoint()).y()-180);
            wait();
            shot(inspectorDock_,name);
        };
        auto count = [&] { return s.commandHistory().undoCount(); };
        auto choose = [&](int i) {
            if (check(combo() && combo()->isEnabled(),"facing enabled")) combo()->setCurrentIndex(i);
            wait(160);
        };
        auto edit = [&](QString key,double value) {
            auto* spin = inspectorPanel_->findChild<QDoubleSpinBox*>("Sprite_billboardAxis"+key);
            if (!check(spin && spin->isVisible() && spin->isEnabled(),"axis editable")) return;
            spin->setValue(value);
            QMetaObject::invokeMethod(spin,"editingFinished",Qt::DirectConnection);
            wait(140);
        };
        panel("single");
        if (!check(combo() && cast() && receive() && axis() && combo()->currentIndex()==0 &&
                   axis()->isHidden() && cast()->isChecked() && receive()->isChecked(),"single controls")) return false;
        auto baseline = SceneSerializer::serialize(s.editScene());
        auto before = count();
        choose(3);
        check(count()==before+1 && sprite().billboard && sprite().billboardLock==2 && s.undo() &&
              baseline==SceneSerializer::serialize(s.editScene()) && s.redo(),"coupled undo redo");
        wait(200);
        before=count();
        edit("Y",.00009);
        auto* warning = inspectorPanel_->findChild<QLabel*>("SpriteProjectionWarning");
        check(count()==before && sprite().billboardAxis.y==1 && warning && warning->isVisible(),"invalid axis");
        panel("invalid");
        edit("Y",.0001);
        check(sprite().billboardAxis.y==.0001f,"minimum");
        edit("Y",1);
        edit("X",.4);
        panel("customAxis");
        choose(0);
        check(!sprite().billboard && sprite().billboardLock==2 && axis() && axis()->isHidden(),"hidden preserves lock");
        choose(1);
        check(sprite().billboard && !sprite().billboardLock,"face camera");
        choose(2);
        check(sprite().billboardLock==1 && sprite().billboardAxis.x==.4f,"Y preserves axis");
        if (!receive()) return false;
        receive()->click();
        wait();
        check(!sprite().receiveShadows && sprite().castShadows && stable(),"independent receive");
        static_cast<void>(s.selectEntities({actor,other}));
        wait(240);
        panel("mixed");
        if (!check(combo() && combo()->currentIndex()==-1 && axis() && axis()->isHidden() &&
                   cast() && cast()->checkState()==Qt::PartiallyChecked && receive() &&
                   receive()->checkState()==Qt::PartiallyChecked,"mixed controls")) return false;
        baseline = SceneSerializer::serialize(s.editScene());
        before = count();
        cast()->click();
        wait(160);
        check(sprite().castShadows && second().castShadows && count()==before+1 && s.undo() &&
              SceneSerializer::serialize(s.editScene())==baseline && s.redo(),"mixed toggle undo redo");
        wait(180);
        choose(3);
        panel("mixedAxes");
        before=count();
        edit("Y",0);
        check(count()==before && sprite().billboardAxis.y==1 && second().billboardAxis.y==1,"atomic reject");
        edit("Z",.75);
        check(sprite().billboardAxis==glm::vec3(.4f,1,.75f) && second().billboardAxis==glm::vec3(0,1,.75f)
              && !sprite().receiveShadows && second().receiveShadows && stable(),"mixed axis isolation");
        baseline = SceneSerializer::serialize(s.editScene());
        const auto saved = paths / "edited.arcscene";
        if (!check(s.saveSceneAs(saved) && s.openScene(saved) && stable() &&
                   baseline==SceneSerializer::serialize(s.editScene()),"round trip")) return false;
        static_cast<void>(s.selectEntity(actor));
        wait(180);
        panel("reopened");
        if (!check(s.enterPlayMode() && s.pausePlayMode(),"panel play")) return false;
        wait(240);
        panel("play");
        check(!cast() || !cast()->isEnabled(),"play locked");
        if (cast()) cast()->click();
        check(s.stopPlayMode() && stable() && baseline==SceneSerializer::serialize(s.editScene()),"stop unchanged");
        return ok;
    };
    const bool passed = run() && ok;
    result["passed"] = passed;
    std::ofstream output(report);
    output << result.dump(2);
    output.close();
    QApplication::exit(passed && output ? 0 : 3);
    return;
}
