#pragma once
#include "LightingInspector.h"
#include <QDragEnterEvent>
#include <QMimeData>
#include <QSpinBox>
#include <QMenu>
#include <QStylePainter>
#include <QStyleOptionComboBox>
#include <bit>

namespace Arc::Editor::LightingUi
{
using Binding = Scene::MaterialBinding;
using Overrides = Scene::MaterialOverrides;
using Surface = Core::SurfaceMaterial;

// One entry per primitive. materialSlot only indexes the model's material table.
inline std::vector<Core::Uuid> meshSlots(const Assets::AssetRegistry &registry, const ModelProvider &snapshot,
                                         Core::Uuid id)
{
    if (!id.isValid())
        return {};
    if (Assets::builtinPrimitiveMesh(id))
        return {Assets::builtinPrimitiveMaterialId()};
    auto model = snapshot ? snapshot(id) : nullptr;
    std::vector<Core::Uuid> result;
    if (model)
    {
        auto geometry = id;
        for (auto &skin : model->skinnedMeshes)
            if (skin.id == id)
                geometry = skin.mesh;
        for (auto &mesh : model->meshes)
            if (mesh.id == geometry)
            {
                if (mesh.submeshes.size() > 1024)
                    return {};
                for (auto &part : mesh.submeshes)
                {
                    if (part.materialSlot >= model->materials.size())
                        return {};
                    result.push_back(model->materials[part.materialSlot].id);
                }
                return result;
            }
        return {};
    }
    auto *owner = Assets::modelResourceOwner(registry, id);
    if (!owner)
        return {};
    auto &settings = owner->importSettings;
    auto count = settings.find("model.slots/" + id.toString());
    if (count == settings.end())
        return {};
    auto n = std::get_if<std::int64_t>(&count->second);
    if (!n || *n < 1 || *n > 1024)
        return {};
    for (int i = 0; i < *n; ++i)
    {
        auto it = settings.find("model.default/" + id.toString() + "/" + std::to_string(i));
        auto *text = it == settings.end() ? nullptr : std::get_if<std::string>(&it->second);
        result.push_back(text ? Core::Uuid::parse(*text).value_or(Core::Uuid{}) : Core::Uuid{});
    }
    return result;
}

class BindingCombo final : public QComboBox
{
    void paintEvent(QPaintEvent *) override
    {
        QStylePainter painter(this);
        QStyleOptionComboBox option;
        initStyleOption(&option);
        const auto rect =
            style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, this);
        option.currentText =
            fontMetrics().elidedText(option.currentText, Qt::ElideMiddle, qMax(0, rect.width() - 6));
        painter.drawComplexControl(QStyle::CC_ComboBox, option);
        painter.drawControl(QStyle::CE_ComboBoxLabel, option);
    }
    int dropped(const QMimeData *data) const
    {
        auto uuid = data->data("application/x-arc-asset-uuid");
        return uuid.isEmpty() ? -1 : findData(QString::fromUtf8(uuid));
    }
    void dragEnterEvent(QDragEnterEvent *e) override
    {
        if (dropped(e->mimeData()) > 0)
            e->acceptProposedAction();
        else
            e->ignore();
    }
    void dragMoveEvent(QDragMoveEvent *e) override
    {
        if (dropped(e->mimeData()) > 0)
            e->acceptProposedAction();
        else
            e->ignore();
    }
    void dropEvent(QDropEvent *e) override
    {
        int index = dropped(e->mimeData());
        if (index <= 0)
        {
            e->ignore();
            return;
        }
        e->acceptProposedAction();
        setCurrentIndex(index);
    }

  public:
    BindingCombo()
    {
        setAcceptDrops(true);
        Theme::configureComboBox(this);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setMinimumWidth(0);
    }
    Core::Uuid selected() const
    {
        return Core::Uuid::parse(currentData().toString().toStdString()).value_or(Core::Uuid{});
    }
    void populate(const Assets::AssetRegistry &assets, Assets::AssetType type, Core::Uuid selectedId,
                  QString empty, QString tooltip = {})
    {
        QSignalBlocker block(this);
        clear();
        addItem(empty, QString{});
        for (auto *r : assets.findByType(type))
        {
            if (r->status != Assets::AssetImportStatus::Ready)
                continue;
            addItem(QString::fromStdWString(r->relativePath.generic_wstring()),
                    QString::fromStdString(r->id.toString()));
        }
        Theme::formatAssetComboLabels(this);
        setItemData(0, tooltip.isEmpty() ? empty : tooltip, Qt::ToolTipRole);
        auto key = QString::fromStdString(selectedId.toString());
        if (selectedId.isValid() && findData(key) < 0)
        {
            addItem(translate("Missing resource") + " " + key, key);
            setItemData(count() - 1, itemText(count() - 1), Qt::ToolTipRole);
        }
        setCurrentIndex(selectedId.isValid() ? findData(key) : 0);
        setToolTip(currentData(Qt::ToolTipRole).toString());
    }
};

