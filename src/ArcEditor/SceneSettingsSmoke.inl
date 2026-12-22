// Included only in runLightingSmoke's isolated ui9O project.
{
    using Settings = Arc::Scene::EnvironmentSettings;
    auto spin = [&](const char *name) { return sceneSettingsPage_->findChild<QDoubleSpinBox *>(name); };
    auto push = [&](const char *name) { return sceneSettingsPage_->findChild<QPushButton *>(name); };
    auto enabled = [&] { return sceneSettingsPage_->findChild<QComboBox *>("EnvironmentEnabled"); };
    using EnvSource = Arc::Scene::EnvironmentSource;
    auto selectedSource = [&] { return static_cast<EnvSource>(enabled()->currentData().toInt()); };
    auto selectSource = [&](EnvSource source) {
        enabled()->setCurrentIndex(enabled()->findData(static_cast<int>(source)));
    };
    auto intensity = [&] { return spin("EnvironmentAmbientIntensity"); };
    auto apply = [&] { return push("SceneEnvironmentApply"); };
    auto reset = [&] { return push("SceneEnvironmentReset"); };
    using Mapping = Arc::Scene::ToneMapping;
    auto background = [&] { return sceneSettingsPage_->findChild<QCheckBox *>("SceneBackgroundOverride"); };
    auto color = [&](int i) {
        return sceneSettingsPage_->findChild<QDoubleSpinBox *>(QString("SceneBackgroundColor_") +
                                                               QString("RGB").mid(i, 1));
    };
    auto exposure = [&] { return spin("SceneExposureEV"); };
    auto mapping = [&] { return sceneSettingsPage_->findChild<QComboBox *>("SceneToneMapping"); };
    auto setMapping = [&](Mapping value) {
        mapping()->setCurrentIndex(mapping()->findData(static_cast<int>(value)));
    };
    auto open = [&] {
        entry->click();
        pump();
    };
    auto answer = [this](QMessageBox::StandardButton choice) {
        QTimer::singleShot(15, this, [this, choice] {
            if (auto *prompt = findChild<QMessageBox *>("DocumentDraftPrompt"))
                prompt->button(choice)->click();
        });
    };
    open();
    auto *firstPage = workspaceTabs_->currentWidget();
    entry->click();
    if (!check(firstPage && firstPage == sceneSettingsPage_ && workspaceTabs_->count() == 3 &&
                   !inspectorPanel_->findChild<QWidget *>("ScenePhysicsSettings"),
               "9T unique empty page"))
        return false;
    if (!check(viewportWorkspace_->closeDocumentTab(firstPage) && !sceneSettingsPage_, "9T synchronous clear"))
        return false;
    entry->click();
    if (!check(firstPage != sceneSettingsPage_ && sceneSettingsPage_ == workspaceTabs_->currentWidget(),
               "9T immediate reopen"))
        return false;
    intensity()->setValue(7);
    answer(QMessageBox::Cancel);
    check(!viewportWorkspace_->closeDocumentTab(sceneSettingsPage_) && intensity()->value() == 7,
          "9T cancel close");
    answer(QMessageBox::Cancel);
    const auto oldDocument = s.documentGeneration();
    createNewScene();
    if (!check(s.documentGeneration() == oldDocument && sceneSettingsPage_ && intensity()->value() == 7,
               "9T cancel scene switch"))
        return false;
    answer(QMessageBox::Discard);
    createNewScene();
    if (!check(!sceneSettingsPage_ && s.documentGeneration() != oldDocument, "9T discard and change scene"))
        return false;
    open();
    if (!check(enabled() && intensity() && apply() && reset() && scene.entityCount() == 0 &&
                   s.selectedEntities().empty() && selectedSource() == EnvSource::None && !apply()->isEnabled() &&
                   !push("SceneGravityToggle")->isChecked(),
               "9T empty defaults"))
        return false;
    if (!check(background() && !background()->isChecked() && exposure() && exposure()->minimum() == -10 &&
                   exposure()->maximum() == 10 && exposure()->value() == 0 && mapping() &&
                   mapping()->count() == 2 && mapping()->currentData().toInt() == static_cast<int>(Mapping::None),
               "9U display defaults"))
        return false;
    for (int i = 0; i < 3; ++i)
        if (!check(color(i) && !color(i)->isEnabled() && color(i)->minimum() == 0 && color(i)->maximum() == 1 &&
                       std::abs(color(i)->value() - Settings{}.display.backgroundColor[i]) < 1e-6,
                   "9U display RGB range and defaults"))
            return false;
    exposure()->setValue(-3.75);
    reset()->click();
    check(!s.isDirty() && s.commandHistory().undoCount() == 0 && exposure()->value() == 0, "9U reset draft only");
    const auto history = s.commandHistory().undoCount();
    selectSource(EnvSource::Solid);
    spin("EnvironmentAmbientR")->setValue(7.25);
    spin("EnvironmentAmbientG")->setValue(0.75);
    spin("EnvironmentAmbientB")->setValue(1000);
    intensity()->setValue(0);
    push("SceneGravityToggle")->click();
    workspaceTabs_->setCurrentWidget(viewport_);
    open();
    check(push("SceneGravityToggle")->isChecked() && intensity()->value() == 0,
          "9T category and tab retain draft");
    push("SceneEnvironmentToggle")->click();
    const Settings black{{7.25f, .75f, 1000}, 0, true};
    check(scene.environmentSettings() == Settings{} && intensity()->value() == 0 && !s.isDirty(),
          "9T collapse preserves draft");
    apply()->click();
    pump();
    apply()->click();
    check(scene.environmentSettings() == black && scene.entityCount() == 0 && s.selectedEntities().empty() &&
              s.commandHistory().undoCount() == history + 1 && s.undo() &&
              scene.environmentSettings() == Settings{} && s.redo() && scene.environmentSettings() == black,
          "9T HDR black one undo redo");
    pump();
    selectSource(EnvSource::None);
    apply()->click();
    auto disabled = black;
    disabled.enabled = false;
    check(scene.environmentSettings() == disabled, "9T disabled retains values");
    const auto displayHistory = s.commandHistory().undoCount();
    background()->click();
    for (int i = 0; i < 3; ++i)
    {
        color(i)->setValue(1);
        check(color(i)->isEnabled() && color(i)->value() == 1, "9U RGB upper");
        color(i)->setValue(0);
        check(color(i)->value() == 0, "9U RGB lower");
    }
    color(1)->setValue(.625);
    color(2)->setValue(1);
    exposure()->setValue(-10);
    setMapping(Mapping::Reinhard);
    background()->click();
    check(!color(1)->isEnabled() && exposure()->isEnabled() && mapping()->isEnabled() && selectedSource() == EnvSource::None,
          "9U independent controls");
    apply()->click();
    auto savedDisplay = disabled;
    savedDisplay.display = {false, {0, .625f, 1}, -10, Mapping::Reinhard};
    check(scene.environmentSettings() == savedDisplay && s.commandHistory().undoCount() == displayHistory + 1 &&
              s.undo() && scene.environmentSettings() == disabled && s.redo() &&
              scene.environmentSettings() == savedDisplay,
          "9U display only disabled undo redo");
    background()->click();
    check(color(1)->value() == .625 && color(2)->value() == 1, "9U override restores channels");
    exposure()->setValue(10);
    setMapping(Mapping::None);
    apply()->click();
    disabled.display = {true, {0, .625f, 1}, 10, Mapping::None};
    check(scene.environmentSettings() == disabled, "9U exposure independent of mapping");
    intensity()->setValue(5);
    apply()->click();
    check(scene.environmentSettings().display == disabled.display && s.undo() &&
              scene.environmentSettings() == disabled,
          "9U ambient only preserves display");
    push("SceneGravityToggle")->click();
    auto *gravity = spin("JoltGravity_1");
    gravity->setValue(-4);
    QMetaObject::invokeMethod(gravity, "editingFinished");
    pump();
    auto *box = spin("Box2DGravity_0");
    box->setValue(3);
    QMetaObject::invokeMethod(box, "editingFinished");
    check(scene.physicsSettings().box2DGravity.x == 3 && s.undo() && scene.physicsSettings().box2DGravity.x != 3 &&
              s.redo() && box->value() == 3,
          "9T Box2D undo redo");
    auto left = [&](QWidget *field) { return field->mapTo(sceneSettingsPage_, QPoint()).x(); };
    check(left(box) == left(spin("JoltGravity_0")) && left(spin("Box2DGravity_1")) == left(gravity) &&
              !apply()->isVisible(),
          "9U physics axis alignment and footer hidden");
    auto checkPartition = [&](bool compact) {
        auto *page = sceneSettingsPage_.data();
        auto *nav = page->findChild<QWidget *>("SceneSettingsNavigation");
        auto *body = page->findChild<QWidget *>("SceneSettingsContent");
        if (!check(nav && body && nav->pos() == QPoint() && nav->property("compact").toBool() == compact,
                   "39.5 navigation origin"))
            return;
        const auto image = page->grab().toImage();
        const auto scale = image.devicePixelRatio();
        const int x = compact ? image.width() - 4 : qRound(nav->width() * scale);
        const int y = compact ? qRound(nav->height() * scale) : image.height() - 4;
        auto sample = [&](int offset) {
            return image.pixelColor(compact ? x : x + offset, compact ? y + offset : y).rgb();
        };
        const bool fills =
            compact ? nav->width() == page->width() && body->y() == nav->height() && body->width() == page->width()
                    : nav->width() == 128 && nav->height() == page->height() && body->x() == 128 &&
                          body->width() + 128 == page->width();
        check(fills && body->geometry().bottom() == page->height() - 1, "39.5 flush edges");
        spdlog::info("39.5 {}x{} nav {}x{} edge {:06x}/{:06x}/{:06x}", page->width(), page->height(), nav->width(),
                     nav->height(), sample(-4) & 0xffffff, sample(-1) & 0xffffff, sample(2) & 0xffffff);
        check(sample(-4) == Theme::color(Theme::Colors::bgChrome).rgb() &&
                  sample(-1) == Theme::color(Theme::Colors::borderSubtle).rgb() &&
                  sample(2) == Theme::color(Theme::Colors::bgPanel).rgb(),
              "39.5 chrome divider panel");
        for (auto *button : nav->findChildren<QPushButton *>())
        {
            const auto center = button->mapTo(page, button->rect().center());
            check(image.pixelColor(compact ? qRound(center.x() * scale) : x - 1,
                                   compact ? y - 1 : qRound(center.y() * scale))
                          .rgb() == Theme::color(Theme::Colors::borderSubtle).rgb(),
                  "39.5 continuous divider");
        }
    };
    shot(sceneSettingsPage_, "physics.bmp");
    checkPartition(false);
    push("SceneEnvironmentToggle")->click();
    exposure()->setValue(-1.75);
    reset()->click();
    pump();
    check(scene.environmentSettings() == Settings{} && scene.physicsSettings().joltGravity.y == -4 && s.undo() &&
              scene.environmentSettings() == disabled && s.redo(),
          "9T reset independent of gravity");
    pump();
    const auto a = scene.createEntity("Sunrise"), b = scene.createEntity("Dusk");
    scene.addComponent<CameraComponent>(a);
    const auto cameraColor = scene.getComponent<CameraComponent>(a).clearColor;
    const auto mixedHistory = s.commandHistory().undoCount();
    selectSource(EnvSource::Solid);
    background()->click();
    color(0)->setValue(.12);
    color(1)->setValue(.21);
    color(2)->setValue(.32);
    exposure()->setValue(-1.25);
    setMapping(Mapping::Reinhard);
    intensity()->setValue(2.5);
    spin("EnvironmentAmbientR")->setValue(.125);
    select(a);
    check(s.selectEntities({a, b}), "9T multi select");
    pump();
    check(workspaceTabs_->currentWidget() == sceneSettingsPage_ &&
              !inspectorPanel_->findChild<QWidget *>("SceneEnvironmentFields"),
          "9T multi stays on central page");
    const auto selection = s.selectedEntities();
    open();
    if (!check(intensity() && intensity()->value() == 2.5 && selectedSource() == EnvSource::Solid, "9T draft across selections"))
        return false;
    entry->setFocus();
    for (auto key : {Qt::Key_Delete, Qt::Key_F2})
    {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
        QApplication::sendEvent(entry, &press);
    }
    apply()->click();
    pump();
    check(scene.entityCount() == 2 && s.selectedEntities() == selection && selection.size() == 2 &&
              scene.environmentSettings().ambientIntensity == 2.5f,
          "9T multi unchanged");
    const auto mixed = scene.environmentSettings();
    check(mixed.enabled && mixed.display.overrideBackground && mixed.display.exposureEV == -1.25f &&
              mixed.display.toneMapping == Mapping::Reinhard &&
              s.commandHistory().undoCount() == mixedHistory + 1 && s.undo() &&
              scene.environmentSettings() == Settings{} && s.redo() && scene.environmentSettings() == mixed,
          "9U mixed one undo redo");
    reset()->click();
    check(scene.environmentSettings() == Settings{} && scene.physicsSettings().joltGravity.y == -4 &&
              scene.getComponent<CameraComponent>(a).clearColor == cameraColor && s.undo() &&
              scene.environmentSettings() == mixed,
          "9U full reset keeps camera and gravity");
    shot(hierarchyDock_, "entry.bmp");
    shot(sceneSettingsPage_, "environment.bmp");
    checkPartition(false);
    shot(workspaceTabs_, "tabs.bmp");
    shot(this, "workbench.bmp");
    const auto normal = size();
    resize(normal.width() + 440, normal.height() + 100);
    pump();
    check(left(intensity()) == left(exposure()) && left(exposure()) == left(mapping()) &&
              left(color(0)) == left(spin("EnvironmentAmbientR")) &&
              left(color(1)) == left(spin("EnvironmentAmbientG")),
          "9U aligned display rows");
    checkPartition(false);
    shot(workspaceTabs_, "wide.bmp");
    push("SceneGravityToggle")->click();
    shot(workspaceTabs_, "widePhysics.bmp");
    checkPartition(false);
    push("SceneEnvironmentToggle")->click();
    resize(normal);
    pump();
    exposure()->setValue(-2.25);
    push("SceneEnvironmentToggle")->setFocus(Qt::TabFocusReason);
    shot(sceneSettingsPage_, "keyboard.bmp");
    background()->setFocus(Qt::TabFocusReason);
    auto keyToggle = [&] {
        QKeyEvent down(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
        QKeyEvent up(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
        QApplication::sendEvent(background(), &down);
        QApplication::sendEvent(background(), &up);
    };
    keyToggle();
    check(!background()->isChecked() && !color(0)->isEnabled() && exposure()->isEnabled(),
          "9U keyboard override off");
    shot(sceneSettingsPage_, "saved.bmp");
    keyToggle();
    check(background()->isChecked() && color(0)->isEnabled() && color(0)->value() == .12,
          "9U keyboard restores RGB");
    for (int w : {290, 360})
    {
        sceneSettingsPage_->setFixedWidth(w);
        pump();
        open();
        for (auto *scroll : sceneSettingsPage_->findChildren<QScrollArea *>())
            if (scroll->isVisible())
                check(scroll->horizontalScrollBar()->maximum() == 0, "9T no overflow");
        check(sceneSettingsPage_->width() == w && intensity()->width() >= 96 &&
                  spin("EnvironmentAmbientB")->width() >= 82,
              "9T narrow values");
        checkPartition(true);
        shot(sceneSettingsPage_, w == 290 ? "environment290.bmp" : "environment360.bmp");
        for (auto *scroll : sceneSettingsPage_->findChildren<QScrollArea *>())
            if (scroll->isVisible())
            {
                auto *bar = scroll->verticalScrollBar();
                const int footerY = apply()->mapTo(sceneSettingsPage_, QPoint()).y();
                bar->setValue(bar->maximum());
                pump();
                check(footerY == apply()->mapTo(sceneSettingsPage_, QPoint()).y() &&
                          !mapping()->visibleRegion().isEmpty() &&
                          mapping()->mapTo(sceneSettingsPage_, QPoint(0, mapping()->height())).y() < footerY,
                      "9U fixed footer clear of last field");
                check(scroll->horizontalScrollBar()->maximum() == 0 && exposure()->width() >= 95 &&
                          color(2)->width() >= 82 && !apply()->visibleRegion().isEmpty(),
                      "9U narrow actions and exposure");
                shot(sceneSettingsPage_, w == 290 ? "display290.bmp" : "display360.bmp");
                auto *originalField = exposure();
                originalField->setFocus(Qt::TabFocusReason);
                pump();
                auto *originalFocus = sceneSettingsPage_->window()->focusWidget();
                const int originalOffset = bar->value();
                for (int pass = 0; pass < 2; ++pass)
                {
                    sceneSettingsPage_->setFixedWidth(700);
                    pump();
                    checkPartition(false);
                    sceneSettingsPage_->setFixedWidth(w);
                    pump();
                    checkPartition(true);
                    check(exposure() == originalField && exposure()->value() == -2.25 &&
                              push("SceneEnvironmentToggle")->isChecked() && originalFocus &&
                              originalFocus == sceneSettingsPage_->window()->focusWidget() &&
                              bar->value() == originalOffset,
                          "39.5 retain focus scroll draft and category");
                }
                bar->setValue(0);
            }
        push("SceneGravityToggle")->click();
        pump();
        check(left(spin("Box2DGravity_0")) == left(spin("JoltGravity_0")) &&
                  left(spin("Box2DGravity_1")) == left(spin("JoltGravity_1")) && !apply()->isVisible(),
              "9U narrow physics aligned");
        checkPartition(true);
        shot(sceneSettingsPage_, w == 290 ? "physics290.bmp" : "physics360.bmp");
        push("SceneEnvironmentToggle")->click();
    }
    sceneSettingsPage_->setMinimumWidth(0);
    sceneSettingsPage_->setMaximumWidth(QWIDGETSIZE_MAX);
    exposure()->setValue(-4.5);
    check(s.undo(), "9T concurrent change");
    apply()->click();
    pump();
    check(!apply()->isEnabled() && scene.environmentSettings() == Settings{} && exposure()->value() == -4.5,
          "9T stale baseline rejected");
    auto *reload = sceneSettingsPage_->findChild<QPushButton *>("SceneEnvironmentReload");
    if (!check(reload && reload->isVisible(), "9T reload offered"))
        return false;
    answer(QMessageBox::Apply);
    if (!check(!viewportWorkspace_->closeDocumentTab(sceneSettingsPage_) && sceneSettingsPage_,
               "9T conflict blocks close"))
        return false;
    reload->click();
    check(intensity()->value() == 1, "9T reload current");
    auto sky = [&] { return sceneSettingsPage_->findChild<QCheckBox *>("SceneSkyboxEnabled"); };
    auto shadow = [&] { return sceneSettingsPage_->findChild<QCheckBox *>("SceneShadowEnabled"); };
    auto texture = [&] { return sceneSettingsPage_->findChild<QComboBox *>("SceneSkyboxTexture"); };
    auto rotation = [&] { return spin("SceneSkyboxRotation"); };
    auto distanceField = [&] { return spin("SceneShadowDistance"); };
    auto bias = [&] { return spin("SceneShadowBias"); };
    auto lightSource = [&] { return sceneSettingsPage_->findChild<QLabel *>("SceneShadowSource"); };
    auto skyStatus = [&] { return sceneSettingsPage_->findChild<QLabel *>("SceneSkyboxStatus"); };
    auto clearSky = [&] { push("SceneSkyboxClear")->click(); };
    auto outdoorShot = [&](const char *name) {
        for (auto *scroll : sceneSettingsPage_->findChildren<QScrollArea *>())
            if (scroll->isVisible())
            {
                auto *bar = scroll->verticalScrollBar();
                bar->setValue(sky()->mapTo(scroll->widget(), QPoint()).y() - 32);
                pump();
                check(scroll->horizontalScrollBar()->maximum() == 0 && texture()->width() >= 128 &&
                          !apply()->visibleRegion().isEmpty(),
                      "9V outdoor layout");
            }
        shot(sceneSettingsPage_, name);
    };
    if (!check(sky() && shadow() && texture() && rotation() && bias() && distanceField() && lightSource() &&
                   !sky()->isEnabled() && !sky()->isChecked() && !shadow()->isChecked() &&
                   rotation()->value() == 0 && distanceField()->value() == 30 && bias()->value() == 1,
               "9V defaults"))
        return false;
    const auto panorama = projectContext_.assetsPath() / "Panorama.bmp";
    auto makePanorama = [&](int phase) {
        QImage pixels(256, 128, QImage::Format_RGB32);
        for (int y = 0; y < pixels.height(); ++y)
            for (int x = 0; x < pixels.width(); ++x)
                pixels.setPixelColor(x, y, QColor::fromHsv((phase + x * 360 / 256) % 360, 135, 230 - y));
        return pixels.save(QString::fromStdWString(panorama.wstring()));
    };
    if (!check(!std::filesystem::exists(panorama) && makePanorama(0), "9V isolated panorama"))
        return false;
    scanAssets();
    if (!check(waitReady() && assetRegistry_->find("Panorama.bmp"), "9V imported panorama"))
        return false;
    const auto skyId = assetRegistry_->find("Panorama.bmp")->id;
    const auto skyKey = QString::fromStdString(skyId.toString());
    const auto otherKey = QString::fromStdString(assetRegistry_->find("Test0.bmp")->id.toString());
    auto selectSky = [&](QString key) { texture()->setCurrentIndex(texture()->findData(key)); };
    auto *files = assetsPanel_->findChild<QListView *>("AssetsContentView");
    if (!check(files != nullptr, "9V assets projection"))
        return false;
    auto deliver = [&](QMimeData &data) {
        QDragEnterEvent enter({4, 4}, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(texture(), &enter);
        if (!enter.isAccepted())
            return false;
        QDropEvent event(QPointF(4, 4), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(texture(), &event);
        return event.isAccepted();
    };
    auto drop = [&](QString single, QString plural, bool folder = false, bool external = false) {
        QMimeData data;
        if (!external)
            data.setProperty("arcAssetProjection", QVariant::fromValue(QPointer<QObject>(files)));
        if (!single.isEmpty())
            data.setData("application/x-arc-asset-uuid", single.toUtf8());
        if (!plural.isEmpty())
            data.setData("application/x-arc-asset-uuids", plural.toUtf8());
        if (folder)
            data.setData("application/x-arc-asset-folders", "Textures");
        return deliver(data);
    };
    auto *filter = assetsPanel_->findChild<QLineEdit *>("AssetsSearch");
    filter->setText("Panorama.bmp");
    pump();
    bool delivered = false;
    for (int row = 0; row < files->model()->rowCount(); ++row)
    {
        auto index = files->model()->index(row, 0);
        if (index.data(Qt::UserRole + 2).toString() != skyKey)
            continue;
        std::unique_ptr<QMimeData> data(files->model()->mimeData({index}));
        delivered = data && deliver(*data);
        break;
    }
    check(delivered && texture()->currentData() == skyKey, "9V Assets model drag");
    filter->clear();
    selectSky(otherKey);
    check(texture()->currentData() == otherKey && !sky()->isChecked() && sky()->isEnabled(),
          "9V non panorama accepted");
    check(!drop(skyKey, skyKey + "\n" + otherKey) && !drop(skyKey, otherKey) && !drop(skyKey, skyKey, true) &&
              !drop(skyKey, skyKey, false, true) && !drop(QString::fromStdString(id.toString()), {}) &&
              !drop("invalid", {}) && texture()->currentData() == otherKey,
          "9V reject mixed external folder multi wrong type");
    check(drop(skyKey, {}) && drop({}, otherKey) && drop(skyKey, skyKey) && texture()->currentData() == skyKey &&
              !sky()->isChecked() && texture()->toolTip().contains("Panorama.bmp"),
          "9V single and dual drag");
    sky()->click();
    shadow()->click();
    rotation()->setValue(-360);
    distanceField()->setValue(1);
    bias()->setValue(0);
    check(rotation()->value() == -360 && distanceField()->value() == 1 && bias()->value() == 0 &&
              lightSource()->isVisible() &&
              lightSource()->text() ==
                  I18n::translate("An enabled directional light with positive intensity is required."),
          "9V lower bounds no source");
    rotation()->setValue(360);
    distanceField()->setValue(1000);
    bias()->setValue(8);
    auto outdoorHistory = s.commandHistory().undoCount();
    apply()->click();
    const auto outdoor = scene.environmentSettings();
    if (!check(!outdoor.enabled && outdoor.sky.enabled && outdoor.sky.texture == skyId &&
                   outdoor.sky.rotationDegrees == 360 && outdoor.shadows.enabled &&
                   outdoor.shadows.distance == 1000 && outdoor.shadows.bias == 8 &&
                   s.commandHistory().undoCount() == outdoorHistory + 1 && s.undo() &&
                   scene.environmentSettings() == Settings{} && s.redo() &&
                   scene.environmentSettings() == outdoor && syncLighting() && materialTextures_.contains(skyId),
               "9V no light apply undo redo resident"))
        return false;
    const auto sunrise = scene.createEntity("Key"), sunset = scene.createEntity("Key");
    const auto low = sunrise.id < sunset.id ? sunrise : sunset;
    const auto high = low == sunrise ? sunset : sunrise;
    scene.addComponent<Light>(high);
    scene.addComponent<Light>(low);
    syncSceneSettings();
    check(lightSource()->text().contains(QString::fromStdString(low.id.toString()).left(8)),
          "9V automatic UUID order");
    scene.getComponent<Light>(low).intensity = 0;
    syncSceneSettings();
    check(lightSource()->text().contains(QString::fromStdString(high.id.toString()).left(8)),
          "9V skip zero intensity");
    scene.getComponent<Light>(low).intensity = 1;
    scene.getComponent<Light>(low).enabled = false;
    syncSceneSettings();
    check(lightSource()->text().contains("Key"), "9V skip disabled");
    scene.getComponent<Light>(low).enabled = true;
    syncSceneSettings();
    outdoorShot("outdoor.bmp");
    for (int w : {290, 360})
    {
        sceneSettingsPage_->setFixedWidth(w);
        pump();
        outdoorShot(w == 290 ? "outdoor290.bmp" : "outdoor360.bmp");
    }
    sceneSettingsPage_->setMinimumWidth(0);
    sceneSettingsPage_->setMaximumWidth(QWIDGETSIZE_MAX);
    pump();
    sky()->click();
    shadow()->click();
    apply()->click();
    check(!scene.environmentSettings().sky.enabled && scene.environmentSettings().sky.texture == skyId &&
              !scene.environmentSettings().shadows.enabled && distanceField()->value() == 1000 &&
              rotation()->value() == 360 && syncLighting() && materialTextures_.contains(skyId),
          "9V disabled dependency retained");
    sky()->click();
    const auto hiddenSky = dir / "DetachedSky.bmp";
    if (std::filesystem::exists(hiddenSky))
        return false;
    std::filesystem::rename(panorama, hiddenSky);
    scanAssets();
    check(!apply()->isEnabled() && !syncLighting() && skyStatus()->text().contains(skyKey) &&
              texture()->currentData() == skyKey,
          "9V missing blocks new enable");
    outdoorShot("missing.bmp");
    clearSky();
    check(!sky()->isChecked() && texture()->currentData().toString().isEmpty() && rotation()->value() == 360 &&
              scene.environmentSettings().sky.texture == skyId,
          "9V clear draft only");
    apply()->click();
    check(!scene.environmentSettings().sky.texture.isValid() && s.undo(), "9V missing clear undo");
    selectSky(otherKey);
    check(texture()->currentData() == otherKey && apply()->isEnabled(), "9V replace missing");
    std::filesystem::rename(hiddenSky, panorama);
    scanAssets();
    if (!check(waitReady() && assetRegistry_->find("Panorama.bmp")->id == skyId &&
                   texture()->currentData() == otherKey,
               "9V recovery keeps draft"))
        return false;
    selectSky(skyKey);
    const auto hash = assetRegistry_->find(skyId)->contentHash;
    texture()->showPopup();
    pump();
    const int listed = texture()->count();
    syncSceneSettings(true);
    check(texture()->view()->isVisible() && texture()->count() == listed && texture()->currentData() == skyKey,
          "9V deferred open popup refresh");
    texture()->hidePopup();
    pump();
    if (!makePanorama(90))
        return false;
    scanAssets();
    check(waitReady() && assetRegistry_->find(skyId)->contentHash != hash && texture()->currentData() == skyKey &&
              materialTextures_.contains(skyId) && !skyStatus()->isVisible(),
          "9V same UUID reimport");
    reset()->click();
    check(scene.environmentSettings() == Settings{} && scene.isAlive(low) && scene.isAlive(high) &&
              assetRegistry_->find(skyId) && scene.physicsSettings().joltGravity.y == -4 &&
              scene.getComponent<CameraComponent>(a).clearColor == cameraColor,
          "9V reset preserves lights camera physics and texture");
    selectSky(skyKey);
    apply()->click();
    const auto beforePlay = scene.environmentSettings();
    check(beforePlay.sky.texture == skyId && !beforePlay.sky.enabled, "9V prebind for Lua");
    const auto luaId = writeAsset("Scripts/Ambient.lua", R"(
return {
    on_create=function()
        local env=Scene.environment
        assert(not env.is_enabled())
        assert(env.get_skybox_texture()~="" and env.set_skybox_enabled(true))
        assert(env.set_skybox_rotation(91) and env.set_shadow_enabled(true))
        assert(env.set_shadow_distance(42) and env.set_shadow_bias(1.75))
        assert(env.set_background_color(0.25,0.5,0.75) and env.is_background_overridden())
        assert(env.set_exposure_ev(-2) and env.set_tone_mapping("reinhard") and not env.is_enabled())
        assert(env.set_ambient_color(2.5,0.25,0.5))
    end,
    update=function()
        local env=Scene.environment
        local nextSky=not env.is_skybox_enabled()
        assert(env.set_skybox_enabled(nextSky) and env.set_shadow_enabled(nextSky))
        assert(env.set_skybox_rotation(nextSky and 91 or -12))
        assert(env.set_shadow_distance(nextSky and 42 or 17) and env.set_shadow_bias(nextSky and 1.75 or 0))
        if env.is_background_overridden() then
            assert(env.set_background_override(false) and env.get_background_color().b==0.75)
            assert(env.set_exposure_ev(-2) and env.set_tone_mapping("none"))
        else
            assert(env.set_background_color(0.25,0.5,0.75))
            assert(env.set_exposure_ev(2) and env.set_tone_mapping("reinhard"))
        end
        assert(env.set_ambient_intensity(env.get_ambient_intensity()+0.125))
    end
})");
    pump(650);
    ScriptComponent driver;
    driver.scriptAsset = luaId;
    scene.addComponent<ScriptComponent>(a, driver);
    check(s.saveSceneAs(dir / "Day.arcscene", &error), "9T clean before play");
    intensity()->setValue(3.25);
    exposure()->setValue(-.75);
    rotation()->setValue(38);
    const auto savedHistory = s.commandHistory().undoCount();
    if (!check(s.enterPlayMode(), "9T enter play"))
        return false;
    pump(450);
    open();
    if (!check(s.runtimeScene() && selectedSource() == EnvSource::Solid && !enabled()->isEnabled() &&
                   !intensity()->isEnabled() && !apply()->isEnabled() && !reset()->isEnabled() &&
                   spin("EnvironmentAmbientR")->value() == 2.5,
               "9T Lua read only"))
        return false;
    const double start = intensity()->value();
    pump(550);
    check(intensity()->value() > start, "9T live polling");
    check(s.pausePlayMode(), "9T pause");
    pump();
    const double paused = intensity()->value();
    stepAction_->trigger();
    check(intensity()->value() == paused + .125 &&
              intensity()->value() == s.runtimeScene()->environmentSettings().ambientIntensity,
          "9T paused step immediate");
    for (int step = 0; step < 2; ++step)
    {
        const bool on = background()->isChecked();
        check(!background()->isEnabled() && !exposure()->isEnabled() && !mapping()->isEnabled() &&
                  color(2)->value() == .75 && exposure()->value() == (on ? 2 : -2) &&
                  mapping()->currentData().toInt() == static_cast<int>(on ? Mapping::Reinhard : Mapping::None),
              "9U Lua display read only");
        const bool skyOn = sky()->isChecked();
        check(!sky()->isEnabled() && !texture()->isEnabled() && !shadow()->isEnabled() &&
                  texture()->currentData() == skyKey && shadow()->isChecked() == skyOn &&
                  rotation()->value() == (skyOn ? 91 : -12) && distanceField()->value() == (skyOn ? 42 : 17) &&
                  bias()->value() == (skyOn ? 1.75 : 0),
              "9V Lua read only");
        if (skyOn)
            outdoorShot("outdoorRuntime.bmp");
        if (on)
            shot(sceneSettingsPage_, "runtime.bmp");
        stepAction_->trigger();
        check(sky()->isChecked() != skyOn, "9V Lua sky step");
        check(background()->isChecked() != on && color(2)->value() == .75, "9U Lua override and preserve");
    }
    if (!sky()->isChecked())
        stepAction_->trigger();
    viewportWorkspace_->setSplitMode(ViewportWorkspace::SplitMode::SplitRight);
    pump(400);
    check(syncLighting() && materialTextures_.contains(skyId) &&
              s.runtimeScene()->environmentSettings().sky.enabled && !scene.environmentSettings().sky.enabled,
          "9V split runtime sky edit fallback");
    check(renderContext_->hasAssetTexture(skyId) && viewport_->isVisible() && gameViewport_->isVisible(),
          "9V texture uploaded in split");
    viewportWorkspace_->setSplitMode(ViewportWorkspace::SplitMode::Tabs);
    open();
    check(s.stopPlayMode(), "9T stop");
    pump(350);
    check(!s.isDirty() && s.commandHistory().undoCount() == savedHistory &&
              scene.environmentSettings() == beforePlay && rotation()->value() == 38 && !sky()->isChecked() &&
              enabled()->isEnabled() && !intensity()->isEnabled() && intensity()->value() == 3.25 && exposure()->value() == -.75 &&
              !background()->isChecked() && selectedSource() == EnvSource::None,
          "9T stop isolated");

    answer(QMessageBox::Apply);
    if (!check(viewportWorkspace_->closeDocumentTab(sceneSettingsPage_) && !sceneSettingsPage_ && s.isDirty() &&
                   scene.environmentSettings().ambientIntensity == 3.25f && s.saveScene(&error) &&
                   s.openScene(dir / "Day.arcscene", &error) &&
                   scene.environmentSettings().display.exposureEV == -.75f &&
                   scene.environmentSettings().sky.rotationDegrees == 38 &&
                   scene.environmentSettings().ambientIntensity == 3.25f &&
                   scene.physicsSettings().joltGravity.y == -4,
               "9T apply close save reopen"))
        return false;
    open();
    const auto prefabFile = dir / "Settings.arcprefab";
    const auto prefab = Prefab::capture(scene, b, error);
    if (!check(prefab && PrefabSerializer::save(*prefab, prefabFile, error), "9T prefab fixture"))
        return false;
    intensity()->setValue(6);
    auto *boundPage = sceneSettingsPage_.data();
    check(!s.openScene(dir / "Missing.arcscene", &error) && sceneSettingsPage_ == boundPage &&
              intensity()->value() == 6,
          "9T failed load retains draft");
    answer(QMessageBox::Discard);
    if (!check(maybeSaveDocument() && s.openScene(prefabFile, &error) && !sceneSettingsPage_, "9T enter prefab"))
        return false;
    open();
    push("SceneGravityToggle")->click();
    check(!enabled()->isEnabled() && !reset()->isEnabled() && !apply()->isEnabled() &&
              !spin("Box2DGravity_0")->isEnabled() && !s.isDirty(),
          "9T prefab isolated");
    if (!check(s.openScene(dir / "Day.arcscene", &error), "9T leave prefab"))
        return false;
    open();
    auto bytes = [](const std::filesystem::path &path) {
        std::ifstream stream(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    {
        const std::string original = "ARC_SCENE 23\nname \"Ambient only\"\nphysics 0 -9 0 0 -9 0\nambient 1 "
                                     "0.123456791 4 0.5 2\nentity_count 0\n";
        const auto path = dir / "Legacy23.arcscene";
        if (!check(Core::writeNewTextFileAtomic(path, original, &error) && s.openScene(path, &error),
                   "9U v23 ambient-only fixture"))
            return false;
        open();
        const auto originalSettings = scene.environmentSettings();
        check(bytes(path) == original && !s.isDirty() && originalSettings.enabled &&
                  originalSettings.ambientIntensity == 2 && originalSettings.ambientColor.r == .123456791f &&
                  originalSettings.display == DisplaySettings{},
              "9U v23 read-only open");
        background()->click();
        color(1)->setValue(.625);
        exposure()->setValue(1.125);
        setMapping(Mapping::Reinhard);
        apply()->click();
        auto expected = originalSettings;
        expected.display = {true, {.08f, .625f, .11f}, 1.125f, Mapping::Reinhard};
        const auto backup = path.string() + ".pre-v23-to-v" + std::to_string(SceneSerializer::currentVersion);
        check(scene.environmentSettings() == expected && s.saveScene(&error) && bytes(backup) == original &&
                  bytes(path).starts_with("ARC_SCENE " + std::to_string(SceneSerializer::currentVersion) + "\n") &&
                  s.openScene(path, &error) && scene.environmentSettings() == expected,
              "9U v23 precision backup reopen");
        open();
    }
    {
        const std::string original = "ARC_SCENE 24\nname \"Display only\"\nphysics 0 -9 0 0 -9 0\nambient 1 0.25 "
                                     "2 3 4\ndisplay 1 0.5 0.25 0.75 -1.5 1\nentity_count 0\n";
        const auto path = dir / "Legacy24.arcscene";
        if (!check(Core::writeNewTextFileAtomic(path, original, &error) && s.openScene(path, &error),
                   "9V v24 fixture"))
            return false;
        open();
        auto expected = scene.environmentSettings();
        check(bytes(path) == original && !s.isDirty() && expected.enabled && expected.ambientIntensity == 4 &&
                  expected.display.toneMapping == Mapping::Reinhard && expected.display.exposureEV == -1.5f &&
                  expected.sky == SkySettings{} && expected.shadows == ShadowSettings{},
              "9V v24 read only defaults");
        selectSky(skyKey);
        sky()->click();
        shadow()->click();
        rotation()->setValue(-78.375);
        apply()->click();
        expected.sky = {skyId, true, -78.375f};
        expected.shadows.enabled = true;
        const auto version = std::to_string(SceneSerializer::currentVersion);
        const auto backup = path.string() + ".pre-v24-to-v" + version;
        check(scene.environmentSettings() == expected && s.saveScene(&error) && bytes(backup) == original &&
                  bytes(path).starts_with("ARC_SCENE " + version + "\n") && s.openScene(path, &error) &&
                  scene.environmentSettings() == expected,
              "9V v24 backup reopen");
        open();
    }
    for (bool solid : {false, true})
    {
        const std::string original = std::string("ARC_SCENE 25\nname \"Legacy sky\"\nphysics 0 -9 0 0 -9 0\nambient ") +
            (solid ? "1" : "0") + " 0.25 2 3 4\noutdoor 1 " + skyId.toString() + " 45 0 30 1\nentity_count 0\n";
        const auto path = dir / (solid ? "Legacy25Solid.arcscene" : "Legacy25Sky.arcscene");
        if (!check(Core::writeNewTextFileAtomic(path, original, &error) && s.openScene(path, &error),
                   "UI-053 open v25"))
            return false;
        open();
        check(selectedSource() == (solid ? EnvSource::Solid : EnvSource::None) &&
                  !scene.environmentSettings().useIbl && sky()->isChecked(), "UI-053 v25 no implicit IBL");
        selectSource(EnvSource::Sky);
        apply()->click();
        const auto version = std::to_string(SceneSerializer::currentVersion);
        check(s.saveScene(&error) && bytes(path.string() + ".pre-v25-to-v" + version) == original &&
                  bytes(path).starts_with("ARC_SCENE " + version + "\n") && s.openScene(path, &error) &&
                  scene.environmentSettings().source() == EnvSource::Sky &&
                  scene.environmentSettings().lightingTexture() == skyId, "UI-053 v25 backup and reopen");
        open();
    }
    for (int version : {21, 22})
    {
        Arc::Scene::Scene legacy;
        const auto owner = legacy.createEntity("Environment"), child = legacy.createEntity("Child");
        legacy.addComponent<SpriteComponent>(owner).layer = 7;
        check(legacy.setParent(child, owner), "9T legacy parent");
        auto text = SceneSerializer::serialize(legacy);
        text.replace(0, text.find('\n'), "ARC_SCENE " + std::to_string(version));
        std::ostringstream marker;
        marker << "Environment 1 " << std::quoted(R"({"version":1,"ambient":[0.25,0.5,8]})") << '\n';
        text.insert(text.find("extensions ", text.find("entity " + owner.id.toString())), marker.str());
        const auto path = dir / ("Legacy" + std::to_string(version) + ".arcscene");
        const auto suffix =
            ".pre-v" + std::to_string(version) + "-to-v" + std::to_string(SceneSerializer::currentVersion);
        intensity()->setValue(6);
        QPointer<QWidget> oldPage = sceneSettingsPage_;
        QPointer<QPushButton> staleApply = apply();
        if (!check(Core::writeNewTextFileAtomic(path, text, &error) && s.openScene(path, &error),
                   "9T legacy open"))
            return false;
        check(!sceneSettingsPage_ && (!oldPage || (!oldPage->isEnabled() && workspaceTabs_->indexOf(oldPage) < 0)),
              "9T detached immediately");
        if (staleApply)
            staleApply->click();
        // closeDocumentTab schedules deleteLater in the outer event loop.
        if (oldPage)
            QCoreApplication::sendPostedEvents(oldPage, QEvent::DeferredDelete);
        pump();
        open();
        const Settings migrated{{.25f, .5f, 8}, 1, true};
        check(!staleApply && bytes(path) == text && !s.isDirty() && scene.environmentSettings() == migrated &&
                  intensity()->value() == 1 && spin("EnvironmentAmbientB")->value() == 8,
              "9T stale document and read-only open");
        intensity()->setValue(4);
        apply()->click();
        check(s.saveScene(&error) && bytes(path.string() + suffix) == text && s.openScene(path, &error) &&
                  scene.entityCount() == 2 && scene.entityName(owner) == "Environment" &&
                  scene.getComponent<SpriteComponent>(owner).layer == 7 &&
                  scene.getComponent<TransformComponent>(child).parent == owner.id &&
                  scene.environmentSettings().ambientIntensity == 4,
              version == 21 ? "9T v21 backup reopen" : "9T v22 backup reopen");
        pump();
        const auto conflict = dir / ("Conflict" + std::to_string(version) + ".arcscene");
        if (!check(Core::writeNewTextFileAtomic(conflict, text, &error) &&
                       Core::writeNewTextFileAtomic(conflict.string() + suffix, "other", &error) &&
                       s.openScene(conflict, &error),
                   "9T conflict fixture"))
            return false;
        open();
        reset()->click();
        error.clear();
        check(!s.saveScene(&error) && !error.empty() && s.isDirty() && bytes(conflict) == text &&
                  bytes(conflict.string() + suffix) == "other",
              "9T backup conflict preserves both");
        pump();
    }
    // Exercise the actual editor viewport with matching opaque/half-alpha lit probes and an unlit control.
    if (!check(s.newScene("Display comparison"), "9U comparison scene"))
        return false;
    for (int i = 0; i < 3; ++i)
    {
        const auto probe = scene.createEntity(i == 0 ? "Lit" : i == 1 ? "Unlit" : "Lit alpha 0.5");
        scene.getComponent<TransformComponent>(probe).translation = {1.75f * (i - 1), 0, 0};
        SpriteComponent spriteProbe;
        spriteProbe.size = {1.35f, 1.35f};
        spriteProbe.tint = {.6f, .4f, .2f, i == 2 ? .5f : 1.f};
        spriteProbe.alphaMode = i == 2 ? 2 : 0;
        spriteProbe.material.parameters.mask = Bits::Mode;
        spriteProbe.material.parameters.values.mode = i == 1 ? 0 : 1;
        scene.addComponent<SpriteComponent>(probe, spriteProbe);
    }
    auto previousCamera = renderContext_->viewportCameraSnapshot();
    const bool grid = renderContext_->spatialGridVisible();
    renderContext_->setSpatialGridVisible(false);
    open();
    selectSource(EnvSource::Solid);
    background()->click();
    for (int i = 0; i < 3; ++i)
    {
        spin(i == 0   ? "EnvironmentAmbientR"
             : i == 1 ? "EnvironmentAmbientG"
                      : "EnvironmentAmbientB")
            ->setValue(.3);
        color(i)->setValue(.125 * (i + 1));
    }
    std::array<std::array<QColor, 4>, 3> samples{};
    bool captured = true;
    for (int pass = 0; pass < 3; ++pass)
    {
        open();
        exposure()->setValue(pass == 0 ? 0 : 2);
        setMapping(pass == 2 ? Mapping::Reinhard : Mapping::None);
        apply()->click();
        workspaceTabs_->setCurrentWidget(viewport_);
        auto view = previousCamera;
        view.spatialEditing = true;
        view.spatialPivot = {0, 0, 0};
        view.spatialAngles = {0, 0};
        view.spatialDistance = 6;
        view.spatialOrthographic = false;
        view.spatialViewPreset = SpatialViewPreset::Perspective;
        renderContext_->restoreViewportCameraSnapshot(view);
        pump(260);
        const auto prior = captures.names();
        renderContext_->setSpatialViewPreset(SpatialViewPreset::Front);
        pump(440);
        const auto source = captures.transition(viewport_->viewportId(),prior);
        const auto image = captures.image(source);
        if (!check(!image.isNull() && captures.alias(QString("displayGpu%1").arg(pass),source),
                   "9U viewport capture"))
        {
            captured = false;
            break;
        }
        for (int i = 0; i < 4; ++i)
        {
            const auto pixel =
                image.pixelColor(i == 3 ? image.width() / 2 : image.width() / 2 + (i - 1) * image.height() / 4,
                                 i == 3 ? image.height() / 5 : image.height() / 2);
            samples[pass][i] = pixel;
            spdlog::info("9U pass {} sample {} RGB {} {} {}", pass, i, pixel.red(), pixel.green(), pixel.blue());
        }
    }
    renderContext_->restoreViewportCameraSnapshot(previousCamera);
    renderContext_->setSpatialGridVisible(grid);
    if (captured)
    {
        check(samples[1][0].red() > samples[0][0].red() && samples[2][0].red() < samples[1][0].red(),
              "9U lit responds to exposure and mapping");
        for (const auto &row : samples)
        {
            check(row[1].rgb() == samples[0][1].rgb() && row[1].rgb() != row[3].rgb() &&
                      row[3].rgb() == samples[0][3].rgb() && std::abs(row[3].red() - 32) <= 1 &&
                      std::abs(row[3].green() - 64) <= 1 && std::abs(row[3].blue() - 96) <= 1,
                  "9U unlit and display background invariant");
            check(std::abs(2 * row[2].red() - row[0].red() - row[3].red()) <= 4 &&
                      std::abs(2 * row[2].green() - row[0].green() - row[3].green()) <= 4 &&
                      std::abs(2 * row[2].blue() - row[0].blue() - row[3].blue()) <= 4,
                  "9U half alpha after mapping");
        }
    }
    // Use the renderer's projection-transition captures for both native child views.
    {
        if (!check(s.newScene("Outdoor comparison"), "9V comparison scene"))
            return false;
        const auto cameraEntity = scene.createEntity("Camera");
        CameraComponent cam;
        cam.primary = true;
        cam.projectionMode = 1;
        cam.nearPlane = .1f;
        cam.farPlane = 100;
        scene.addComponent<CameraComponent>(cameraEntity, cam);
        scene.getComponent<TransformComponent>(cameraEntity).translation = {0, 0, 6};
        const auto sun = scene.createEntity("Sun");
        scene.addComponent<Light>(sun);
        scene.getComponent<TransformComponent>(sun).rotation = glm::quat(glm::vec3(-.42f, -.55f, 0));
        auto meshProbe = [&](const char *name, Assets::BuiltinPrimitive kind, glm::vec3 position,
                             glm::vec3 scale) {
            const auto entity = scene.createEntity(name);
            MeshRendererComponent mesh;
            mesh.meshAsset = Assets::builtinPrimitiveId(kind);
            mesh.overrides[0].mask = Bits::Mode;
            mesh.overrides[0].values.mode = 1;
            scene.addComponent<MeshRendererComponent>(entity, mesh);
            scene.getComponent<TransformComponent>(entity).translation = position;
            scene.getComponent<TransformComponent>(entity).scale = scale;
        };
        meshProbe("Receiver", Assets::BuiltinPrimitive::Cube, {0, 0, -1}, {4.0f, 3.6f, .15f});
        meshProbe("Caster", Assets::BuiltinPrimitive::Sphere, {-.45f, .35f, .2f}, glm::vec3(1.25f));
        auto probeCamera = previousCamera;
        probeCamera.spatialEditing = true;
        probeCamera.spatialPivot = {0, 0, 0};
        probeCamera.spatialAngles = {0, 0};
        probeCamera.spatialDistance = 6;
        probeCamera.spatialOrthographic = false;
        probeCamera.spatialViewPreset = SpatialViewPreset::Perspective;
        renderContext_->restoreViewportCameraSnapshot(probeCamera);
        renderContext_->setSpatialGridVisible(false);
        open();
        selectSky(skyKey);
        sky()->click();
        distanceField()->setValue(10);
        std::array<QImage, 2> prior;
        for (int pass = 0; pass < 2; ++pass)
        {
            if (pass)
                shadow()->click();
            apply()->click();
            viewportWorkspace_->setSplitMode(ViewportWorkspace::SplitMode::SplitRight);
            scene.getComponent<CameraComponent>(cameraEntity).projectionMode = 0;
            renderContext_->setSpatialViewPreset(SpatialViewPreset::Front);
            pump(540);
            check(syncLighting() && viewport_->isVisible() && gameViewport_->isVisible() &&
                      scene.environmentSettings().sky.enabled &&
                      scene.environmentSettings().shadows.enabled == (pass != 0),
                  "9V split sky and shadow setting");
            const auto existing = captures.names();
            scene.getComponent<CameraComponent>(cameraEntity).projectionMode = 1;
            renderContext_->restoreViewportCameraSnapshot(probeCamera);
            pump(720);
            int slot = 0;
            for (auto *view : {viewport_, gameViewport_})
            {
                const auto source = captures.transition(view->viewportId(),existing);
                const auto image = captures.image(source);
                const auto fileName = QString("sky%1%2").arg(slot ? "Game" : "Scene").arg(pass ? "" : "Off");
                if (!check(!image.isNull() && captures.alias(fileName,source), "9V GPU capture"))
                    return false;
                const auto &before = prior[slot];
                if (pass)
                {
                    if (!check(before.size() == image.size(), "9V matched view dimensions"))
                        return false;
                    int darker = 0;
                    for (int y = 0; y < image.height(); ++y)
                        for (int x = 0; x < image.width(); ++x)
                            if (qGray(before.pixel(x, y)) > qGray(image.pixel(x, y)) + 30)
                                ++darker;
                    spdlog::info("9V viewport {} darker pixels {}", view->viewportId(), darker);
                    check(darker > 100, "9V visible shadow change");
                    const auto left = image.pixelColor(image.width() / 4, image.height() / 12);
                    const auto right = image.pixelColor(3 * image.width() / 4, image.height() / 12);
                    check(left != right && left == before.pixelColor(image.width() / 4, image.height() / 12),
                          "9V sky gradient stable");
                }
                prior[slot++] = image;
            }
            viewportWorkspace_->setSplitMode(ViewportWorkspace::SplitMode::Tabs);
            open();
        }
#include "EnvironmentLightingSmoke.inl"
        renderContext_->restoreViewportCameraSnapshot(previousCamera);
        renderContext_->setSpatialGridVisible(grid);
    }
    check(s.newScene("Finished"), "9T finish");
    pump();
}
