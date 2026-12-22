#pragma once

#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"

#include <Arc/Animation/Flipbook.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/FlipbookEditing.h>
#include <Arc/Project/ProjectContext.h>

#include <bimg/bimg.h>
#include <bimg/decode.h>
#include <bx/allocator.h>
#include <bx/error.h>

#include <QCheckBox>
#include <QCollator>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStyle>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Arc::Editor
{
inline constexpr auto kFlipbookAssetUuidMime = "application/x-arc-asset-uuid";
inline constexpr auto kFlipbookAssetUuidsMime = "application/x-arc-asset-uuids";
inline constexpr auto kFlipbookAssetFoldersMime = "application/x-arc-asset-folders";

class FlipbookTextureDropComboBox final : public QComboBox
{
public:
    explicit FlipbookTextureDropComboBox(QWidget* parent = nullptr)
        : QComboBox(parent)
    {
        setAcceptDrops(true);
    }

    std::function<bool()> canDrop;
    std::function<bool(Core::Uuid)> isReadyTexture;
    std::function<void(Core::Uuid)> onTextureDropped;

protected:
    std::optional<Core::Uuid> extractReadyTexture(const QMimeData* mime) const
    {
        if (mime == nullptr || !isReadyTexture)
            return std::nullopt;
        if (mime->hasFormat(kFlipbookAssetUuidMime))
        {
            const std::string raw = QString::fromUtf8(mime->data(kFlipbookAssetUuidMime)).trimmed().toStdString();
            if (const auto parsed = Core::Uuid::parse(raw); parsed.has_value() && isReadyTexture(*parsed))
                return parsed;
        }
        if (mime->hasFormat(kFlipbookAssetUuidsMime))
        {
            const QStringList lines = QString::fromUtf8(mime->data(kFlipbookAssetUuidsMime))
                .split('\n', Qt::SkipEmptyParts);
            for (const QString& line : lines)
            {
                if (const auto parsed = Core::Uuid::parse(line.trimmed().toStdString());
                    parsed.has_value() && isReadyTexture(*parsed))
                {
                    return parsed;
                }
            }
        }
        return std::nullopt;
    }

    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event != nullptr && canDrop && canDrop() && extractReadyTexture(event->mimeData()).has_value())
        {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            return;
        }
        if (event != nullptr)
            event->ignore();
    }

    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (event != nullptr && canDrop && canDrop() && extractReadyTexture(event->mimeData()).has_value())
        {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            return;
        }
        if (event != nullptr)
            event->ignore();
    }

    void dropEvent(QDropEvent* event) override
    {
        if (event == nullptr || !canDrop || !canDrop())
        {
            if (event != nullptr)
                event->ignore();
            return;
        }
        if (const auto id = extractReadyTexture(event->mimeData()); id.has_value())
        {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            if (onTextureDropped)
                onTextureDropped(*id);
            return;
        }
        event->ignore();
    }
};

class FlipbookFramesTableWidget final : public QTableWidget
{
public:
    FlipbookFramesTableWidget(int rows, int columns, QWidget* parent = nullptr)
        : QTableWidget(rows, columns, parent)
    {
        setDragDropMode(QAbstractItemView::DropOnly);
        setAcceptDrops(true);
        if (viewport() != nullptr)
            viewport()->setAcceptDrops(true);
        setDropIndicatorShown(true);
    }

    std::function<bool()> canDrop;
    std::function<bool(const QMimeData*)> hasDroppableAssets;
    std::function<void(const QMimeData*)> onAssetsDropped;

protected:
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event != nullptr && canDrop && canDrop()
            && hasDroppableAssets && hasDroppableAssets(event->mimeData()))
        {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            return;
        }
        if (event != nullptr)
            event->ignore();
    }

    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (event != nullptr && canDrop && canDrop()
            && hasDroppableAssets && hasDroppableAssets(event->mimeData()))
        {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            return;
        }
        if (event != nullptr)
            event->ignore();
    }

    void dropEvent(QDropEvent* event) override
    {
        if (event != nullptr && canDrop && canDrop()
            && hasDroppableAssets && hasDroppableAssets(event->mimeData()))
        {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            if (onAssetsDropped)
                onAssetsDropped(event->mimeData());
            return;
        }
        if (event != nullptr)
            event->ignore();
    }
};

class FlipbookPreviewCanvas final : public QWidget
{
public:
    explicit FlipbookPreviewCanvas(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setObjectName("FlipbookPreview");
        setMinimumSize(220, 180);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setSample(
        const std::optional<Animation::Sample>& sample,
        const QImage& image,
        const std::size_t totalFrames,
        const double clipDuration)
    {
        sample_ = sample;
        image_ = image;
        totalFrames_ = totalFrames;
        clipDuration_ = clipDuration;
        update();
    }

    [[nodiscard]] const std::optional<Animation::Sample>& lastSample() const noexcept { return sample_; }
    [[nodiscard]] const QImage& lastImage() const noexcept { return image_; }
    [[nodiscard]] std::uint64_t paintCount() const noexcept { return paintCount_; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        ++paintCount_;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const QRect bounds = rect().adjusted(1, 1, -1, -1);
        // Checkerboard background using global Theme semantic tokens
        constexpr int tile = 12;
        const QColor c1 = Theme::color(Theme::Colors::bgPanel);
        const QColor c2 = Theme::color(Theme::Colors::bgInput);
        painter.save();
        painter.setClipRect(bounds);
        for (int y = bounds.top(); y <= bounds.bottom(); y += tile)
        {
            for (int x = bounds.left(); x <= bounds.right(); x += tile)
            {
                const bool alt = (((x - bounds.left()) / tile) + ((y - bounds.top()) / tile)) % 2 == 0;
                painter.fillRect(QRect(x, y, tile, tile), alt ? c1 : c2);
            }
        }

        const QRect imageArea = bounds.adjusted(12, 12, -12, -32);
        if (!image_.isNull() && imageArea.width() > 4 && imageArea.height() > 4)
        {
            const qreal sx = static_cast<qreal>(imageArea.width()) / static_cast<qreal>(image_.width());
            const qreal sy = static_cast<qreal>(imageArea.height()) / static_cast<qreal>(image_.height());
            const qreal scale = std::min(sx, sy);
            const int drawW = std::max(1, static_cast<int>(std::round(image_.width() * scale)));
            const int drawH = std::max(1, static_cast<int>(std::round(image_.height() * scale)));
            const QRect target(
                imageArea.center().x() - drawW / 2,
                imageArea.center().y() - drawH / 2,
                drawW,
                drawH);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, image_.width() > 32 && image_.height() > 32);
            painter.drawImage(target, image_);
        }
        else
        {
            painter.setPen(Theme::color(Theme::Colors::textMuted));
            painter.drawText(imageArea, Qt::AlignCenter, I18n::translate("No preview texture"));
        }

        // Bottom overlay bar derived from global Theme bgChrome token
        const QRect overlayRect(bounds.left(), bounds.bottom() - 26, bounds.width(), 26);
        QColor overlayBg = Theme::color(Theme::Colors::bgChrome);
        overlayBg.setAlpha(210);
        painter.fillRect(overlayRect, overlayBg);
        painter.setPen(Theme::color(Theme::Colors::textBright));
        QString overlayText;
        if (sample_.has_value())
        {
            overlayText = QString(I18n::translate("%1 | Frame %2/%3 | %4 / %5 s%6"))
                .arg(QString::fromStdString(sample_->state))
                .arg(static_cast<qulonglong>(sample_->frame + 1))
                .arg(static_cast<qulonglong>(totalFrames_))
                .arg(sample_->time, 0, 'f', 3)
                .arg(clipDuration_, 0, 'f', 3)
                .arg(sample_->finished ? QStringLiteral(" [") + I18n::translate("Finished") + QStringLiteral("]") : QString{});
        }
        else
        {
            overlayText = I18n::translate("Preview unavailable");
        }
        painter.drawText(overlayRect.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, overlayText);
        painter.restore();

        painter.setPen(Theme::color(Theme::Colors::borderSubtle));
        painter.drawRect(bounds);
    }

private:
    std::optional<Animation::Sample> sample_;
    QImage image_;
    std::size_t totalFrames_ = 0;
    double clipDuration_ = 0.0;
    std::uint64_t paintCount_ = 0;
};

