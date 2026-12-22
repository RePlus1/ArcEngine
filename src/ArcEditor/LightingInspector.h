#pragma once
#include "MaterialParameterWidget.h"
#include "EditorIcons.h"
#include <Arc/Assets/Model.h>
#include <Arc/Assets/BuiltinPrimitives.h>
#include <QToolButton>

namespace Arc::Editor::LightingUi
{
inline bool handles(std::string_view id)
{
    return id == "Light";
}
template <class T>
bool commit(EditorServices &s, const Context &context, Scene::Entity entity, const std::optional<T> &before,
            std::optional<T> after, QLabel *status)
{
    auto &scene = s.editScene();
    if (!context.current(s) || !s.isEditing() || s.selectedEntities().size() != 1 ||
        s.selectedEntity() != entity || !scene.isAlive(entity) ||
        scene.hasComponent<T>(entity) != before.has_value() ||
        (before && scene.getComponent<T>(entity) != *before))
    {
        status->setText(translate("Target changed. Revert to reload."));
        status->show();
        return false;
    }
    auto error = std::make_shared<std::string>();
    QPointer<QLabel> label = status;
    const bool ok = s.executeCommand(std::make_unique<SetLightingComponentCommand<T>>(entity, after, error));
    if (label)
    {
        label->setText(ok ? QString{} : translate("Cannot apply changes") + " " + QString::fromStdString(*error));
        label->setVisible(!ok);
    }
    return ok;
}
// Only the Inspector picker knows these keys. All three create the same Light component.
struct LightChoice
{
    const char *key;
    const char *label;
    int type;
};
inline constexpr LightChoice lightChoices[] = {
    {"Light", "Light (Directional)", 0},
    {"__light_point", "Light (Point)", 1},
    {"__light_spot", "Light (Spot)", 2},
};

inline std::optional<Scene::LightComponent> newLightPreset(int type)
{
    if (type < 0 || type > 2)
        return std::nullopt;
    return Scene::LightComponent{type, glm::vec3(1.0F), type == 0 ? 1.0F : 16.0F,
                                 type == 0 ? 10.0F : 16.0F, 20.0F, 30.0F, true};
}

inline bool add(EditorServices &s, const Context &ctx, Scene::Entity e, int type, QLabel *status)
{
    const auto light = newLightPreset(type);
    return light && Scene::validLight(*light) && commit<Scene::LightComponent>(s, ctx, e, {}, light, status);
}

using ModelProvider = std::function<std::shared_ptr<const Assets::ModelAsset>(Core::Uuid)>;
using OpenMaterial = std::function<void(Core::Uuid)>;
template <class T> class Card final : public Fields
{
    EditorServices &services;
    Scene::Entity entity;
    Context context;
    T original, draft;
    QLabel *status = note(""), *budget = note("");
    QPushButton *apply = button("Apply Changes"), *reset = button("Revert");
    QFormLayout *f;
    bool busy = false;
    void updateState()
    {
        const bool dirty = draft != original;
        apply->setEnabled(dirty && services.isEditing());
        reset->setEnabled(dirty);
        if constexpr (std::is_same_v<T, Scene::LightComponent>)
        {
            f->setRowVisible(4, draft.type != 0);
            f->setRowVisible(5, draft.type == 2);
            f->setRowVisible(6, draft.type == 2);
            int n = 0;
            auto &scene = services.editScene();
            for (auto e : scene.query<T>())
                if (scene.getComponent<T>(e).enabled)
                    ++n;
            budget->setText(translate("Enabled lights: %1 / 8").arg(n));
        }
    }

  public:
    Card(EditorServices &s, Scene::Entity e)
        : services(s), entity(e), context(s), original(s.editScene().getComponent<T>(e)), draft(original)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *fields = new QWidget;
        f = form(fields);
        layout->addWidget(fields);
        if constexpr (std::is_same_v<T, Scene::LightComponent>)
        {
            f->addRow(translate("Enabled"), check("LightingEnabled", draft.enabled));
            f->addRow(translate("Type"), choice("LightingType", draft.type, {"Directional", "Point", "Spot"}));
            f->addRow(color("Linear RGB", "LightingColor", draft.color, 1));
            f->addRow(translate("Intensity"), scalar("LightingIntensity", draft.intensity, 0, 100000));
            f->addRow(translate("Range"), scalar("LightingRange", draft.range, .001, 100000));
            f->addRow(translate("Inner half-angle"), scalar("LightingInnerAngle", draft.innerAngle, 0, 89.8));
            f->addRow(translate("Outer half-angle"), scalar("LightingOuterAngle", draft.outerAngle, .1, 89.9));
            layout->addWidget(budget);
            layout->addWidget(note("Direction follows local -Z. Disabled lights still activate lighting."));
        }
        changed = [this] { updateState(); };
        status->setProperty("warningBanner", true);
        status->hide();
        layout->addWidget(status);
        auto *actions = new QHBoxLayout;
        if constexpr (std::is_same_v<T, Scene::LightComponent>)
            setObjectName("LightEditor");
        apply->setObjectName("MaterialApply");
        apply->setProperty("variant", "primary");
        actions->addWidget(reset);
        actions->addWidget(apply);
        layout->addLayout(actions);
        connect(reset, &QPushButton::clicked, this, [this] {
            draft = original;
            status->hide();
            reconcile(true);
        });
        connect(apply, &QPushButton::clicked, this, [this] {
            busy = true;
            QPointer<Card> guard(this);
            const bool ok = commit<T>(services, context, entity, original, draft, status);
            if (!guard)
                return;
            busy = false;
            if (ok)
            {
                original = draft;
                updateState();
            }
        });
        if (s.selectedEntities().size() != 1)
            layout->insertWidget(0, note("Select one entity to edit lighting."));
        setEnabled(s.isEditing() && s.selectedEntities().size() == 1);
        updateState();
    }
    void removeComponent()
    {
        commit<T>(services, context, entity, original, std::nullopt, status);
    }
    void reconcile(bool resources = false)
    {
        if (busy || !context.current(services))
            return;
        auto &scene = services.editScene();
        if (!scene.isAlive(entity) || !scene.hasComponent<T>(entity))
            return;
        const auto now = scene.getComponent<T>(entity);
        if (draft == original && (resources || now != original))
        {
            original = draft = now;
            refresh();
        }
        updateState();
    }
};
} // namespace Arc::Editor::LightingUi