inline QToolButton *disclosure(QString name, QWidget *body, bool expanded)
{
    auto *b = new QToolButton;
    b->setObjectName(name);
    b->setAutoRaise(true);

    auto show = [body, b](bool on) {
        b->setIcon(Icons::icon(on ? Icons::Id::ChevronDown : Icons::Id::ChevronRight, 12));
        body->setVisible(on);
    };
    QObject::connect(b, &QToolButton::clicked, b, [show, body] { show(body->isHidden()); });
    b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

    show(expanded);
    return b;
}

struct BindingSource
{
    EditorServices &services;
    Scene::Entity entity;
    bool sprite;
    const Assets::AssetRegistry &assets;
    ModelProvider snapshot;
    OpenMaterial edit;
    std::function<bool()> session;
    Context context;
    Core::Uuid mesh;
    bool current() const
    {
        if ((session && !session()) || !context.current(services) || !services.isEditing() ||
            services.selectedEntities().size() != 1 || services.selectedEntity() != entity)
            return false;
        auto &scene = services.editScene();
        if (!scene.isAlive(entity))
            return false;
        if (sprite)
            return scene.hasComponent<Scene::SpriteComponent>(entity);
        return scene.hasComponent<Scene::MeshRendererComponent>(entity) &&
               scene.getComponent<Scene::MeshRendererComponent>(entity).meshAsset == mesh;
    }
    std::vector<Core::Uuid> mapping() const
    {
        return sprite ? std::vector<Core::Uuid>(1) : meshSlots(assets, snapshot, mesh);
    }
    Binding read(size_t i) const
    {
        auto &scene = services.editScene();
        return sprite ? scene.getComponent<Scene::SpriteComponent>(entity).material
                      : scene.getComponent<Scene::MeshRendererComponent>(entity).binding(i);
    }
};