class FlipbookEditorDialog final : public QDialog
{
public:
    FlipbookEditorDialog(
        EditorServices& services,
        const Project::ProjectContext& project,
        Assets::AssetRegistry& assets,
        Core::Uuid assetId,
        std::function<void()> onApplied,
        QWidget* parent = nullptr)
        : QDialog(parent)
        , services_(services)
        , project_(project)
        , assets_(assets)
        , assetId_(assetId)
        , capturedSessionId_(project.sessionId())
        , capturedDocId_(services.documentId())
        , capturedDocGen_(services.documentGeneration())
        , onApplied_(std::move(onApplied))
    {
        setObjectName("FlipbookEditorDialog");
        setWindowTitle(I18n::translate("Flipbook Editor"));
        setModal(false);
        resize(880, 620);

        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(12, 12, 12, 12);
        root->setSpacing(8);

        // Header path label
        const auto* rec = assets_.find(assetId_);
        const QString assetLabel = rec != nullptr
            ? QString::fromStdWString(rec->relativePath.wstring())
            : QString::fromStdString(assetId_.toString());
        auto* header = new QLabel(
            QString(I18n::translate("Flipbook Asset: %1")).arg(assetLabel),
            this);
        root->addWidget(header);

        auto* splitter = new QSplitter(Qt::Horizontal, this);
        root->addWidget(splitter, 1);

        // Left pane: Preview + State + Transport controls
        auto* leftPane = new QWidget(splitter);
        auto* leftLayout = new QVBoxLayout(leftPane);
        leftLayout->setContentsMargins(0, 0, 6, 0);
        leftLayout->setSpacing(6);

        previewCanvas_ = new FlipbookPreviewCanvas(leftPane);
        leftLayout->addWidget(previewCanvas_, 1);

        // State selector + clip management row
        auto* stateRow = new QHBoxLayout();
        stateRow->setContentsMargins(0, 0, 0, 0);
        stateRow->setSpacing(4);
        stateRow->addWidget(new QLabel(I18n::translate("State"), leftPane));
        stateCombo_ = new QComboBox(leftPane);
        stateCombo_->setObjectName("FlipbookState");
        Theme::configureComboBox(stateCombo_);
        stateRow->addWidget(stateCombo_, 1);
        addClipBtn_ = new QPushButton(I18n::translate("Add Clip"), leftPane);
        removeClipBtn_ = new QPushButton(I18n::translate("Remove"), leftPane);
        moveClipUpBtn_ = new QPushButton(I18n::translate("Up"), leftPane);
        moveClipDownBtn_ = new QPushButton(I18n::translate("Down"), leftPane);
        stateRow->addWidget(addClipBtn_);
        stateRow->addWidget(removeClipBtn_);
        stateRow->addWidget(moveClipUpBtn_);
        stateRow->addWidget(moveClipDownBtn_);
        leftLayout->addLayout(stateRow);

        // Clip name + Loop row
        auto* clipMetaRow = new QHBoxLayout();
        clipMetaRow->setContentsMargins(0, 0, 0, 0);
        clipMetaRow->setSpacing(6);
        clipMetaRow->addWidget(new QLabel(I18n::translate("Clip Name"), leftPane));
        clipNameEdit_ = new QLineEdit(leftPane);
        clipNameEdit_->setMaxLength(64);
        clipMetaRow->addWidget(clipNameEdit_, 1);
        clipLoopCheck_ = new QCheckBox(I18n::translate("Loop"), leftPane);
        clipMetaRow->addWidget(clipLoopCheck_);
        leftLayout->addLayout(clipMetaRow);

        // Time + Play / Pause / Stop row
        auto* transportRow = new QHBoxLayout();
        transportRow->setContentsMargins(0, 0, 0, 0);
        transportRow->setSpacing(4);
        transportRow->addWidget(new QLabel(I18n::translate("Time (s)"), leftPane));
        timeSpin_ = new QDoubleSpinBox(leftPane);
        timeSpin_->setObjectName("FlipbookTime");
        timeSpin_->setProperty("noButtons", true);
        timeSpin_->setDecimals(3);
        timeSpin_->setSingleStep(0.05);
        timeSpin_->setRange(0.0, 3600.0);
        timeSpin_->setMaximumWidth(100);
        transportRow->addWidget(timeSpin_);

        playBtn_ = new QPushButton(I18n::translate("Play"), leftPane);
        playBtn_->setObjectName("FlipbookPlay");
        pauseBtn_ = new QPushButton(I18n::translate("Pause"), leftPane);
        pauseBtn_->setObjectName("FlipbookPause");
        stopBtn_ = new QPushButton(I18n::translate("Stop"), leftPane);
        stopBtn_->setObjectName("FlipbookStop");
        transportRow->addWidget(playBtn_);
        transportRow->addWidget(pauseBtn_);
        transportRow->addWidget(stopBtn_);
        transportRow->addStretch(1);
        leftLayout->addLayout(transportRow);

        // Right pane: Frames table + Markers table
        auto* rightPane = new QWidget(splitter);
        auto* rightLayout = new QVBoxLayout(rightPane);
        rightLayout->setContentsMargins(6, 0, 0, 0);
        rightLayout->setSpacing(6);

        // Frames header + buttons
        auto* framesHeader = new QHBoxLayout();
        framesHeader->setContentsMargins(0, 0, 0, 0);
        framesHeader->setSpacing(4);
        framesHeader->addWidget(new QLabel(I18n::translate("Frames"), rightPane));
        framesHeader->addStretch(1);
        importFolderBtn_ = new QPushButton(I18n::translate("Add Frames from Folder..."), rightPane);
        importFolderBtn_->setObjectName("FlipbookImportFolder");
        addFrameBtn_ = new QPushButton(I18n::translate("Add Frame"), rightPane);
        addFrameBtn_->setObjectName("FlipbookAddFrame");
        removeFrameBtn_ = new QPushButton(I18n::translate("Remove"), rightPane);
        removeFrameBtn_->setObjectName("FlipbookRemoveFrame");
        moveFrameUpBtn_ = new QPushButton(I18n::translate("Up"), rightPane);
        moveFrameUpBtn_->setObjectName("FlipbookMoveFrameUp");
        moveFrameDownBtn_ = new QPushButton(I18n::translate("Down"), rightPane);
        moveFrameDownBtn_->setObjectName("FlipbookMoveFrameDown");
        framesHeader->addWidget(importFolderBtn_);
        framesHeader->addWidget(addFrameBtn_);
        framesHeader->addWidget(removeFrameBtn_);
        framesHeader->addWidget(moveFrameUpBtn_);
        framesHeader->addWidget(moveFrameDownBtn_);
        rightLayout->addLayout(framesHeader);

        framesTable_ = new FlipbookFramesTableWidget(0, 3, rightPane);
        framesTable_->setObjectName("FlipbookFrames");
        framesTable_->canDrop = [this]() {
            return loaded_ && services_.isEditing() && !draft_.clips.empty();
        };
        framesTable_->hasDroppableAssets = [this](const QMimeData* mime) {
            return !collectDroppedTextures(mime).empty();
        };
        framesTable_->onAssetsDropped = [this](const QMimeData* mime) {
            const auto textures = collectDroppedTextures(mime);
            if (!textures.empty())
                appendFrameTextures(textures);
        };
        framesTable_->setHorizontalHeaderLabels({
            I18n::translate("#"),
            I18n::translate("Texture"),
            I18n::translate("Duration (s)")
        });
        framesTable_->verticalHeader()->setVisible(false);
        framesTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        framesTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        framesTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        framesTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        framesTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        rightLayout->addWidget(framesTable_, 1);

        // Markers header + buttons
        auto* markersHeader = new QHBoxLayout();
        markersHeader->setContentsMargins(0, 0, 0, 0);
        markersHeader->setSpacing(4);
        markersHeader->addWidget(new QLabel(I18n::translate("Event Markers"), rightPane));
        markersHeader->addStretch(1);
        addMarkerBtn_ = new QPushButton(I18n::translate("Add Marker"), rightPane);
        addMarkerBtn_->setObjectName("FlipbookAddMarker");
        removeMarkerBtn_ = new QPushButton(I18n::translate("Remove"), rightPane);
        removeMarkerBtn_->setObjectName("FlipbookRemoveMarker");
        sortMarkersBtn_ = new QPushButton(I18n::translate("Sort by Time"), rightPane);
        sortMarkersBtn_->setObjectName("FlipbookSortMarkers");
        markersHeader->addWidget(addMarkerBtn_);
        markersHeader->addWidget(removeMarkerBtn_);
        markersHeader->addWidget(sortMarkersBtn_);
        rightLayout->addLayout(markersHeader);

        markersTable_ = new QTableWidget(0, 3, rightPane);
        markersTable_->setObjectName("FlipbookMarkers");
        markersTable_->setHorizontalHeaderLabels({
            I18n::translate("Time (s)"),
            I18n::translate("Name"),
            I18n::translate("Payload")
        });
        markersTable_->verticalHeader()->setVisible(false);
        markersTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        markersTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        markersTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        markersTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        markersTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        rightLayout->addWidget(markersTable_, 1);

        splitter->setStretchFactor(0, 4);
        splitter->setStretchFactor(1, 5);

        // Status banner
        statusLabel_ = new QLabel(this);
        statusLabel_->setObjectName("FlipbookStatus");
        statusLabel_->setWordWrap(true);
        statusLabel_->setProperty("muted", true);
        root->addWidget(statusLabel_);

        // Bottom buttons
        auto* bottomRow = new QHBoxLayout();
        bottomRow->setContentsMargins(0, 0, 0, 0);
        bottomRow->setSpacing(8);
        bottomRow->addStretch(1);
        closeBtn_ = new QPushButton(I18n::translate("Close"), this);
        applyBtn_ = new QPushButton(I18n::translate("Apply Changes"), this);
        applyBtn_->setObjectName("FlipbookApply");
        applyBtn_->setProperty("variant", "primary");
        bottomRow->addWidget(closeBtn_);
        bottomRow->addWidget(applyBtn_);
        root->addLayout(bottomRow);

        // Disable auto-default / default on all buttons to prevent Enter in inputs from triggering actions
        for (QPushButton* btn : findChildren<QPushButton*>())
        {
            btn->setAutoDefault(false);
            btn->setDefault(false);
        }

        // Local read-only playback timer
        playbackTimer_ = new QTimer(this);
        playbackTimer_->setInterval(16);
        connect(playbackTimer_, &QTimer::timeout, this, [this]() { tickPlayback(); });

        wireSignals();
        modeListener_ = services_.onModeChanged([this](EditorMode) {
            refreshClipDetails();
            if (!services_.isEditing())
                setStatusMessage(I18n::translate("Read-only preview in Play/Pause mode. Stop Play to edit."), false);
        });
        loadSourceReadOnly();
        refreshAllUi();
    }

