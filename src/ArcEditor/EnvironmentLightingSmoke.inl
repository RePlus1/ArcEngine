// Optional backend fixtures are copied into the isolated lighting project.
if (const auto fixtures = qEnvironmentVariable("ARC_IBL_FIXTURE_DIR"); !fixtures.isEmpty())
{
    const auto assets = projectContext_.assetsPath();
    for (const auto *name : {"linear.hdr", "linear.exr", "panorama.png"})
    {
        std::error_code ec;
        if (!check(std::filesystem::copy_file(std::filesystem::path(fixtures.toStdWString()) / name,
                                              assets / name, ec), "UI-053 copy fixture"))
            return false;
    }
    scanAssets();
    auto imported = [&](const char *name) {
        for (int n = 0; n < 75; ++n)
        {
            pump(60);
            processCompletedAssetImports();
            auto *record = assetRegistry_->find(name);
            if (record && record->status == Assets::AssetImportStatus::Ready)
                return record->id;
        }
        return Core::Uuid{};
    };
    const auto hdr = imported("linear.hdr"), exr = imported("linear.exr"), map = imported("panorama.png");
    if (!check(hdr.isValid() && exr.isValid() && map.isValid(), "UI-053 import HDR EXR panorama"))
        return false;
    if (!check(s.newScene("IBL comparison"), "UI-053 scene"))
        return false;
    auto cameraId = scene.createEntity("Camera");
    scene.addComponent<CameraComponent>(cameraId, cam);
    scene.getComponent<TransformComponent>(cameraId).translation = {0, 0, 6};
    for (int i = 0; i < 3; ++i)
    {
        const auto e = scene.createEntity("Sphere");
        MeshRendererComponent mesh;
        mesh.meshAsset = Assets::builtinPrimitiveId(Assets::BuiltinPrimitive::Sphere);
        auto &slot = mesh.overrides[0];
        slot.mask = Bits::Mode | Bits::Metallic | Bits::Roughness;
        slot.values.mode = i == 0 ? 1 : 2;
        slot.values.metallic = i == 0 ? 0.f : 1.f;
        slot.values.roughness = i == 1 ? .05f : .85f;
        scene.addComponent<MeshRendererComponent>(e, mesh);
        scene.getComponent<TransformComponent>(e).translation = {(i - 1) * 1.35f, 0, 0};
    }
    open();
    auto picker = [&] { return sceneSettingsPage_->findChild<QComboBox *>("SceneIblTexture"); };
    auto linked = [&] { return sceneSettingsPage_->findChild<QCheckBox *>("SceneIblSyncSkyRotation"); };
    auto angle = [&] { return spin("SceneIblRotation"); };
    auto keyOf = [](Core::Uuid uuid) { return QString::fromStdString(uuid.toString()); };
    auto bindMap = [&](Core::Uuid uuid) { picker()->setCurrentIndex(picker()->findData(keyOf(uuid))); };
    auto applied = [&](EnvSource expected) {
        apply()->click();
        pump();
        return scene.environmentSettings().source() == expected && syncLighting();
    };
    selectSource(EnvSource::Texture);
    if (!check(enabled()->count() == 4 && picker() && linked() && angle() && !apply()->isEnabled() &&
               linked()->isChecked() && angle()->isReadOnly() && !intensity()->isEnabled(),
               "UI-053 incomplete source blocked"))
        return false;
    QMimeData data;
    data.setProperty("arcAssetProjection", QVariant::fromValue(QPointer<QObject>(files)));
    data.setData("application/x-arc-asset-uuid", keyOf(exr).toUtf8());
    QDragEnterEvent enterMap({4, 4}, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(picker(), &enterMap);
    QDropEvent dropMap(QPointF(4, 4), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(picker(), &dropMap);
    check(enterMap.isAccepted() && dropMap.isAccepted() && picker()->currentData() == keyOf(exr),
          "UI-053 independent drop");
    spin("SceneIblIntensity")->setValue(.25);
    selectSky(keyOf(hdr));
    rotation()->setValue(45);
    check(angle()->value() == 45, "UI-053 sync independent map");
    linked()->click();
    angle()->setValue(-90);
    linked()->click();
    check(angle()->value() == 45 && angle()->isReadOnly(), "UI-053 follow sky");
    linked()->click();
    check(angle()->value() == -90 && !angle()->isReadOnly(), "UI-053 recover independent angle");
    for (int width : {290, 360, 700})
    {
        sceneSettingsPage_->setFixedWidth(width);
        pump();
        for (auto *area : sceneSettingsPage_->findChildren<QScrollArea *>())
            if (area->isVisible())
            {
                area->verticalScrollBar()->setValue(0);
                check(!area->horizontalScrollBar()->maximum() && !apply()->visibleRegion().isEmpty(),
                      "UI-053 responsive");
            }
        shot(sceneSettingsPage_, width == 290 ? "ibl290.bmp" : width == 360 ? "ibl360.bmp" : "ibl700.bmp");
    }
    sceneSettingsPage_->setMinimumWidth(0);
    sceneSettingsPage_->setMaximumWidth(QWIDGETSIZE_MAX);
    answer(QMessageBox::Cancel);
    check(!viewportWorkspace_->closeDocumentTab(sceneSettingsPage_) && !scene.environmentSettings().useIbl &&
              selectedSource() == EnvSource::Texture, "UI-053 cancel draft");
    if (!check(applied(EnvSource::Texture) && materialTextures_.contains(hdr) && materialTextures_.contains(exr)
               && scene.environmentSettings().lightingTexture() == exr, "UI-053 independent linear upload"))
        return false;
    const auto saved = scene.environmentSettings();
    check(s.undo() && !scene.environmentSettings().useIbl && s.redo() && scene.environmentSettings() == saved,
          "UI-053 undo redo");
    const auto path = dir / "Ibl.arcscene";
    if (!check(s.saveSceneAs(path, &error) && s.openScene(path, &error) && scene.environmentSettings() == saved,
               "UI-053 save reopen"))
        return false;
    open();
    selectSource(EnvSource::Sky);
    if (!check(s.enterPlayMode(), "UI-053 play"))
        return false;
    pump();
    open();
    check(!enabled()->isEnabled() && selectedSource() == EnvSource::Texture &&
              !picker()->isEnabled(), "UI-053 runtime value");
    check(s.stopPlayMode(), "UI-053 stop");
    pump();
    check(selectedSource() == EnvSource::Sky && scene.environmentSettings() == saved,
          "UI-053 stop restores draft");
    clearSky();
    check(selectedSource() == EnvSource::None && !sky()->isChecked(), "UI-053 clear shared");
    selectSky(keyOf(hdr));
    selectSource(EnvSource::Texture);
    push("SceneIblClear")->click();
    check(selectedSource() == EnvSource::None && picker()->currentData().toString().isEmpty(),
          "UI-053 clear independent");
    bindMap(exr);
    selectSource(EnvSource::Texture);
    const auto originalExr = assets / "linear.exr";
    const auto hidden = dir / "saved.exr";
    std::filesystem::rename(originalExr, hidden);
    scanAssets();
    pump();
    check(!syncLighting() && picker()->currentData() == keyOf(exr) && selectedSource() == EnvSource::Texture &&
              !apply()->isEnabled(), "UI-053 missing retains UUID");
    selectSource(EnvSource::None);
    check(!apply()->isEnabled() && picker()->isVisible(), "UI-053 inactive repair");
    bindMap(map);
    check(apply()->isEnabled(), "UI-053 replacement");
    auto badExr = bytes(hidden);
    const auto compression = badExr.find("compression");
    if (!check(compression != std::string::npos && compression + 28 < badExr.size(), "UI-053 compression field"))
        return false;
    // EXR attribute name and type are both "compression", followed by the uint32 payload length.
    badExr[compression + 28] = 3;
    if (!Core::writeNewTextFileAtomic(originalExr, badExr, &error))
        return false;
    scanAssets();
    for (int n = 0; n < 75; ++n)
    {
        pump(60);
        processCompletedAssetImports();
        const auto *record = assetRegistry_->find(exr);
        if (record && record->status == Assets::AssetImportStatus::Failed)
            break;
    }
    check(assetRegistry_->find(exr) && assetRegistry_->find(exr)->errorMessage.find("ENV_EXR_COMPRESSION") !=
              std::string::npos && !syncLighting(), "UI-053 compressed EXR rejected");
    std::filesystem::rename(originalExr, dir / "invalid.exr");
    std::filesystem::rename(hidden, originalExr);
    scanAssets();
    if (!check(imported("linear.exr") == exr && syncLighting(), "UI-053 recover EXR"))
        return false;
    bindMap(exr);
    selectSource(EnvSource::Texture);
    if (!check(applied(EnvSource::Texture), "UI-053 restored source"))
        return false;
    const bool icons = renderContext_->entityIconsVisible();
    renderContext_->setEntityIconsVisible(false);
    auto capturePair = [&](const char *tag) {
        if (!check(scene.isAlive(cameraId), "UI-053 camera retained"))
            return;
        viewportWorkspace_->setSplitMode(ViewportWorkspace::SplitMode::SplitRight);
        scene.getComponent<CameraComponent>(cameraId).projectionMode = 0;
        renderContext_->setSpatialViewPreset(SpatialViewPreset::Front);
        pump(540);
        const auto existing = captures.names();
        scene.getComponent<CameraComponent>(cameraId).projectionMode = 1;
        renderContext_->restoreViewportCameraSnapshot(probeCamera);
        pump(720);
        for (auto *view : {viewport_, gameViewport_})
        {
            const auto source = captures.transition(view->viewportId(),existing);
            const auto image = captures.image(source);
            const auto file = QString("ibl-%1-%2").arg(tag, view == viewport_ ? "Scene" : "Game");
            check(!image.isNull() && captures.alias(file,source), "UI-053 GPU capture");
        }
        viewportWorkspace_->setSplitMode(ViewportWorkspace::SplitMode::Tabs);
        open();
    };
    capturePair("exr");
    selectSource(EnvSource::Sky);
    check(applied(EnvSource::Sky) && !sky()->isChecked(), "UI-053 HDR sky hidden");
    capturePair("hdr");
    selectSky(keyOf(map));
    bindMap(map);
    angle()->setValue(0);
    spin("SceneIblIntensity")->setValue(1);
    for (auto mode : {EnvSource::None, EnvSource::Solid, EnvSource::Sky, EnvSource::Texture,
                      EnvSource::Sky, EnvSource::Solid, EnvSource::None})
    {
        selectSource(mode);
        if (mode == EnvSource::Solid)
            spin("EnvironmentAmbientR")->setValue(.75);
        check(applied(mode) && scene.environmentSettings().enabled == (mode == EnvSource::Solid),
              "UI-053 forward reverse");
        capturePair(mode == EnvSource::None ? "off" : mode == EnvSource::Solid ? "solid" :
                    mode == EnvSource::Sky ? "shared" : "independent");
    }
    selectSource(EnvSource::Texture);
    angle()->setValue(-90);
    check(applied(EnvSource::Texture), "UI-053 rotate");
    capturePair("rotated");
    selectSky(skyKey);
    sky()->click();
    check(applied(EnvSource::Texture) && scene.environmentSettings().lightingTexture() == map,
          "UI-053 independent background");
    capturePair("visible");
    reset()->click();
    check(scene.environmentSettings() == Settings{} && s.undo(), "UI-053 reset undo");
    const auto courtyard = assets / "Scenes/courtyard-on.arcscene";
    if (std::filesystem::exists(courtyard))
    {
        if (!check(s.openScene(courtyard, &error), "UI-053 open courtyard"))
            return false;
        open();
        cameraId = {};
        for (auto e : scene.entities())
            if (scene.hasComponent<CameraComponent>(e) && scene.getComponent<CameraComponent>(e).primary)
                cameraId = e;
        const auto original = scene.environmentSettings();
        if (!check(scene.isAlive(cameraId) && original.source() == EnvSource::Texture &&
                       original.ibl.intensity == .28f && syncLighting(), "UI-053 sample B ready"))
            return false;
        capturePair("courtyardOn");
        selectSource(EnvSource::None);
        auto off = original;
        off.setSource(EnvSource::None);
        check(applied(EnvSource::None) && scene.environmentSettings() == off, "UI-053 sample B only source");
        capturePair("courtyardOff");
        check(s.undo() && scene.environmentSettings() == original, "UI-053 sample B undo");
    }
    renderContext_->setEntityIconsVisible(icons);
}
