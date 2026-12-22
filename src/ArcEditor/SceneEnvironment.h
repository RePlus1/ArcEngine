#pragma once

#include "SceneSettingsFields.h"
#include "SkyboxTexture.h"
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Scene/SceneSettings.h>
#include <QComboBox>
#include <QSignalBlocker>
#include <array>
#include <functional>

namespace Arc::Editor::LightingUi
{
// Only edit values participate in the document draft.
struct EnvironmentDraft
{
    Context context;
    Scene::EnvironmentSettings original, value;
    explicit EnvironmentDraft(EditorServices &services)
        : context(services), original(services.editScene().environmentSettings()), value(original)
    {
    }
};

class SceneEnvironment final : public QWidget
{
    using Settings = Scene::EnvironmentSettings;
    EditorServices &services_;
    EnvironmentDraft draft_;
    bool retired_ = false;
    QTimer poll_;
    struct ColorRow
    {
        InputColor *sample = new InputColor;
        std::array<Decimal *, 3> fields{};
    };
    ColorRow ambient_, background_;
    SettingsRow *backgroundRow_{};
    QBoxLayout *actions_{};
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);

        actions_->setDirection(width() < reset_->sizeHint().width() + apply_->sizeHint().width() + 12
                                   ? QBoxLayout::TopToBottom
                                   : QBoxLayout::LeftToRight);
    }

    std::optional<std::size_t> generation_;
    std::optional<Settings> displayed_;
    QLabel *status_ = note("Runtime · Read only");
    QLabel *resourceError_ = note("Missing texture");
    QPushButton *reload_ = button("Reload environment settings");
    using Source = Scene::EnvironmentSource;
    QComboBox *enabled_ = new QComboBox;
    SkyboxTexture *ibl_ = new SkyboxTexture(services_);
    QPushButton *unbind_ = button("Clear");
    QPushButton *locate_ = button("Go to skybox");
    QLabel *iblStatus_ = note("Lighting source");
    QLabel *format_ = note("HDR: -Y +X RGBE. EXR: single-part, zero origin, uncompressed RGB(A) HALF/FLOAT scanlines. Max 4096×2048. LDR panoramas also supported.");
    QCheckBox *syncSky_ = new SettingsCheck(translate("Sync sky rotation"));
    Decimal *iblIntensity_{}, *iblRotation_{};
    SettingsRow *iblRow_{};
    Decimal *intensity_{};
    QCheckBox *override_ = new SettingsCheck(translate("Override camera background"));
    QCheckBox *sky_ = new SettingsCheck(translate("Enable skybox"));
    SkyboxTexture *texture_ = new SkyboxTexture(services_);
    QPushButton *clear_ = button("Clear");
    QLabel *warning_ = note("Select a panorama texture first.");
    Decimal *rotation_{}, *distance_{}, *bias_{};
    QCheckBox *shadows_ = new SettingsCheck(translate("Enable shadows"));
    QLabel *source_ = note("Shadows off");
    Decimal *exposure_{};
    QComboBox *tone_ = new QComboBox;
    QPushButton *reset_ = button("Reset entire environment");
    QPushButton *apply_ = button("Apply");
    QWidget *body_ = new QWidget;
    QWidget *footer_ = new QWidget;

    bool editable() const
    {
        return !retired_ && services_.isEditing() && !services_.isPrefabDocument() &&
               draft_.context.current(services_);
    }

    bool bindingValid(const Settings &value) const
    {
        if (value.ibl.texture.isValid() && !ibl_->problem(value.ibl.texture).isEmpty())
            return false;
        if (value.useIbl && !texture_->problem(value.lightingTexture()).isEmpty())
            return false;
        const auto &old = draft_.original.sky;
        const auto &sky = value.sky;
        if (!sky.texture.isValid())
            return !sky.enabled;
        if (sky.texture == old.texture && !sky.enabled && old.enabled)
            return true;
        return texture_->problem(sky.texture).isEmpty();
    }

    void derived(const Settings &value, const Scene::Scene &scene)
    {
        const auto id = value.sky.texture;
        texture_->refresh(id);
        ibl_->refresh(value.ibl.texture);
        const bool independent = value.source() == Source::Texture;
        const bool shared = value.source() == Source::Sky;
        const bool solid = value.source() == Source::Solid;
        const bool bound = value.ibl.texture.isValid();
        const auto problem = ibl_->problem(value.ibl.texture);
        for (auto *field : ambient_.fields)
            field->setEnabled(solid);
        intensity_->setEnabled(solid);
        intensity_->parentWidget()->setVisible(!value.useIbl);
        ambient_.fields.front()->parentWidget()->setVisible(!value.useIbl);
        iblRow_->setVisible(independent || bound);
        iblRow_->setCaption(independent ? "Texture" : "Saved map");
        unbind_->setEnabled(bound);
        locate_->setVisible(shared);
        format_->setVisible(independent || shared || bound);
        syncSky_->setVisible(value.useIbl);
        iblIntensity_->parentWidget()->setVisible(value.useIbl);
        iblRotation_->parentWidget()->setVisible(value.useIbl);
        iblRotation_->setReadOnly(value.ibl.syncSkyRotation);
        {
            const QSignalBlocker a(enabled_), b(syncSky_), c(iblRotation_), d(iblIntensity_);
            enabled_->setCurrentIndex(enabled_->findData(static_cast<int>(value.source())));
            syncSky_->setChecked(value.ibl.syncSkyRotation);
            if (iblRotation_->value() != value.lightingRotation())
                iblRotation_->setValue(value.lightingRotation());
            if (iblIntensity_->value() != value.ibl.intensity)
                iblIntensity_->setValue(value.ibl.intensity);
        }
        QString message;
        if (value.source() == Source::None)
            message = translate("Legacy unlit behavior or 0.03 lit fallback.");
        if (shared)
            message = translate("Sky map: %1").arg(texture_->currentText());
        if (value.useIbl)
        {
            const auto issue = texture_->problem(value.lightingTexture());
            if (!issue.isEmpty())
                message += " " + issue;
            else
                message += " " + translate("Clearing the active map switches lighting to None.");
        }
        if (bound && !problem.isEmpty())
            message += "\n" + translate("Repair or clear the saved map") + " · " + problem + " · " +
                       QString::fromStdString(value.ibl.texture.toString());
        iblStatus_->setText(message.trimmed());
        iblStatus_->setVisible(!message.isEmpty());
        iblStatus_->setToolTip(shared ? texture_->toolTip() : ibl_->toolTip());
        auto issue = texture_->problem(id);
        sky_->setEnabled(value.sky.enabled || issue.isEmpty());
        clear_->setEnabled(id.isValid());
        if (!issue.isEmpty() && id.isValid())
            issue += QStringLiteral(" · ") + QString::fromStdString(id.toString()) + "\n" +
                     translate("Restore, replace or clear the texture. Disabling keeps the dependency.");
        warning_->setText(issue);
        warning_->setVisible(!issue.isEmpty());
        source_->setVisible(value.shadows.enabled);
        if (!value.shadows.enabled)
            return;
        std::string error;
        auto frame = Rendering::captureLighting(scene, error);
        if (!frame)
        {
            source_->setText(translate("Light capture failed") + " · " + QString::fromStdString(error));
            return;
        }
        frame->shadows = value.shadows;
        const auto index = frame->shadowLight();
        if (!index)
        {
            source_->setText(translate("An enabled directional light with positive intensity is required."));
            return;
        }
        const auto light = frame->lights[*index].entity;
        const auto name = scene.entityName({light});
        auto label = QString::fromStdString(std::string(name));
        for (size_t i = 0; i < frame->count; ++i)
            if (i != *index && scene.entityName({frame->lights[i].entity}) == name)
            {
                label += " · " + QString::fromStdString(light.toString()).left(8);
                break;
            }
        source_->setText(translate("Automatic source: %1").arg(label));
    }

    void preview(const Settings &value)
    {
        ambient_.sample->showColor(value.ambientColor, true);
        background_.sample->showColor(value.display.backgroundColor, false);
        backgroundRow_->setCaption(value.display.overrideBackground ? "Display RGB" : "Saved RGB");
        background_.sample->setToolTip(translate(
            value.display.overrideBackground ? "Display RGB · Opaque when overridden" : "Saved fallback color"));
        override_->setToolTip(background_.sample->toolTip());
    }
    void display(const Settings &value)
    {
        if (displayed_ == value)
            return;
        const QSignalBlocker block(enabled_), blockOverride(override_), blockTone(tone_);
        const QSignalBlocker skyBlock(sky_), shadowBlock(shadows_);
        sky_->setChecked(value.sky.enabled);
        shadows_->setChecked(value.shadows.enabled);
        enabled_->setCurrentIndex(enabled_->findData(static_cast<int>(value.source())));
        override_->setChecked(value.display.overrideBackground);
        tone_->setCurrentIndex(tone_->findData(static_cast<int>(value.display.toneMapping)));
        auto sync = [](Decimal *field, float target) {
            const QSignalBlocker guard(field);
            field->setValue(target);
        };
        for (int i = 0; i < 3; ++i)
        {
            if (!displayed_ || displayed_->ambientColor[i] != value.ambientColor[i])
                sync(ambient_.fields[i], value.ambientColor[i]);
            if (!displayed_ || displayed_->display.backgroundColor[i] != value.display.backgroundColor[i])
                sync(background_.fields[i], value.display.backgroundColor[i]);
            background_.fields[i]->setEnabled(value.display.overrideBackground);
        }
        if (!displayed_ || displayed_->ambientIntensity != value.ambientIntensity)
            sync(intensity_, value.ambientIntensity);
        if (!displayed_ || displayed_->display.exposureEV != value.display.exposureEV)
            sync(exposure_, value.display.exposureEV);
        if (!displayed_ || displayed_->sky.rotationDegrees != value.sky.rotationDegrees)
            sync(rotation_, value.sky.rotationDegrees);
        if (!displayed_ || displayed_->shadows.distance != value.shadows.distance)
            sync(distance_, value.shadows.distance);
        if (!displayed_ || displayed_->shadows.bias != value.shadows.bias)
            sync(bias_, value.shadows.bias);
        preview(value);
        displayed_ = value;
    }

    bool commit(Settings value)
    {
        if (!editable() || !Scene::validEnvironmentSettings(value))
            return false;
        if (services_.editScene().environmentSettings() != draft_.original)
        {
            reconcile();
            return false;
        }
        if (!bindingValid(value))
        {
            reconcile();
            return false;
        }
        if (value != draft_.original &&
            !services_.executeCommand(std::make_unique<SetSceneEnvironmentCommand>(value)))
        {
            status_->setText(translate("Could not apply environment settings."));
            status_->show();
            return false;
        }
        draft_.value = draft_.original = value;
        reconcile();
        return true;
    }

    void changed()
    {
        if (displayed_ != draft_.value)
            preview(draft_.value);
        displayed_ = draft_.value;
        derived(draft_.value, services_.editScene());
        if (draftChanged)
            draftChanged();
        apply_->setEnabled(draft_.value != draft_.original && Scene::validEnvironmentSettings(draft_.value) &&
                           bindingValid(draft_.value));
    }

    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        texture_->invalidate();
        reconcile();
    }
    void hideEvent(QHideEvent *event) override
    {
        poll_.stop();
        QWidget::hideEvent(event);
    }

    Decimal *number(const QString &name, double low, double high, double step)
    {
        auto *field = new Decimal;
        field->setObjectName(name);
        field->setProperty("noButtons", true);
        field->setDecimals(6);
        field->setRange(low, high);
        field->setSingleStep(step);
        field->setMaximumWidth(112);
        field->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        return field;
    }

    void addColor(QVBoxLayout *layout, ColorRow &color, bool background)
    {
        auto *rgb = new SettingsRow(background ? "Display RGB" : "Linear RGB", color.sample);
        if (background)
            backgroundRow_ = rgb;
        rgb->setObjectName(background ? "SceneBackgroundColor" : "EnvironmentAmbient");
        const char *labels[] = {"R", "G", "B"};
        for (int i = 0; i < 3; ++i)
        {
            const auto name =
                QString(background ? "SceneBackgroundColor_%1" : "EnvironmentAmbient%1").arg(labels[i]);
            auto *field = color.fields[i] = number(name, 0, background ? 1 : 1000, .01);
            rgb->add(field, labels[i]);
            connect(field, &QDoubleSpinBox::valueChanged, this, [this, i, background](double v) {
                if (!editable())
                    return;
                auto &value = draft_.value;
                (background ? value.display.backgroundColor : value.ambientColor)[i] = static_cast<float>(v);
                changed();
            });
        }
        layout->addWidget(rgb);
    }

    void addField(QVBoxLayout *layout, const char *text, QWidget *field)
    {
        auto *row = new SettingsRow(text);
        row->add(field);
        layout->addWidget(row);
    }

    void addHeading(QVBoxLayout *layout, const char *text)
    {
        auto *title = new QLabel(translate(text));
        title->setProperty("settingsHeading", true);
        title->setWordWrap(true);
        layout->addSpacing(5);
        layout->addWidget(title);
    }

  public:
    void showResourceError(const std::string &error)
    {
        QString message;
        if (error.starts_with("ENV_FLOAT_UPLOAD_FAILED") || error.starts_with("IBL_TEXTURE_MISSING"))
            message = translate("Map upload failed. Reimport the texture or retry with a smaller panorama.");
        else if (error.starts_with("ENV_EXR_COMPRESSION"))
            message = translate("Export uncompressed EXR scanlines.");
        else if (error.starts_with("ENV_IMAGE_INVALID"))
            message = translate("Re-export a supported panorama.");
        else if (error.starts_with("SKY_TEXTURE_INVALID") || error.starts_with("IBL_TEXTURE_INVALID"))
            message = translate("Repair or clear the saved map");
        resourceError_->setVisible(!message.isEmpty());
        if (!message.isEmpty())
            resourceError_->setText(QString::fromStdString(error.substr(0, error.find(':'))) + " · " + message);
    }

    explicit SceneEnvironment(EditorServices &s) : services_(s), draft_(s)
    {
        setObjectName("SceneEnvironmentFields");
        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->addWidget(status_);
        reload_->setObjectName("SceneEnvironmentReload");
        outer->addWidget(reload_);
        auto *scroll = new SettingsScroll;
        // Keep the wrap width stable while Qt negotiates the form's height for width.
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        body_->setMaximumWidth(640);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setWidget(body_);
        outer->addWidget(scroll, 1);
        auto *layout = new QVBoxLayout(body_);
        layout->setContentsMargins(0, 0, 10, 8);
        layout->setAlignment(Qt::AlignTop);
        layout->setSpacing(7);
        auto *heading = new QLabel(translate("Environment lighting"));
        heading->setProperty("settingsHeading", true);
        layout->addWidget(heading);
        enabled_->setObjectName("EnvironmentEnabled");
        Theme::configureComboBox(enabled_);
        enabled_->addItem(translate("None"), static_cast<int>(Source::None));
        enabled_->addItem(translate("Solid ambient"), static_cast<int>(Source::Solid));
        enabled_->addItem(translate("Skybox map"), static_cast<int>(Source::Sky));
        enabled_->addItem(translate("Independent map"), static_cast<int>(Source::Texture));
        addField(layout, "Lighting source", enabled_);
        int sourceWidth = enabled_->width();
        for (int i = 0; i < enabled_->count(); ++i)
            sourceWidth = std::max(sourceWidth, enabled_->fontMetrics().horizontalAdvance(enabled_->itemText(i)) + 68);
        enabled_->setFixedWidth(sourceWidth);
        iblStatus_->setObjectName("SceneIblStatus");
        iblStatus_->setTextFormat(Qt::PlainText);
        layout->addWidget(iblStatus_);
        resourceError_->hide();
        resourceError_->setTextFormat(Qt::PlainText);
        layout->addWidget(resourceError_);
        layout->addWidget(locate_, 0, Qt::AlignLeft);
        connect(locate_, &QPushButton::clicked, this, [this, scroll] {
            scroll->ensureWidgetVisible(texture_);
            texture_->setFocus();
        });
        ambient_.sample->setToolTip(translate("Linear RGB preview before intensity and exposure"));
        addColor(layout, ambient_, false);
        intensity_ = number("EnvironmentAmbientIntensity", 0, 1000, .1);
        addField(layout, "Intensity", intensity_);
        connect(intensity_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            if (!editable())
                return;
            draft_.value.ambientIntensity = static_cast<float>(v);
            changed();
        });
        connect(enabled_, &QComboBox::currentIndexChanged, this, [this](int) {
            if (!editable() || !body_->isEnabled())
                return;
            draft_.value.setSource(static_cast<Source>(enabled_->currentData().toInt()));
            changed();
        });
        iblRow_ = new SettingsRow("Texture");
        ibl_->setObjectName("SceneIblTexture");
        unbind_->setObjectName("SceneIblClear");
        iblRow_->addPicker(ibl_, unbind_);
        layout->addWidget(iblRow_);
        layout->addWidget(format_);
        ibl_->choose = [this](Core::Uuid id) {
            if (!editable() || !body_->isEnabled() || !ibl_->problem(id).isEmpty())
                return false;
            draft_.value.ibl.texture = id;
            changed();
            return true;
        };
        connect(unbind_, &QPushButton::clicked, this, [this] {
            if (!editable())
                return;
            if (draft_.value.source() == Source::Texture)
                draft_.value.setSource(Source::None);
            draft_.value.ibl.texture = {};
            changed();
        });
        iblIntensity_ = number("SceneIblIntensity", 0, 1000, .1);
        iblRotation_ = number("SceneIblRotation", -360, 360, 1);
        addField(layout, "Map intensity", iblIntensity_);
        syncSky_->setObjectName("SceneIblSyncSkyRotation");
        layout->addWidget(syncSky_);
        addField(layout, "Rotation (°)", iblRotation_);
        connect(syncSky_, &QCheckBox::toggled, this, [this](bool on) {
            if (!editable())
                return;
            draft_.value.ibl.syncSkyRotation = on;
            changed();
        });
        addHeading(layout, "Background");
        override_->setObjectName("SceneBackgroundOverride");
        layout->addWidget(override_);
        addColor(layout, background_, true);
        connect(override_, &QCheckBox::toggled, this, [this](bool checked) {
            if (!editable())
                return;
            draft_.value.display.overrideBackground = checked;
            for (auto *field : background_.fields)
                field->setEnabled(checked);
            changed();
        });
        addHeading(layout, "Skybox");
        sky_->setObjectName("SceneSkyboxEnabled");
        layout->addWidget(sky_);
        layout->addWidget(note("Skybox → scene background → view or camera background"));
        auto *row = new SettingsRow("Texture");
        clear_->setObjectName("SceneSkyboxClear");
        row->addPicker(texture_, clear_);
        layout->addWidget(row);
        layout->addWidget(note("Choose or drop a texture. A 2:1 equirectangular panorama works best."));
        warning_->setObjectName("SceneSkyboxStatus");
        warning_->setTextFormat(Qt::PlainText);
        layout->addWidget(warning_);
        rotation_ = number("SceneSkyboxRotation", -360, 360, 1);
        addField(layout, "Rotation (°)", rotation_);
        sky_->setToolTip(translate(
            "Sky visibility is independent of lighting. Clearing a shared map switches lighting to None."));
        texture_->choose = [this](Core::Uuid id) {
            if (!editable() || !body_->isEnabled() || !texture_->problem(id).isEmpty())
                return false;
            draft_.value.sky.texture = id;
            changed();
            return true;
        };
        connect(clear_, &QPushButton::clicked, this, [this] {
            if (!editable())
                return;
            if (draft_.value.source() == Source::Sky)
                draft_.value.setSource(Source::None);
            draft_.value.sky.texture = {};
            draft_.value.sky.enabled = false;
            const QSignalBlocker block(sky_);
            sky_->setChecked(false);
            changed();
        });
        connect(sky_, &QCheckBox::toggled, this, [this](bool on) {
            if (!editable())
                return;
            draft_.value.sky.enabled = on;
            changed();
        });
        addHeading(layout, "Directional shadows");
        shadows_->setObjectName("SceneShadowEnabled");
        layout->addWidget(shadows_);
        source_->setObjectName("SceneShadowSource");
        source_->setTextFormat(Qt::PlainText);
        layout->addWidget(source_);
        distance_ = number("SceneShadowDistance", 1, 1000, 1);
        distance_->setToolTip(translate("World units. Greater distance reduces shadow detail."));
        addField(layout, "Distance", distance_);
        bias_ = number("SceneShadowBias", 0, 8, .1);
        bias_->setToolTip(translate("Too little bias causes stripes. Too much detaches shadows from objects."));
        addField(layout, "Bias (texels)", bias_);
        connect(shadows_, &QCheckBox::toggled, this, [this](bool on) {
            if (!editable())
                return;
            draft_.value.shadows.enabled = on;
            changed();
        });
        auto bindNumber = [this](Decimal *field, auto assign) {
            connect(field, &QDoubleSpinBox::valueChanged, this, [this, assign](double v) {
                if (!editable())
                    return;
                assign(draft_.value, static_cast<float>(v));
                changed();
            });
        };
        bindNumber(iblIntensity_, [](Settings &v, float x) { v.ibl.intensity = x; });
        bindNumber(iblRotation_, [](Settings &v, float x) {
            if (!v.ibl.syncSkyRotation)
                v.ibl.rotationDegrees = x;
        });
        bindNumber(rotation_, [](Settings &v, float x) { v.sky.rotationDegrees = x; });
        bindNumber(distance_, [](Settings &v, float x) { v.shadows.distance = x; });
        bindNumber(bias_, [](Settings &v, float x) { v.shadows.bias = x; });
        addHeading(layout, "Lit material display");
        layout->addWidget(note("Only lit materials are affected. Background and unlit materials stay unchanged."));
        exposure_ = number("SceneExposureEV", -10, 10, .1);
        exposure_->setToolTip(translate("Each +1 EV doubles linear brightness before tone mapping."));
        addField(layout, "Exposure (EV)", exposure_);
        connect(exposure_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            if (!editable())
                return;
            draft_.value.display.exposureEV = static_cast<float>(v);
            changed();
        });
        tone_->setObjectName("SceneToneMapping");
        tone_->addItem(translate("None"), static_cast<int>(Scene::ToneMapping::None));
        tone_->addItem(translate("Reinhard"), static_cast<int>(Scene::ToneMapping::Reinhard));
        addField(layout, "Tone mapping", tone_);
        connect(tone_, &QComboBox::currentIndexChanged, this, [this](int index) {
            if (!editable() || index < 0)
                return;
            draft_.value.display.toneMapping = static_cast<Scene::ToneMapping>(tone_->itemData(index).toInt());
            changed();
        });
        auto *footer = footer_;
        footer->setObjectName("SceneEnvironmentActions");
        auto *footerLayout = new QVBoxLayout(footer);
        footer->setAttribute(Qt::WA_StyledBackground);
        footerLayout->setContentsMargins(0, 9, 0, 12);
        auto *hint = note("Reset clears both maps, lighting, shadows and display settings. Files, lights, physics and cameras are preserved.");
        footerLayout->addWidget(hint);
        reset_->setToolTip(hint->text());
        outer->addWidget(footer);
        reset_->setObjectName("SceneEnvironmentReset");
        apply_->setObjectName("SceneEnvironmentApply");
        apply_->setProperty("variant", "primary");
        actions_ = new QHBoxLayout;
        actions_->addStretch();
        actions_->addWidget(reset_);
        actions_->addWidget(apply_);
        footerLayout->addLayout(actions_);
        connect(reset_, &QPushButton::clicked, this, [this] { commit({}); });
        connect(apply_, &QPushButton::clicked, this, [this] { commit(draft_.value); });
        connect(reload_, &QPushButton::clicked, this, [this] {
            if (!editable())
                return;
            draft_.value = draft_.original = services_.editScene().environmentSettings();
            reconcile();
        });
        poll_.setInterval(250);
        connect(&poll_, &QTimer::timeout, this, [this] { reconcile(); });
        reconcile();
    }

    std::function<void()> draftChanged;
    bool current() const
    {
        return !retired_ && draft_.context.current(services_);
    }
    bool modified() const
    {
        return draft_.value != draft_.original;
    }
    bool saveDraft()
    {
        return commit(draft_.value);
    }
    void retire()
    {
        retired_ = true;
        poll_.stop();
        draftChanged = {};
    }

    void invalidateAssets()
    {
        texture_->invalidate();
        ibl_->invalidate();
    }
    void reconcile()
    {
        if (!current())
        {
            poll_.stop();
            setEnabled(false);
            return;
        }
        if (!services_.isEditing())
        {
            if (!isVisible())
            {
                poll_.stop();
                return;
            }
            if (!poll_.isActive())
                poll_.start();
            const auto *runtime = services_.runtimeScene();
            const auto generation = services_.runtimeSceneGeneration();
            if (generation_ != generation)
            {
                generation_ = generation;
                displayed_.reset();
            }
            status_->setText(runtime ? translate("Runtime · Read only") : translate("Runtime scene unavailable"));
            status_->show();
            reload_->hide();
            body_->setEnabled(false);
            footer_->setEnabled(false);
            body_->setVisible(runtime != nullptr);
            if (runtime)
            {
                const auto value = runtime->environmentSettings();
                display(value);
                derived(value, *runtime);
            }
            return;
        }
        poll_.stop();
        generation_.reset();
        body_->show();
        const auto current = services_.editScene().environmentSettings();
        if (draft_.value == draft_.original || draft_.value == current)
            draft_.value = draft_.original = current;
        const bool conflict = current != draft_.original;
        status_->setVisible(conflict);
        reload_->setVisible(conflict);
        if (conflict)
            status_->setText(translate("Environment settings changed. Reload to discard this draft."));
        body_->setEnabled(editable() && !conflict);
        footer_->setEnabled(editable() && !conflict);
        display(draft_.value);
        changed();
    }
};
} // namespace Arc::Editor::LightingUi
