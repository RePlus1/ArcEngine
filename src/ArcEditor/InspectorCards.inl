bool InspectorPanel::reuseCard(const std::string &key)
{
    const auto found = cards_.find(key);
    if (found == cards_.end())
    {
        valueStart_ = valueSyncers_.size();
        assetStart_ = assetSyncers_.size();
        return false;
    }
    const auto &card = found->second;
    // Leave stable cards in place, including their focus and editor state.
    if (contentLayout_->indexOf(card.widget) != cardIndex_)
    {
        contentLayout_->removeWidget(card.widget);
        contentLayout_->insertWidget(cardIndex_, card.widget);
    }
    ++cardIndex_;
    for (const auto &sync : card.values)
        if (sync)
            sync();
    valueSyncers_.insert(valueSyncers_.end(), card.values.begin(), card.values.end());
    assetSyncers_.insert(assetSyncers_.end(), card.assets.begin(), card.assets.end());
    return true;
}

void InspectorPanel::finishCard(const std::string &key, QWidget *widget)
{
    widget->setProperty("componentKey", QString::fromStdString(key));
    cards_[key] = CardState{widget,
                            shapes_.at(key),
                            {valueSyncers_.begin() + valueStart_, valueSyncers_.end()},
                            {assetSyncers_.begin() + assetStart_, assetSyncers_.end()}};
    contentLayout_->insertWidget(cardIndex_++, widget);
    if (isVisible())
        widget->show();
}

void InspectorPanel::jumpTo(QWidget *widget, bool added)
{
    if (!widget)
        return;
    if (auto *group = dynamic_cast<CollapsibleGroupBox *>(widget))
    {
        group->setCollapsed(false);
        if (added)
            group->pulse();
    }
    contentLayout_->invalidate();
    const int h = scroll_->viewport()->height();
    content_->resize(scroll_->viewport()->width(), std::max(h, contentLayout_->sizeHint().height()));
    contentLayout_->activate();
    auto *bar = scroll_->verticalScrollBar();
    const int top = widget->y() - 6;
    const int bottom = widget->geometry().bottom() + 7;
    if (top < bar->value() || bottom - top > h)
        bar->setValue(top);
    else if (bottom > bar->value() + h)
        bar->setValue(bottom - h);
}

