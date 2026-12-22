// Included inside InspectorPanel.cpp's anonymous namespace, alongside the standard field helpers.
class SpriteProjectionFields final : public QWidget
{
    using Sprite = Arc::Scene::SpriteComponent;
    using Entity = Arc::Scene::Entity;
    using Services = Arc::Editor::EditorServices;
    using Change = std::function<void(Sprite&)>;

    Services& services_;
    const Arc::Editor::LightingUi::Context context_;
    const std::vector<Entity> targets_; // Entity contains only the UUID.
    QCheckBox* cast_ = new QCheckBox(this);
    QCheckBox* receive_ = new QCheckBox(this);
    QComboBox* facing_ = new QComboBox(this);
    QWidget* axis_ = new QWidget(this);
    QLabel* mixedAxes_ = new QLabel(axis_);
    QLabel* warning_ = new QLabel(this);
    std::array<QDoubleSpinBox*, 3> spins_{};
    std::array<bool, 3> edited_{};
    std::vector<glm::vec3> displayedAxes_;
    std::size_t epoch_ = 0;

    static int mode(const Sprite& sprite)
    {
        return sprite.billboard ? sprite.billboardLock + 1 : 0;
    }

    bool current() const
    {
        if (!context_.current(services_) || targets_.empty() || services_.selectedEntities() != targets_)
            return false;
        const auto& scene = services_.editScene();
        return std::all_of(targets_.begin(), targets_.end(), [&](Entity e) {
            return scene.isAlive(e) && scene.hasComponent<Sprite>(e);
        });
    }

    bool sameAxes() const
    {
        return displayedAxes_.size() == targets_.size() &&
            std::equal(targets_.begin(), targets_.end(), displayedAxes_.begin(), [&](Entity e, const glm::vec3& axis) {
                return services_.editScene().getComponent<Sprite>(e).billboardAxis == axis;
            });
    }

    bool submit(const Change& change, bool axisEdit)
    {
        using namespace Arc::Editor;
        if (!current() || !services_.isEditing() || services_.commandHistory().hasActiveTransaction())
            return false;
        if (axisEdit && !sameAxes()) return false;
        const auto& scene = services_.editScene();
        bool changed = false;
        for (const auto e : targets_)
        {
            const auto& before = scene.getComponent<Sprite>(e);
            if (axisEdit && mode(before) != 3) return false;
            auto next = before;
            change(next);
            if (!Arc::Scene::validSprite(next)) return false;
            changed |= before.billboard != next.billboard || before.billboardLock != next.billboardLock ||
                       before.billboardAxis != next.billboardAxis || before.castShadows != next.castShadows ||
                       before.receiveShadows != next.receiveShadows;
        }
        if (!changed) return true;

        if (targets_.size() > 1)
        {
            std::string error;
            return executeLevelEdit(services_, "Set Common Property",
                [&](Arc::Scene::Scene& staged, std::vector<Entity>& selection, std::string&) {
                    if (selection != targets_) return false;
                    for (auto e : selection)
                    {
                        if (!staged.isAlive(e) || !staged.hasComponent<Sprite>(e)) return false;
                        auto& sprite = staged.getComponent<Sprite>(e);
                        change(sprite);
                        if (!Arc::Scene::validSprite(sprite)) return false;
                    }
                    return true;
                }, error);
        }

        const auto e = targets_.front();
        const auto before = scene.getComponent<Sprite>(e);
        auto next = before;
        change(next);
        const auto set = [&](const char* key, PropertyValue value) {
            return services_.executeCommand(std::make_unique<SetReflectedPropertyCommand>(e, "Sprite", key, value));
        };
        if (before.castShadows != next.castShadows) return set("castShadows", next.castShadows);
        if (before.receiveShadows != next.receiveShadows) return set("receiveShadows", next.receiveShadows);
        if (before.billboardAxis != next.billboardAxis) return set("billboardAxis", next.billboardAxis);
        if (before.billboardLock == next.billboardLock) return set("billboard", next.billboard);
        if (before.billboard == next.billboard) return set("billboardLock", next.billboardLock);
        if (!services_.beginTransaction("Set Sprite Facing")) return false;
        if (set("billboardLock", next.billboardLock) && set("billboard", next.billboard))
            return services_.commitTransaction();
        static_cast<void>(services_.cancelTransaction());
        return false;
    }

