// Opt-in extension of --scene-grid-smoke-report, only for disposable ui9W projects.
if (qEnvironmentVariableIsSet("ARC_ENTITY_ICON_SMOKE"))
{
    using namespace Arc;
    using namespace Arc::Scene;
    auto &s = *editorServices_;
    auto &scene = s.editScene();
    auto &ctx = *renderContext_;
    auto *icons = findChild<QAction *>("showCameraLightIconsAction");
    auto *spatial = findChild<QAction *>("SpatialEditingAction");
    auto *grid = findChild<QAction *>("SceneGridToggle");
    const Arc::Editor::SmokeScreenshots shots;
    if (!projectContext_.root().filename().string().starts_with("ui9W-") || !icons || !grid || !spatial ||
        qEnvironmentVariableIsEmpty("ARC_SCREENSHOT_DIR") || !scene.entities().empty())
    {
        QApplication::exit(3);
        return;
    }
    bool ok = true;
    nlohmann::json result;
    auto check = [&](bool pass, const char *label) {
        result["checks"].push_back({{"name", label}, {"ok", pass}});
        spdlog::info("9W {} = {}", label, pass);
        ok &= pass;
        return pass;
    };
    auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    };
    auto finish = [&] {
        result["passed"] = ok;
        result["dpr"] = viewport_->scaleFactor();
        const auto written = Core::writeTextFileAtomic(report, result.dump(2));
        QApplication::exit(ok && written ? 0 : 3);
    };
    const bool previous = qEnvironmentVariableIsSet("ARC_ICON_REOPEN");
    const auto batchState = [&](bool enabled) {
        const auto f=ctx.sceneFilter();
        if (!f || !ctx.entityIconsVisible()) return false;
        for (auto h : {ViewportHelper::CameraIcon,ViewportHelper::CameraFrustum,
                       ViewportHelper::LightIcon,ViewportHelper::LightRange})
            if (f->enabled(h)!=enabled) return false;
        return true;
    };
    check(workspaceTabs_->count() == 2 && icons->isCheckable() && icons->isEnabled() &&
              icons->isChecked()==!previous && batchState(!previous),
          "default pair and icons");
    const auto initial = SceneSerializer::serialize(scene);
    const auto history = s.commandHistory().undoCount();
    const auto dirty = s.isDirty();
    const auto assets = assetRegistry_->size();
    restoreSession_ = true;
    restoreProjectViewportState();
    check(icons->isChecked() == !previous && batchState(!previous), "project preference");
    if (!previous)
        icons->trigger();
    restoreSession_ = false;
    icons->setChecked(true);
    restoreSession_ = true;
    restoreProjectViewportState();
    restoreSession_ = false;
    check(!icons->isChecked() && batchState(false), "restore off without writeback");
    icons->trigger();
    check(initial == SceneSerializer::serialize(scene) && history == s.commandHistory().undoCount() &&
              dirty == s.isDirty() && assets == assetRegistry_->size(),
          "preference isolation");
    if (previous)
    {
        icons->trigger();
        finish();
        return;
    }
    // The original seven-icon fixture predates the independent empty-origin category.
    auto* originAction = findChild<QAction*>("SceneHelperOrigin");
    if (!check(originAction && originAction->isEnabled(),"origin category")) { finish(); return; }
    const bool originsBefore = originAction->isChecked();
    if (originsBefore) originAction->trigger();
    showMaximized();
    grid->setChecked(false);
    wait(250);
    const auto place = [&](const char *name, glm::vec3 position) {
        const auto e = scene.createEntity(name);
        scene.getComponent<TransformComponent>(e).translation = position;
        return e;
    };
    const auto cubeId = Assets::builtinPrimitiveId(Assets::BuiltinPrimitive::Cube);
    const auto mesh = place("Under camera", {-1.55f, 1.2f, 0});
    scene.addComponent<MeshRendererComponent>(mesh).meshAsset = cubeId;
    scene.getComponent<TransformComponent>(mesh).scale = glm::vec3(1.45f);
    const auto normal = place("Camera", {-1.55f, 1.2f, 0});
    CameraComponent camera;
    camera.orthographicHeight = 2;
    camera.nearPlane = .1f;
    camera.farPlane = 2.5f;
    scene.addComponent<CameraComponent>(normal, camera);
    const auto mainCam = place("Main", {0, 0, .8f});
    CameraComponent game;
    game.primary = true;
    game.nearPlane = .05f;
    game.farPlane = 30;
    scene.addComponent<CameraComponent>(mainCam, game);
    const auto both = place("Lamp camera mesh", {1.55f, 1.2f, 0});
    scene.addComponent<CameraComponent>(both, camera);
    scene.addComponent<LightComponent>(both);
    scene.addComponent<MeshRendererComponent>(both).meshAsset = cubeId;
    const auto parent = place("Rig", {0, -1.5f, 0});
    const auto bulb = place("Bulb", {-1.5f, 0, 0});
    scene.addComponent<LightComponent>(bulb).type = 1;
    check(scene.setParent(bulb, parent), "parent");
    const auto sun = place("Sun", {0, -1.5f, 0});
    scene.addComponent<LightComponent>(sun);
    const auto spot = place("Spot", {1.5f, -1.5f, 0});
    LightComponent off;
    off.type = 2;
    off.enabled = false;
    scene.addComponent<LightComponent>(spot, off);
    const auto sprite = place("Under spot", {1.5f, -1.5f, 0});
    scene.addComponent<SpriteComponent>(sprite).layer = 2;
    auto select = [&](std::optional<Entity> e = {}) { static_cast<void>(s.selectEntity(e)); };
    auto view = [&](int mode) {
        spatial->setChecked(mode != 0);
        auto snap = ctx.viewportCameraSnapshot();
        snap.spatialEditing = mode != 0;
        snap.spatialAngles = {0, 0};
        snap.spatialPivot = {0, 0, 0};
        snap.spatialDistance = 8;
        snap.spatialOrthographic = mode == 2;
        snap.spatialViewPreset = mode == 2 ? SpatialViewPreset::Front : SpatialViewPreset::Perspective;
        ctx.restoreViewportCameraSnapshot(snap);
    };
    auto layout = [&] {
        const auto px = viewport_->pixelSize();
        return sceneIconLayout(ctx, s, {float(px.width()), float(px.height()), float(viewport_->scaleFactor())});
    };
    auto point = [&](Entity target, EntityIconKind kind = EntityIconKind::Camera) {
        for (const auto &icon : layout())
            if (icon.entity == target && icon.kind == kind)
            {
                check(icon.rect.z == 32 && icon.rect.w == 32, "32 logical pixels");
                return QPointF(icon.rect.x + icon.rect.z * .5, icon.rect.y + icon.rect.w * .5);
            }
        check(false, "missing projected target");
        return QPointF(-100, -100);
    };
    auto click = [&](QPointF p, Qt::KeyboardModifiers mods = Qt::NoModifier, BgfxViewport *target = nullptr) {
        auto *v = target ? target : viewport_;
        QMouseEvent down(QEvent::MouseButtonPress, p, v->mapToGlobal(p), Qt::LeftButton, Qt::LeftButton, mods);
        QApplication::sendEvent(v, &down);
        if (mods.testFlag(Qt::ShiftModifier))
            check(ctx.selectionRectangle.has_value(), "shift enters marquee");
        QMouseEvent up(QEvent::MouseButtonRelease, p, v->mapToGlobal(p), Qt::LeftButton, Qt::NoButton, mods);
        QApplication::sendEvent(v, &up);
    };
    const auto fixture = SceneSerializer::serialize(scene);
    const auto baseline = s.isDirty();
    for (int mode : {0, 1, 2})
    {
        view(mode);
        wait(320);
        check(icons->isEnabled() && grid->isEnabled() == (mode != 0), "menu independent");
        select();
        const auto p = point(normal);
        click(p);
        check(s.selectedEntity() == normal, "camera over mesh");
        icons->trigger();
        check(layout().empty() && s.selectedEntity() == normal, "hidden retains selection");
        select();
        click(p);
        if (mode != 0)
            check(s.selectedEntity() == mesh, "hidden mesh fallback");
        icons->trigger();
        select();
        const auto light = point(spot, EntityIconKind::SpotLight);
        click(light);
        check(s.selectedEntity() == spot, "disabled spot over sprite");
        if (!mode)
        {
            icons->trigger();
            select();
            click(light);
            check(s.selectedEntity() == sprite, "2D sprite fallback");
            icons->trigger();
        }
        select();
        click(point(both));
        check(s.selectedEntity() == both, "same entity camera");
        select();
        click(point(both, EntityIconKind::DirectionalLight));
        check(s.selectedEntity() == both, "same entity light");
        const auto other = point(bulb, EntityIconKind::PointLight);
        click(other, Qt::ControlModifier);
        check(s.selectedEntities().size() == 2 && s.selectedEntity() == bulb, "ctrl add");
        click(other, Qt::ControlModifier);
        check(s.selectedEntities().size() == 1 && s.selectedEntity() == both, "ctrl remove");
        select();
        click(p, Qt::ShiftModifier);
        check(!ctx.selectionRectangle, "shift release");
        if (mode)
        {
            select();
            click(p + QPointF(0, 24));
            check(s.selectedEntity() == mesh, "mesh outside icon");
            select();
            click(p, Qt::AltModifier);
            check(!s.selectedEntity(), "navigation wins");
        }
    }
    check(fixture == SceneSerializer::serialize(scene) && s.commandHistory().undoCount() == history &&
              baseline == s.isDirty() && assetRegistry_->size() == assets,
          "selection and toggle isolation");
    using Workspace = Arc::Editor::ViewportWorkspace;
    viewportWorkspace_->setSplitMode(Workspace::SplitMode::SplitRight);
    wait(400);
    const bool atlas = qEnvironmentVariableIsSet("ARC_ICON_ATLAS_CHECK");
    const auto sceneMin = viewport_->minimumSize(), sceneMax = viewport_->maximumSize();
    const auto gameMin = gameViewport_->minimumSize(), gameMax = gameViewport_->maximumSize();
    if (atlas)
    {
        // Match the original split captures without scaling the output images.
        const bool high = qFuzzyCompare(double(viewport_->scaleFactor()), 1.5);
        viewport_->setFixedSize(high ? QSize(358, 437) : QSize(362, 456));
        gameViewport_->setFixedSize(high ? QSize(358, 437) : QSize(361, 456));
        wait(250);
    }
    auto capture = [&](int mode, bool enabled, bool selected, const QString &stem,
                       std::optional<Entity> target = {}, std::optional<QPointF> hover = {}) {
        select(selected ? std::optional(normal) : target);
        if (icons->isChecked()!=enabled) icons->trigger();
        view(mode == 1 ? 0 : 1);
        scene.getComponent<CameraComponent>(mainCam).projectionMode = 1;
        wait(380);
        const auto prior = shots.names();
        view(mode);
        scene.getComponent<CameraComponent>(mainCam).projectionMode = 0;
        if (hover)
        {
            const auto p = *hover;
            QMouseEvent move(QEvent::MouseMove, p, viewport_->mapToGlobal(p), Qt::NoButton, Qt::NoButton,
                             Qt::NoModifier);
            QApplication::sendEvent(viewport_, &move);
        }
        wait(680);
        std::array<QImage, 2> images;
        int slot = 0;
        for (auto *v : {viewport_, gameViewport_})
        {
            auto &image = images[slot++];
            const auto file = shots.transition(v->viewportId(),prior);
            image = shots.image(file);
            spdlog::info("9W viewport {} capture {}x{} expected {}x{}", v->viewportId(), image.width(),
                         image.height(), v->pixelSize().width(), v->pixelSize().height());
            check(!image.isNull() && image.size() == v->pixelSize() &&
                      shots.alias(stem + (v == viewport_ ? "-Scene" : "-Game"),file),
                  "native capture at physical size");
        }
        return images;
    };
    for (int mode : {0, 1, 2})
    {
        const auto name = QString(mode == 0 ? "2D" : mode == 1 ? "Perspective" : "Ortho");
        const auto hidden = capture(mode, false, false, name + "Off");
        const auto visible = capture(mode, true, false, name + "On");
        check(visible[1] == hidden[1], "Game unaffected");
        if (!check(!visible[0].isNull() && hidden[0].size() == visible[0].size() && layout().size() == 7,
                   "complete icon layout"))
        {
            finish();
            return;
        }

        {
            const auto scale = viewport_->scaleFactor();
            for (const auto &icon : layout())
            {
                const auto r = icon.rect;
                const QRect box(qRound(r.x * scale), qRound(r.y * scale), qRound(r.z * scale),
                                qRound(r.w * scale));
                check(visible[0].copy(box) != hidden[0].copy(box), "shared layout matches drawn icon");
            }
        }
        if (mode != 0)
            scene.getComponent<CameraComponent>(normal).projectionMode = 1;
        const auto pickedOff = capture(mode, false, true, name + "SelectedOff");
        const auto picked = capture(mode, true, true, name + "Selected");
        check(pickedOff[1] == picked[1], "Game unaffected by selected camera");
        const auto p = point(normal) * viewport_->scaleFactor();
        int changed = 0;
        if (!picked[0].isNull() && picked[0].size() == pickedOff[0].size())
        {
            for (int y = 0; y < picked[0].height(); ++y)
                for (int x = 0; x < picked[0].width(); ++x)
                    if (std::hypot(x - p.x(), y - p.y()) > 40 * viewport_->scaleFactor() &&
                        picked[0].pixel(x, y) != pickedOff[0].pixel(x, y) &&
                        picked[0].pixel(x, y) != visible[0].pixel(x, y))
                        ++changed;
        }
        result["guidePixels"][name.toStdString()] = changed;
        check(changed > 30, "selected guide outside icon");
        select();
        click(point(sun, EntityIconKind::DirectionalLight));
        check(s.selectedEntity() == sun, "split pick");
    }
    if (atlas)
    {
#include "EntityIconAtlasSmoke.inl"
        viewport_->setMinimumSize(sceneMin);
        viewport_->setMaximumSize(sceneMax);
        gameViewport_->setMinimumSize(gameMin);
        gameViewport_->setMaximumSize(gameMax);
    }
    viewportWorkspace_->setSplitMode(Workspace::SplitMode::Tabs);
    view(1);
    wait(220);
    select();
    const auto old = point(bulb, EntityIconKind::PointLight);
    scene.getComponent<TransformComponent>(parent).translation.x = -1;
    click(old);
    check(s.selectedEntity() != bulb, "old parent location empty");
    const auto moved = point(bulb, EntityIconKind::PointLight);
    click(moved);
    check(s.selectedEntity() == bulb, "new parent location");
    select();
    check(scene.destroyEntity(bulb), "delete bulb");
    click(moved);
    check(!s.selectedEntity(), "no stale hit");
    select();
    const auto beforePlay = SceneSerializer::serialize(scene);
    const auto beforeUndo = s.commandHistory().undoCount();
    if (check(s.enterPlayMode(), "enter play"))
    {
        viewportWorkspace_->setSplitMode(Workspace::SplitMode::SplitRight);
        wait(420);
        for (int pass = 0; pass < 2; ++pass)
        {
            if (pass)
                check(s.pausePlayMode(), "pause");
            select();
            const auto p = point(normal);
            click(p);
            check(s.selectedEntity() == normal, "runtime edit-scene icon");
            click(point(spot, EntityIconKind::SpotLight), Qt::ControlModifier);
            check(s.selectedEntities().size() == 2, "runtime ctrl");
            click(point(sun, EntityIconKind::DirectionalLight), Qt::NoModifier, gameViewport_);
            check(s.selectedEntities().size() == 2, "game input isolated");
            icons->trigger();
            click(p);
            check(s.selectedEntities().size() == 2, "runtime miss unchanged");
            icons->trigger();
        }
        check(s.stopPlayMode(), "stop");
        viewportWorkspace_->setSplitMode(Workspace::SplitMode::Tabs);
        wait(200);
        check(beforePlay == SceneSerializer::serialize(scene) && beforeUndo == s.commandHistory().undoCount(),
              "play selection read only");
    }
    const auto stale = point(normal);
    check(s.newScene("Empty"), "switch document");
    click(stale);
    check(layout().empty() && !s.selectedEntity(), "document invalidation");
    if (qEnvironmentVariableIsSet("ARC_CAMERA_FRUSTUM_SMOKE"))
    {
#include "CameraFrustumSmoke.inl"
    }
    if (originAction->isChecked()!=originsBefore) originAction->trigger();
    if (icons->isChecked()) icons->trigger();
    finish();
    return;
}
