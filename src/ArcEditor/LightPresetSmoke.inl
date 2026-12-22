// Opt-in branch of runLightingSmoke, isolated from the material fixtures.
if (!dir.filename().string().starts_with("ui9O-UI057-") || !s.newScene("Light presets"))
    return false;
showMaximized();
inspectorDock_->show();
inspectorDock_->raise();
pump();
auto *choices = inspectorPanel_->findChild<QComboBox *>("InspectorComponentSearch");
auto *add = inspectorPanel_->findChild<QPushButton *>("InspectorAddComponent");
if (!check(choices && add, "preset picker")) return false;
const auto count = [&] { return s.commandHistory().undoCount(); };
const auto has = [&](Entity e) { return s.editScene().isAlive(e) && s.editScene().hasComponent<Light>(e); };
const auto matches = [&](Entity e, const Light &light) {
    return has(e) && s.editScene().getComponent<Light>(e) == light;
};
const auto card = [&] { return inspectorPanel_->findChild<QWidget *>("LightEditor"); };
const auto group = [&]() -> QWidget * {
    for (auto *widget = card(); widget; widget = widget->parentWidget())
        if (widget->property("componentKey").toString() == "builtin:Light") return widget;
    return nullptr;
};
const auto spin = [&](const char *name) { return card()->findChild<QDoubleSpinBox *>(name); };
const auto type = [&] { return card()->findChild<QComboBox *>("LightingType"); };
const auto apply = [&] { return card()->findChild<QPushButton *>("MaterialApply"); };
const auto echo = [&](const Light &l) {
    if (!card() || !type() || !apply() || !card()->findChild<QWidget *>("LightingColor")) return false;
    const auto *enabled = card()->findChild<QCheckBox *>("LightingEnabled");
    const auto field = [&](const char *name, float value, bool visible = true) {
        auto *control = spin(name);
        return control && control->isVisibleTo(card()) == visible && std::abs(control->value() - value) < .0001;
    };
    return enabled && enabled->isChecked() == l.enabled && type()->currentIndex() == l.type &&
           field("LightingColorR", l.color.r) && field("LightingColorG", l.color.g) &&
           field("LightingColorB", l.color.b) && field("LightingIntensity", l.intensity) &&
           field("LightingRange", l.range, l.type != 0) && field("LightingInnerAngle", l.innerAngle, l.type == 2) &&
           field("LightingOuterAngle", l.outerAngle, l.type == 2);
};
const char *keys[] = {"Light", "__light_point", "__light_spot"};
const char *labels[] = {"Light (Directional)", "Light (Point)", "Light (Spot)"};
const char *shots[] = {"directional.bmp", "point.bmp", "spot.bmp"};
const auto available = [&](bool present) {
    const int first = choices->findData(keys[0]);
    for (int i = 0; i < 3; ++i)
    {
        const int row = choices->findData(keys[i]);
        if (present ? (row < 0 || row != first + i || choices->itemText(row) != I18n::translate(labels[i]))
                    : row >= 0)
            return false;
    }
    return true;
};
const auto choose = [&](int i) { choices->setCurrentIndex(choices->findData(keys[i])); };
check(!LightingUi::newLightPreset(-1) && !LightingUi::newLightPreset(3), "invalid preset type");
std::vector<Entity> lamps;
std::vector<Light> presets;
for (int i = 0; i < 3; ++i)
{
    const auto e = s.editScene().createEntity(labels[i]);
    lamps.push_back(e);
    const Light expected{i, glm::vec3(1), i ? 16.f : 1.f, i ? 16.f : 10.f, 20, 30, true};
    presets.push_back(expected);
    s.editScene().getComponent<TransformComponent>(e).translation = {float(i), 2, 4};
    s.editScene().getComponent<TransformComponent>(e).setRotation2D(.3f);
    const auto world = s.editScene().worldTransform(e);
    select(e);
    if (!check(available(true), "three adjacent choices")) return false;
    const auto before = count();
    choose(i);
    choices->showPopup();
    pump(80);
    if (i == 0) shot(choices->view()->window(), "choices.bmp");
    choices->hidePopup();
    choices->setEditText("?");
    add->click();
    check(count() == before && !has(e), "cancel and mismatched text");
    choices->setCurrentIndex(-1);
    choose(i);
    spdlog::info("Preset selection {} {}", i, choices->currentText().toStdString());
    add->click();
    pump();
    if (!check(matches(e, expected) && count() == before + 1 && s.editScene().worldTransform(e) == world,
               "preset complete and transform unchanged")) return false;
    check(available(false), "unique light");
    if (!check(echo(expected), "preset fields and visibility")) return false;
    check(group() && card()->isVisible() && !card()->visibleRegion().isEmpty(), "light card located");
    shot(inspectorDock_, shots[i]);
    check(s.undo() && !has(e), "one step remove");
    pump();
    spdlog::info("Undo preset {} selected={} count={} rows={},{},{} card={}", i, s.selectedEntity() == e,
                 choices->count(), choices->findData(keys[0]), choices->findData(keys[1]),
                 choices->findData(keys[2]), card() != nullptr);
    check(available(true), "choices restored");
    check(s.redo() && matches(e, expected), "redo original preset");
    pump();
}
const auto sample = projectContext_.assetsPath() / "Scenes/UI057.arcscene";
if (!check(s.saveSceneAs(sample) && s.openScene(sample), "save and reopen presets")) return false;
pump();
for (int i = 0; i < 3; ++i)
{
    select(lamps[i]);
    if (!check(matches(lamps[i], presets[i]) && echo(presets[i]), "reopened values")) return false;
}
const auto spot = lamps[2];
const Light tuned{2, {.25f, .5f, .75f}, 7, 13, 11, 41, false};
const auto tune = [&] {
    spin("LightingIntensity")->setValue(7);
    spin("LightingRange")->setValue(13);
    spin("LightingInnerAngle")->setValue(11);
    spin("LightingOuterAngle")->setValue(41);
    spin("LightingColorR")->setValue(.25);
    spin("LightingColorG")->setValue(.5);
    spin("LightingColorB")->setValue(.75);
    card()->findChild<QCheckBox *>("LightingEnabled")->click();
};
tune();
type()->setCurrentIndex(0);
Light draft = tuned;
draft.type = 0;
check(echo(draft) && matches(spot, presets[2]), "hidden draft untouched");
for (auto *b : card()->findChildren<QPushButton *>())
    if (b->text() == I18n::translate("Revert")) b->click();