    void apply(const Change& change, bool axisEdit = false)
    {
        const bool accepted = submit(change, axisEdit);
        sync();
        warning_->setText(Arc::Editor::I18n::translate(axisEdit
            ? "Use a finite world-space axis with length at least 0.0001." : "Cannot apply changes"));
        warning_->setVisible(!accepted);
    }

public:
    SpriteProjectionFields(Services& services, QWidget* parent)
        : QWidget(parent), services_(services), context_(services), targets_(services.selectedEntities())
    {
        using namespace Arc::Editor;
        auto* form = new QFormLayout(this);
        configureInspectorForm(form);
        form->setContentsMargins(0, 0, 0, 0);
        cast_->setObjectName("Sprite_castShadows");
        receive_->setObjectName("Sprite_receiveShadows");
        form->addRow(cast_);
        form->addRow(receive_);
        connect(cast_, &QCheckBox::clicked, this, [this](bool value) {
            apply([value](Sprite& sprite) { sprite.castShadows = value; });
        });
        connect(receive_, &QCheckBox::clicked, this, [this](bool value) {
            apply([value](Sprite& sprite) { sprite.receiveShadows = value; });
        });

        facing_->setObjectName("Sprite_billboard");
        for (auto label : {"Fixed", "Face Camera", "Lock World Y", "Custom World Axis"})
            facing_->addItem(I18n::translate(label));
        facing_->setPlaceholderText(I18n::translate("Mixed"));
        Theme::configureComboBox(facing_);
        facing_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        form->addRow(new ElidedPropertyLabel(I18n::translate("Facing"), this));
        form->addRow(facing_);
        connect(facing_, &QComboBox::currentIndexChanged, this, [this](int index) {
            if (index < 0 || index > 3) return;
            apply([index](Sprite& sprite) {
                sprite.billboard = index != 0;
                if (sprite.billboard) sprite.billboardLock = index - 1;
            });
        });

        axis_->setObjectName("Sprite_billboardAxis");
        axis_->setToolTip(I18n::translate("Use a finite world-space axis with length at least 0.0001."));
        auto* layout = new QVBoxLayout(axis_);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(3);
        auto* heading = new QHBoxLayout;
        heading->addWidget(new QLabel(I18n::translate("World Axis"), axis_));
        heading->addWidget(mixedAxes_);
        heading->addStretch();
        layout->addLayout(heading);
        auto* row = new QHBoxLayout;
        row->setSpacing(3);
        layout->addLayout(row);
        const char* axisProps[] = {"x", "y", "z"};
        for (int i = 0; i < 3; ++i)
        {
            auto* spin = spins_[i] = makeFloatSpin(axis_, 0);
            spin->setDecimals(7);
            spin->setRange(-1.0e20, 1.0e20);
            spin->setObjectName(QStringLiteral("Sprite_billboardAxis") + QLatin1Char("XYZ"[i]));
            row->addWidget(makeAxisSpinCell(axis_, "XYZ"[i], axisProps[i], spin), 1);
            connect(spin, &QDoubleSpinBox::valueChanged, this, [this, i] { edited_[i] = true; });
            connect(spin->findChild<QLineEdit*>(), &QLineEdit::textEdited, this, [this, i] { edited_[i] = true; });
            connect(spin, &QDoubleSpinBox::editingFinished, this, [this, i] {
                if (!edited_[i]) return;
                edited_[i] = false;
                if (epoch_ != services_.editEpoch()) { sync(); return; }
                const float value = static_cast<float>(spins_[i]->value());
                apply([i, value](Sprite& sprite) { sprite.billboardAxis[i] = value; }, true);
            });
        }
        form->addRow(axis_);
        warning_->setObjectName("SpriteProjectionWarning");
        warning_->setProperty("warningBanner", true);
        warning_->setWordWrap(true);
        warning_->hide();
        form->addRow(warning_);
        sync();
    }

    void sync()
    {
        using Arc::Editor::I18n::translate;
        if (!current()) { setEnabled(false); return; }
        setEnabled(services_.isEditing());
        const auto& scene = services_.editScene();
        const auto& first = scene.getComponent<Sprite>(targets_.front());
        const auto mixed = [&](auto read) {
            return std::any_of(targets_.begin() + 1, targets_.end(), [&](Entity e) {
                return read(scene.getComponent<Sprite>(e)) != read(first);
            });
        };
        const auto toggle = [&](QCheckBox* box, const char* label, bool Sprite::*field) {
            const QSignalBlocker guard(box);
            const bool differs = mixed([field](const Sprite& sprite) { return sprite.*field; });
            box->setText(translate(label) + (differs ? translate(" (Mixed)") : QString{}));
            box->setTristate(differs);
            box->setCheckState(differs ? Qt::PartiallyChecked : (first.*field ? Qt::Checked : Qt::Unchecked));
        };
        toggle(cast_, "Cast 3D Shadows", &Sprite::castShadows);
        toggle(receive_, "Receive 3D Shadows", &Sprite::receiveShadows);
        const QSignalBlocker guard(facing_);
        const int index = mixed(mode) ? -1 : mode(first);
        facing_->setCurrentIndex(index);
        facing_->setToolTip(facing_->currentText());
        if (epoch_ != services_.editEpoch() || !sameAxes())
        {
            displayedAxes_.clear();
            for (const auto e : targets_) displayedAxes_.push_back(scene.getComponent<Sprite>(e).billboardAxis);
            edited_.fill(false);
            warning_->hide();
            epoch_ = services_.editEpoch();
        }
        axis_->setVisible(index == 3);
        QString axes;
        for (int i = 0; i < 3; ++i)
        {
            if (mixed([i](const Sprite& sprite) { return sprite.billboardAxis[i]; }))
                axes += QLatin1Char("XYZ"[i]);
            if (edited_[i] && index == 3 && spins_[i]->hasFocus()) continue;
            edited_[i] = false;
            const QSignalBlocker block(spins_[i]);
            spins_[i]->setValue(first.billboardAxis[i]);
        }
        mixedAxes_->setText(axes.isEmpty() ? QString{} : axes + translate(" (Mixed)"));
    }
};
