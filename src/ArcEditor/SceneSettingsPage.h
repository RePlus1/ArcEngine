#pragma once
#include "DocumentDraft.h"
#include "SceneEnvironment.h"
#include <QButtonGroup>
#include <QScrollArea>
#include <QStackedWidget>

namespace Arc::Editor
{
class SceneSettingsPage final : public QWidget, public DocumentDraft
{
    EditorServices &services_;
    LightingUi::SceneEnvironment *environment_;
    QBoxLayout *columns_;
    QWidget *navigation_;
    QBoxLayout *choices_;
    QStackedWidget *sections_;
    QWidget *gravity_;
    QLabel *physicsStatus_;
    std::array<LightingUi::Decimal *, 5> axes_{};
    QLabel *title_;
    QWidget *content_;
    static constexpr int navigationWidth = 128;
    static constexpr int normalInset = 24;
    bool compact_ = false;
    std::array<std::optional<float>, 5> baseline_{};
    std::array<double, 5> shown_{};

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        const int reserve = style()->pixelMetric(QStyle::PM_ScrollBarExtent);
        const int input = std::clamp(fontMetrics().horizontalAdvance("-1000.000000") + 18, 98, 112);
        const int axis = std::max(12, fontMetrics().horizontalAdvance("W"));
        const int vectorWidth = 3 * (input + axis + 4) + 2 * 7;
        const bool narrow = width() < navigationWidth + normalInset * 2 + vectorWidth + reserve;
        if (compact_ != narrow || !navigation_->property("compact").isValid())
        {
            compact_ = narrow;
            navigation_->setProperty("compact", narrow);
            navigation_->style()->unpolish(navigation_);
            navigation_->style()->polish(navigation_);
            navigation_->update();
            for (auto *item : navigation_->findChildren<QPushButton *>())
            {
                item->style()->unpolish(item);
                item->style()->polish(item);
            }
            columns_->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
            choices_->setDirection(narrow ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
            choices_->setContentsMargins(0, narrow ? 0 : 20, narrow ? 0 : 1, narrow ? 1 : 0);
            navigation_->setMinimumSize(narrow ? 0 : navigationWidth, narrow ? 30 : 0);
            navigation_->setMaximumSize(narrow ? QWIDGETSIZE_MAX : navigationWidth, narrow ? 30 : QWIDGETSIZE_MAX);
            const int inset = narrow ? 12 : normalInset;
            content_->layout()->setContentsMargins(inset, narrow ? 10 : 20, inset, 0);
        }
    }
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        sync();
    }
    void hideEvent(QHideEvent *event) override
    {
        if (playback)
            playback(false);
        QWidget::hideEvent(event);
    }
    QVBoxLayout *section(const char *heading)
    {
        auto *scroll = new LightingUi::SettingsScroll;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        auto *content = new QWidget;
        content->setMaximumWidth(640);
        auto *layout = new QVBoxLayout(content);
        layout->setContentsMargins(0, 0, 12, 16);
        layout->setAlignment(Qt::AlignTop);
        layout->setSpacing(16);
        auto *title = new QLabel(I18n::translate(heading));
        title->setProperty("settingsHeading", true);
        layout->addWidget(title);
        scroll->setWidget(content);
        sections_->addWidget(scroll);
        return layout;
    }

    void editAxis(int index)
    {
        auto *field = axes_[index];
        if (!environment_->current() || !services_.isEditing() || services_.isPrefabDocument() ||
            !field->isEnabled())
            return;
        const auto baseline = std::exchange(baseline_[index], std::nullopt);
        auto settings = services_.editScene().physicsSettings();
        auto &value = index < 2 ? settings.box2DGravity[index] : settings.joltGravity[index - 2];
        if (baseline != value)
        {
            sync();
            return;
        }
        if (shown_[index] == field->value())
        {
            sync();
            return;
        }
        value = static_cast<float>(field->value());
        if (Scene::validPhysicsSettings(settings) && settings != services_.editScene().physicsSettings())
            static_cast<void>(
                services_.executeCommand(std::make_unique<SetScenePhysicsSettingsCommand>(settings)));
        sync();
    }

    void buildPhysics()
    {
        auto *layout = section("Gravity settings");
        auto *physics = new QWidget;
        physics->setObjectName("ScenePhysicsSettings");
        auto *outer = new QVBoxLayout(physics);
        outer->setContentsMargins(0, 0, 0, 0);
        physicsStatus_ = LightingUi::note("Runtime · Read only");
        outer->addWidget(physicsStatus_);
        gravity_ = new QWidget;
        gravity_->setObjectName("SceneGravityFields");
        outer->addWidget(gravity_);
        auto *form = new QVBoxLayout(gravity_);
        form->setContentsMargins(0, 0, 0, 0);
        form->setSpacing(7);
        for (int jolt = 0; jolt <= 1; ++jolt)
        {
            auto *row = new LightingUi::SettingsRow(jolt ? "Jolt" : "Box2D");
            form->addWidget(row);
            for (int axis = 0; axis < 2 + jolt; ++axis)
            {
                const int index = axis + 2 * jolt;
                auto *field = axes_[index] = new LightingUi::Decimal;
                field->setObjectName(QString("%1Gravity_%2").arg(jolt ? "Jolt" : "Box2D").arg(axis));
                field->setProperty("noButtons", true);
                field->setRange(-1000, 1000);
                field->setDecimals(6);
                field->setSingleStep(.1);
                field->setMaximumWidth(112);
                field->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                row->add(field, axis == 0 ? "X" : axis == 1 ? "Y" : "Z");
                connect(field, &QDoubleSpinBox::editingFinished, this, [this, index] { editAxis(index); });
            }
        }
        layout->addWidget(physics);
    }

