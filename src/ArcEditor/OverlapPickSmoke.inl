// Runs only within SceneDisplaySmoke's disposable BE-026 project guard.
if (mode.startsWith("overlap"))
{
    const auto history = s.commandHistory().undoCount();
    const auto dirty = s.isDirty();
    const auto world = s.editScene().worldTransform(ground);
    const auto owner = s.editScene().getComponent<TransformComponent>(ground).parent;
    const auto inspectorName = [&] {
        if (auto* dock = findChild<QDockWidget*>("InspectorDock"))
            for (auto* field : dock->findChildren<QLineEdit*>())
                if (field->placeholderText() == Arc::Editor::I18n::translate("Entity name")) return field->text();
        return QString{};
    };
    const auto expect = [&](Entity target, std::string label) {
        const auto actual = s.selectedEntity();
        data["steps"].push_back({label, actual ? actual->id.toString() : "", inspectorName().toStdString()});
        check(actual == target, label);
    };
    const auto right = [&](QWidget* w, bool drag=false) {
        auto send = [&](QEvent::Type type, QPoint pt) {
            QMouseEvent ev(type,pt,w->mapToGlobal(pt),type==QEvent::MouseMove ? Qt::NoButton : Qt::RightButton,
                type==QEvent::MouseButtonRelease ? Qt::NoButton : Qt::RightButton,Qt::ControlModifier);
            QApplication::sendEvent(w,&ev);
        };
        send(QEvent::MouseButtonPress,center);
        if (drag) {
            send(QEvent::MouseMove,center+QPoint(12,0));
            send(QEvent::MouseMove,center);
        }
        send(QEvent::MouseButtonRelease,center);
        wait(150);
        return qobject_cast<QListWidget*>(QApplication::activePopupWidget());
    };
    const auto key = [&](QWidget* w,int code) {
        QKeyEvent e(QEvent::KeyPress,code,Qt::NoModifier);
        QApplication::sendEvent(w,&e);
        wait();
    };
    if (mode=="overlap-on" || mode=="overlap-off") {
        check(action("Origin")->isChecked()==(mode=="overlap-on"),"saved origin");
        return;
    }
    check(!action("Origin")->isChecked(),"default off");
    action("CameraIcon")->trigger();
    if (mode=="overlap-hole") {
        click(viewport_,center);
        expect(behind,"hole");
        snap("hole");
        return;
    }
    snap("default");
    check(filter()->enabled(H::TransformGizmo),"handles on");
    click(viewport_,center);
    expect(ground,"near");
    snap("near");
    const auto name = inspectorName();
    auto* list = right(viewport_);
    if (!check(list && list->count()>=4,"list opens")) return;
    for (int i=0;i<list->count();++i) data["list"].push_back(list->item(i)->text().toStdString());
    check(list->count()==16 && list->item(0)->text()=="Parent / Child / Ground"
        && list->item(1)->text()=="Parent / Child" && list->item(2)->text()=="Parent"
        && list->item(3)->text()=="Ground","path and order");
    const auto physical = QCursor::pos();
    // Position the disposable popup under the cursor without moving the system pointer.
    const auto anchor = list->visualItemRect(list->item(4)).center();
    list->move(list->pos()+physical-list->viewport()->mapToGlobal(anchor));
    wait();
    auto sendHover = [&](int index) {
        const auto local=list->visualItemRect(list->item(index)).center();
        const auto global=list->viewport()->mapToGlobal(local);
        QMouseEvent ev(QEvent::MouseMove,local,global,Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(list->viewport(),&ev);
        data["hover"].push_back({global.x(),global.y(),list->currentRow()});
    };
    sendHover(4);
    data["parked"]={physical.x(),physical.y(),list->viewport()->rect().contains(list->viewport()->mapFromGlobal(physical))};
    key(list,Qt::Key_End);
    check(list->verticalScrollBar()->value()>0,"scroll");
    key(list,Qt::Key_Home);
    key(list,Qt::Key_Down);
    check(ctx.pickPreview==child.id && tree->property("scenePickPreview").toString().toStdString()==child.id.toString()
        && s.selectedEntity()==ground && inspectorName()==name && name=="Ground","preview without selection");
    check(shots.save("candidates",list->grab().toImage()),"list image");
    snap("parentPreview");
    check(ctx.pickPreview==child.id && s.selectedEntity()==ground && list->currentRow()==1,"preview retained");
    const auto still=QCursor::pos();
    data["afterKeys"]={still.x(),still.y(),list->currentRow()};
    sendHover(2);
    check(list->currentRow()==2 && ctx.pickPreview==parent.id && s.selectedEntity()==ground &&
        tree->property("scenePickPreview").toString().toStdString()==parent.id.toString(),"same popup cursor takeover");
    check(shots.save("cursor",list->grab().toImage()),"cursor image");
    key(list,Qt::Key_Escape);
    check(!ctx.pickPreview.isValid() && !QApplication::activePopupWidget(),"esc");
    click(viewport_,center);
    expect(behind,"cancel then far");
    snap("far");
    for (int i=10;i<=21;++i) {
        click(viewport_,center);
        check(s.selectedEntity() && s.editScene().entityName(*s.selectedEntity())=="Layer"+std::to_string(i),"layer "+std::to_string(i));
    }
    click(viewport_,center);
    expect(ground,"wrap");
    auto offsetClick = [&](int x,Entity expected,const char* label) {
        click(viewport_,center+QPoint(x,0));
        expect(expected,label);
    };
    offsetClick(3,behind,"3 continues");
    offsetClick(4,ground,"4 resets");
    offsetClick(-1,ground,"5 resets");
    offsetClick(5,ground,"6 resets");
    offsetClick(0,ground,"anchor 0");
    offsetClick(2,behind,"anchor 2");
    offsetClick(4,ground,"anchor 4");
    click(viewport_,center);
    expect(ground,"point return");
    auto shifted=pose;
    shifted.spatialAngles.x=.01F;
    ctx.restoreViewportCameraSnapshot(shifted);
    wait();
    click(viewport_,center);
    expect(ground,"camera reset");
    ctx.restoreViewportCameraSnapshot(pose);
    wait();
    click(viewport_,center);
    toggle(behind,1);
    click(viewport_,center);
    expect(ground,"lock reset");
    toggle(behind,1);
    check(!right(viewport_,true),"drag return");
    click(viewport_,center);
    expect(ground,"after drag");
    mouse(viewport_,QEvent::MouseButtonDblClick,center);
    wait();
    check(s.selectedEntity()==ground && ctx.viewportCameraSnapshot().spatialDistance!=pose.spatialDistance,"double focus");
    ctx.restoreViewportCameraSnapshot(pose);
    wait();
    key(viewport_,Qt::Key_F);
    check(ctx.viewportCameraSnapshot().spatialDistance!=pose.spatialDistance,"F focus");
    ctx.restoreViewportCameraSnapshot(pose);
    wait();
    list=right(viewport_);
    if (!check(list!=nullptr,"invalidation list")) return;
    key(list,Qt::Key_Down);
    const auto mesh=s.editScene().getComponent<MeshRendererComponent>(ground).meshAsset;
    s.editScene().getComponent<MeshRendererComponent>(ground).meshAsset={};
    key(list,Qt::Key_Return);
    check(!ctx.pickPreview.isValid() && !QApplication::activePopupWidget() && s.selectedEntity()==ground,"invalid rejected");
    click(viewport_,center);
    expect(behind,"stale mesh skipped");
    s.editScene().getComponent<MeshRendererComponent>(ground).meshAsset=mesh;
    wait(220);
    click(viewport_,center);
    expect(ground,"mesh restored");
    list=right(viewport_);
    if (!check(list!=nullptr,"reopen")) return;
    key(list,Qt::Key_Down);
    key(list,Qt::Key_Return);
    expect(child,"enter parent");
    check(inspectorName()=="Child","inspector commit");
    list=right(viewport_);
    if (!check(list!=nullptr,"pointer list")) return;
    const auto pt=list->visualItemRect(list->item(2)).center();
    QMouseEvent hover(QEvent::MouseMove,pt,list->viewport()->mapToGlobal(pt),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(list->viewport(),&hover);
    wait();
    check(ctx.pickPreview==parent.id && s.selectedEntity()==child,"pointer preview");
    click(list->viewport(),pt);
    expect(parent,"pointer commit");
    list=right(viewport_);
    if (!check(list!=nullptr,"outside list")) return;
    mouse(list,QEvent::MouseButtonPress,QPoint(-20,-20));
    wait();
    check(!QApplication::activePopupWidget() && !ctx.pickPreview.isValid() && s.selectedEntity()==parent,"outside");
    // Same leaf and same full path must remain distinguishable.
    const Entity extra{Arc::Core::Uuid::parse("be260000-0000-4000-8000-000000000010").value()};
    s.editScene().setEntityName(extra,"Ground");
    list=right(viewport_);
    if (!check(list && list->count()>4,"same path list")) return;
    check(list->item(3)->text()!=list->item(4)->text() && list->item(4)->text().startsWith("Ground"),"same path distinct");
    key(list,Qt::Key_Escape);
    s.editScene().setEntityName(extra,"Layer10");
    click(tree->viewport(),row(parent).center());
    for (int denied : {1,4}) {
        batch(true,denied);
        list=right(viewport_);
        if (!check(list!=nullptr,"filtered list")) return;
        check(list->count()==13 && ctx.pickPreview==behind.id && !state(ground).effective.pickable,"subtree excluded");
        key(list,Qt::Key_Escape);
        batch(true,denied-1);
    }
    click(tree->viewport(),row(child).center(),Qt::ControlModifier);
    check(selected(child)&&selected(parent),"same point multi");
    snap("multi");
    snap("handles");
    action("TransformGizmo")->trigger();
    snap("noHandles");
    click(tree->viewport(),row(empty).center());
    expect(empty,"tree empty");
    snap("selectedOff");
    click(viewport_,center+QPoint(87,43));
    check(!selected(empty),"no selected hot area");
    action("Origin")->trigger();
    snap("enabled");
    click(viewport_,center);
    expect(ground,"model first");
    list=right(viewport_);
    if (!check(list!=nullptr,"dedup list")) return;
    check(list->count()==16,"dedup");
    key(list,Qt::Key_Escape);
    action("Origin")->trigger();
    pose.spatialEditing=false;
    viewport_->setSpatialEditing(false);
    ctx.restoreViewportCameraSnapshot(pose);
    wait();
    const auto origin=center+QPoint(80,40);
    click(viewport_,origin);
    check(!selected(empty),"2D off");
    box(origin,2);
    check(!selected(empty),"2D off box");
    action("Origin")->trigger();
    click(viewport_,origin);
    expect(empty,"2D on");
    click(viewport_,center);
    expect(ground,"2D near");
    list=right(viewport_);
    if (!check(list!=nullptr,"2D popup")) return;
    key(list,Qt::Key_Escape);
    click(viewport_,center);
    expect(behind,"2D far");
    check(!right(gameViewport_),"Game no popup");
    check(history==s.commandHistory().undoCount() && dirty==s.isDirty()
        && world==s.editScene().worldTransform(ground)
        && owner==s.editScene().getComponent<TransformComponent>(ground).parent,"unchanged");
    list=right(viewport_);
    if (!check(list!=nullptr,"scene switch popup")) return;
    check(open("Other") && !ctx.pickPreview.isValid() && !QApplication::activePopupWidget()
        && tree->property("scenePickPreview").toString().isEmpty(),"scene switch clears");
    if (!open("Viewport")) return;
    click(viewport_,center);
    expect(ground,"scene reset");
    check(s.enterPlayMode(),"play");
    wait(250);
    check(!right(viewport_) && !ctx.pickPreview.isValid(),"runtime");
    check(s.stopPlayMode(),"stop");
    return;
}
