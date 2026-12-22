// Only disposable, complete copies of the BE-026 fixture.
if (qEnvironmentVariableIsSet("ARC_VIEWPORT_FILTER_SMOKE"))
{
    using namespace Arc::Scene;
    using H = ViewportHelper;
    const auto root = projectContext_.root();
    const Arc::Editor::SmokeScreenshots shots;
    if (!root.filename().string().starts_with("ui051-") || !std::filesystem::exists(root/".ui051-fixture")
        || qEnvironmentVariableIsEmpty("ARC_SCREENSHOT_DIR"))
    {
        QApplication::exit(3);
        return;
    }
    auto& s=*editorServices_;
    auto& ctx=*renderContext_;
    auto* tree=findChild<QTreeWidget*>("HierarchyTree");
    auto* menu=findChild<QMenu*>("SceneHelpersMenu");
    auto* legacy=findChild<QAction*>("showCameraLightIconsAction");
    const auto mode=qEnvironmentVariable("ARC_VIEWPORT_FILTER_SMOKE");
    bool ok=true;
    nlohmann::json data;
    auto check=[&](bool pass,std::string name){
        ok &= pass;
        data["checks"].push_back({{"name",name},{"ok",pass}});
        if (!pass) spdlog::error("UI051 failed {}",name);
        return pass;
    };
    auto wait=[](int ms=80){
        QEventLoop loop;
        QTimer::singleShot(ms,&loop,&QEventLoop::quit);
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    };
    auto run=[&](){
        if (!check(tree && menu && legacy,"controls")) return;
        for (auto* dock:findChildren<QDockWidget*>()) if (!dock->isAncestorOf(tree)) dock->hide();
        resize(1570,800);
        tree->setMinimumWidth(270);
        viewportWorkspace_->setSplitMode(Arc::Editor::ViewportWorkspace::SplitMode::SplitRight);
        for(auto* v:{viewport_,gameViewport_}) v->setFixedSize(540,400);
        viewport_->setSpatialEditing(true);
        ctx.setSpatialGridVisible(false);
        auto pose=ctx.viewportCameraSnapshot();
        pose.spatialEditing=true;
        pose.spatialPivot={0,0,0};
        pose.spatialAngles={0,0};
        pose.spatialDistance=8;
        pose.spatialOrthographic=false;
        pose.spatialViewPreset=SpatialViewPreset::Perspective;
        pose.sceneCameraCenter={0,0};
        pose.sceneCameraHeight=10;
        ctx.restoreViewportCameraSnapshot(pose);
        wait(450);
        auto open=[&](std::string name){
            if (!check(s.openScene(projectContext_.assetsPath()/"Scenes"/(name+".arcscene")),name)) return false;
            (void)s.selectEntity(std::nullopt);
            wait(300);
            tree->expandAll();
            wait();
            return check(syncLighting() && tree->isVisible() && viewport_->isVisible() && gameViewport_->isVisible(),"split");
        };
        if (!open("Viewport")) return;
        Entity ids[11]{};
        for(int i=1;i<=10;++i){
            ids[i]={Arc::Core::Uuid::parse(std::string("be260000-0000-4000-8000-00000000000")+"0123456789a"[i]).value()};
            if (!check(s.editScene().isAlive(ids[i]),"fixture "+std::to_string(i))) return;
        }
        const auto parent=ids[2],child=ids[3],grand=ids[4],ground=ids[6],behind=ids[7],mixed=ids[8],empty=ids[9];
        auto filter=[&]{return ctx.sceneFilter();};
        auto state=[&](Entity e){return filter()->state(e.id);};
        data["dpr"]=viewport_->scaleFactor();
        data["mode"]=mode.toStdString();
        auto action=[&](const char* name){return findChild<QAction*>(QString("SceneHelper")+name);};
        auto snap=[&](std::string tag){
            wait();
            auto& entry=data["states"][tag];
            entry["selected"]=nlohmann::json::array();
            for(auto e:s.selectedEntities()) entry["selected"].push_back(e.id.toString());
            for(auto i:{2,3,4,6,7,8}){
                auto v=state(ids[i]);
                auto flags=[](ViewportFlags f){return std::array{f.visible,f.pickable,f.helpers};};
                entry[ids[i].id.toString()]={flags(v.self),flags(v.subtree),flags(v.inherited),flags(v.effective)};
            }
            for(int i=0;i<int(H::Count);++i) entry["helpers"].push_back(filter()->enabled(H(i)));
            check(shots.save(QString::fromStdString(tag+"-Tree"),tree->grab().toImage()),tag+" hierarchy");
            auto warm=pose;
            warm.spatialOrthographic=true;
            warm.spatialViewPreset=SpatialViewPreset::OrthoFree;
            auto& lens=s.editScene().getComponent<CameraComponent>(ids[1]).projectionMode;
            const int original=lens;
            lens=1-original;
            ctx.restoreViewportCameraSnapshot(warm);
            wait(220);
            const auto old=shots.names();
            ctx.restoreViewportCameraSnapshot(pose);
            s.editScene().getComponent<CameraComponent>(ids[1]).projectionMode=original;
            wait(260);
            for(auto* v:{viewport_,gameViewport_}){
                const auto role=v==viewport_?"Scene":"Game";
                QString file;
                QImage image;
                for(int i=0;i<12 && image.isNull();++i){
                    file=shots.transition(v->viewportId(),old);
                    image=shots.image(file);
                    if(!image.isNull()) data["captures"][tag][role]=file.toStdString();
                    if(image.isNull()) wait(70);
                }
                check(!image.isNull() && image.size()==v->pixelSize() &&
                    shots.alias(QString::fromStdString(tag+"-"+role),file),tag+" "+role);
            }
        };
        auto mouse=[](QWidget* w,QEvent::Type type,QPoint p,Qt::KeyboardModifiers mods={}){
            QMouseEvent event(type,p,w->mapToGlobal(p),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                              type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mods);
            QApplication::sendEvent(w,&event);
        };
        auto click=[&](QWidget* w,QPoint p,Qt::KeyboardModifiers mods={}){
            mouse(w,QEvent::MouseButtonPress,p,mods);
            mouse(w,QEvent::MouseButtonRelease,p,mods);
            wait();
        };
        auto row=[&](Entity e){
            tree->expandAll();
            for(QTreeWidgetItemIterator it(tree);*it;++it)
                if((*it)->data(0,Qt::UserRole).toString().toStdString()==e.id.toString()){
                    tree->scrollToItem(*it);
                    return tree->visualItemRect(*it);
                }
            return QRect{};
        };
        auto toggle=[&](Entity e,int i){
            const auto r=row(e);
            const auto selected=s.selectedEntities();
            if (!check(r.isValid() && tree->viewport()->width()>=205,"row available")) return;
            click(tree->viewport(),{r.right()-55+22*i,r.center().y()});
            check(s.selectedEntities()==selected,"row preserves selection");
        };
        auto selected=[&](Entity e){
            const auto& list=s.selectedEntities();
            return std::find(list.begin(),list.end(),e)!=list.end();
        };
        const QPoint center(viewport_->width()/2,viewport_->height()/2);
        auto box=[&](QPoint p,int radius,bool append=false){
            const auto mod=Qt::ShiftModifier|(append?Qt::ControlModifier:Qt::NoModifier);
            const QPoint delta(radius,radius);
            mouse(viewport_,QEvent::MouseButtonPress,p-delta,mod);
            mouse(viewport_,QEvent::MouseMove,p+delta,mod);
            wait();
            mouse(viewport_,QEvent::MouseButtonRelease,p+delta,mod);
            wait();
        };
        auto batch=[&](bool subtree,int index){
            const auto pos=row(parent).center();
            bool fired=false;
            QTimer::singleShot(80,tree,[&]{
                auto* popup=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                if(!popup)return;
                auto* sub=popup->findChild<QMenu*>(subtree?"SceneViewportSubtree":"SceneViewportSelf");
                if(sub && sub->isEnabled() && sub->actions().size()>index){
                    data["menus"].push_back(sub->title().toStdString());
                    sub->actions()[index]->trigger();fired=true;
                }
                popup->close();
            });
            tree->customContextMenuRequested(pos);
            wait(130);
            check(fired,"context command");
        };
#include "OverlapPickSmoke.inl"
        if(mode=="corrupt"){check(!legacy->isEnabled(),"corrupt guarded");return;}
        if(mode=="joints"){
            // In-memory overlay input, deliberately independent of a model importer.
            const auto skeleton=Arc::Core::Uuid::parse("8ad53478-7375-4fe1-92f7-b293df828699").value();
            const auto model=Arc::Core::Uuid::parse("c943f625-57f3-4741-875a-0792aaf1032d").value();
            s.editScene().addComponent<SkeletonComponent>(empty,SkeletonComponent{model,{skeleton}});
            glm::mat4 second(1.f);
            second[3].y=.8f;
            ctx.setCharacterPosePreview(empty.id,skeleton,{},{{0,std::nullopt,glm::mat4(1.f)},{1,0,second}},true);
            auto joint=[&](bool expected,std::string name){
                (void)s.selectEntity(std::nullopt);
                ctx.setSelectedPreviewJoint({},{},std::nullopt);
                wait();
                QMouseEvent move(QEvent::MouseMove,center,viewport_->mapToGlobal(center),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(viewport_,&move);
                check(ctx.hoveredPreviewJoint().has_value()==expected,name+" hover");
                click(viewport_,center);
                check(expected ? ctx.selectedPreviewJoint() && ctx.selectedPreviewJoint()->owner==empty.id :
                    !ctx.selectedPreviewJoint() && selected(ground),name+" click");
            };
            joint(true,"joint");
            ctx.setSelectedPreviewJoint({},{},std::nullopt);
            snap("joint");
            toggle(empty,1);
            check(!ctx.hoveredPreviewJoint(),"joint hover cleared");
            snap("jointLocked");
            joint(false,"locked");
            toggle(empty,1);
            action("Skeleton")->trigger();
            (void)s.selectEntity(std::nullopt);
            snap("jointOff");
            joint(false,"off");
            action("Skeleton")->trigger();
            joint(true,"restored");
            ctx.clearAllCharacterPosePreviews();
            return;
        }
        if(mode=="extra"){
            auto* shortcut=findChild<QToolButton*>("SceneSplitHelpersButton");
            auto* tabs=findChild<QToolButton*>("SceneHelpersButton");
            check(shortcut && tabs && shortcut->isVisible() && shortcut->menu()==menu && tabs->menu()==menu,"shared shortcut");
            const auto file=root/"Settings"/"EditorViewport.json";
            auto* retry=findChild<QAction*>("RetryViewportPreferences");
            if(!filter()->enabled(H::Origin)) action("Origin")->trigger();
            action("Origin")->trigger();
            {
                std::ifstream held(file);
                action("Origin")->trigger();
                check(held && retry && retry->isVisible() && retry->isEnabled() && filter()->enabled(H::Origin),"save failure draft");
            }
            if(retry) retry->trigger();
            check(retry && !retry->isVisible() && filter()->enabled(H::Origin),"retry");
            click(tree->viewport(),row(child).center());
            click(tree->viewport(),row(ids[5]).center(),Qt::ControlModifier);
            check(selected(child)&&selected(ids[5]),"siblings");
            auto command=[&](bool stale){
                QTimer::singleShot(70,tree,[&,stale]{
                    auto* popup=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                    if(!popup) return;
                    auto* sub=popup->findChild<QMenu*>("SceneViewportSelf");
                    if(sub && sub->isEnabled() && sub->actions().size()>7){
                        if(stale) (void)s.selectEntity(ground);
                        sub->actions()[7]->trigger();
                    }
                    popup->close();
                });
                tree->customContextMenuRequested(row(child).center());
                wait(140);
            };
            command(true);
            check(selected(ground) && state(child).self.helpers && state(ids[5]).self.helpers,"stale batch rejected");
            click(tree->viewport(),row(child).center());
            click(tree->viewport(),row(ids[5]).center(),Qt::ControlModifier);
            command(false);
            check(!state(child).self.helpers && !state(ids[5]).self.helpers && state(grand).effective.helpers,"sibling helpers");
            tree->collapseAll();
            auto* search=findChild<QLineEdit*>("HierarchySearch");
            if(!check(search!=nullptr,"search"))return;
            search->setText("Child");wait();
            toggle(child,2);
            check(state(child).effective.helpers && !state(ids[5]).effective.helpers,"search recovery");
            search->clear();wait();
            toggle(ids[5],2);
            check(state(ids[5]).effective.helpers,"re-expand recovery");
            (void)s.selectEntity(std::nullopt);
            mouse(viewport_,QEvent::MouseButtonPress,center-QPoint(8,8),Qt::ShiftModifier);
            mouse(viewport_,QEvent::MouseMove,center+QPoint(8,8),Qt::ShiftModifier);
            check(ctx.selectionRectangle.has_value(),"marquee active");
            action("Guides")->trigger();
            mouse(viewport_,QEvent::MouseButtonRelease,center+QPoint(8,8),Qt::ShiftModifier);
            check(!ctx.selectionRectangle && s.selectedEntities().empty(),"marquee cancelled");
            return;
        }
        if(mode=="legacy"){check(!legacy->isChecked() && !filter()->enabled(H::CameraIcon) &&
            !filter()->enabled(H::LightRange) && !filter()->enabled(H::Origin),"legacy migration");
            legacy->trigger();check(filter()->enabled(H::LightRange),"legacy batch");return;}
        if(mode=="Source" || mode=="reopen"){
            auto preset=[&]{return !state(ground).effective.visible && !state(grand).effective.pickable &&
                !filter()->enabled(H::LightIcon) && filter()->enabled(H::CameraIcon);};
            check(preset(),"preset");
            snap("preset");
            check(s.enterPlayMode(),"play");
            wait(220);
            if(s.runtimeScene()){
                check(s.runtimeScene()->isAlive(ground) &&
                    s.runtimeScene()->getComponent<MeshRendererComponent>(ground).enabled,"runtime ground enabled");
                check(s.pausePlayMode(),"pause");
                wait(100);
                check(s.stopPlayMode() && preset(),"stop retains preferences");
            }
            if(!open("Other")) return;
            check(state(ground).effective.visible && state(grand).effective.pickable && !filter()->enabled(H::LightIcon),"Other isolation");
            snap("other");
            if(open("Viewport")) check(preset(),"return");
            return;
        }
        const auto history=s.commandHistory().undoCount();
        const auto dirty=s.isDirty();
        check(legacy->isChecked() && state(ground).effective.visible && state(grand).effective.pickable,"Control defaults");
        menu->popup(tree->mapToGlobal(QPoint(5,10)));
        wait(240);
        check(shots.save("menu",menu->grab().toImage()),"menu");
        menu->close();
        for(auto [key,h]:std::initializer_list<std::pair<const char*,H>>{
            {"CameraIcon",H::CameraIcon},{"CameraFrustum",H::CameraFrustum},{"LightIcon",H::LightIcon},
            {"LightRange",H::LightRange},{"Origin",H::Origin},{"MeshBounds",H::MeshBounds},
            {"SpriteBorder",H::SpriteBorder},{"Collider",H::Collider},{"Skeleton",H::Skeleton},
            {"Guides",H::Guides},{"TransformGizmo",H::TransformGizmo}}){
            auto* a=action(key);
            if(h==H::Origin && a && !a->isChecked()) a->trigger();
            if(!check(a && a->isChecked(),key))return;
            a->trigger();check(!filter()->enabled(h),std::string(key)+" off");
            a->trigger();check(filter()->enabled(h),std::string(key)+" on");
        }
        action("CameraIcon")->trigger();
        check(!legacy->isChecked() && filter()->enabled(H::LightIcon),"partial");
        auto probe=[&](std::string tag,Entity target,bool front){
            (void)s.selectEntity(std::nullopt);wait();
            click(viewport_,center);
            check(s.selectedEntity()==target,tag+" click");
            snap(tag+"Click");
            (void)s.selectEntity(std::nullopt);wait();
            box(center,12);
            check(selected(ground)==front && selected(behind),tag+" box");
            snap(tag+"Box");
        };
        probe("front",ground,true);
        toggle(ground,1);
        check(!state(ground).effective.pickable && state(ground).effective.visible,"lock");
        probe("locked",behind,false);
        toggle(ground,0);
        probe("hidden",behind,false);
        toggle(ground,0);toggle(ground,1);
        probe("restored",ground,true);
        const auto hover=[&](QPoint pt){
            QMouseEvent ev(QEvent::MouseMove,pt,viewport_->mapToGlobal(pt),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(viewport_,&ev);
        };
        (void)s.selectEntity(ground);wait();
        const auto handle=center+QPoint(32,0);
        hover(handle);
        check(ctx.hoveredTransformPart()>=0,"transform hover");
        const auto before=s.editScene().worldTransform(ground);
        mouse(viewport_,QEvent::MouseButtonPress,handle);
        for(int dx=2;dx<=40;dx+=2) mouse(viewport_,QEvent::MouseMove,handle+QPoint(dx,0));
        check(before!=s.editScene().worldTransform(ground),"drag preview");
        toggle(ground,1);
        mouse(viewport_,QEvent::MouseButtonRelease,handle+QPoint(40,0));
        hover(handle);
        check(ctx.hoveredTransformPart()<0 && before==s.editScene().worldTransform(ground) &&
              s.commandHistory().undoCount()==history,"lock cancels drag and hover");
        toggle(ground,1);
        toggle(ground,2);
        (void)s.selectEntity(std::nullopt);wait();click(viewport_,center);
        check(selected(ground) && !state(ground).effective.helpers,"body without helpers");
        snap("noHelpers");
        toggle(ground,2);
        action("CameraIcon")->trigger();
        (void)s.selectEntity(mixed);
        snap("mixed");
        action("LightIcon")->trigger();snap("range");
        action("LightRange")->trigger();snap("cameraOnly");
        action("LightRange")->trigger();action("LightIcon")->trigger();
        (void)s.selectEntity(std::nullopt);
        const auto originalLight=s.editScene().getComponent<LightComponent>(mixed);
        check(!originalLight.enabled,"disabled mixed");
        auto enabled=originalLight;
        enabled.enabled=true;
        enabled.type=0;
        enabled.intensity=2.f;
        s.editScene().getComponent<LightComponent>(mixed)=enabled;
        snap("lit");
        action("LightIcon")->trigger();snap("litNoIcon");
        toggle(mixed,0);snap("noLight");
        toggle(mixed,0);action("LightIcon")->trigger();
        s.editScene().getComponent<LightComponent>(mixed)=originalLight;
        check(history==s.commandHistory().undoCount() && dirty==s.isDirty(),"non-editing preferences");
        auto choose=[&]{
            click(tree->viewport(),row(parent).center());
            click(tree->viewport(),row(child).center(),Qt::ControlModifier);
            check(selected(parent)&&selected(child),"hierarchy ctrl");
        };
        choose();
        batch(false,1);
        check(!state(parent).self.visible && !state(child).self.visible && state(grand).effective.visible,"self not subtree");
        toggle(child,0);
        batch(false,0);
        check(state(parent).self.visible && state(child).self.visible,"mixed self show");
        toggle(child,1);
        batch(true,4);
        check(!state(parent).subtree.pickable && state(child).subtree.pickable && !state(grand).inherited.pickable,"deduplicated roots");
        snap("inherited");
        check(s.executeCommand(std::make_unique<Arc::Editor::ReparentEntityCommand>(child,std::nullopt)) &&
              state(grand).effective.pickable && !state(child).effective.pickable,"detach");
        check(s.undo()&&!state(grand).effective.pickable,"undo parent");
        choose();batch(true,3);
        check(!state(child).self.pickable && state(grand).effective.pickable,"child retained");
        check(s.executeCommand(std::make_unique<Arc::Editor::DeleteEntityCommand>(child)) &&
              !s.editScene().isAlive(child) && s.undo() && !state(child).self.pickable,"delete undo");
        toggle(child,1);
        (void)s.selectEntity(std::nullopt);
        viewport_->setSpatialEditing(false);
        auto flat=pose;
        flat.spatialEditing=false;
        ctx.restoreViewportCameraSnapshot(flat);
        wait(240);
        auto origin=center+QPoint(80,40);
        auto edge=origin+QPoint(7,0);
        data["origin"]={origin.x(),origin.y(),edge.x(),edge.y()};
        (void)s.selectEntity(ids[10]);
        ctx.setPhysicsDebugWorlds(true,false);
        ctx.setPhysicsDebug(true);
        wait(160);
        const auto wires=ctx.lastScenePhysicsDebugLineCount();
        toggle(ids[10],2);
        check(wires>0 && ctx.lastScenePhysicsDebugLineCount()<wires,"collision leaf hidden");
        toggle(ids[10],2);
        check(ctx.lastScenePhysicsDebugLineCount()==wires,"collision restored");
        ctx.setPhysicsDebug(false);
        ctx.setColliderEditTarget(Arc::Editor::ColliderEditTarget::BoxCollider2D);
        wait();
        QPoint colliderPt;
        for(int dx=10;dx<=35;++dx){
            auto pt=center+QPoint(120+dx,0);
            hover(pt);
            if(ctx.hoveredColliderHandle()>=0){colliderPt=pt;break;}
        }
        check(!colliderPt.isNull(),"collider handle");
        toggle(ids[10],1);hover(colliderPt);
        check(ctx.hoveredColliderHandle()<0,"collider locked");
        toggle(ids[10],1);
        action("Collider")->trigger();hover(colliderPt);
        check(ctx.hoveredColliderHandle()<0,"collider off");
        action("Collider")->trigger();
        ctx.setColliderEditMode(false);
        (void)s.selectEntity(std::nullopt);wait();
        click(viewport_,edge);
        check(!selected(empty),"2D origin +7 click");
        (void)s.selectEntity(std::nullopt);box(edge,2);
        check(selected(empty),"2D origin box intersects diamond at +5");
        (void)s.selectEntity(std::nullopt);box(origin+QPoint(9,0),2);
        check(!selected(empty),"2D origin box outside diamond at +7");
        click(viewport_,origin);
        check(selected(empty),"2D origin center");
        (void)s.selectEntity(std::nullopt);box(origin,2);
        check(selected(empty),"2D origin center box");
        (void)s.selectEntity(std::nullopt);
        action("Origin")->trigger();
        click(viewport_,origin);check(!selected(empty),"origin off");
        action("Origin")->trigger();
        toggle(empty,1);
        click(viewport_,origin);check(!selected(empty),"origin locked");
        toggle(empty,1);
        action("CameraIcon")->trigger();
        click(viewport_,origin);
        click(viewport_,center,Qt::ControlModifier);
        // Both projections now order ordinary meshes by ray distance.
        for(auto e:s.selectedEntities()) data["ctrlAdd"].push_back(e.id.toString());
        check(selected(empty)&&selected(ground)&&!selected(behind),"ctrl add");
        click(viewport_,center,Qt::ControlModifier);
        check(selected(empty)&&s.selectedEntities().size()==1,"ctrl remove");
        toggle(ground,1);
        click(viewport_,center,Qt::ControlModifier);
        check(selected(empty)&&selected(behind)&&!selected(ground),"2D filtered mesh");
        toggle(ground,1);
        click(viewport_,origin);
        box(center,10,true);
        check(selected(empty)&&selected(ground)&&selected(behind),"ctrl shift append");
        action("CameraIcon")->trigger();
        choose();batch(true,4);
        toggle(ground,0);
        action("LightIcon")->trigger();
    };
    run();
    data["passed"]=ok;
    const bool saved=Arc::Core::writeTextFileAtomic(report,data.dump(2));
    QApplication::exit(ok && saved?0:3);
    return;
}