check(echo(presets[2]), "revert preset");
tune();
apply()->click();
pump();
if (!check(matches(spot, tuned), "manual values")) return false;
for (int t : {0, 1, 2})
{
    Light old = draft;
    old.type = s.editScene().getComponent<Light>(spot).type;
    draft.type = t;
    type()->setCurrentIndex(t);
    check(echo(draft), "change type only");
    apply()->click();
    pump();
    check(matches(spot, draft) && s.undo() && matches(spot, old) && s.redo() && matches(spot, draft),
          "apply undo redo complete values");
    pump();
}
shot(inspectorDock_, "manual.bmp");
select(lamps[0]);
type()->setCurrentIndex(1);
apply()->click();
pump();
Light legacy = presets[0];
legacy.type = 1;
check(matches(lamps[0], legacy) && echo(legacy), "old defaults stay 1 and 10");
type()->setCurrentIndex(2);
apply()->click();
pump();
legacy.type = 2;
check(matches(lamps[0], legacy) && echo(legacy), "spot old defaults retained");
const auto edited = projectContext_.assetsPath() / "Scenes/Edited.arcscene";
if (!check(s.saveSceneAs(edited) && s.openScene(edited) && matches(spot, tuned) && matches(lamps[0], legacy),
           "saved manual and old values")) return false;
