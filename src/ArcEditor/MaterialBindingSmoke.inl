// Exercised only by the isolated lighting fixture.
{
    auto *panel = inspectorPanel_;
    auto *scroll = panel->findChild<QScrollArea *>();
    auto *rec = assetRegistry_->find(std::filesystem::path("Models/Embedded/rig.gltf"));
    if (!check(rec != nullptr, "embedded glTF registered"))
        return false;
    const auto modelId = rec->id;
    std::shared_ptr<const Assets::ModelAsset> model;
    for (int i = 0; !model && i < 40; ++i)
    {
        model = cachedModelSnapshotForResource(modelId);
        if (!model)
            pump(100);
    }
    if (!check(model && !model->meshes.empty() && model->meshes.front().submeshes.size() == 2, "two primitives"))
        return false;
    const auto &geometry = model->meshes.front();
    auto inherited = Assets::modelSurface(model->materials.at(geometry.submeshes[1].materialSlot));
    auto pair = scene.createEntity("Two primitives and Sprite");
    scene.addComponent<MeshRendererComponent>(pair, MeshRendererComponent{geometry.id, {}});
    scene.addComponent<SpriteComponent>(pair, SpriteComponent{});
    select(pair);
    auto binding = [&](int i) { return scene.getComponent<MeshRendererComponent>(pair).binding(i); };
    auto spriteBinding = [&] { return scene.getComponent<SpriteComponent>(pair).material; };
    const QString first = "MeshMaterialSlot_0", second = "MeshMaterialSlot_1", sp = "SpriteMaterialSlot_0";
    auto combo = [&](QString key) { return panel->findChild<QComboBox *>(key); };
    auto click = [&](QString key) {
        auto *b = panel->findChild<QAbstractButton *>(key);
        if (check(b && b->isEnabled(), key.toStdString().c_str()))
            b->click();
    };
    auto act = [&](QString key) {
        auto *a = panel->findChild<QAction *>(key);
        if (check(a != nullptr, key.toStdString().c_str()))
            a->trigger();
    };
    auto position = [&](QString key, int width, const char *name) {
        panel->setFixedWidth(width);
        pump();
        auto *widget = panel->findChild<QWidget *>(key);
        if (!check(widget && scroll, "scroll target"))
            return;
        scroll->verticalScrollBar()->setValue(widget->mapTo(scroll->widget(), QPoint()).y() - 40);
        shot(panel, name);
        check(scroll->horizontalScrollBar()->maximum() == 0 && panel->width() == width, "width and overflow");
    };
    if (!check(combo(first) && combo(second) && combo(sp) && !combo(second + "_Value_mode"),
               "lazy separate controls"))
        return false;
    click(second + "_Expand");
    auto *local = panel->findChild<QDoubleSpinBox *>(second + "_Value_metallic");
    auto *texture = combo(second + "_Value_baseTexture");
    if (!check(local && texture && inherited.baseTexture.isValid() &&
                   texture->currentText() == I18n::translate("Embedded image") && binding(1).empty() &&
                   std::abs(local->value() - inherited.metallic) < 1e-5 && syncLighting(),
               "embedded inheritance"))
        return false;
    position(first, 290, "inherited.bmp");
    click(second + "_Override_baseTexture");
    check(texture->currentIndex() == 0, "embedded is not a texture UUID");
    click(second + "_Override_baseTexture");
    check(texture->currentText() == I18n::translate("Embedded image"), "restore embedded");
    click(second + "_Override_metallic");
    local->setValue(.71);
    click(second + "_Apply");
    check(binding(1).parameters.mask == Bits::Metallic &&
              binding(1).parameters.apply(inherited).baseTexture == inherited.baseTexture,
          "scalar keeps embedded image");
    act(second + "_Reset");
    auto assign = [&](QString key, Core::Uuid material) {
        auto *c = combo(key);
        auto index = c->findData(QString::fromStdString(material.toString()));
        if (!check(index > 0, "material candidate"))
            return;
        c->setCurrentIndex(index);
    };
    assign(first, id);
    const auto unchanged = binding(0);
    if (!check(unchanged.materialAsset == id && binding(1).empty() && assetsPanel_->selectAsset(id),
               "first slot and reveal"))
        return false;
    auto *view = assetsPanel_->findChild<QListView *>("AssetsContentView");
    if (!check(view && view->selectionModel()->selectedRows().size() == 1, "9Q selection"))
        return false;
    std::unique_ptr<QMimeData> mime(view->model()->mimeData(view->selectionModel()->selectedRows()));
    auto *destination = combo(second);
    QDragEnterEvent enter({5, 5}, Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
    QDragMoveEvent move({5, 5}, Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
    QDropEvent drop(QPointF(5, 5), Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
    for (QEvent *e : std::array<QEvent *, 3>{&enter, &move, &drop})
        QApplication::sendEvent(destination, e);
    check(enter.isAccepted() && move.isAccepted() && drop.isAccepted() && binding(1) == unchanged && s.undo() &&
              binding(1).empty() && s.redo() && binding(1) == unchanged,
          "9Q drop one command");
    pump();
    click(sp + "_Expand");
    click(sp + "_Override_mode");
    combo(sp + "_Value_mode")->setCurrentIndex(3);
    click(sp + "_Apply");
    auto separate = spriteBinding();
    check(separate.parameters.mask == Bits::Mode && separate.parameters.values.mode == 3 &&
              binding(0) == unchanged && binding(1) == unchanged,
          "same entity Sprite independent");
    const char *names[] = {"mode",
                           "baseColor",
                           "emissive",
                           "metallic",
                           "roughness",
                           "normalScale",
                           "occlusion",
                           "toonBands",
                           "alphaMode",
                           "alphaCutoff",
                           "doubleSided",
                           "baseTexture",
                           "normalTexture",
                           "metallicRoughnessTexture",
                           "occlusionTexture",
                           "emissiveTexture"};
    for (unsigned i = 0; i < 16; ++i)
    {
        auto key = second + "_Override_" + names[i];
        auto *box = panel->findChild<QCheckBox *>(key);
        if (!check(box && panel->findChild<QWidget *>(second + "_Value_" + names[i]), names[i]))
            return false;
        box->click();
        click(second + "_Apply");
        check(binding(1).parameters.mask == (1u << i) && binding(1).parameters.apply(external) == external,
              "initialize from effective field");
        auto expected = external;
        auto anchor = second + "_Value_" + names[i];
        auto scalar = [&](float &member, double v, QString suffix = QString{}) {
            auto *input = panel->findChild<QDoubleSpinBox *>(anchor + suffix);
            if (check(input && input->isEnabled(), "editable scalar"))
                input->setValue(v);
            member = static_cast<float>(v);
        };
        switch (1u << i)
        {
        case Bits::Mode:
            combo(anchor)->setCurrentIndex(expected.mode = 1);
            break;
        case Bits::BaseColor:
            scalar(expected.baseColor.g, .76, "G");
            break;
        case Bits::Emissive:
            scalar(expected.emissive.r, .15, "R");
            break;
        case Bits::Metallic:
            scalar(expected.metallic, .62);
            break;
        case Bits::Roughness:
            scalar(expected.roughness, .72);
            break;
        case Bits::NormalScale:
            scalar(expected.normalScale, 2.5);
            break;
        case Bits::Occlusion:
            scalar(expected.occlusion, .17);
            break;
        case Bits::ToonBands:
            panel->findChild<QSpinBox *>(anchor)->setValue(expected.toonBands = 7);
            break;
        case Bits::AlphaMode:
            combo(anchor)->setCurrentIndex(expected.alphaMode = 2);
            break;
        case Bits::AlphaCutoff:
            scalar(expected.alphaCutoff, .35);
            break;
        case Bits::DoubleSided:
            panel->findChild<QCheckBox *>(anchor)->click();
            expected.doubleSided = !external.doubleSided;
            break;
        default: {
            const auto alt = i == 11 ? external.normalTexture : external.baseTexture;
            combo(anchor)->setCurrentIndex(combo(anchor)->findData(QString::fromStdString(alt.toString())));
            Core::Uuid *channels[] = {&expected.baseTexture, &expected.normalTexture,
                                      &expected.metallicRoughnessTexture, &expected.occlusionTexture,
                                      &expected.emissiveTexture};
            *channels[i - 11] = alt;
            break;
        }
        }
        click(second + "_Apply");
        auto current = binding(1);
        check(current.parameters.mask == (1u << i) && expected != external &&
                  current.parameters.apply(external) == expected,
              "isolated field");
        box->click();
        click(second + "_Apply");
        check(binding(1) == unchanged && binding(0) == unchanged && spriteBinding() == separate, "inherit again");
    }
    click(second + "_Override_baseTexture");
    texture->setCurrentIndex(texture->findData(QString::fromStdString(external.normalTexture.toString())));
    click(second + "_Apply");
    check(binding(1).parameters.apply(external).baseTexture == external.normalTexture, "replace texture");
    texture->setCurrentIndex(0);
    click(second + "_Apply");
    check(binding(1).parameters.mask == Bits::BaseTexture &&
              !binding(1).parameters.apply(external).baseTexture.isValid(),
          "clear texture");
    click(second + "_Override_baseTexture");
    click(second + "_Apply");
    check(binding(1) == unchanged && s.undo() && binding(1).parameters.mask == Bits::BaseTexture && s.redo() &&
              binding(1) == unchanged,
          "last bit undo redo");
    pump();
    click(second + "_Override_metallic");
    local->setValue(.37);
    auto altered = unchanged;
    altered.parameters.mask = Bits::Roughness;
    altered.parameters.values.roughness = .93F;
    check(s.executeCommand(std::make_unique<SetMaterialBindingCommand>(pair, MaterialTarget::Mesh, 1, altered)),
          "concurrent slot edit");
    panel->findChild<QPushButton *>(second + "_Apply")->click();
    pump();
    check(binding(1) == altered && local->value() == .37, "stale baseline protected");
    click(second + "_Revert");
    check(s.undo(), "undo concurrent edit");
    pump();
    click(second + "_Override_metallic");
    local->setValue(.37);
    auto changed = external;
    changed.roughness = .59F;
    const auto hash = Assets::AssetCache::hashFile(file, &error);
    if (!check(hash && s.executeCommand(std::make_unique<EditMaterialCommand>(
                           projectContext_, *assetRegistry_, id, s.documentId(), s.documentGeneration(), *hash,
                           changed)),
               "change shared material"))
        return false;
    scanAssets();
    check(waitReady(), "shared reimport");
    panel->refreshAssets();
    pump(220);
    check(local->value() == .37 && panel->findChild<QDoubleSpinBox *>(second + "_Value_roughness")->value() == .59,
          "draft and new inheritance");
    check(s.undo(), "restore shared asset");
    scanAssets();
    check(waitReady(), "restored shared import");
    pump();

    auto *shared = assetRegistry_->find(std::filesystem::path("Shared.arcmaterial"));
    if (!check(shared != nullptr, "second material"))
        return false;
    auto sharedId = shared->id;
    assign(second, sharedId);
    check(binding(1) == unchanged && local->value() == .37 &&
              combo(second)->currentData().toString() == QString::fromStdString(id.toString()),
          "dirty choice guard");
    click(second + "_Apply");
    assign(second, sharedId);
    check(binding(1).materialAsset == sharedId && binding(1).parameters.values.metallic == .37F,
          "switch preserves fields");
    assign(second, id);
    click(second + "_Override_mode");
    combo(second + "_Value_mode")->setCurrentIndex(3);
    check(local->isHidden() && local->value() == .37, "hidden PBR override");
    combo(second + "_Value_mode")->setCurrentIndex(2);
    click(second + "_Apply");
    pump();
    position(first, 290, "mesh290.bmp");
    position(first, 360, "mesh360.bmp");
    position(sp, 360, "sprite360.bmp");
    panel->setMinimumWidth(0);
    panel->setMaximumWidth(QWIDGETSIZE_MAX);
    act(second + "_ClearReference");
    check(!binding(1).materialAsset.isValid() && binding(1).parameters.values.metallic == .37F, "clear reference");
    assign(second, id);
    act(second + "_ClearOverrides");
    check(binding(1) == unchanged, "clear parameters");
    act(second + "_Reset");
    check(binding(1).empty() && binding(0) == unchanged && spriteBinding() == separate, "reset independent");
    click(second + "_Override_metallic");
    local->setValue(.88);
    QPointer<QDoubleSpinBox> pending = local;
    static_cast<void>(s.selectEntity(std::nullopt));
    pump();
    check(!pending && binding(1).empty(), "selection discards old draft");
    static_cast<void>(scene.destroyEntity(pair));
    Arc::Scene::Scene old;
    auto entity = old.createEntity();
    old.addComponent<MeshRendererComponent>(entity, MeshRendererComponent{geometry.id, {sharedId}});
    old.addComponent<SpriteComponent>(entity, SpriteComponent{});
    auto text = SceneSerializer::serialize(old);
    text.replace(0, 12, "ARC_SCENE 21");
    auto json = std::string(R"({"version":1,"material":")") + id.toString() +
                R"(","overrideParameters":false,"surface":)" + Core::serializeSurfaceMaterial(external) + "}";
    std::ostringstream marker;
    marker << "MaterialInstance 1 " << std::quoted(json) << '\n';
    text.insert(text.find("extensions "), marker.str());
    auto loaded = SceneSerializer::deserialize(text);
    if (!check(loaded && loaded.scene->getComponent<MeshRendererComponent>(entity).binding(1) == unchanged &&
                   loaded.scene->getComponent<SpriteComponent>(entity).material == unchanged,
               "v21 to renderer bindings"))
        return false;
    auto path = dir / "Migrated.arcscene";
    check(SceneSerializer::save(*loaded.scene, path, &error), "current version save");
    auto reopened = SceneSerializer::load(path);
    const auto saved = reopened ? SceneSerializer::serialize(*reopened.scene) : std::string{};
    check(reopened && saved.substr(0, saved.find('\n')) == "ARC_SCENE " + std::to_string(SceneSerializer::currentVersion) &&
              reopened.scene->getComponent<MeshRendererComponent>(entity).binding(0) == unchanged &&
              reopened.scene->getComponent<SpriteComponent>(entity).material == unchanged,
          "current version reopen");
}