class BindingRow final : public QWidget
{
    BindingSource &src;
    size_t slot;
    Core::Uuid imported;
    QString prefix;
    Binding original, draft;
    Surface effective;
    std::optional<Surface> base;
    QSet<QString> embedded;
    QWidget *body = new QWidget;
    QVBoxLayout *layout = new QVBoxLayout(body);
    QToolButton *expand;
    BindingCombo *reference = new BindingCombo;
    QToolButton *open = new QToolButton;
    QLabel *message = note(""), *hint = note("");
    QPushButton *apply = nullptr, *revert = nullptr;
    QToolButton *more = nullptr;
    bool busy = false, conflict = false;
    struct FieldRow
    {
        Overrides::Field bit;
        QCheckBox *toggle;
        QWidget *row;
        QWidget *value;
        std::function<void()> sync;
    };
    std::vector<FieldRow> fields;
    bool dirty() const
    {
        return original != draft;
    }
    void warn(QString text)
    {
        message->setText(text);
        message->setVisible(!text.isEmpty());
    }
    Surface spriteDefaults() const
    {
        Surface result;
        const auto &sp = src.services.editScene().getComponent<Scene::SpriteComponent>(src.entity);
        result.alphaMode = sp.alphaMode;
        result.alphaCutoff = sp.alphaCutoff;
        result.doubleSided = sp.doubleSided;
        return result;
    }
    void resolve()
    {
        base.reset();
        embedded.clear();
        auto id = draft.materialAsset.isValid() ? draft.materialAsset : imported;
        auto *rec = src.assets.find(id);
        const bool standalone = rec && rec->type == Assets::AssetType::Material &&
                                rec->importer == "MaterialImporter" && rec->importerVersion == 1;
        open->setEnabled(standalone && draft.materialAsset.isValid());
        QString label = src.sprite ? translate("Sprite defaults") : translate("Imported material");
        QString tip;
        if (auto *r = src.assets.find(imported))
        {
            label = QString::fromStdWString(r->relativePath.filename().wstring());
            tip = QString::fromStdWString(r->relativePath.generic_wstring());
        }
        reference->populate(src.assets, Assets::AssetType::Material, draft.materialAsset,
                            translate("Inherit · %1").arg(label), tip);
        if (src.sprite && !id.isValid())
        {
            base = spriteDefaults();
        }
        else if (id == Assets::builtinPrimitiveMaterialId())
        {
            base = Assets::modelSurface(Assets::builtinPrimitiveModel().materials.front());
        }
        else if (standalone && src.services.projectContext())
        {
            std::string why;
            std::error_code ec;
            auto root = std::filesystem::canonical(src.services.projectContext()->assetsPath(), ec);
            if (!ec)
            {
                auto path = std::filesystem::canonical(root / rec->relativePath, ec);
                auto rel = path.lexically_relative(root);
                if (!ec && !rel.empty() && !rel.has_root_path() && *rel.begin() != "..")
                    base = Assets::loadMaterial(path, why);
            }
        }
        else if (id.isValid() && src.snapshot)
        {
            auto model = src.snapshot(id);
            if (!model && !src.sprite)
                model = src.snapshot(src.mesh);
            if (model)
            {
                for (auto &m : model->materials)
                    if (m.id == id)
                    {
                        base = Assets::modelSurface(m);
                        break;
                    }
                for (auto &image : model->images)
                    embedded.insert(QString::fromStdString(image.id.toString()));
            }
        }
        if (!base)
            warn(translate("Material unavailable") + " " +
                 (rec ? QString::fromStdWString(rec->relativePath.filename().wstring())
                      : QString::fromStdString(id.toString())));
        else if (!conflict)
            warn({});
    }
    void commit(Binding next)
    {
        if (busy)
            return;
        if (!src.current() || src.read(slot) != original || conflict)
        {
            warn(translate("Target changed. Revert to reload."));
            return;
        }
        auto map = src.mapping();
        if (slot >= map.size() || map[slot] != imported)
        {
            warn(translate("Target changed. Revert to reload."));
            return;
        }
        if (!next.parameters.mask)
            next.parameters = {};
        else
            next.parameters.values = next.parameters.apply({});
        if (next == original)
        {
            draft = original;
            resolve();
            render();
            return;
        }
        auto error = std::make_shared<std::string>();
        QPointer<BindingRow> guard(this);
        busy = true;
        bool ok = src.services.executeCommand(std::make_unique<SetMaterialBindingCommand>(
            src.entity, src.sprite ? MaterialTarget::Sprite : MaterialTarget::Mesh, slot, next, error));
        if (!guard)
            return;
        busy = false;
        if (!src.current())
            return;
        if (ok)
            original = draft = src.read(slot);
        resolve();
        render();
        if (!ok)
            warn(translate("Cannot apply changes") + " " + QString::fromStdString(*error));
    }
    void immediate(Binding value)
    {
        if (dirty())
        {
            warn(translate("Apply or revert this slot first."));
            return;
        }
        commit(value);
    }
    static bool relevant(Overrides::Field bit, const Surface &m)
    {
        switch (bit)
        {
        case Overrides::ToonBands:
            return m.mode == 3;
        case Overrides::Metallic:
        case Overrides::Roughness:
        case Overrides::MetallicRoughnessTexture:
            return m.mode == 2;
        case Overrides::NormalScale:
        case Overrides::Occlusion:
        case Overrides::Emissive:
        case Overrides::NormalTexture:
        case Overrides::OcclusionTexture:
        case Overrides::EmissiveTexture:
            return m.mode != 0;
        case Overrides::AlphaCutoff:
            return m.alphaMode == 1;
        default:
            return true;
        }
    }
    void render(bool sync = true)
    {
        auto mask = draft.parameters.mask;
        expand->setText(QString("#%1").arg(slot) + (mask ? QString(" · %1").arg(std::popcount(mask)) : QString{}));
        expand->setToolTip(translate("%1 overrides").arg(std::popcount(mask)));
        if (!apply)
            return;
        effective = draft.parameters.apply(base.value_or(Surface{}));
        bool compatibility = false;
        if (!src.sprite && effective.mode && !(mask & Overrides::Mode))
        {
            const auto *r = src.assets.find(draft.materialAsset);
            if (!r || r->importer != "MaterialImporter")
            {
                std::string reason;
                auto light = Rendering::captureLighting(src.services.editScene(), reason);
                compatibility = light && !light->active;
            }
        }
        auto text =
            compatibility
                ? translate("Without lights, this imported material renders Unlit. Override Mode to opt in.")
            : src.sprite && !effective.baseTexture.isValid() ? translate("Uses the Sprite texture.")
                                                             : QString{};
        hint->setText(text);
        hint->setVisible(!text.isEmpty());
        for (auto &f : fields)
        {
            bool on = (mask & f.bit) != 0, visible = relevant(f.bit, effective);
            QSignalBlocker block(f.toggle);
            f.toggle->setChecked(on);
            f.row->setVisible(visible && (base.has_value() || on));
            f.value->setVisible(visible);
            f.value->setEnabled(on);
            if (sync)
                f.sync();
        }
        apply->setEnabled(dirty() && !conflict && base.has_value());
        revert->setEnabled(dirty() || conflict);
    }
    template <class T, class Factory>
    void field(Overrides::Field bit, const char *name, const char *label, T Surface::*member, Factory create)
    {
        auto *row = new Fields;
        auto *line = new QGridLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(3);
        auto *toggle = new QCheckBox(translate(label));
        toggle->setToolTip(translate("Override this field"));
        toggle->setObjectName(prefix + "_Override_" + name);
        QString anchor = prefix + "_Value_" + name;
        auto *value = create(row, effective.*member, anchor.toUtf8().constData());
        value->setObjectName(anchor);
        line->addWidget(toggle, 0, 0);
        // Short scalars fit alongside the label. Colors and asset pickers need the full width.
        if constexpr (std::is_same_v<T, float> || std::is_same_v<T, bool> || std::is_same_v<T, int>)
        {
            line->addWidget(value, 0, 1);
            line->setColumnStretch(1, 1);
        }
        else
            line->addWidget(value, 1, 0, 1, 2);
        layout->addWidget(row);
        fields.push_back({bit, toggle, row, value, [row] { row->refresh(); }});
        connect(toggle, &QCheckBox::toggled, this, [this, member, bit](bool on) {
            auto &p = draft.parameters;
            if (on)
            {
                p.mask |= bit;
                p.values.*member = effective.*member;
                if constexpr (std::is_same_v<T, Core::Uuid>)
                {
                    if ((effective.*member).isValid() &&
                        !src.assets.isValidReference(effective.*member, Assets::AssetType::Texture))
                    {
                        p.values.*member = {};
                        warn(
                            translate("Embedded image inherited. Choose a project texture or apply to clear it."));
                    }
                }
            }
            else
            {
                p.mask &= ~bit;
                p.values.*member = Surface{}.*member;
                if (!p.mask)
                    p = {};
            }
            render();
        });
        row->changed = [this, member, bit] {
            if (draft.parameters.mask & bit)
            {
                draft.parameters.values.*member = effective.*member;
                render(false);
            }
        };
    }
    void build()
    {
        layout->setContentsMargins(4, 4, 1, 6);
        layout->setSpacing(6);
        layout->addWidget(hint);
        auto number = [](double lo, double hi) {
            return [=](Fields *f, float &v, const char *n) { return f->scalar(n, v, lo, hi); };
        };
        auto texture = [this](Fields *f, Core::Uuid &id, const char *) {
            auto *c = new BindingCombo;
            f->sync.push_back([this, c, &id] {
                c->populate(src.assets, Assets::AssetType::Texture, id, translate("None"));
                if (id.isValid() && embedded.contains(QString::fromStdString(id.toString())) &&
                    !src.assets.isValidReference(id, Assets::AssetType::Texture))
                {
                    QSignalBlocker b(c);
                    c->setItemText(c->currentIndex(), translate("Embedded image"));
                    c->setToolTip(translate("Embedded image"));
                }
            });
            connect(c, &QComboBox::currentIndexChanged, f, [f, c, &id](int) {
                id = c->selected();
                c->setToolTip(c->currentData(Qt::ToolTipRole).toString());
                f->touch();
            });
            return c;
        };
        field(Overrides::Mode, "mode", "Mode", &Surface::mode, [](Fields *f, int &v, const char *n) {
            return f->choice(n, v, {"Unlit", "Lambert", "PBR", "Toon"});
        });
        field(Overrides::BaseColor, "baseColor", "Base RGBA", &Surface::baseColor,
              [](Fields *f, auto &v, const char *n) { return f->color("", n, v, 1); });
        field(Overrides::BaseTexture, "baseTexture", "Base texture", &Surface::baseTexture, texture);
        field(Overrides::Metallic, "metallic", "Metallic", &Surface::metallic, number(0, 1));
        field(Overrides::Roughness, "roughness", "Roughness", &Surface::roughness, number(.045, 1));
        field(Overrides::MetallicRoughnessTexture, "metallicRoughnessTexture", "MR",
              &Surface::metallicRoughnessTexture, texture);
        field(Overrides::NormalScale, "normalScale", "Normal scale", &Surface::normalScale, number(0, 4));
        field(Overrides::NormalTexture, "normalTexture", "Normal", &Surface::normalTexture, texture);
        field(Overrides::Occlusion, "occlusion", "AO strength", &Surface::occlusion, number(0, 1));
        field(Overrides::OcclusionTexture, "occlusionTexture", "AO", &Surface::occlusionTexture, texture);
        field(Overrides::Emissive, "emissive", "Emission RGB", &Surface::emissive,
              [](Fields *f, auto &v, const char *n) { return f->color("", n, v, 10000); });
        field(Overrides::EmissiveTexture, "emissiveTexture", "Emission", &Surface::emissiveTexture, texture);
        field(Overrides::ToonBands, "toonBands", "Toon bands", &Surface::toonBands,
              [](Fields *f, int &v, const char *) {
                  auto *c = new QSpinBox;
                  c->setRange(1, 8);
                  c->setMaximumWidth(112);
                  c->setProperty("noButtons", true);
                  f->sync.push_back([c, &v] {
                      QSignalBlocker guard(c);
                      c->setValue(v);
                  });
                  connect(c, &QSpinBox::valueChanged, f, [f, &v](int n) {
                      v = n;
                      f->touch();
                  });
                  return c;
              });
        field(Overrides::AlphaMode, "alphaMode", "Alpha", &Surface::alphaMode,
              [](Fields *f, int &v, const char *n) { return f->choice(n, v, {"Opaque", "Mask", "Blend"}); });
        field(Overrides::AlphaCutoff, "alphaCutoff", "Cutoff", &Surface::alphaCutoff, number(0, 1));
        field(Overrides::DoubleSided, "doubleSided", "Double sided", &Surface::doubleSided,
              [](Fields *f, bool &v, const char *n) {
                  auto *c = f->check(n, v);
                  c->setText(translate("Enabled"));
                  return c;
              });
        auto *bar = new QHBoxLayout;
        apply = button("Apply");
        apply->setProperty("variant", "primary");
        apply->setObjectName(prefix + "_Apply");
        revert = button("Revert");
        revert->setObjectName(prefix + "_Revert");
        more = new QToolButton;
        more->setAutoRaise(true);
        more->setIcon(Icons::icon(Icons::Id::MoreDots, 14));
        more->setToolTip(translate("Material"));
        more->setPopupMode(QToolButton::InstantPopup);
        auto *menu = new QMenu(more);
        more->setMenu(menu);
        // Expose hidden overrides individually without switching shading or alpha mode.
        for (const auto &field : fields)
        {
            auto *hidden = menu->addAction(field.toggle->text());
            hidden->setCheckable(true);
            connect(menu, &QMenu::aboutToShow, hidden, [this, hidden, field] {
                hidden->setVisible((draft.parameters.mask & field.bit) && !relevant(field.bit, effective));
                hidden->setChecked(true);
            });
            connect(hidden, &QAction::triggered, field.toggle, [box = field.toggle] { box->setChecked(false); });
        }
        menu->addAction(translate("Clear material reference"), this,
                        [this] {
                            auto b = original;
                            b.materialAsset = {};
                            immediate(b);
                        })
            ->setObjectName(prefix + "_ClearReference");
        menu->addAction(translate("Clear overrides"), this,
                        [this] {
                            auto b = original;
                            b.parameters = {};
                            immediate(b);
                        })
            ->setObjectName(prefix + "_ClearOverrides");
        menu->addAction(translate("Reset slot"), this, [this] { immediate({}); })
            ->setObjectName(prefix + "_Reset");
        bar->addWidget(more);
        bar->addStretch();
        bar->addWidget(revert);
        bar->addWidget(apply);
        layout->addLayout(bar);
        connect(apply, &QPushButton::clicked, this, [this] { commit(draft); });
        connect(revert, &QPushButton::clicked, this, [this] {
            if (!src.current())
                return;
            auto map = src.mapping();
            if (slot >= map.size())
                return;
            draft = original = src.read(slot);
            imported = map[slot];
            conflict = false;
            resolve();
            render();
        });
        render();
    }