select(spot);
std::string error;
const auto prefab = Prefab::capture(s.editScene(), spot, error);
if (!check(prefab.has_value(), "prefab capture")) return false;
const auto decoded = PrefabSerializer::deserialize(PrefabSerializer::serialize(*prefab), error);
if (!check(decoded.has_value(), "prefab round trip")) return false;
Arc::Scene::Scene detached;
const auto instance = decoded->instantiateSpatial(detached, {1, 2, 3}, error);
check(instance && detached.hasComponent<Light>(*instance) && detached.getComponent<Light>(*instance) == tuned,
      "prefab exact light");
// Exercise the same payload as Copy/Paste without touching the system clipboard.
const auto data = captureEntityClipboard();
const auto oldCount = s.editScene().entityCount();
const auto verifyCopy = [&] {
    auto e = s.selectedEntity();
    return e && *e != spot && s.editScene().entityCount() == oldCount + 1 && matches(*e, tuned);
};
pasteEntityClipboard(data);
pump();
check(verifyCopy(), "paste exact light");
if (s.editScene().entityCount() > oldCount) check(s.undo(), "paste undo");
select(spot);
auto *duplicate = findChild<QAction *>("DuplicateEntityAction");
if (!check(duplicate != nullptr, "duplicate action")) return false;
duplicate->trigger();
pump();
check(verifyCopy(), "duplicate exact light");
if (s.editScene().entityCount() > oldCount) check(s.undo(), "duplicate undo");
select(spot);
if (!check(card() && echo(tuned), "manual card restored")) return false;
spin("LightingIntensity")->setValue(22);
s.editScene().getComponent<Light>(spot).range = 19;
apply()->click();
check(s.editScene().getComponent<Light>(spot).range == 19 &&
      s.editScene().getComponent<Light>(spot).intensity == 7, "stale draft refused");
const auto freeEntity = s.editScene().createEntity("No light");
select(freeEntity);
choose(1);
const auto beforeBlocked = count();
static_cast<void>(s.selectEntities({freeEntity, spot}));
pump();
add->click();
check(!add->isEnabled() && !has(freeEntity) && count() == beforeBlocked, "multi selection");
select(freeEntity);
choose(2);
if (check(s.enterPlayMode(), "enter play"))
{
    pump();
    add->click();
    check(!has(freeEntity) && count() == beforeBlocked, "play guard");
    check(s.stopPlayMode(), "stop play");
    pump();
}
select(freeEntity);
choose(2);
const int idx = choices->currentIndex();
choices->setItemData(idx, "__light_invalid");
add->click();
choices->setItemData(idx, keys[2]);
check(!has(freeEntity) && count() == beforeBlocked, "unknown option");
for (int i = 0; i < 6; ++i)
{
    const auto lamp = s.editScene().createEntity("Budget");
    s.editScene().addComponent<Light>(lamp, Light{});
}
choose(1);
add->click();
pump();
check(!has(freeEntity) && count() == beforeBlocked, "ninth refused");
shot(inspectorDock_, "budget.bmp");
select(lamps[1]);
if (!check(card() != nullptr, "remove target")) return false;
auto *more = group() ? group()->findChild<QToolButton *>("InspectorComponentMore") : nullptr;
if (!check(more && more->menu() && !more->menu()->actions().empty(), "remove menu")) return false;
more->menu()->actions().front()->trigger();
pump();
check(!has(lamps[1]) && available(true) && s.undo() && matches(lamps[1], presets[1]), "remove restore choices");
const auto oldFile = projectContext_.assetsPath() / "Scenes/courtyard-on.arcscene";
if (!check(s.openScene(oldFile), "legacy scene")) return false;
pump();
int found = 0;
for (auto e : s.editScene().query<Light>())
{
    Light original;
    original.intensity = 2;
    if (matches(e, original)) ++found;
}
check(found == 1, "old directional intensity two");
spdlog::info("Lighting preset smoke: passed={}", ok);
return ok;
