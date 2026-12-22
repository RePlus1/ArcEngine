void InspectorPanel::addPhysicsControls(QVBoxLayout& layout)
{
    const auto selected=services_.selectedEntity();if(!selected)return;
    const auto e=*selected;const auto& scene=services_.editScene();
    const bool box=scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(e),jolt=scene.hasComponent<Arc::Scene::Collider3DComponent>(e);
    if(!box&&!jolt)return;
    if(reuseCard("physics"))return;
    const bool hasBody=scene.hasComponent<Arc::Scene::RigidBody2DComponent>(e)||scene.hasComponent<Arc::Scene::RigidBody3DComponent>(e);
    const std::string physExpandedKey = "physics:conversion:expanded";
    auto* conversion=new CollapsibleGroupBox(
        hasBody?Arc::Editor::I18n::translate("Physics Backend Conversion"):Arc::Editor::I18n::translate("Collider Backend Conversion"),
        !collapsedSections_.contains(physExpandedKey),
        [this, physExpandedKey](bool collapsed) {
            if (collapsed) collapsedSections_.erase(physExpandedKey);
            else collapsedSections_.insert(physExpandedKey);
        },
        content_);
    auto* body = conversion->bodyWidget();
    auto* form=conversion->bodyLayout();
    const bool planar=jolt&&scene.hasComponent<Arc::Scene::RigidBody3DComponent>(e)&&scene.getComponent<Arc::Scene::RigidBody3DComponent>(e).planar;
    form->addWidget(new QLabel(box?Arc::Editor::I18n::translate("Current: Box2D"):planar?Arc::Editor::I18n::translate("Current: Jolt Planar"):Arc::Editor::I18n::translate("Current: Jolt 3D"),body));
    if(!hasBody)
    {
        std::string attachErr;
        const auto attached = Arc::Physics::resolveColliderAttachment(
            scene, e, box ? Arc::Scene::PhysicsBackend::Box2D : Arc::Scene::PhysicsBackend::Jolt, attachErr);
        QString statusText;
        if (attached.has_value() && attached->body != e)
        {
            statusText = QString(Arc::Editor::I18n::translate("Child collider attached to parent rigid body: %1"))
                .arg(QString::fromStdString(std::string(scene.entityName(attached->body))));
        }
        else if (!attached.has_value())
        {
            statusText = Arc::Editor::I18n::translate("Child collider has no compatible ancestor rigid body.");
        }
        else
        {
            statusText = Arc::Editor::I18n::translate("Static collider only. No rigid-body component is attached.");
        }
        auto* statusLabel = new QLabel(statusText, body);
        statusLabel->setProperty("muted", true);
        statusLabel->setWordWrap(true);
        form->addWidget(statusLabel);
    }
    auto* actionRow = new QWidget(body);
    auto* actionLayout = new QHBoxLayout(actionRow);
    actionLayout->setContentsMargins(0, 0, 0, 0);
    actionLayout->setSpacing(6);
    auto* target=new QComboBox(actionRow);target->setObjectName("PhysicsConversionTarget");Arc::Editor::Theme::configureComboBox(target);target->setMinimumWidth(112);target->setMaximumWidth(148);target->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);target->addItem("Box2D",0);if(hasBody)target->addItem("Jolt Planar",1);target->addItem("Jolt 3D",2);target->setCurrentIndex(target->findData(box?0:planar?1:2));
    auto* description=new QLabel(body);description->setObjectName("PhysicsConversionPreview");description->setWordWrap(true);description->setProperty("muted", true);description->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    auto* apply=new QPushButton(Arc::Editor::I18n::translate("Apply Conversion"),actionRow);apply->setObjectName("ApplyPhysicsConversion");
    const auto update=[this,e,target,description,apply,body,conversion]{
        const auto mode = static_cast<Arc::Editor::PhysicsBodyMode>(target->currentData().toInt());
        auto p=Arc::Editor::previewPhysicsConversion(services_,{e},mode);
        QString previewText;
        if (p.supported)
        {
            const QString modeName = mode == Arc::Editor::PhysicsBodyMode::Box2D
                ? QStringLiteral("Box2D")
                : mode == Arc::Editor::PhysicsBodyMode::JoltPlanar
                    ? QStringLiteral("Jolt Planar")
                    : QStringLiteral("Jolt 3D");
            const QString detailLine = mode == Arc::Editor::PhysicsBodyMode::Box2D
                ? Arc::Editor::I18n::translate("Z remains visual; collider thickness and planar constraint are removed.")
                : Arc::Editor::I18n::translate("Box2D boxes receive local thickness 1; planar depth is the current Transform Z.");
            previewText = QString(Arc::Editor::I18n::translate(
                "Convert %1 entity(s) to %2. Preserve UUID, Transform, body type, XY velocity, gravity, damping, sensor and filter.\n"
                "%3\n"
                "Collider-only entities remain static colliders; no rigid-body component is added.\n"
                "Solver behavior may differ. Scripts and their API calls are not rewritten. Apply is undoable."))
                .arg(1)
                .arg(modeName, detailLine);
        }
        else
        {
            previewText = Arc::Editor::I18n::translate(p.description.c_str());
        }
        description->setText(previewText);
        apply->setEnabled(services_.isEditing()&&p.supported);
        description->updateGeometry();
        body->updateGeometry();
        conversion->updateGeometry();
        if (content_ != nullptr && content_->layout() != nullptr)
            content_->layout()->activate();
    };
    connect(target,&QComboBox::currentIndexChanged,this,[update](int){update();});
    connect(apply,&QPushButton::clicked,this,[this,e,target]{static_cast<void>(services_.executeCommand(std::make_unique<Arc::Editor::ConvertPhysicsCommand>(std::vector{e},static_cast<Arc::Editor::PhysicsBodyMode>(target->currentData().toInt()))));scheduleRefresh();});
    actionLayout->addWidget(target);actionLayout->addWidget(apply);actionLayout->addStretch(1);
    form->addWidget(actionRow);form->addWidget(description);target->setEnabled(services_.isEditing());update();finishCard("physics",conversion);
}