  public:
    BindingRow(BindingSource &source, size_t i, Core::Uuid inherited)
        : src(source), slot(i), imported(inherited),
          prefix(QString(src.sprite ? "SpriteMaterialSlot_%1" : "MeshMaterialSlot_%1").arg(slot))
    {
        setObjectName(prefix + "_Editor");
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(3);
        auto *bar = new QHBoxLayout;
        bar->setSpacing(3);
        expand = disclosure(prefix + "_Expand", body, false);
        reference->setObjectName(prefix);
        open->setAutoRaise(true);
        open->setObjectName(prefix + "_Open");
        open->setIcon(Icons::icon(Icons::Id::MaterialAsset, 14));
        open->setToolTip(translate("Edit shared material for all users"));
        bar->addWidget(expand);
        bar->addWidget(reference, 1);
        bar->addWidget(open);
        column->addLayout(bar);
        message->setProperty("warningBanner", true);
        column->addWidget(message);
        column->addWidget(body);
        hint->setParent(body);
        hint->hide();
        original = draft = src.read(slot);
        resolve();
        render();
        connect(expand, &QToolButton::clicked, this, [this] {
            if (!apply)
                build();
            else if (!body->isHidden())
                render(false);
        });
        connect(open, &QToolButton::clicked, this, [this] {
            if (src.current() && src.edit && src.read(slot) == original)
                src.edit(original.materialAsset);
        });
        connect(reference, &QComboBox::currentIndexChanged, this, [this](int) {
            auto next = original;
            next.materialAsset = reference->selected();
            QPointer<BindingRow> guard(this);
            immediate(next);
            if (guard && reference->selected() != original.materialAsset)
            {
                QSignalBlocker b(reference);
                reference->setCurrentIndex(
                    original.materialAsset.isValid()
                        ? reference->findData(QString::fromStdString(original.materialAsset.toString()))
                        : 0);
            }
        });
    }
    void reconcile(bool resources, Core::Uuid inherited)
    {
        if (busy)
            return;
        auto next = src.read(slot);
        if (next != original || imported != inherited)
        {
            if (dirty())
            {
                conflict = true;
                warn(translate("Target changed. Revert to reload."));
                render(false);
                return;
            }
            original = draft = next;
            imported = inherited;
            resources = true;
            conflict = false;
        }
        if (resources || (src.sprite && !draft.materialAsset.isValid() && base != spriteDefaults()))
        {
            resolve();
            render();
        }
        else if (apply && !src.sprite && !body->isHidden())
            render(false);
    }
};

