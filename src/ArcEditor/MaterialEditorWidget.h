#pragma once
#include "DocumentDraft.h"
#include "MaterialParameterWidget.h"
#include <QScrollArea>

namespace Arc::Editor
{
class MaterialEditorWidget final : public QWidget, public DocumentDraft
{
    EditorServices &services;
    const Project::ProjectContext &project;
    Assets::AssetRegistry &assets;
    Core::Uuid id;
    LightingUi::Context context;
    Core::SurfaceMaterial baseline, draft;
    std::string hash;
    LightingUi::Parameters *params;
    QLabel *status, *title;
    QPushButton *apply, *reset;
    bool valid = false, submitting = false;
    bool textureReady(Core::Uuid value) const
    {
        const auto *rec = assets.find(value);
        return !value.isValid() ||
               (rec && rec->type == Assets::AssetType::Texture && rec->status == Assets::AssetImportStatus::Ready);
    }
    using Update = std::function<void()>;
    Update onSaved, onTitle;
    void state()
    {
        const bool editable = context.current(services) && services.isEditing() && !hash.empty();
        params->setEnabled(editable);
        apply->setEnabled(editable && modified() && valid);
        reset->setEnabled(modified() || !valid);
        onTitle();
    }
    bool fail(const std::string &error)
    {
        valid = false;
        status->setText(I18n::translate("Material unavailable") + " " + QString::fromStdString(error));
        status->show();
        state();
        return false;
    }

  public:
    MaterialEditorWidget(EditorServices &s, const Project::ProjectContext &p, Assets::AssetRegistry &a,
                         Core::Uuid asset, Update saved, Update titleChanged)
        : services(s), project(p), assets(a), id(asset), context(s), onSaved(std::move(saved)),
          onTitle(std::move(titleChanged))
    {
        using namespace LightingUi;
        setObjectName("MaterialEditorWidget");
        auto *layout = new QVBoxLayout(this);
        title = new QLabel;
        layout->addWidget(title);
        auto *scroll = new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        params = new Parameters(draft, a);
        auto *page = new QWidget;
        auto *stack = new QVBoxLayout(page);
        stack->addWidget(params);
        stack->addStretch();
        scroll->setWidget(page);
        layout->addWidget(scroll, 1);
        status = note("");
        status->setProperty("warningBanner", true);
        layout->addWidget(status);
        auto *row = new QHBoxLayout;
        reset = button("Revert");
        apply = button("Apply Changes");
        apply->setObjectName("MaterialApply");
        apply->setProperty("variant", "primary");
        row->addStretch();
        row->addWidget(reset);
        row->addWidget(apply);
        layout->addLayout(row);
        params->changed = [this] {
            params->visibility();
            state();
        };
        connect(reset, &QPushButton::clicked, this, [this] { reload(true); });
        connect(apply, &QPushButton::clicked, this, [this] { saveDraft(); });
        reload(true);
    }
    bool modified() const override
    {
        return draft != baseline;
    }
    void reload(bool discard = false)
    {
        if (submitting)
            return;
        if (!context.current(services))
        {
            fail("MATERIAL_CONTEXT_STALE");
            return;
        }
        const auto *rec = assets.find(id);
        if (!rec || rec->type != Assets::AssetType::Material || rec->importer != "MaterialImporter" ||
            rec->importerVersion != 1)
        {
            fail("MATERIAL_RESOURCE_MISSING");
            return;
        }
        title->setText(QString::fromStdWString(rec->relativePath.filename().wstring()));
        std::error_code ec;
        const auto root = std::filesystem::canonical(project.assetsPath(), ec);
        if (ec)
        {
            fail("MATERIAL_ROOT_MISSING");
            return;
        }
        const auto path = std::filesystem::canonical(root / rec->relativePath, ec);
        const auto rel = path.lexically_relative(root);
        if (ec || rel.empty() || rel.is_absolute() || *rel.begin() == "..")
        {
            fail("MATERIAL_PATH_INVALID");
            return;
        }
        const auto meta =
            Assets::AssetMetadataSerializer::load(Assets::AssetMetadataSerializer::metaPathFor(path));
        if (!meta || meta.metadata->id != id || meta.metadata->type != rec->type ||
            meta.metadata->importer != rec->importer || meta.metadata->importerVersion != 1)
        {
            fail("MATERIAL_IDENTITY_CHANGED");
            return;
        }
        std::ifstream in(path, std::ios::binary);
        std::array<char, 32769> buffer;
        in.read(buffer.data(), buffer.size());
        if (in.bad() || in.gcount() > 32768)
        {
            fail("MATERIAL_FILE_INVALID");
            return;
        }
        const std::string raw(buffer.data(), static_cast<size_t>(in.gcount()));
        const auto nextHash = Assets::AssetCache::hashText(raw);
        std::string error;
        auto value = Core::parseSurfaceMaterial(raw, error);
        if (!value)
        {
            fail(error);
            return;
        }
        if (!discard && modified() && hash != nextHash)
        {
            fail("MATERIAL_SOURCE_CHANGED");
            return;
        }
        if (discard || hash != nextHash)
        {
            hash = nextHash;
            draft = baseline = *value;
            params->refresh();
        }
        else
            params->refreshAssets();
        valid = true;
        status->hide();
        for (auto texture : Core::surfaceTextures(draft))
            if (!textureReady(texture))
            {
                status->setText(I18n::translate("Missing resource") + " " +
                                QString::fromStdString(texture.toString()));
                status->show();
                break;
            }
        state();
    }
    bool saveDraft() override
    {
        if (!modified())
            return true;
        if (!services.isEditing() || !context.current(services) || !valid)
            return false;
        for (auto texture : Core::surfaceTextures(draft))
            if (!textureReady(texture))
            {
                status->setText(I18n::translate("Missing resource") + " " +
                                QString::fromStdString(texture.toString()));
                status->show();
                return false;
            }
        auto error = std::make_shared<std::string>();
        submitting = true;
        const bool ok = services.executeCommand(std::make_unique<EditMaterialCommand>(
            project, assets, id, context.document, context.generation, hash, draft, error));
        submitting = false;
        if (!ok)
        {
            status->setText(I18n::translate("Cannot apply changes") + " " + QString::fromStdString(*error));
            status->show();
            return false;
        }
        hash = Assets::AssetCache::hashText(Core::serializeSurfaceMaterial(draft));
        baseline = draft;
        status->hide();
        state();
        onSaved();
        return true;
    }
};
} // namespace Arc::Editor