    ~FlipbookEditorDialog() override
    {
        if (modeListener_ != 0)
        {
            services_.removeListener(modeListener_);
            modeListener_ = 0;
        }
        if (playbackTimer_ != nullptr)
            playbackTimer_->stop();
    }

    [[nodiscard]] bool loaded() const noexcept { return loaded_; }
    [[nodiscard]] bool applied() const noexcept { return applied_; }
    [[nodiscard]] Core::Uuid assetId() const noexcept { return assetId_; }
    [[nodiscard]] const Animation::Flipbook& draft() const noexcept { return draft_; }

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event != nullptr && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter))
        {
            event->accept();
            return;
        }
        QDialog::keyPressEvent(event);
    }

private:
    void setStatusMessage(const QString& text, const bool isError)
    {
        statusLabel_->setProperty("muted", !isError);
        statusLabel_->setProperty("warningBanner", isError);
        statusLabel_->setText(text);
        statusLabel_->style()->unpolish(statusLabel_);
        statusLabel_->style()->polish(statusLabel_);
    }

    void loadSourceReadOnly()
    {
        loaded_ = false;
        const auto* record = assets_.find(assetId_);
        if (record == nullptr || record->type != Assets::AssetType::Flipbook)
        {
            setStatusMessage(I18n::translate("Flipbook resource is missing"), true);
            return;
        }
        const std::filesystem::path sourcePath = project_.assetsPath() / record->relativePath;
        std::error_code ec;
        const auto sz = std::filesystem::file_size(sourcePath, ec);
        if (ec || sz > 4ULL * 1024ULL * 1024ULL)
        {
            setStatusMessage(I18n::translate("Flipbook source unavailable or exceeds 4 MiB"), true);
            return;
        }
        std::ifstream input(sourcePath, std::ios::binary);
        std::string raw(std::istreambuf_iterator<char>{input}, {});
        if (!input)
        {
            setStatusMessage(I18n::translate("Cannot read flipbook source"), true);
            return;
        }
        std::string parseError;
        auto parsed = Assets::parseFlipbook(raw, parseError);
        if (!parsed.has_value())
        {
            setStatusMessage(
                QString(I18n::translate("Failed to parse flipbook: %1")).arg(QString::fromStdString(parseError)),
                true);
            return;
        }
        expectedSourceHash_ = Assets::AssetCache::hashText(raw);
        draft_ = std::move(*parsed);
        loaded_ = true;
        if (!services_.isEditing())
            setStatusMessage(I18n::translate("Read-only preview in Play/Pause mode. Stop Play to edit."), false);
        else
            setStatusMessage(I18n::translate("Editing local copy. Click Apply Changes to save and record undo history."), false);
    }

    [[nodiscard]] QImage loadTextureImageCached(const Core::Uuid id)
    {
        if (!id.isValid())
            return {};
        if (const auto it = textureCache_.find(id); it != textureCache_.end())
            return it->second;
        QImage img;
        if (const auto* rec = assets_.find(id);
            rec != nullptr && rec->type == Assets::AssetType::Texture)
        {
            const std::filesystem::path absPath = project_.assetsPath() / rec->relativePath;
            std::error_code szEc;
            const auto fileSize = std::filesystem::file_size(absPath, szEc);
            if (!szEc && fileSize > 0 && fileSize <= 256ULL * 1024ULL * 1024ULL)
            {
                std::ifstream input(absPath, std::ios::binary);
                const std::vector<unsigned char> bytes(
                    std::istreambuf_iterator<char>{input},
                    std::istreambuf_iterator<char>{});
                if (!input.bad() && !bytes.empty()
                    && bytes.size() <= static_cast<std::size_t>(std::numeric_limits<int>::max()))
                {
                    if (!img.loadFromData(bytes.data(), static_cast<int>(bytes.size())) || img.isNull())
                    {
                        bx::DefaultAllocator allocator;
                        bx::Error decodeError;
                        bimg::ImageContainer* decoded = bimg::imageParse(
                            &allocator,
                            bytes.data(),
                            static_cast<std::uint32_t>(bytes.size()),
                            bimg::TextureFormat::RGBA8,
                            &decodeError);
                        if (decodeError.isOk() && decoded != nullptr
                            && decoded->m_width > 0 && decoded->m_height > 0)
                        {
                            QImage fallback(
                                static_cast<const unsigned char*>(decoded->m_data),
                                static_cast<int>(decoded->m_width),
                                static_cast<int>(decoded->m_height),
                                static_cast<int>(decoded->m_width * 4U),
                                QImage::Format_RGBA8888);
                            img = fallback.copy();
                        }
                        if (decoded != nullptr)
                            bimg::imageFree(decoded);
                    }
                }
            }
            constexpr int kMaxPreviewEdge = 512;
            if (!img.isNull() && (img.width() > kMaxPreviewEdge || img.height() > kMaxPreviewEdge))
            {
                img = img.scaled(
                    kMaxPreviewEdge,
                    kMaxPreviewEdge,
                    Qt::KeepAspectRatio,
                    Qt::SmoothTransformation);
            }
        }
        if (img.isNull())
            return {};
        constexpr std::size_t kMaxCacheEntries = 64;
        constexpr std::size_t kMaxCacheBytes = 32ULL * 1024ULL * 1024ULL;
        const std::size_t imgBytes = static_cast<std::size_t>(img.sizeInBytes());
        while (!textureCacheOrder_.empty()
            && (textureCache_.size() >= kMaxCacheEntries || textureCacheBytes_ + imgBytes > kMaxCacheBytes))
        {
            const Core::Uuid oldest = textureCacheOrder_.front();
            textureCacheOrder_.pop_front();
            if (const auto oldIt = textureCache_.find(oldest); oldIt != textureCache_.end())
            {
                const std::size_t oldBytes = oldIt->second.isNull()
                    ? 0ULL
                    : static_cast<std::size_t>(oldIt->second.sizeInBytes());
                textureCacheBytes_ = textureCacheBytes_ >= oldBytes ? (textureCacheBytes_ - oldBytes) : 0ULL;
                textureCache_.erase(oldIt);
            }
        }
        textureCache_.emplace(id, img);
        textureCacheOrder_.push_back(id);
        textureCacheBytes_ += imgBytes;
        return img;
    }

    [[nodiscard]] std::size_t currentClipIndex() const
    {
        if (draft_.clips.empty())
            return 0;
        const int idx = stateCombo_ != nullptr ? stateCombo_->currentIndex() : 0;
        return static_cast<std::size_t>(std::clamp(idx, 0, static_cast<int>(draft_.clips.size()) - 1));
    }

    void stopLocalPlayback(const bool resetTime)
    {
        if (playbackTimer_ != nullptr)
            playbackTimer_->stop();
        player_.stop();
        if (resetTime && timeSpin_ != nullptr)
        {
            const QSignalBlocker blocker(timeSpin_);
            timeSpin_->setValue(0.0);
        }
    }

    [[nodiscard]] static double frameStartTime(const Animation::Clip& clip, const std::size_t row)
    {
        double t = 0.0;
        const std::size_t limit = std::min(row, clip.frames.size());
        for (std::size_t i = 0; i < limit; ++i)
            t += std::max(0.0, clip.frames[i].duration);
        return t;
    }

    void seekToFrameRow(const std::size_t row)
    {
        if (!loaded_ || draft_.clips.empty())
            return;
        const auto& clip = draft_.clips[currentClipIndex()];
        if (row >= clip.frames.size())
            return;
        stopLocalPlayback(false);
        const double t = frameStartTime(clip, row);
        if (timeSpin_ != nullptr)
        {
            const QSignalBlocker blocker(timeSpin_);
            timeSpin_->setValue(t);
        }
        refreshPreviewAtCurrentTime();
    }

    [[nodiscard]] bool isReadyTexture(const Core::Uuid id) const
    {
        if (!id.isValid())
            return false;
        const auto* rec = assets_.find(id);
        return rec != nullptr
            && rec->type == Assets::AssetType::Texture
            && rec->status == Assets::AssetImportStatus::Ready;
    }

    [[nodiscard]] static bool isPathInsideRoot(
        const std::filesystem::path& root,
        const std::filesystem::path& candidate)
    {
        std::error_code ec;
        const auto normRoot = std::filesystem::weakly_canonical(root, ec);
        if (ec)
            return false;
        const auto normCand = std::filesystem::weakly_canonical(candidate, ec);
        if (ec)
            return false;
        auto rIt = normRoot.begin();
        auto cIt = normCand.begin();
        for (; rIt != normRoot.end(); ++rIt, ++cIt)
        {
            if (cIt == normCand.end() || *rIt != *cIt)
                return false;
        }
        return true;
    }

    [[nodiscard]] std::vector<Core::Uuid> collectReadyTexturesInFolder(
        const std::filesystem::path& folderAbs) const
    {
        std::vector<const Assets::AssetRecord*> matched;
        if (!isPathInsideRoot(project_.assetsPath(), folderAbs))
            return {};
        for (const auto* rec : assets_.findByType(Assets::AssetType::Texture))
        {
            if (rec == nullptr || rec->status != Assets::AssetImportStatus::Ready)
                continue;
            const std::filesystem::path absPath = project_.assetsPath() / rec->relativePath;
            if (isPathInsideRoot(folderAbs, absPath))
                matched.push_back(rec);
        }
        QCollator collator;
        collator.setNumericMode(true);
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        std::sort(matched.begin(), matched.end(), [&](const Assets::AssetRecord* a, const Assets::AssetRecord* b) {
            return collator.compare(
                QString::fromStdWString(a->relativePath.wstring()),
                QString::fromStdWString(b->relativePath.wstring())) < 0;
        });
        std::vector<Core::Uuid> result;
        result.reserve(matched.size());
        for (const auto* rec : matched)
            result.push_back(rec->id);
        return result;
    }

    [[nodiscard]] std::vector<Core::Uuid> collectDroppedTextures(const QMimeData* mime) const
    {
        std::vector<Core::Uuid> result;
        if (mime == nullptr)
            return result;
        if (mime->hasFormat(kFlipbookAssetUuidsMime))
        {
            const QStringList lines = QString::fromUtf8(mime->data(kFlipbookAssetUuidsMime))
                .split('\n', Qt::SkipEmptyParts);
            for (const QString& line : lines)
            {
                if (const auto parsed = Core::Uuid::parse(line.trimmed().toStdString());
                    parsed.has_value() && isReadyTexture(*parsed))
                {
                    result.push_back(*parsed);
                }
            }
        }
        else if (mime->hasFormat(kFlipbookAssetUuidMime))
        {
            const std::string raw = QString::fromUtf8(mime->data(kFlipbookAssetUuidMime)).trimmed().toStdString();
            if (const auto parsed = Core::Uuid::parse(raw); parsed.has_value() && isReadyTexture(*parsed))
                result.push_back(*parsed);
        }
        if (mime->hasFormat(kFlipbookAssetFoldersMime))
        {
            const QStringList folderLines = QString::fromUtf8(mime->data(kFlipbookAssetFoldersMime))
                .split('\n', Qt::SkipEmptyParts);
            for (const QString& folderRel : folderLines)
            {
                const std::filesystem::path folderAbs = project_.assetsPath()
                    / std::filesystem::path(folderRel.trimmed().toStdWString());
                const auto folderTextures = collectReadyTexturesInFolder(folderAbs);
                result.insert(result.end(), folderTextures.begin(), folderTextures.end());
            }
        }
        return result;
    }

    void appendFrameTextures(const std::vector<Core::Uuid>& textureIds)
    {
        if (!loaded_ || !services_.isEditing() || draft_.clips.empty() || textureIds.empty())
            return;
        stopLocalPlayback(false);
        auto& clip = draft_.clips[currentClipIndex()];
        const std::size_t firstNewRow = clip.frames.size();
        std::size_t added = 0;
        for (const Core::Uuid id : textureIds)
        {
            if (isReadyTexture(id))
            {
                clip.frames.push_back({id, 0.1});
                ++added;
            }
        }
        if (added == 0)
            return;
        refreshClipDetails();
        if (firstNewRow < clip.frames.size())
        {
            framesTable_->selectRow(static_cast<int>(firstNewRow));
            seekToFrameRow(firstNewRow);
        }
        setStatusMessage(
            QString(I18n::translate("Added %1 frame(s).")).arg(static_cast<qulonglong>(added)),
            false);
    }

    void refreshPreviewAtCurrentTime()
    {
        if (!loaded_ || draft_.clips.empty())
        {
            previewCanvas_->setSample(std::nullopt, {}, 0, 0.0);
            return;
        }
        const std::size_t stateIdx = currentClipIndex();
        const auto& clip = draft_.clips[stateIdx];
        const double clipDur = Animation::duration(clip);
        const double clampedTime = std::clamp(timeSpin_->value(), 0.0, clipDur);
        auto snapshot = std::make_shared<const Animation::Flipbook>(draft_);
        auto sample = previewFlipbook(std::move(snapshot), stateIdx, clampedTime);
        if (!sample.has_value() && !clip.frames.empty())
        {
            std::size_t frameIdx = clip.frames.size() - 1;
            double accum = 0.0;
            for (std::size_t i = 0; i < clip.frames.size(); ++i)
            {
                const double dur = std::max(0.0, clip.frames[i].duration);
                if (clampedTime < accum + dur || i + 1 == clip.frames.size())
                {
                    frameIdx = i;
                    break;
                }
                accum += dur;
            }
            Animation::Sample fallback;
            fallback.state = clip.name;
            fallback.frame = frameIdx;
            fallback.texture = clip.frames[frameIdx].texture;
            fallback.time = clampedTime;
            fallback.finished = !clip.loop && clipDur > 0.0 && clampedTime >= clipDur;
            sample = fallback;
        }
        QImage img;
        if (sample.has_value())
            img = loadTextureImageCached(sample->texture);
        previewCanvas_->setSample(sample, img, clip.frames.size(), clipDur);
    }

    void tickPlayback()
    {
        if (!player_.bound())
        {
            stopLocalPlayback(false);
            return;
        }
        const double dt = std::clamp(
            static_cast<double>(playbackClock_.restart()) / 1000.0,
            0.0,
            0.1);
        static_cast<void>(player_.advance(dt, 1.0));
        const Animation::Sample sample = player_.sample();
        {
            const QSignalBlocker blocker(timeSpin_);
            timeSpin_->setValue(sample.time);
        }
        const std::size_t stateIdx = currentClipIndex();
        const double clipDur = stateIdx < draft_.clips.size() ? Animation::duration(draft_.clips[stateIdx]) : 0.0;
        const std::size_t frameCount = stateIdx < draft_.clips.size() ? draft_.clips[stateIdx].frames.size() : 0;
        previewCanvas_->setSample(sample, loadTextureImageCached(sample.texture), frameCount, clipDur);
        if (sample.finished)
            stopLocalPlayback(false);
    }

    void rebuildStateCombo(const std::size_t selectIndex)
    {
        const QSignalBlocker blocker(stateCombo_);
        stateCombo_->clear();
        for (std::size_t i = 0; i < draft_.clips.size(); ++i)
        {
            const QString label = QStringLiteral("[%1] %2")
                .arg(static_cast<qulonglong>(i))
                .arg(QString::fromStdString(draft_.clips[i].name));
            stateCombo_->addItem(label, static_cast<int>(i));
        }
        if (!draft_.clips.empty())
        {
            const int clamped = std::clamp(
                static_cast<int>(selectIndex),
                0,
                static_cast<int>(draft_.clips.size()) - 1);
            stateCombo_->setCurrentIndex(clamped);
        }
    }

    void rebuildFramesTable()
    {
        rebuildingTables_ = true;
        for (int r = 0; r < framesTable_->rowCount(); ++r)
        {
            for (int c = 0; c < framesTable_->columnCount(); ++c)
            {
                if (auto* w = framesTable_->cellWidget(r, c))
                    w->setObjectName(QString());
            }
        }
        framesTable_->setRowCount(0);
        if (!loaded_ || draft_.clips.empty())
        {
            rebuildingTables_ = false;
            return;
        }
        const std::size_t stateIdx = currentClipIndex();
        auto& clip = draft_.clips[stateIdx];
        const bool editable = services_.isEditing();

        std::vector<const Assets::AssetRecord*> textures = assets_.findByType(Assets::AssetType::Texture);
        std::sort(textures.begin(), textures.end(), [](const Assets::AssetRecord* a, const Assets::AssetRecord* b) {
            return a->relativePath.generic_string() < b->relativePath.generic_string();
        });

        framesTable_->setRowCount(static_cast<int>(clip.frames.size()));
        for (std::size_t row = 0; row < clip.frames.size(); ++row)
        {
            auto* idxItem = new QTableWidgetItem(QString::number(row));
            idxItem->setFlags(idxItem->flags() & ~Qt::ItemIsEditable);
            framesTable_->setItem(static_cast<int>(row), 0, idxItem);

            auto* texCombo = new FlipbookTextureDropComboBox(framesTable_);
            texCombo->setObjectName(QStringLiteral("FlipbookFrameTexture_%1").arg(static_cast<qulonglong>(row)));
            Theme::configureComboBox(texCombo);
            int selected = -1;
            for (const auto* tex : textures)
            {
                if (tex == nullptr || tex->status != Assets::AssetImportStatus::Ready)
                    continue;
                texCombo->addItem(
                    QString::fromStdWString(tex->relativePath.wstring()),
                    QString::fromStdString(tex->id.toString()));
                if (tex->id == clip.frames[row].texture)
                    selected = texCombo->count() - 1;
            }
            if (selected < 0)
            {
                const QString missingId = QString::fromStdString(clip.frames[row].texture.toString());
                texCombo->addItem(QString(I18n::translate("Missing (%1)")).arg(missingId), missingId);
                selected = texCombo->count() - 1;
            }
            texCombo->setCurrentIndex(selected);
            texCombo->setEnabled(editable);
            texCombo->canDrop = [this]() { return loaded_ && services_.isEditing(); };
            texCombo->isReadyTexture = [this](const Core::Uuid id) { return isReadyTexture(id); };
            texCombo->onTextureDropped = [this, stateIdx, row, texCombo](const Core::Uuid id) {
                if (stateIdx >= draft_.clips.size() || row >= draft_.clips[stateIdx].frames.size())
                    return;
                const QString idStr = QString::fromStdString(id.toString());
                int idx = texCombo->findData(idStr);
                if (idx < 0)
                {
                    if (const auto* rec = assets_.find(id); rec != nullptr)
                    {
                        texCombo->addItem(QString::fromStdWString(rec->relativePath.wstring()), idStr);
                        idx = texCombo->count() - 1;
                    }
                }
                if (idx >= 0 && idx != texCombo->currentIndex())
                {
                    texCombo->setCurrentIndex(idx);
                }
                else
                {
                    draft_.clips[stateIdx].frames[row].texture = id;
                    seekToFrameRow(row);
                }
            };
            connect(texCombo, &QComboBox::currentIndexChanged, this, [this, stateIdx, row, texCombo](int) {
                if (stateIdx >= draft_.clips.size() || row >= draft_.clips[stateIdx].frames.size())
                    return;
                if (const auto parsed = Core::Uuid::parse(texCombo->currentData().toString().toStdString()))
                {
                    draft_.clips[stateIdx].frames[row].texture = *parsed;
                    seekToFrameRow(row);
                }
            });
            framesTable_->setCellWidget(static_cast<int>(row), 1, texCombo);

            auto* durSpin = new QDoubleSpinBox(framesTable_);
            durSpin->setObjectName(QStringLiteral("FlipbookFrameDuration_%1").arg(static_cast<qulonglong>(row)));
            durSpin->setProperty("noButtons", true);
            durSpin->setDecimals(3);
            durSpin->setRange(0.001, 60.0);
            durSpin->setSingleStep(0.01);
            durSpin->setValue(clip.frames[row].duration);
            durSpin->setMaximumWidth(96);
            durSpin->setEnabled(editable);
            connect(durSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, stateIdx, row](double val) {
                if (stateIdx >= draft_.clips.size() || row >= draft_.clips[stateIdx].frames.size())
                    return;
                draft_.clips[stateIdx].frames[row].duration = val;
                updateTimeSpinRange();
                stopLocalPlayback(false);
                refreshPreviewAtCurrentTime();
            });
            framesTable_->setCellWidget(static_cast<int>(row), 2, durSpin);
        }
        rebuildingTables_ = false;
    }

    void rebuildMarkersTable()
    {
        for (int r = 0; r < markersTable_->rowCount(); ++r)
        {
            for (int c = 0; c < markersTable_->columnCount(); ++c)
            {
                if (auto* w = markersTable_->cellWidget(r, c))
                    w->setObjectName(QString());
            }
        }
        markersTable_->setRowCount(0);
        if (!loaded_ || draft_.clips.empty())
            return;
        const std::size_t stateIdx = currentClipIndex();
        auto& clip = draft_.clips[stateIdx];
        const double clipDur = Animation::duration(clip);
        const bool editable = services_.isEditing();

        markersTable_->setRowCount(static_cast<int>(clip.markers.size()));
        for (std::size_t row = 0; row < clip.markers.size(); ++row)
        {
            auto* tSpin = new QDoubleSpinBox(markersTable_);
            tSpin->setObjectName(QStringLiteral("FlipbookMarkerTime_%1").arg(static_cast<qulonglong>(row)));
            tSpin->setProperty("noButtons", true);
            tSpin->setDecimals(3);
            tSpin->setRange(0.0, std::max(0.0, clipDur));
            tSpin->setSingleStep(0.01);
            tSpin->setValue(clip.markers[row].time);
            tSpin->setMaximumWidth(96);
            tSpin->setEnabled(editable);
            connect(tSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, stateIdx, row](double val) {
                if (stateIdx >= draft_.clips.size() || row >= draft_.clips[stateIdx].markers.size())
                    return;
                draft_.clips[stateIdx].markers[row].time = val;
            });
            markersTable_->setCellWidget(static_cast<int>(row), 0, tSpin);

            auto* nameEdit = new QLineEdit(QString::fromStdString(clip.markers[row].name), markersTable_);
            nameEdit->setObjectName(QStringLiteral("FlipbookMarkerName_%1").arg(static_cast<qulonglong>(row)));
            nameEdit->setMaxLength(64);
            nameEdit->setEnabled(editable);
            connect(nameEdit, &QLineEdit::textChanged, this, [this, stateIdx, row](const QString& text) {
                if (stateIdx >= draft_.clips.size() || row >= draft_.clips[stateIdx].markers.size())
                    return;
                draft_.clips[stateIdx].markers[row].name = text.toUtf8().toStdString();
            });
            markersTable_->setCellWidget(static_cast<int>(row), 1, nameEdit);

            auto* payloadEdit = new QLineEdit(QString::fromStdString(clip.markers[row].payload), markersTable_);
            payloadEdit->setObjectName(QStringLiteral("FlipbookMarkerPayload_%1").arg(static_cast<qulonglong>(row)));
            payloadEdit->setMaxLength(256);
            payloadEdit->setEnabled(editable);
            connect(payloadEdit, &QLineEdit::textChanged, this, [this, stateIdx, row](const QString& text) {
                if (stateIdx >= draft_.clips.size() || row >= draft_.clips[stateIdx].markers.size())
                    return;
                draft_.clips[stateIdx].markers[row].payload = text.toUtf8().toStdString();
            });
            markersTable_->setCellWidget(static_cast<int>(row), 2, payloadEdit);
        }
    }

    void updateTimeSpinRange()
    {
        if (!loaded_ || draft_.clips.empty())
            return;
        const double clipDur = Animation::duration(draft_.clips[currentClipIndex()]);
        const QSignalBlocker blocker(timeSpin_);
        timeSpin_->setRange(0.0, std::max(0.0, clipDur));
        if (timeSpin_->value() > clipDur)
            timeSpin_->setValue(clipDur);
    }

    void refreshClipDetails()
    {
        const bool editable = loaded_ && services_.isEditing();
        const bool hasClips = loaded_ && !draft_.clips.empty();
        if (hasClips)
        {
            const std::size_t idx = currentClipIndex();
            const QSignalBlocker bName(clipNameEdit_);
            clipNameEdit_->setText(QString::fromStdString(draft_.clips[idx].name));
            const QSignalBlocker bLoop(clipLoopCheck_);
            clipLoopCheck_->setChecked(draft_.clips[idx].loop);
        }
        clipNameEdit_->setEnabled(editable && hasClips);
        clipLoopCheck_->setEnabled(editable && hasClips);
        addClipBtn_->setEnabled(editable && draft_.clips.size() < 64);
        removeClipBtn_->setEnabled(editable && draft_.clips.size() > 1);
        moveClipUpBtn_->setEnabled(editable && hasClips && currentClipIndex() > 0);
        moveClipDownBtn_->setEnabled(editable && hasClips && currentClipIndex() + 1 < draft_.clips.size());

        importFolderBtn_->setEnabled(editable && hasClips);
        addFrameBtn_->setEnabled(editable && hasClips);
        removeFrameBtn_->setEnabled(editable && hasClips && draft_.clips[currentClipIndex()].frames.size() > 1);
        moveFrameUpBtn_->setEnabled(editable && hasClips);
        moveFrameDownBtn_->setEnabled(editable && hasClips);

        addMarkerBtn_->setEnabled(editable && hasClips);
        removeMarkerBtn_->setEnabled(editable && hasClips && !draft_.clips[currentClipIndex()].markers.empty());
        sortMarkersBtn_->setEnabled(editable && hasClips && draft_.clips[currentClipIndex()].markers.size() > 1);

        playBtn_->setEnabled(hasClips);
        pauseBtn_->setEnabled(hasClips);
        stopBtn_->setEnabled(hasClips);
        timeSpin_->setEnabled(hasClips);
        applyBtn_->setEnabled(editable && hasClips);

        updateTimeSpinRange();
        rebuildFramesTable();
        rebuildMarkersTable();
        refreshPreviewAtCurrentTime();
    }

    void refreshAllUi(const std::size_t selectIndex = 0)
    {
        rebuildStateCombo(selectIndex);
        refreshClipDetails();
    }

    [[nodiscard]] Core::Uuid firstReadyTextureId() const
    {
        for (const auto* tex : assets_.findByType(Assets::AssetType::Texture))
        {
            if (tex != nullptr && tex->status == Assets::AssetImportStatus::Ready)
                return tex->id;
        }
        if (!draft_.clips.empty() && !draft_.clips.front().frames.empty())
            return draft_.clips.front().frames.front().texture;
        return {};
    }

    void wireSignals()
    {
        connect(stateCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
            stopLocalPlayback(true);
            refreshClipDetails();
        });

        connect(clipNameEdit_, &QLineEdit::editingFinished, this, [this]() {
            if (!loaded_ || draft_.clips.empty())
                return;
            const std::size_t idx = currentClipIndex();
            const std::string newName = clipNameEdit_->text().trimmed().toUtf8().toStdString();
            if (!newName.empty())
            {
                draft_.clips[idx].name = newName;
                rebuildStateCombo(idx);
                refreshPreviewAtCurrentTime();
            }
        });

        connect(clipLoopCheck_, &QCheckBox::toggled, this, [this](bool checked) {
            if (!loaded_ || draft_.clips.empty())
                return;
            draft_.clips[currentClipIndex()].loop = checked;
            stopLocalPlayback(false);
            refreshPreviewAtCurrentTime();
        });

        connect(addClipBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.size() >= 64)
                return;
            stopLocalPlayback(true);
            std::string name;
            for (std::size_t n = draft_.clips.size() + 1;; ++n)
            {
                name = "Clip" + std::to_string(n);
                const bool exists = std::any_of(draft_.clips.begin(), draft_.clips.end(),
                    [&](const Animation::Clip& c) { return c.name == name; });
                if (!exists)
                    break;
            }
            Animation::Clip clip;
            clip.name = std::move(name);
            clip.loop = true;
            clip.frames.push_back({firstReadyTextureId(), 0.1});
            draft_.clips.push_back(std::move(clip));
            refreshAllUi(draft_.clips.size() - 1);
        });

        connect(removeClipBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.size() <= 1)
                return;
            stopLocalPlayback(true);
            const std::size_t idx = currentClipIndex();
            draft_.clips.erase(draft_.clips.begin() + static_cast<std::ptrdiff_t>(idx));
            refreshAllUi(idx > 0 ? idx - 1 : 0);
            setStatusMessage(I18n::translate("Clip list changed; verify Animator initialState indices on scene entities."), false);
        });

        connect(moveClipUpBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.size() <= 1)
                return;
            const std::size_t idx = currentClipIndex();
            if (idx == 0)
                return;
            stopLocalPlayback(true);
            std::swap(draft_.clips[idx - 1], draft_.clips[idx]);
            refreshAllUi(idx - 1);
            setStatusMessage(I18n::translate("Clip order changed; verify Animator initialState indices on scene entities."), false);
        });

        connect(moveClipDownBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.size() <= 1)
                return;
            const std::size_t idx = currentClipIndex();
            if (idx + 1 >= draft_.clips.size())
                return;
            stopLocalPlayback(true);
            std::swap(draft_.clips[idx], draft_.clips[idx + 1]);
            refreshAllUi(idx + 1);
            setStatusMessage(I18n::translate("Clip order changed; verify Animator initialState indices on scene entities."), false);
        });

        connect(timeSpin_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
            if (playbackTimer_->isActive())
                stopLocalPlayback(false);
            refreshPreviewAtCurrentTime();
        });

        connect(playBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || draft_.clips.empty())
                return;
            auto snapshot = std::make_shared<const Animation::Flipbook>(draft_);
            const std::size_t stateIdx = currentClipIndex();
            if (!player_.bind(std::move(snapshot), stateIdx))
                return;
            const double clipDur = Animation::duration(draft_.clips[stateIdx]);
            const double startTime = timeSpin_->value() >= clipDur ? 0.0 : timeSpin_->value();
            static_cast<void>(player_.seek(startTime));
            player_.setPaused(false);
            playbackClock_.start();
            playbackTimer_->start();
        });

        connect(pauseBtn_, &QPushButton::clicked, this, [this]() {
            if (playbackTimer_->isActive())
                playbackTimer_->stop();
            player_.setPaused(true);
        });

        connect(stopBtn_, &QPushButton::clicked, this, [this]() {
            stopLocalPlayback(true);
            refreshPreviewAtCurrentTime();
        });

        connect(framesTable_, &QTableWidget::currentCellChanged, this,
            [this](int currentRow, int, int, int) {
                if (rebuildingTables_ || currentRow < 0)
                    return;
                seekToFrameRow(static_cast<std::size_t>(currentRow));
            });

        connect(importFolderBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.empty())
                return;
            const QString chosen = QFileDialog::getExistingDirectory(
                this,
                I18n::translate("Add Frames from Folder..."),
                QString::fromStdWString(project_.assetsPath().wstring()));
            if (chosen.isEmpty())
                return;
            const std::filesystem::path folderAbs(chosen.toStdWString());
            if (!isPathInsideRoot(project_.assetsPath(), folderAbs))
            {
                setStatusMessage(
                    I18n::translate("Selected folder must be inside the project's Assets directory."),
                    true);
                return;
            }
            const auto textures = collectReadyTexturesInFolder(folderAbs);
            if (textures.empty())
            {
                setStatusMessage(
                    I18n::translate("No ready textures found in the selected folder."),
                    true);
                return;
            }
            appendFrameTextures(textures);
        });

        connect(addFrameBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.empty())
                return;
            stopLocalPlayback(false);
            auto& clip = draft_.clips[currentClipIndex()];
            const Core::Uuid texId = !clip.frames.empty() ? clip.frames.back().texture : firstReadyTextureId();
            clip.frames.push_back({texId, 0.1});
            refreshClipDetails();
        });

        connect(removeFrameBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.empty())
                return;
            auto& clip = draft_.clips[currentClipIndex()];
            if (clip.frames.size() <= 1)
                return;
            stopLocalPlayback(false);
            const int row = framesTable_->currentRow();
            const std::size_t idx = (row >= 0 && static_cast<std::size_t>(row) < clip.frames.size())
                ? static_cast<std::size_t>(row)
                : clip.frames.size() - 1;
            clip.frames.erase(clip.frames.begin() + static_cast<std::ptrdiff_t>(idx));
            refreshClipDetails();
        });

        connect(moveFrameUpBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.empty())
                return;
            auto& clip = draft_.clips[currentClipIndex()];
            const int row = framesTable_->currentRow();
            if (row <= 0 || static_cast<std::size_t>(row) >= clip.frames.size())
                return;
            stopLocalPlayback(false);
            std::swap(clip.frames[static_cast<std::size_t>(row - 1)], clip.frames[static_cast<std::size_t>(row)]);
            refreshClipDetails();
            framesTable_->selectRow(row - 1);
        });

        connect(moveFrameDownBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.empty())
                return;
            auto& clip = draft_.clips[currentClipIndex()];
            const int row = framesTable_->currentRow();
            if (row < 0 || static_cast<std::size_t>(row + 1) >= clip.frames.size())
                return;
            stopLocalPlayback(false);
            std::swap(clip.frames[static_cast<std::size_t>(row)], clip.frames[static_cast<std::size_t>(row + 1)]);
            refreshClipDetails();
            framesTable_->selectRow(row + 1);
        });

        connect(addMarkerBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.empty())
                return;
            auto& clip = draft_.clips[currentClipIndex()];
            const double clipDur = Animation::duration(clip);
            const double t = std::clamp(timeSpin_->value(), 0.0, std::max(0.0, clipDur - 0.001));
            clip.markers.push_back({t, "Event", {}});
            std::stable_sort(clip.markers.begin(), clip.markers.end(),
                [](const Animation::Marker& a, const Animation::Marker& b) { return a.time < b.time; });
            refreshClipDetails();
        });

        connect(removeMarkerBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.empty())
                return;
            auto& clip = draft_.clips[currentClipIndex()];
            if (clip.markers.empty())
                return;
            const int row = markersTable_->currentRow();
            const std::size_t idx = (row >= 0 && static_cast<std::size_t>(row) < clip.markers.size())
                ? static_cast<std::size_t>(row)
                : clip.markers.size() - 1;
            clip.markers.erase(clip.markers.begin() + static_cast<std::ptrdiff_t>(idx));
            refreshClipDetails();
        });

        connect(sortMarkersBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.empty())
                return;
            auto& clip = draft_.clips[currentClipIndex()];
            std::stable_sort(clip.markers.begin(), clip.markers.end(),
                [](const Animation::Marker& a, const Animation::Marker& b) { return a.time < b.time; });
            refreshClipDetails();
        });

        connect(applyBtn_, &QPushButton::clicked, this, [this]() { executeApply(); });
        connect(closeBtn_, &QPushButton::clicked, this, [this]() { reject(); });
    }

    void executeApply()
    {
        if (!loaded_)
            return;
        stopLocalPlayback(false);

        if (!services_.isEditing()
            || services_.projectContext() == nullptr
            || services_.projectContext()->sessionId() != capturedSessionId_
            || !capturedDocId_.isValid()
            || services_.documentId() != capturedDocId_
            || services_.documentGeneration() != capturedDocGen_)
        {
            setStatusMessage(I18n::translate("Flipbook edit context is stale"), true);
            return;
        }

        for (auto& clip : draft_.clips)
        {
            std::stable_sort(clip.markers.begin(), clip.markers.end(),
                [](const Animation::Marker& a, const Animation::Marker& b) { return a.time < b.time; });
        }

        std::string validErr;
        if (!Animation::valid(draft_, validErr))
        {
            setStatusMessage(I18n::translate(validErr.c_str()), true);
            return;
        }

        auto errorPtr = std::make_shared<std::string>();
        const bool ok = services_.executeCommand(
            std::make_unique<EditFlipbookCommand>(
                project_,
                assets_,
                assetId_,
                capturedDocId_,
                capturedDocGen_,
                expectedSourceHash_,
                draft_,
                errorPtr));
        if (!ok)
        {
            const std::string msg = (errorPtr && !errorPtr->empty())
                ? *errorPtr
                : std::string("Failed to save flipbook changes.");
            setStatusMessage(I18n::translate(msg.c_str()), true);
            return;
        }

        try
        {
            expectedSourceHash_ = Assets::AssetCache::hashText(Assets::serializeFlipbook(draft_));
        }
        catch (...)
        {
        }
        applied_ = true;
        setStatusMessage(I18n::translate("Flipbook changes applied and queued for reimport."), false);
        if (onApplied_)
            onApplied_();
    }

    EditorServices& services_;
    const Project::ProjectContext& project_;
    Assets::AssetRegistry& assets_;
    Core::Uuid assetId_;
    Core::Uuid capturedSessionId_;
    Core::Uuid capturedDocId_;
    std::size_t capturedDocGen_ = 0;
    std::function<void()> onApplied_;

    Animation::Flipbook draft_;
    std::string expectedSourceHash_;
    bool loaded_ = false;
    bool applied_ = false;
    bool rebuildingTables_ = false;
    Animation::FlipbookPlayer player_;
    std::map<Core::Uuid, QImage> textureCache_;
    std::deque<Core::Uuid> textureCacheOrder_;
    std::size_t textureCacheBytes_ = 0;
    EditorServices::ListenerId modeListener_ = 0;

    FlipbookPreviewCanvas* previewCanvas_ = nullptr;
    QComboBox* stateCombo_ = nullptr;
    QLineEdit* clipNameEdit_ = nullptr;
    QCheckBox* clipLoopCheck_ = nullptr;
    QPushButton* addClipBtn_ = nullptr;
    QPushButton* removeClipBtn_ = nullptr;
    QPushButton* moveClipUpBtn_ = nullptr;
    QPushButton* moveClipDownBtn_ = nullptr;
    QDoubleSpinBox* timeSpin_ = nullptr;
    QPushButton* playBtn_ = nullptr;
    QPushButton* pauseBtn_ = nullptr;
    QPushButton* stopBtn_ = nullptr;
    FlipbookFramesTableWidget* framesTable_ = nullptr;
    QPushButton* importFolderBtn_ = nullptr;
    QPushButton* addFrameBtn_ = nullptr;
    QPushButton* removeFrameBtn_ = nullptr;
    QPushButton* moveFrameUpBtn_ = nullptr;
    QPushButton* moveFrameDownBtn_ = nullptr;
    QTableWidget* markersTable_ = nullptr;
    QPushButton* addMarkerBtn_ = nullptr;
    QPushButton* removeMarkerBtn_ = nullptr;
    QPushButton* sortMarkersBtn_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* applyBtn_ = nullptr;
    QPushButton* closeBtn_ = nullptr;
    QTimer* playbackTimer_ = nullptr;
    QElapsedTimer playbackClock_;
};
} // namespace Arc::Editor