class BindingSection final : public QWidget
{
    BindingSource source;
    std::vector<BindingRow *> rows;

  public:
    BindingSection(EditorServices &services, Scene::Entity entity, bool sprite,
                   const Assets::AssetRegistry &assets, ModelProvider snapshot, OpenMaterial edit,
                   std::function<bool()> session)
        : source{services, entity, sprite, assets, snapshot, edit, session, Context(services), {}}
    {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(0, 2, 0, 0);
        column->setSpacing(4);
        auto *body = new QWidget;
        auto *list = new QVBoxLayout(body);
        list->setContentsMargins(0, 0, 0, 0);
        list->setSpacing(4);
        auto *header = disclosure(sprite ? "SpriteMaterials" : "MeshMaterials", body, true);
        header->setText(translate("Material"));
        column->addWidget(header, 0, Qt::AlignLeft);
        column->addWidget(body);
        if (!sprite)
            source.mesh = services.editScene().getComponent<Scene::MeshRendererComponent>(entity).meshAsset;
        auto map = source.mapping();
        if (map.empty())
            list->addWidget(note("No valid mesh slots yet. Check the model import (1–1024 slots)."));
        for (size_t i = 0; i < map.size(); ++i)
        {
            auto *row = new BindingRow(source, i, map[i]);
            rows.push_back(row);
            list->addWidget(row);
        }
        setEnabled(source.current());
    }
    void reconcile(bool resources)
    {
        if (!source.current())
            return;
        auto map = source.mapping();
        if (map.size() != rows.size())
            return;
        for (size_t i = 0; i < map.size(); ++i)
            rows[i]->reconcile(resources, map[i]);
    }
};
} // namespace Arc::Editor::LightingUi
