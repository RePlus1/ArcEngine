#pragma once
#include "EditorLanguage.h"
#include "EditorTheme.h"
#include <Arc/Editor/LightingEditing.h>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QPainter>
#include <QTimer>
#include <QPointer>

namespace Arc::Editor::LightingUi
{
using I18n::translate;
inline QPushButton *button(const char *title)
{
    auto *b = new QPushButton(translate(title));
    b->setAutoDefault(false);
    b->setDefault(false);
    b->setMinimumWidth(0);
    return b;
}
inline QLabel *note(const char *title)
{
    auto *l = new QLabel(translate(title));
    l->setWordWrap(true);
    l->setMinimumWidth(0);
    l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    l->setProperty("muted", true);
    return l;
}
inline QFormLayout *form(QWidget *parent)
{
    auto *f = new QFormLayout(parent);
    f->setContentsMargins(3, 6, 3, 6);
    f->setSpacing(5);
    f->setRowWrapPolicy(QFormLayout::WrapLongRows);
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return f;
}
struct Context
{
    Core::Uuid session, document;
    std::size_t generation;
    explicit Context(EditorServices &s)
        : session(s.projectContext() ? s.projectContext()->sessionId() : Core::Uuid{}), document(s.documentId()),
          generation(s.documentGeneration())
    {
    }
    bool current(EditorServices &s) const
    {
        return document == s.documentId() && generation == s.documentGeneration() &&
               session == (s.projectContext() ? s.projectContext()->sessionId() : Core::Uuid{});
    }
};

// Bind only local draft values. Refresh never writes back to a scene.
class Decimal final : public QDoubleSpinBox
{
    QString textFromValue(double number) const override
    {
        auto text = QDoubleSpinBox::textFromValue(number);
        if (text.contains(locale().decimalPoint()))
        {
            while (text.endsWith('0'))
                text.chop(1);
            if (text.endsWith(locale().decimalPoint()))
                text.chop(1);
        }
        return text;
    }
};
class ResourceCombo : public QComboBox
{
  public:
    std::function<void()> deferred;
    void hidePopup() override
    {
        QComboBox::hidePopup();
        if (deferred)
            QTimer::singleShot(0, this, std::exchange(deferred, {}));
    }
};
class Fields : public QWidget
{
  public:
    using QWidget::QWidget;
    std::function<void()> changed;
    std::vector<std::function<void()>> sync, assets;
    void refresh()
    {
        for (auto &fn : sync)
            fn();
    }
    void refreshAssets()
    {
        for (auto &fn : assets)
            fn();
    }
    void touch()
    {
        if (changed)
            changed();
    }
    QDoubleSpinBox *scalar(const char *name, float &v, double lo, double hi)
    {
        auto *s = new Decimal;
        s->setObjectName(name);
        s->setDecimals(6);
        s->setRange(lo, hi);
        s->setSingleStep(hi <= 4 ? .01 : .1);
        s->setProperty("noButtons", true);
        s->setMaximumWidth(112);
        s->setMinimumWidth(88);
        s->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        s->setValue(v);
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, &v](double d) {
            v = static_cast<float>(d);
            touch();
        });
        sync.push_back([s, &v] {
            QSignalBlocker guard(s);
            s->setValue(v);
        });
        return s;
    }
    template <class V> QWidget *color(const char *title, const char *name, V &v, double hi)
    {
        auto *row = new QWidget;
        row->setObjectName(name);
        auto *grid = new QGridLayout(row);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setSpacing(3);
        auto *swatch = new QLabel;
        swatch->setFixedSize(18, 16);
        auto paint = [swatch, &v] {
            QPixmap image(18, 16);
            image.fill(QColor::fromRgbF(std::min(1.f, v.r), std::min(1.f, v.g), std::min(1.f, v.b)));
            swatch->setPixmap(image);
        };
        paint();
        sync.push_back(paint);
        auto *heading = new QHBoxLayout;
        heading->addWidget(swatch);
        heading->addWidget(new QLabel(translate(title)));
        heading->addStretch();
        grid->addLayout(heading, 0, 0, 1, 2);
        for (int i = 0; i < v.length(); ++i)
        {
            auto *s = scalar("", v[i], 0, i == 3 ? 1 : hi);
            s->setObjectName(QString(name) + QString("RGBA").at(i));
            s->setPrefix(QString("RGBA").mid(i, 1) + " ");
            s->setMinimumWidth(74);
            grid->addWidget(s, 1 + i / 2, i % 2);
            connect(s, &QDoubleSpinBox::valueChanged, this, paint);
        }
        return row;
    }
    QCheckBox *check(const char *name, bool &v)
    {
        auto *c = new QCheckBox;
        c->setObjectName(name);
        c->setChecked(v);
        connect(c, &QCheckBox::toggled, this, [this, &v](bool b) {
            v = b;
            touch();
        });
        sync.push_back([c, &v] {
            QSignalBlocker guard(c);
            c->setChecked(v);
        });
        return c;
    }
    QComboBox *choice(const char *name, int &v, std::initializer_list<const char *> labels)
    {
        auto *c = new QComboBox;
        c->setObjectName(name);
        for (auto text : labels)
            c->addItem(translate(text));
        Theme::configureComboBox(c);
        c->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        c->setCurrentIndex(v);
        connect(c, &QComboBox::currentIndexChanged, this, [this, &v](int i) {
            v = i;
            touch();
        });
        sync.push_back([c, &v] {
            QSignalBlocker guard(c);
            c->setCurrentIndex(v);
        });
        return c;
    }
    QComboBox *asset(const char *name, Core::Uuid &v, const Assets::AssetRegistry &registry,
                     Assets::AssetType type)
    {
        auto *c = new ResourceCombo;
        c->setObjectName(name);
        Theme::configureComboBox(c);
        c->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        auto fill = [c, &v, &registry, type] {
            QSignalBlocker guard(c);
            c->clear();
            c->addItem(translate("None"), QString{});
            for (auto *r : registry.findByType(type))
            {
                if (r->status == Assets::AssetImportStatus::Missing)
                    continue;
                c->addItem(QString::fromStdWString(r->relativePath.wstring()),
                           QString::fromStdString(r->id.toString()));
            }
            auto id = QString::fromStdString(v.toString());
            if (v.isValid() && c->findData(id) < 0)
                c->addItem(translate("Missing resource") + " " + id, id);
            c->setCurrentIndex(v.isValid() ? c->findData(id) : 0);
            Theme::formatAssetComboLabels(c);
            c->setToolTip(c->currentData(Qt::ToolTipRole).toString());
        };
        fill();
        auto schedule = [c, fill] {
            if (c->view()->isVisible())
                c->deferred = fill;
            else
                fill();
        };
        sync.push_back(schedule);
        assets.push_back(schedule);
        connect(c, &QComboBox::currentIndexChanged, this, [this, c, &v](int) {
            v = Core::Uuid::parse(c->currentData().toString().toStdString()).value_or(Core::Uuid{});
            c->setToolTip(c->currentData(Qt::ToolTipRole).toString());
            touch();
        });
        return c;
    }
};