void InspectorPanel::buildComponentBar(QVBoxLayout *outerLayout)
{
    using namespace Arc;
    using namespace Arc::Editor;
    auto *addRow = new QWidget(this);
    addRow->setObjectName("InspectorComponentBar");
    addRow->setFixedHeight(30);
    auto *addLayout = new QHBoxLayout(addRow);
    addLayout->setContentsMargins(6, 3, 6, 3);
    addLayout->setSpacing(4);
    auto *componentCombo = new QComboBox(addRow);
    componentCombo->setObjectName("InspectorComponentSearch");
    Arc::Editor::Theme::configureComboBox(componentCombo);
    componentCombo->setEditable(true);
    componentCombo->setInsertPolicy(QComboBox::NoInsert);
    componentCombo->completer()->setCompletionMode(QCompleter::PopupCompletion);
    componentCombo->completer()->setFilterMode(Qt::MatchContains);
    componentCombo->setMinimumWidth(0);
    componentCombo->setMinimumContentsLength(4);
    componentCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    auto *addButton = new QPushButton(Arc::Editor::I18n::translate("Add Component"), addRow);
    addButton->setMinimumWidth(0);
    addButton->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    addButton->setIcon(Arc::Editor::Icons::icon(
        Arc::Editor::Icons::Id::Plus, 13, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::textOnAccent)));
    addButton->setProperty("variant", "primary");
    componentCombo->setFixedHeight(24);
    addButton->setFixedHeight(24);
    addButton->setObjectName("InspectorAddComponent");
    auto *failure = LightingUi::note("");
    failure->setProperty("warningBanner", true);
    failure->hide();
    struct Target
    {
        std::optional<Scene::Entity> selection;
        std::optional<LightingUi::Context> context;
        bool hasLight = false;
    };
    auto target = std::make_shared<Target>();
    populateComponents_ = [this, target, componentCombo, addButton, failure] {
        const auto selected = services_.selectedEntity();
        const bool valid =
            selected && services_.selectedEntities().size() == 1 && services_.editScene().isAlive(*selected);
        const bool hasLight = valid && services_.editScene().hasComponent<Scene::LightComponent>(*selected);
        // A popup may still be active when Undo or Remove changes the set of valid choices.
        if (!target->context || !target->context->current(services_) || target->selection != selected ||
            target->hasLight != hasLight)
        {
            failure->hide();
            componentCombo->hidePopup();
            if (auto *popup = componentCombo->completer()->popup())
                popup->hide();
            componentCombo->clear();
            componentCombo->setProperty("arcRawItemsKey", {});
        }
        target->selection = selected;
        target->hasLight = hasLight;
        target->context.emplace(services_);
        componentCombo->setEnabled(valid && services_.isEditing());
        addButton->setEnabled(false);
        if (!valid)
        {
            componentCombo->clear();
            componentCombo->setProperty("arcRawItemsKey", {});
            return;
        }
        const auto entity = *selected;
        std::vector<std::pair<QString, QString>> desired;
        for (const auto &component : Arc::Editor::ReflectionRegistry::components())
        {
            if (component.id != "Transform" && component.id != "Script" &&
                !component.contains(services_.editScene(), entity))
            {
                if (LightingUi::handles(component.id))
                {
                    for (const auto &choice : LightingUi::lightChoices)
                        desired.emplace_back(I18n::translate(choice.label), QString::fromLatin1(choice.key));
                }
                else
                    desired.emplace_back(Arc::Editor::I18n::displayName(component.displayName),
                                         QString::fromStdString(component.id));
            }
        }
        if (!services_.editScene().hasComponent<Arc::Scene::BoneAttachmentComponent>(entity))
        {
            desired.emplace_back(Arc::Editor::I18n::translate("Bone Attachment"),
                                 QStringLiteral("__builtin_BoneAttachment"));
        }
        for (const auto *script : assets_.findByType(Arc::Assets::AssetType::Script))
        {
            if (!isUsableScriptRecord(script, assetRoot_))
                continue;
            std::ifstream input(assetRoot_ / script->relativePath);
            const std::string source(std::istreambuf_iterator<char>{input}, {});
            const auto schema = Arc::Scripting::parseScriptParameterSchema(
                source, script->relativePath.generic_string(), moduleProvider_);
            QString name = QString::fromStdString(script->relativePath.stem().string());
            if (schema && !schema.componentJson.empty())
            {
                Arc::Scene::DataComponentCatalog catalog;
                std::string error;
                if (catalog.add(script->id, schema.componentJson, error))
                    name = QString::fromStdString(catalog.schemas().begin()->second.name);
            }
            desired.emplace_back(I18n::translate("Project / %1").arg(name),
                                 QString::fromStdString("lua/" + script->id.toString()));
        }
        const QString prevData = componentCombo->currentData().toString();
        if (syncComboItemsInPlace(componentCombo, desired, prevData, false))
            Theme::refreshComboPopupWidth(componentCombo);
        addButton->setEnabled(services_.isEditing() && componentCombo->count() > 0 &&
                              services_.selectedEntities().size() == 1);
    };
    addLayout->addWidget(componentCombo, 1);
    addLayout->addWidget(addButton);
    outerLayout->addWidget(addRow);
    addButton->setAutoDefault(false);
    addButton->setDefault(false);

    outerLayout->addWidget(failure);
    connect(addButton, &QPushButton::clicked, this, [this, target, componentCombo, failure] {
        if (!target->selection || target->selection != services_.selectedEntity() || !target->context ||
            !target->context->current(services_) || !services_.isEditing() ||
            services_.selectedEntities().size() != 1 || !services_.editScene().isAlive(*target->selection))
            return;
        const auto entity = *target->selection;
        const auto context = *target->context;
        auto id = componentCombo->currentData().toString().toStdString();
        if (id.empty() ||
            componentCombo->currentText() != componentCombo->itemText(componentCombo->currentIndex()))
            return;
        std::optional<int> lightType;
        if (id == "Light" || id.starts_with("__light_"))
        {
            for (const auto &choice : LightingUi::lightChoices)
                if (id == choice.key && componentCombo->currentText() == I18n::translate(choice.label))
                    lightType = choice.type;
            if (!lightType)
                return;
            id = "Light";
        }
        failure->hide();
        std::string key;
        if (id == "__builtin_BoneAttachment" &&
            services_.editScene().hasComponent<Scene::BoneAttachmentComponent>(entity))
            return;
        if (!id.starts_with("lua/") && id != "__builtin_BoneAttachment")
        {
            const auto &registry = ReflectionRegistry::components();
            if (std::none_of(registry.begin(), registry.end(), [&](const auto &component) {
                    return component.id == id && id != "Transform" && id != "Script" &&
                           !component.contains(services_.editScene(), entity);
                }))
                return;
        }
        if (id.starts_with("lua/"))
        {
            auto targetAsset = Core::Uuid::parse(id.substr(4));
            if (!targetAsset)
                return;
            if (!isUsableScriptRecord(assets_.find(*targetAsset), assetRoot_))
                return;
            std::unordered_set<std::string> before;
            if (services_.editScene().hasComponent<Scene::ScriptComponent>(entity))
            {
                const auto &scripts = services_.editScene().getComponent<Scene::ScriptComponent>(entity);
                before.insert(scripts.instanceId.toString());
                for (const auto &extra : scripts.additional)
                    before.insert(extra.instanceId.toString());
            }
            addScriptComponent(entity, *targetAsset);
            const auto &scene = services_.editScene();
            if (scene.isAlive(entity) && scene.hasComponent<Scene::ScriptComponent>(entity))
            {
                const auto &scripts = scene.getComponent<Scene::ScriptComponent>(entity);
                const auto check = [&](const Scene::ScriptInstance &item) {
                    auto candidate = "ext:" + item.instanceId.toString();
                    if (item.scriptAsset == *targetAsset && !before.contains(item.instanceId.toString()))
                        key = candidate;
                };
                check(scripts);
                for (const auto &extra : scripts.additional)
                    check(extra);
            }
        }
        else if (id == "__builtin_BoneAttachment")
        {
            if (services_.executeCommand(
                    std::make_unique<SetBoneAttachmentCommand>(entity, Scene::BoneAttachmentComponent{})))
                key = "builtin:BoneAttachment";
        }
        else if (lightType)
        {
            if (LightingUi::add(services_, context, entity, *lightType, failure))
                key = "builtin:" + id;
        }
        else if (services_.executeCommand(std::make_unique<AddComponentCommand>(entity, id)))
            key = "builtin:" + id;
        if (!key.empty() && services_.selectedEntity() == entity && context.current(services_))
        {
            pendingAdd_ = key;
            scheduleRefresh();
        }
        else if (failure->isHidden())
        {
            failure->setText(I18n::translate("Cannot apply changes"));
            failure->show();
        }
    });
    auto *more = new QToolButton(addRow);
    more->setObjectName("InspectorMore");
    more->setFixedSize(24, 24);
    more->setAutoRaise(true);
    more->setIcon(Icons::icon(Icons::Id::MoreDots, 15, Theme::color(Theme::Colors::textSecondary)));
    more->setToolTip(I18n::translate("Component actions"));
    more->setPopupMode(QToolButton::InstantPopup);
    addLayout->addWidget(more);
    auto *menu = new QMenu(more);
    more->setMenu(menu);
    auto *jump = menu->addMenu(I18n::translate("Jump to component"));
    connect(menu, &QMenu::aboutToShow, this, [this, jump] {
        jump->clear();
        QHash<QString, int> counts;
        for (int i = 0; i < contentLayout_->count(); ++i)
        {
            auto *group = dynamic_cast<CollapsibleGroupBox *>(contentLayout_->itemAt(i)->widget());
            if (!group)
                continue;
            if (group->property("componentKey") == "physics")
                continue;
            auto name = group->title();
            int n = ++counts[name];
            if (n > 1)
                name += QStringLiteral(" (%1)").arg(n);
            jump->addAction(name, group, [this, group] { jumpTo(group); });
        }
        jump->setEnabled(!jump->isEmpty());
    });
    for (bool collapse : {true, false})
        menu->addAction(collapse ? I18n::translate("Collapse all") : I18n::translate("Expand all"), this,
                        [this, collapse] {
                            for (auto &[key, card] : cards_)
                                if (key != "physics")
                                    if (auto *group = dynamic_cast<CollapsibleGroupBox *>(card.widget))
                                        group->setCollapsed(collapse);
                        });
}