  public:
    explicit SceneSettingsPage(EditorServices &services) : services_(services)
    {
        setObjectName("SceneSettingsPage");
        setAttribute(Qt::WA_StyledBackground);
        columns_ = new QHBoxLayout(this);
        columns_->setContentsMargins(0, 0, 0, 0);
        columns_->setSpacing(0);
        navigation_ = new QWidget;
        navigation_->setObjectName("SceneSettingsNavigation");
        navigation_->setAttribute(Qt::WA_StyledBackground);
        navigation_->setFixedWidth(navigationWidth);
        choices_ = new QVBoxLayout(navigation_);
        choices_->setContentsMargins(0, 20, 1, 0);
        choices_->setSpacing(2);
        columns_->addWidget(navigation_);
        content_ = new QWidget;
        content_->setObjectName("SceneSettingsContent");
        content_->setAttribute(Qt::WA_StyledBackground);
        auto *contentLayout = new QVBoxLayout(content_);
        contentLayout->setContentsMargins(normalInset, 20, normalInset, 0);
        contentLayout->setSpacing(13);
        title_ = new QLabel(I18n::translate("Environment"));
        title_->setFixedHeight(28);
        title_->setObjectName("SceneSettingsTitle");
        contentLayout->addWidget(title_);
        sections_ = new QStackedWidget;
        contentLayout->addWidget(sections_, 1);
        columns_->addWidget(content_, 1);
        auto *group = new QButtonGroup(this);
        for (int index = 0; index < 2; ++index)
        {
            auto *item = LightingUi::button(index ? "Physics" : "Environment");
            item->setObjectName(index ? "SceneGravityToggle" : "SceneEnvironmentToggle");
            item->setIcon(Icons::icon(index ? Icons::Id::PhysicsWireframe : Icons::Id::SpaceWorld, 14,
                                      Theme::color(Theme::Colors::textSecondary)));
            item->setIconSize(QSize(14, 14));
            item->setFixedHeight(28);
            item->setCheckable(true);
            item->setChecked(index == 0);
            item->setFocusPolicy(Qt::StrongFocus);
            group->addButton(item, index);
            choices_->addWidget(item);
        }
        choices_->addStretch();
        environment_ = new LightingUi::SceneEnvironment(services);
        sections_->addWidget(environment_);
        buildPhysics();
        connect(group, &QButtonGroup::idClicked, sections_, &QStackedWidget::setCurrentIndex);
        connect(sections_, &QStackedWidget::currentChanged, this, [this](int index) {
            title_->setText(I18n::translate(index ? "Physics" : "Environment"));
            sync();
        });
        sync();
    }
    std::function<void(bool)> playback;
    void onDraftChanged(std::function<void()> fn)
    {
        environment_->draftChanged = std::move(fn);
    }
    bool modified() const override
    {
        return environment_->modified();
    }
    bool saveDraft() override
    {
        return environment_->saveDraft();
    }
    bool current() const
    {
        return environment_->current();
    }
    void retire()
    {
        if (playback)
            playback(false);
        playback = {};
        environment_->retire();
        setEnabled(false);
    }
    void showResourceError(const std::string &error)
    {
        environment_->showResourceError(error);
    }
    void invalidateAssets()
    {
        environment_->invalidateAssets();
    }
    void sync()
    {
        if (!current())
            return;
        if (playback)
            playback(isVisible() && services_.isPlaying());
        environment_->reconcile();
        const bool edit = services_.isEditing();
        const auto *scene = edit ? &services_.editScene() : services_.runtimeScene();
        physicsStatus_->setVisible(!edit);
        physicsStatus_->setText(I18n::translate(scene ? "Runtime · Read only" : "Runtime scene unavailable"));
        gravity_->setVisible(scene != nullptr);
        gravity_->setEnabled(edit && !services_.isPrefabDocument());
        if (!scene)
            return;
        const auto settings = scene->physicsSettings();
        for (int index = 0; index < 5; ++index)
        {
            auto *field = axes_[index];
            const float value = index < 2 ? settings.box2DGravity[index] : settings.joltGravity[index - 2];
            if (edit && field->hasFocus() && baseline_[index] && field->value() != shown_[index])
                continue;
            const QSignalBlocker block(field);
            field->setValue(value);
            baseline_[index] = value;
            shown_[index] = field->value();
        }
    }
};
} // namespace Arc::Editor