class Parameters final : public Fields
{
    QGridLayout *grid;
    QGroupBox *base, *textures, *render;
    QFormLayout *b, *t, *r;
    bool wide = false;
    Core::SurfaceMaterial &m;
    void layoutGroups()
    {
        grid->addWidget(base, 1, 0, wide ? 2 : 1, 1, Qt::AlignTop);
        grid->addWidget(textures, wide ? 1 : 2, wide ? 1 : 0, Qt::AlignTop);
        grid->addWidget(render, wide ? 2 : 3, wide ? 1 : 0, Qt::AlignTop);
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(1, wide ? 1 : 0);
    }
    void resizeEvent(QResizeEvent *e) override
    {
        Fields::resizeEvent(e);
        if (wide != (width() >= 580))
        {
            wide = !wide;
            layoutGroups();
        }
    }

  public:
    Parameters(Core::SurfaceMaterial &draft, const Assets::AssetRegistry &registry) : m(draft)
    {
        grid = new QGridLayout(this);
        grid->setContentsMargins(0, 0, 0, 0);
        auto *mode = choice("MaterialMode", m.mode, {"Unlit", "Lambert", "PBR", "Toon"});
        grid->addWidget(mode, 0, 0, 1, 2);
        base = new QGroupBox(translate("Surface"));
        textures = new QGroupBox(translate("Texture channels"));
        render = new QGroupBox(translate("Render settings"));
        layoutGroups();
        b = form(base);
        t = form(textures);
        r = form(render);
        b->addRow(color("Base RGBA", "MaterialBaseColor", m.baseColor, 1));
        b->addRow(translate("Metallic"), scalar("MaterialMetallic", m.metallic, 0, 1));
        b->addRow(translate("Roughness"), scalar("MaterialRoughness", m.roughness, .045, 1));
        b->addRow(translate("Normal scale"), scalar("MaterialNormalScale", m.normalScale, 0, 4));
        b->addRow(translate("AO strength"), scalar("MaterialOcclusion", m.occlusion, 0, 1));
        b->addRow(color("Emission RGB", "MaterialEmissive", m.emissive, 10000));
        auto *bands = new QSpinBox;
        bands->setObjectName("MaterialToonBands");
        bands->setProperty("noButtons", true);
        bands->setMaximumWidth(112);
        bands->setRange(1, 8);
        bands->setValue(m.toonBands);
        connect(bands, &QSpinBox::valueChanged, this, [this](int i) {
            m.toonBands = i;
            touch();
        });
        sync.push_back([this, bands] {
            QSignalBlocker guard(bands);
            bands->setValue(m.toonBands);
        });
        b->addRow(translate("Toon bands"), bands);
        auto texture = [&](const char *label, const char *name, Core::Uuid &id, const char *tip) {
            auto *c = asset(name, id, registry, Assets::AssetType::Texture);
            t->addRow(translate(label), c);
            t->labelForField(c)->setToolTip(translate(tip));
        };
        texture("Base", "MaterialBaseTexture", m.baseTexture, "Base color (sRGB)");
        texture("Normal", "MaterialNormalTexture", m.normalTexture, "Normal (linear)");
        texture("MR", "MaterialMetallicRoughnessTexture", m.metallicRoughnessTexture,
                "Linear G = roughness, B = metallic");
        texture("AO", "MaterialOcclusionTexture", m.occlusionTexture, "Linear R = occlusion");
        texture("Emission", "MaterialEmissiveTexture", m.emissiveTexture, "Emission (sRGB)");
        r->addRow(translate("Alpha"), choice("MaterialAlphaMode", m.alphaMode, {"Opaque", "Mask", "Blend"}));
        r->addRow(translate("Cutoff"), scalar("MaterialAlphaCutoff", m.alphaCutoff, 0, 1));
        r->addRow(translate("Double sided"), check("MaterialDoubleSided", m.doubleSided));
        sync.push_back([this] { visibility(); });
        visibility();
    }
    void visibility()
    {
        b->setRowVisible(1, m.mode == 2);
        b->setRowVisible(2, m.mode == 2);
        for (int i = 3; i <= 5; ++i)
            b->setRowVisible(i, m.mode != 0);
        b->setRowVisible(6, m.mode == 3);
        for (int i = 1; i <= 4; ++i)
            t->setRowVisible(i, i == 2 ? m.mode == 2 : m.mode != 0);
        r->setRowVisible(1, m.alphaMode == 1);
    }
};
} // namespace Arc::Editor::LightingUi
