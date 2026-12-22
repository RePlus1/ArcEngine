#pragma once
#include "MaterialParameterWidget.h"
#include <Arc/Assets/AssetRegistry.h>
#include <QDragEnterEvent>
#include <QListView>
#include <QDockWidget>
#include <QTreeWidget>
#include <QMimeData>

namespace Arc::Editor::LightingUi
{
class SkyboxTexture final : public ResourceCombo
{
    EditorServices &services_;
    bool dirty_ = true;
    Core::Uuid shown_;
    QString issue_;
    static QString key(Core::Uuid id)
    {
        return id.isValid() ? QString::fromStdString(id.toString()) : QString{};
    }

    Core::Uuid dropped(const QDropEvent *event) const
    {
        const auto *data = event->mimeData();
        auto *files = window()->findChild<QListView *>("AssetsContentView");
        if (!files || !data || !(event->possibleActions() & Qt::CopyAction) || data->hasUrls() ||
            data->hasFormat("application/x-arc-asset-folders"))
            return {};
        const auto *dock = window()->findChild<QDockWidget *>("AssetsDock");
        const auto *origin = event->source()
                                 ? event->source()
                                 : data->property("arcAssetProjection").value<QPointer<QObject>>().data();
        if (!dock || !origin || (origin != files && origin != dock->findChild<QTreeWidget *>()))
            return {};
        Core::Uuid result;
        for (auto format : {"application/x-arc-asset-uuid", "application/x-arc-asset-uuids"})
        {
            if (!data->hasFormat(format))
                continue;
            const auto bytes = data->data(format);
            if (bytes.contains('\n') || bytes.contains('\r'))
                return {};
            auto id = Core::Uuid::parse(bytes.toStdString());
            if (!id || !id->isValid() || (result.isValid() && result != *id))
                return {};
            result = *id;
        }
        return result.isValid() && problem(result).isEmpty() ? result : Core::Uuid{};
    }
    void dragEnterEvent(QDragEnterEvent *event) override
    {
        if (!dropped(event).isValid())
            return event->ignore();
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
    void dropEvent(QDropEvent *event) override
    {
        const auto id = dropped(event);
        if (!id.isValid() || !choose(id))
            return event->ignore();
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
    void showPopup() override
    {
        dirty_ = true;
        refresh(shown_);
        ResourceCombo::showPopup();
    }

  public:
    std::function<bool(Core::Uuid)> choose;
    explicit SkyboxTexture(EditorServices &services) : services_(services)
    {
        setObjectName("SceneSkyboxTexture");
        setAcceptDrops(true);
        Theme::configureComboBox(this);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        connect(this, &QComboBox::currentIndexChanged, this, [this](int) {
            auto id = Core::Uuid::parse(currentData().toString().toStdString());
            if (!id || !choose(*id))
                refresh(shown_);
        });
    }
    QString problem(Core::Uuid id) const
    {
        using State = Assets::AssetImportStatus;
        if (!id.isValid())
            return translate("Select a panorama texture first.");
        auto *registry = services_.projectAssets();
        const auto *record = registry ? registry->find(id) : nullptr;
        if (!record || record->status == State::Missing)
            return translate("Missing texture");
        if (record->type != Assets::AssetType::Texture)
            return translate("Expected a texture");
        if (record->status == State::Ready)
            return {};
        if (record->status == State::Failed)
        {
            const auto error = QString::fromStdString(record->errorMessage);
            return translate("Texture import failed") + " · " +
                   (error.contains("ENV_EXR_COMPRESSION") ? translate("Export uncompressed EXR scanlines.") :
                    error.contains("ENV_IMAGE_INVALID") ? translate("Re-export a supported panorama.") : error);
        }
        return translate(record->status == State::Importing ? "Importing texture" : "Texture not imported");
    }
    void invalidate()
    {
        dirty_ = true;
    }
    void refresh(Core::Uuid id)
    {
        const auto issue = problem(id);
        dirty_ |= issue != issue_ || (id != shown_ && (!issue.isEmpty() || findData(key(id)) < 0));
        shown_ = id;
        issue_ = issue;
        if (view()->isVisible())
        {
            deferred = [this] { refresh(shown_); };
            return;
        }
        QSignalBlocker guard(this);
        if (dirty_)
        {
            dirty_ = false;
            clear();
            addItem(translate("Select texture"), QString{});
            if (auto *registry = services_.projectAssets())
                for (auto *r : registry->findByType(Assets::AssetType::Texture))
                    if (r->status == Assets::AssetImportStatus::Ready || r->id == id)
                        addItem(QString::fromStdWString(r->relativePath.generic_wstring()), key(r->id));
            if (id.isValid() && findData(key(id)) < 0)
                addItem(translate("Missing resource") + " " + key(id), key(id));
            Theme::formatAssetComboLabels(this);
        }
        setCurrentIndex(id.isValid() ? findData(key(id)) : 0);
        setToolTip(currentData(Qt::ToolTipRole).toString());
    }
};
} // namespace Arc::Editor::LightingUi
