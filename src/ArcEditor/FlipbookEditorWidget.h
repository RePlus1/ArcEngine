#pragma once
#include "DocumentDraft.h"

#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"
#include "SpriteSliceSelection.h"

#include <Arc/Animation/Flipbook.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Assets/SpriteSheet.h>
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
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMetaObject>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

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
#include <thread>
#include <utility>
#include <vector>

namespace Arc::Editor
{

inline constexpr auto kFlipbookTabAssetUuidMime = "application/x-arc-asset-uuid";
inline constexpr auto kFlipbookTabAssetUuidsMime = "application/x-arc-asset-uuids";
inline constexpr auto kFlipbookTabAssetFoldersMime = "application/x-arc-asset-folders";

inline QRect flipbookUvToPixelRect(const QImage& img, const glm::vec4& uvRect)
{
    if (img.isNull() || img.width() <= 0 || img.height() <= 0)
        return {};
    const int x0 = std::clamp(static_cast<int>(std::lround(static_cast<double>(uvRect.x) * img.width())), 0, img.width() - 1);
    const int y0 = std::clamp(static_cast<int>(std::lround(static_cast<double>(uvRect.y) * img.height())), 0, img.height() - 1);
    const int x1 = std::clamp(static_cast<int>(std::lround(static_cast<double>(uvRect.z) * img.width())), x0 + 1, img.width());
    const int y1 = std::clamp(static_cast<int>(std::lround(static_cast<double>(uvRect.w) * img.height())), y0 + 1, img.height());
    return QRect(x0, y0, std::max(1, x1 - x0), std::max(1, y1 - y0));
}

inline QImage flipbookDecodeFullTexture(const std::filesystem::path& absPath)
{
    QImage img;
    std::error_code szEc;
    const auto fileSize = std::filesystem::file_size(absPath, szEc);
    if (szEc || fileSize == 0 || fileSize > 256ULL * 1024ULL * 1024ULL)
        return {};
    std::ifstream input(absPath, std::ios::binary);
    const std::vector<unsigned char> bytes(
        std::istreambuf_iterator<char>{input},
        std::istreambuf_iterator<char>{});
    if (input.bad() || bytes.empty() || bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return {};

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
        if (decodeError.isOk() && decoded != nullptr && decoded->m_width > 0 && decoded->m_height > 0)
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
    return img;
}

class FlipbookSheetDropCombo final : public QComboBox
{
public:
    explicit FlipbookSheetDropCombo(QWidget* parent = nullptr)
        : QComboBox(parent)
    {
        setAcceptDrops(true);
    }

    std::function<bool()> canDrop;
    std::function<bool(Core::Uuid)> isReadyTexture;
    std::function<void(Core::Uuid)> onTextureDropped;

protected:
    std::optional<Core::Uuid> extractTexture(const QMimeData* mime) const
    {
        if (mime == nullptr || !isReadyTexture)
            return std::nullopt;
        if (mime->hasFormat(kFlipbookTabAssetUuidMime))
        {
            const std::string raw = QString::fromUtf8(mime->data(kFlipbookTabAssetUuidMime)).trimmed().toStdString();
            if (const auto id = Core::Uuid::parse(raw); id.has_value() && isReadyTexture(*id))
                return id;
        }
        if (mime->hasFormat(kFlipbookTabAssetUuidsMime))
        {
            const QStringList parts = QString::fromUtf8(mime->data(kFlipbookTabAssetUuidsMime))
                .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            for (const QString& part : parts)
            {
                if (const auto id = Core::Uuid::parse(part.trimmed().toStdString()); id.has_value() && isReadyTexture(*id))
                    return id;
            }
        }
        return std::nullopt;
    }

    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (canDrop && canDrop() && extractTexture(event->mimeData()).has_value())
        {
            event->acceptProposedAction();
            return;
        }
        QComboBox::dragEnterEvent(event);
    }

    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (canDrop && canDrop() && extractTexture(event->mimeData()).has_value())
        {
            event->acceptProposedAction();
            return;
        }
        QComboBox::dragMoveEvent(event);
    }

    void dropEvent(QDropEvent* event) override
    {
        if (canDrop && canDrop())
        {
            if (const auto id = extractTexture(event->mimeData()); id.has_value() && onTextureDropped)
            {
                onTextureDropped(*id);
                event->acceptProposedAction();
                return;
            }
        }
        QComboBox::dropEvent(event);
    }
};

class FlipbookFrameListWidget final : public QListWidget
{
public:
    explicit FlipbookFrameListWidget(QWidget* parent = nullptr)
        : QListWidget(parent)
    {
        setAcceptDrops(true);
        setDropIndicatorShown(true);
        setDragDropMode(QAbstractItemView::DropOnly);
        if (viewport() != nullptr)
            viewport()->setAcceptDrops(true);
    }

    std::function<bool()> canDrop;
    std::function<bool(const QMimeData*)> hasDroppableAssets;
    std::function<void(const QMimeData*)> onAssetsDropped;

protected:
    bool viewportEvent(QEvent* event) override
    {
        if (event != nullptr && canDrop && canDrop() && hasDroppableAssets)
        {
            if (event->type() == QEvent::DragEnter)
            {
                auto* ev = static_cast<QDragEnterEvent*>(event);
                if (hasDroppableAssets(ev->mimeData()))
                {
                    ev->acceptProposedAction();
                    return true;
                }
            }
            else if (event->type() == QEvent::DragMove)
            {
                auto* ev = static_cast<QDragMoveEvent*>(event);
                if (hasDroppableAssets(ev->mimeData()))
                {
                    ev->acceptProposedAction();
                    return true;
                }
            }
            else if (event->type() == QEvent::Drop)
            {
                auto* ev = static_cast<QDropEvent*>(event);
                if (hasDroppableAssets(ev->mimeData()))
                {
                    if (onAssetsDropped)
                        onAssetsDropped(ev->mimeData());
                    ev->acceptProposedAction();
                    return true;
                }
            }
        }
        return QListWidget::viewportEvent(event);
    }

    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (canDrop && canDrop() && hasDroppableAssets && hasDroppableAssets(event->mimeData()))
        {
            event->acceptProposedAction();
            return;
        }
        QListWidget::dragEnterEvent(event);
    }

    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (canDrop && canDrop() && hasDroppableAssets && hasDroppableAssets(event->mimeData()))
        {
            event->acceptProposedAction();
            return;
        }
        QListWidget::dragMoveEvent(event);
    }

    void dropEvent(QDropEvent* event) override
    {
        if (canDrop && canDrop() && hasDroppableAssets && hasDroppableAssets(event->mimeData()))
        {
            if (onAssetsDropped)
                onAssetsDropped(event->mimeData());
            event->acceptProposedAction();
            return;
        }
        QListWidget::dropEvent(event);
    }
};

class FlipbookWorkbenchPreviewCanvas final : public QWidget
{
public:
    explicit FlipbookWorkbenchPreviewCanvas(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setObjectName("FlipbookPreview");
        setMinimumSize(120, 120);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setPixelCrisp(const bool crisp)
    {
        if (pixelCrisp_ == crisp)
            return;
        pixelCrisp_ = crisp;
        update();
    }

    [[nodiscard]] bool pixelCrisp() const noexcept { return pixelCrisp_; }

    void setSample(
        const QImage& fullImage,
        const glm::vec4& uvRect,
        std::optional<Animation::Sample> sample,
        QString placeholder)
    {
        lastSample_ = sample;
        lastUvRect_ = uvRect;
        placeholder_ = std::move(placeholder);
        if (!fullImage.isNull())
        {
            const QRect cropRect = flipbookUvToPixelRect(fullImage, uvRect);
            lastCroppedImage_ = cropRect.isValid() ? fullImage.copy(cropRect) : fullImage;
        }
        else
        {
            lastCroppedImage_ = {};
        }
        update();
    }

    [[nodiscard]] int paintCount() const noexcept { return paintCount_; }
    [[nodiscard]] std::optional<Animation::Sample> lastSample() const noexcept { return lastSample_; }
    [[nodiscard]] const QImage& lastImage() const noexcept { return lastCroppedImage_; }
    [[nodiscard]] glm::vec4 lastUvRect() const noexcept { return lastUvRect_; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        ++paintCount_;
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, !pixelCrisp_);
        const QRect area = rect().adjusted(2, 2, -2, -2);
        const QColor bgA = Theme::color(Theme::Colors::bgElevated);
        const QColor bgB = Theme::color(Theme::Colors::bgPanel);
        constexpr int kTile = 12;
        for (int y = area.top(); y < area.bottom(); y += kTile)
        {
            for (int x = area.left(); x < area.right(); x += kTile)
            {
                const bool odd = (((x - area.left()) / kTile) + ((y - area.top()) / kTile)) % 2 != 0;
                const QRect cell(x, y, std::min(kTile, area.right() - x + 1), std::min(kTile, area.bottom() - y + 1));
                painter.fillRect(cell, odd ? bgA : bgB);
            }
        }
        painter.setPen(Theme::color(Theme::Colors::borderSubtle));
        painter.drawRect(area.adjusted(0, 0, -1, -1));

        if (!lastCroppedImage_.isNull())
        {
            const QRect inner = area.adjusted(10, 10, -10, -10);
            const QSize targetSize = lastCroppedImage_.size().scaled(inner.size(), Qt::KeepAspectRatio);
            const QRect dst(
                inner.left() + (inner.width() - targetSize.width()) / 2,
                inner.top() + (inner.height() - targetSize.height()) / 2,
                targetSize.width(),
                targetSize.height());
            const QImage scaled = lastCroppedImage_.scaled(
                targetSize,
                Qt::KeepAspectRatio,
                pixelCrisp_ ? Qt::FastTransformation : Qt::SmoothTransformation);
            painter.drawImage(dst, scaled);
        }
        else
        {
            painter.setPen(Theme::color(Theme::Colors::textMuted));
            painter.drawText(area, Qt::AlignCenter | Qt::TextWordWrap,
                             placeholder_.isEmpty() ? I18n::translate("No preview texture") : placeholder_);
        }
    }

private:
    bool pixelCrisp_ = true;
    QImage lastCroppedImage_;
    std::optional<Animation::Sample> lastSample_;
    glm::vec4 lastUvRect_{0.0F, 0.0F, 1.0F, 1.0F};
    QString placeholder_;
    int paintCount_ = 0;
};

// Header-only (NO Q_OBJECT) central document tab workbench for 2D Flipbook & SpriteSheet UV slicing.
class FlipbookEditorWidget final : public QWidget, public DocumentDraft
{
    std::string savedDraft_;
public:
    bool modified() const override {
        if(!loaded_)return false;
        try { return savedDraft_!=Assets::serializeFlipbook(draft_); }
        catch(const std::exception&){return true;}
    }
    bool saveDraft() override { applyChanges();return !modified(); }
    FlipbookEditorWidget(
        EditorServices& services,
        const Project::ProjectContext& project,
        Assets::AssetRegistry& assets,
        const Core::Uuid assetId,
        std::function<void()> onApplied = {},
        QWidget* parent = nullptr)
        : QWidget(parent)
        , services_(services)
        , project_(project)
        , assets_(assets)
        , assetId_(assetId)
        , capturedSessionId_(project.sessionId())
        , capturedDocId_(services.documentId())
        , capturedDocGen_(services.documentGeneration())
        , onApplied_(std::move(onApplied))
    {
        setObjectName("FlipbookEditorTab");
        setFocusPolicy(Qt::StrongFocus);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        buildUi();
        loadFromDisk();
        populateSheetSourceCombo();
        populateFolderSourceCombo();
        refreshCanvasTextureAndRecommendations();
        refreshAllUi();
        updatePreview();

        modeListener_ = services_.onModeChanged([this](const EditorMode) {
            updateEditingAvailability();
        });
    }

    ~FlipbookEditorWidget() override
    {
        if (playTimer_ != nullptr)
            playTimer_->stop();
        if (modeListener_ != 0)
            services_.removeListener(modeListener_);
    }

    [[nodiscard]] QSize minimumSizeHint() const override { return QSize(260, 200); }
    [[nodiscard]] QSize sizeHint() const override { return QSize(680, 480); }

    [[nodiscard]] Core::Uuid assetId() const noexcept { return assetId_; }
    [[nodiscard]] bool loaded() const noexcept { return loaded_; }
    [[nodiscard]] bool applied() const noexcept { return applied_; }
    [[nodiscard]] const Animation::Flipbook& draft() const noexcept { return draft_; }
    [[nodiscard]] FlipbookWorkbenchPreviewCanvas* previewCanvas() const noexcept { return previewCanvas_; }

    void setScanPauseHandler(std::function<void(bool)> handler)
    {
        scanPauseHandler_ = std::move(handler);
    }

    void refreshAssetList()
    {
        populateSheetSourceCombo();
        populateFolderSourceCombo();
        refreshCanvasTextureAndRecommendations();
        rebuildFramesList();
        updatePreview();
    }

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event != nullptr && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter))
        {
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }

private:
    struct SliceCandidate
    {
        Core::Uuid textureId;
        glm::vec4 uvRect{0.0F, 0.0F, 1.0F, 1.0F};
        std::uint32_t pxX = 0;
        std::uint32_t pxY = 0;
        std::uint32_t pxWidth = 0;
        std::uint32_t pxHeight = 0;
        QString name;
        QString label;
    };

    [[nodiscard]] static QString candidateDisplayName(const SliceCandidate& cand, const std::size_t idx)
    {
        return !cand.name.isEmpty() ? cand.name : QStringLiteral("#%1").arg(static_cast<qulonglong>(idx));
    }

    static void disableButtonAutoDefault(QWidget* root)
    {
        if (root == nullptr)
            return;
        for (QPushButton* btn : root->findChildren<QPushButton*>())
        {
            btn->setAutoDefault(false);
            btn->setDefault(false);
        }
    }

    static QSpinBox* makeCompactIntSpin(const int minVal, const int maxVal, const int val, QWidget* parent)
    {
        auto* spin = new QSpinBox(parent);
        spin->setRange(minVal, maxVal);
        spin->setValue(val);
        spin->setProperty("noButtons", true);
        spin->setFixedWidth(56);
        return spin;
    }

    [[nodiscard]] bool isReadyTexture(const Core::Uuid id) const
    {
        const auto* rec = assets_.find(id);
        return rec != nullptr && rec->type == Assets::AssetType::Texture
            && rec->status == Assets::AssetImportStatus::Ready;
    }

    // Saving atlas metadata invalidates the import cache. This preview reads
    // the source image and metadata, not the pending runtime texture.
    static bool canPreviewSheet(const Assets::AssetRecord* record)
    {
        if (!record || record->type != Assets::AssetType::Texture) return false;
        using Status = Assets::AssetImportStatus;
        return record->status == Status::Ready
            || ((record->status == Status::NotImported || record->status == Status::Importing)
                && record->importSettings.contains(Assets::kSpriteSlicesImportSettingKey));
    }

    [[nodiscard]] std::size_t totalDraftFrames() const noexcept
    {
        std::size_t total = 0;
        for (const auto& c : draft_.clips)
            total += c.frames.size();
        return total;
    }

    [[nodiscard]] Animation::Clip* currentClip()
    {
        if (draft_.clips.empty() || stateCombo_ == nullptr)
            return nullptr;
        const int idx = stateCombo_->currentIndex();
        if (idx < 0 || static_cast<std::size_t>(idx) >= draft_.clips.size())
            return nullptr;
        return &draft_.clips[static_cast<std::size_t>(idx)];
    }

    [[nodiscard]] const Animation::Clip* currentClip() const
    {
        if (draft_.clips.empty() || stateCombo_ == nullptr)
            return nullptr;
        const int idx = stateCombo_->currentIndex();
        if (idx < 0 || static_cast<std::size_t>(idx) >= draft_.clips.size())
            return nullptr;
        return &draft_.clips[static_cast<std::size_t>(idx)];
    }

    void setStatusMessage(const QString& text, const bool isWarning)
    {
        if (statusLabel_ == nullptr)
            return;
        statusLabel_->setText(text);
        statusLabel_->setProperty("warningBanner", isWarning);
        statusLabel_->setProperty("muted", !isWarning);
        if (statusLabel_->style() != nullptr)
        {
            statusLabel_->style()->unpolish(statusLabel_);
            statusLabel_->style()->polish(statusLabel_);
        }
    }

    void buildUi()
    {
        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);

        auto* scrollArea = new QScrollArea(this);
        scrollArea->setWidgetResizable(true);
        scrollArea->setFrameShape(QFrame::NoFrame);
        scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scrollArea->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        scrollArea->viewport()->setAutoFillBackground(false);

        auto* content = new QWidget(scrollArea);
        content->setAutoFillBackground(false);
        auto* root = new QVBoxLayout(content);
        root->setContentsMargins(8, 6, 8, 6);
        root->setSpacing(6);

        // ===== 1. Top Control Bar =====
        auto* topBar = new QHBoxLayout();
        topBar->setContentsMargins(0, 0, 0, 0);
        topBar->setSpacing(6);

        pathPill_ = new QLabel(content);
        pathPill_->setProperty("muted", true);
        pathPill_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        topBar->addWidget(pathPill_, 1);

        auto* clipLbl = new QLabel(I18n::translate("Clip"), content);
        clipLbl->setProperty("muted", true);
        topBar->addWidget(clipLbl);

        stateCombo_ = new QComboBox(content);
        stateCombo_->setObjectName("FlipbookState");
        Theme::configureComboBox(stateCombo_);
        stateCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        stateCombo_->setMinimumContentsLength(8);
        stateCombo_->setMinimumWidth(90);
        topBar->addWidget(stateCombo_);

        clipNameEdit_ = new QLineEdit(content);
        clipNameEdit_->setPlaceholderText(I18n::translate("Clip name"));
        clipNameEdit_->setMaximumWidth(120);
        topBar->addWidget(clipNameEdit_);

        addClipBtn_ = new QPushButton(I18n::translate("+ Clip"), content);
        removeClipBtn_ = new QPushButton(I18n::translate("- Clip"), content);
        topBar->addWidget(addClipBtn_);
        topBar->addWidget(removeClipBtn_);

        loopCheck_ = new QCheckBox(I18n::translate("Loop"), content);
        topBar->addWidget(loopCheck_);

        applyBtn_ = new QPushButton(I18n::translate("Apply Changes"), content);
        applyBtn_->setObjectName("FlipbookApply");
        applyBtn_->setProperty("variant", "primary");
        topBar->addWidget(applyBtn_);
        root->addLayout(topBar);

        statusLabel_ = new QLabel(content);
        statusLabel_->setObjectName("FlipbookStatus");
        statusLabel_->setWordWrap(true);
        statusLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        statusLabel_->setProperty("muted", true);
        root->addWidget(statusLabel_);

        // ===== 2. Vertical Main Splitter (Middle Workspace / Bottom Slicer Pool) =====
        auto* verticalSplit = new QSplitter(Qt::Vertical, content);
        verticalSplit->setChildrenCollapsible(false);

        auto* midSplit = new QSplitter(Qt::Horizontal, verticalSplit);
        midSplit->setChildrenCollapsible(false);

        // --- Middle-Left: Frames / Markers Sub-Tabs ---
        auto* leftTabs = new QTabWidget(midSplit);
        leftTabs->setDocumentMode(true);
        leftTabs->setMinimumWidth(0);

        // Sub-tab 1: Frames Card Flow
        auto* framesTab = new QWidget(leftTabs);
        auto* framesRoot = new QVBoxLayout(framesTab);
        framesRoot->setContentsMargins(4, 4, 4, 4);
        framesRoot->setSpacing(4);

        auto* framesBar1 = new QHBoxLayout();
        framesBar1->setSpacing(4);
        auto* fpsLbl = new QLabel(I18n::translate("FPS"), framesTab);
        fpsLbl->setProperty("muted", true);
        fpsSpin_ = new QDoubleSpinBox(framesTab);
        fpsSpin_->setObjectName("FlipbookFpsSpin");
        fpsSpin_->setProperty("noButtons", true);
        fpsSpin_->setDecimals(1);
        fpsSpin_->setRange(0.1, 120.0);
        fpsSpin_->setValue(10.0);
        fpsSpin_->setFixedWidth(54);
        applyFpsBtn_ = new QPushButton(I18n::translate("Set All FPS"), framesTab);
        framesBar1->addWidget(fpsLbl);
        framesBar1->addWidget(fpsSpin_);
        framesBar1->addWidget(applyFpsBtn_);

        auto* durLbl = new QLabel(I18n::translate("Frame (s)"), framesTab);
        durLbl->setProperty("muted", true);
        frameDurSpin_ = new QDoubleSpinBox(framesTab);
        frameDurSpin_->setObjectName("FlipbookFrameDuration");
        frameDurSpin_->setProperty("noButtons", true);
        frameDurSpin_->setDecimals(3);
        frameDurSpin_->setRange(0.001, 60.0);
        frameDurSpin_->setSingleStep(0.01);
        frameDurSpin_->setValue(0.1);
        frameDurSpin_->setFixedWidth(64);
        frameDurSpin_->setEnabled(false);
        framesBar1->addWidget(durLbl);
        framesBar1->addWidget(frameDurSpin_);
        framesBar1->addStretch(1);
        framesRoot->addLayout(framesBar1);

        auto* framesBar2 = new QHBoxLayout();
        framesBar2->setSpacing(4);
        addFrameBtn_ = new QPushButton(I18n::translate("+ Frame"), framesTab);
        addFrameBtn_->setObjectName("FlipbookAddFrame");
        removeFrameBtn_ = new QPushButton(I18n::translate("Remove"), framesTab);
        removeFrameBtn_->setObjectName("FlipbookRemoveFrame");
        moveFrameUpBtn_ = new QPushButton(QStringLiteral("↑"), framesTab);
        moveFrameUpBtn_->setObjectName("FlipbookMoveFrameUp");
        moveFrameUpBtn_->setToolTip(I18n::translate("Up"));
        moveFrameUpBtn_->setFixedWidth(28);
        moveFrameDownBtn_ = new QPushButton(QStringLiteral("↓"), framesTab);
        moveFrameDownBtn_->setObjectName("FlipbookMoveFrameDown");
        moveFrameDownBtn_->setToolTip(I18n::translate("Down"));
        moveFrameDownBtn_->setFixedWidth(28);
        clearFramesBtn_ = new QPushButton(I18n::translate("Clear"), framesTab);
        importFolderBtn_ = new QPushButton(I18n::translate("Import Folder..."), framesTab);
        importFolderBtn_->setObjectName("FlipbookImportFolder");
        framesBar2->addWidget(addFrameBtn_);
        framesBar2->addWidget(removeFrameBtn_);
        framesBar2->addWidget(moveFrameUpBtn_);
        framesBar2->addWidget(moveFrameDownBtn_);
        framesBar2->addWidget(clearFramesBtn_);
        framesBar2->addWidget(importFolderBtn_);
        framesBar2->addStretch(1);
        framesRoot->addLayout(framesBar2);

        framesList_ = new FlipbookFrameListWidget(framesTab);
        framesList_->setObjectName("FlipbookFrames");
        framesList_->setViewMode(QListView::IconMode);
        framesList_->setResizeMode(QListView::Adjust);
        framesList_->setWrapping(true);
        framesList_->setFlow(QListView::LeftToRight);
        framesList_->setMovement(QListView::Static);
        framesList_->setAcceptDrops(true);
        if (framesList_->viewport() != nullptr)
            framesList_->viewport()->setAcceptDrops(true);
        framesList_->setSpacing(6);
        framesList_->setIconSize(QSize(56, 56));
        framesList_->setGridSize(QSize(78, 86));
        framesList_->setSelectionMode(QAbstractItemView::SingleSelection);
        framesList_->canDrop = [this]() { return loaded_ && services_.isEditing(); };
        framesList_->hasDroppableAssets = [this](const QMimeData* mime) { return !extractDroppedTextures(mime).empty(); };
        framesList_->onAssetsDropped = [this](const QMimeData* mime) { appendDroppedTextures(mime); };
        framesRoot->addWidget(framesList_, 1);
        leftTabs->addTab(framesTab, I18n::translate("Frames"));

        // Sub-tab 2: Markers Table
        auto* markersTab = new QWidget(leftTabs);
        auto* markersRoot = new QVBoxLayout(markersTab);
        markersRoot->setContentsMargins(4, 4, 4, 4);
        markersRoot->setSpacing(4);

        auto* markersBar = new QHBoxLayout();
        markersBar->setSpacing(4);
        addMarkerBtn_ = new QPushButton(I18n::translate("+ Marker"), markersTab);
        addMarkerBtn_->setObjectName("FlipbookAddMarker");
        removeMarkerBtn_ = new QPushButton(I18n::translate("Remove"), markersTab);
        removeMarkerBtn_->setObjectName("FlipbookRemoveMarker");
        sortMarkersBtn_ = new QPushButton(I18n::translate("Sort"), markersTab);
        sortMarkersBtn_->setObjectName("FlipbookSortMarkers");
        markersBar->addWidget(addMarkerBtn_);
        markersBar->addWidget(removeMarkerBtn_);
        markersBar->addWidget(sortMarkersBtn_);
        markersBar->addStretch(1);
        markersRoot->addLayout(markersBar);

        markersTable_ = new QTableWidget(0, 3, markersTab);
        markersTable_->setObjectName("FlipbookMarkers");
        markersTable_->setHorizontalHeaderLabels({
            I18n::translate("Time (s)"),
            I18n::translate("Name"),
            I18n::translate("Payload")});
        markersTable_->horizontalHeader()->setStretchLastSection(true);
        markersTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        markersTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        markersRoot->addWidget(markersTable_, 1);
        leftTabs->addTab(markersTab, I18n::translate("Markers"));

        // --- Middle-Right: Large Preview Canvas + Playback Bar ---
        auto* previewPane = new QWidget(midSplit);
        previewPane->setMinimumWidth(0);
        auto* previewLayout = new QVBoxLayout(previewPane);
        previewLayout->setContentsMargins(4, 4, 4, 4);
        previewLayout->setSpacing(4);

        auto* playBar = new QHBoxLayout();
        playBar->setSpacing(4);
        playBtn_ = new QPushButton(I18n::translate("Play"), previewPane);
        playBtn_->setObjectName("FlipbookPlay");
        pauseBtn_ = new QPushButton(I18n::translate("Pause"), previewPane);
        pauseBtn_->setObjectName("FlipbookPause");
        stopBtn_ = new QPushButton(I18n::translate("Stop"), previewPane);
        stopBtn_->setObjectName("FlipbookStop");
        prevFrameBtn_ = new QPushButton(QStringLiteral("<"), previewPane);
        prevFrameBtn_->setFixedWidth(28);
        nextFrameBtn_ = new QPushButton(QStringLiteral(">"), previewPane);
        nextFrameBtn_->setFixedWidth(28);
        timeSpin_ = new QDoubleSpinBox(previewPane);
        timeSpin_->setObjectName("FlipbookTime");
        timeSpin_->setProperty("noButtons", true);
        timeSpin_->setDecimals(3);
        timeSpin_->setRange(0.0, 3600.0);
        timeSpin_->setSingleStep(0.05);
        timeSpin_->setFixedWidth(68);
        frameReadoutLabel_ = new QLabel(previewPane);
        frameReadoutLabel_->setProperty("muted", true);
        frameReadoutLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        pixelCrispCheck_ = new QCheckBox(I18n::translate("Pixel Crisp"), previewPane);
        pixelCrispCheck_->setObjectName("FlipbookPixelCrisp");
        pixelCrispCheck_->setChecked(true);

        playBar->addWidget(playBtn_);
        playBar->addWidget(pauseBtn_);
        playBar->addWidget(stopBtn_);
        playBar->addWidget(prevFrameBtn_);
        playBar->addWidget(nextFrameBtn_);
        playBar->addWidget(timeSpin_);
        playBar->addWidget(frameReadoutLabel_, 1);
        playBar->addWidget(pixelCrispCheck_);
        previewLayout->addLayout(playBar);

        previewCanvas_ = new FlipbookWorkbenchPreviewCanvas(previewPane);
        previewLayout->addWidget(previewCanvas_, 1);

        midSplit->addWidget(leftTabs);
        midSplit->addWidget(previewPane);
        midSplit->setStretchFactor(0, 3);
        midSplit->setStretchFactor(1, 2);

        // ===== 3. Bottom Zone: SpriteSheet Slicer / Candidate Pool =====
        auto* bottomPane = new QWidget(verticalSplit);
        bottomPane->setMinimumWidth(0);
        auto* bottomLayout = new QVBoxLayout(bottomPane);
        bottomLayout->setContentsMargins(4, 4, 4, 4);
        bottomLayout->setSpacing(4);

        auto* sliceBar1 = new QHBoxLayout();
        sliceBar1->setSpacing(6);
        srcLbl_ = new QLabel(I18n::translate("SpriteSheet"), bottomPane);
        srcLbl_->setProperty("muted", true);
        sheetSourceCombo_ = new FlipbookSheetDropCombo(bottomPane);
        sheetSourceCombo_->setObjectName("FlipbookSheetSource");
        Theme::configureComboBox(sheetSourceCombo_);
        sheetSourceCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        sheetSourceCombo_->setMinimumContentsLength(10);
        sheetSourceCombo_->setMinimumWidth(100);
        sheetSourceCombo_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        sheetSourceCombo_->canDrop = [this]() { return loaded_; };
        sheetSourceCombo_->isReadyTexture = [this](const Core::Uuid id) { return isReadyTexture(id); };
        sheetSourceCombo_->onTextureDropped = [this](const Core::Uuid id) {
            const int idx = sheetSourceCombo_->findData(QString::fromStdString(id.toString()));
            if (idx >= 0)
            {
                sheetSourceCombo_->setCurrentIndex(idx);
                executeSlicing();
            }
        };

        folderLbl_ = new QLabel(I18n::translate("Folder"), bottomPane);
        folderLbl_->setProperty("muted", true);
        folderSourceCombo_ = new QComboBox(bottomPane);
        folderSourceCombo_->setObjectName("FlipbookFolderSource");
        Theme::configureComboBox(folderSourceCombo_);
        folderSourceCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        folderSourceCombo_->setMinimumContentsLength(10);
        folderSourceCombo_->setMinimumWidth(100);
        folderSourceCombo_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        folderBrowseBtn_ = new QPushButton(I18n::translate("Browse..."), bottomPane);
        folderBrowseBtn_->setObjectName("FlipbookFolderBrowse");

        auto* modeLbl = new QLabel(I18n::translate("Slice Mode"), bottomPane);
        modeLbl->setProperty("muted", true);
        sliceModeCombo_ = new QComboBox(bottomPane);
        sliceModeCombo_->setObjectName("FlipbookSliceMode");
        Theme::configureComboBox(sliceModeCombo_);
        sliceModeCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        sliceModeCombo_->setMinimumContentsLength(10);
        sliceModeCombo_->addItem(I18n::translate("Grid: Cell Size"), 0);
        sliceModeCombo_->addItem(I18n::translate("Grid: Rows x Cols"), 1);
        sliceModeCombo_->addItem(I18n::translate("Automatic (Alpha)"), 2);
        sliceModeCombo_->addItem(I18n::translate("Folder Textures"), 3);

        sliceApplyBtn_ = new QPushButton(I18n::translate("Reslice"), bottomPane);
        sliceApplyBtn_->setObjectName("FlipbookSliceApply");
        importAtlasBtn_ = new QPushButton(I18n::translate("Import Atlas..."), bottomPane);
        importAtlasBtn_->setObjectName("FlipbookImportAtlas");
        saveAtlasSlicesBtn_ = new QPushButton(I18n::translate("Save Slices to Atlas"), bottomPane);
        saveAtlasSlicesBtn_->setObjectName("FlipbookSaveAtlasSlices");
        addAllSlicesBtn_ = new QPushButton(I18n::translate("Add All Slices"), bottomPane);
        addAllSlicesBtn_->setObjectName("FlipbookAddAllSlices");

        sliceBar1->addWidget(srcLbl_);
        sliceBar1->addWidget(sheetSourceCombo_, 1);
        sliceBar1->addWidget(folderLbl_);
        sliceBar1->addWidget(folderSourceCombo_, 1);
        sliceBar1->addWidget(folderBrowseBtn_);
        sliceBar1->addWidget(modeLbl);
        sliceBar1->addWidget(sliceModeCombo_);
        sliceBar1->addWidget(sliceApplyBtn_);
        sliceBar1->addWidget(importAtlasBtn_);
        sliceBar1->addWidget(saveAtlasSlicesBtn_);
        sliceBar1->addWidget(addAllSlicesBtn_);
        bottomLayout->addLayout(sliceBar1);

        auto* sliceBar2 = new QHBoxLayout();
        sliceBar2->setSpacing(6);
        cellWLbl_ = new QLabel(I18n::translate("Cell W"), bottomPane);
        cellWLbl_->setProperty("muted", true);
        cellWSpin_ = makeCompactIntSpin(1, 16384, 32, bottomPane);
        cellWSpin_->setObjectName("FlipbookSliceCellW");
        cellHLbl_ = new QLabel(I18n::translate("Cell H"), bottomPane);
        cellHLbl_->setProperty("muted", true);
        cellHSpin_ = makeCompactIntSpin(1, 16384, 32, bottomPane);
        cellHSpin_->setObjectName("FlipbookSliceCellH");

        colsLbl_ = new QLabel(I18n::translate("Cols"), bottomPane);
        colsLbl_->setProperty("muted", true);
        colsSpin_ = makeCompactIntSpin(1, 4096, 4, bottomPane);
        colsSpin_->setObjectName("FlipbookSliceCols");
        rowsLbl_ = new QLabel(I18n::translate("Rows"), bottomPane);
        rowsLbl_->setProperty("muted", true);
        rowsSpin_ = makeCompactIntSpin(1, 4096, 1, bottomPane);
        rowsSpin_->setObjectName("FlipbookSliceRows");

        marginLbl_ = new QLabel(I18n::translate("Margin"), bottomPane);
        marginLbl_->setProperty("muted", true);
        marginSpin_ = makeCompactIntSpin(0, 4096, 0, bottomPane);
        marginSpin_->setObjectName("FlipbookSliceMargin");
        spacingLbl_ = new QLabel(I18n::translate("Spacing"), bottomPane);
        spacingLbl_->setProperty("muted", true);
        spacingSpin_ = makeCompactIntSpin(0, 4096, 0, bottomPane);
        spacingSpin_->setObjectName("FlipbookSliceSpacing");

        skipEmptyCheck_ = new QCheckBox(I18n::translate("Skip Empty"), bottomPane);
        skipEmptyCheck_->setObjectName("FlipbookSliceSkipEmpty");
        skipEmptyCheck_->setChecked(true);
        alphaLbl_ = new QLabel(I18n::translate("Alpha >"), bottomPane);
        alphaLbl_->setProperty("muted", true);
        alphaSpin_ = makeCompactIntSpin(0, 254, 0, bottomPane);
        alphaSpin_->setObjectName("FlipbookSliceAlpha");

        minWLbl_ = new QLabel(I18n::translate("Min W"), bottomPane);
        minWLbl_->setProperty("muted", true);
        minWSpin_ = makeCompactIntSpin(1, 4096, 1, bottomPane);
        minWSpin_->setObjectName("FlipbookSliceMinW");
        minHLbl_ = new QLabel(I18n::translate("Min H"), bottomPane);
        minHLbl_->setProperty("muted", true);
        minHSpin_ = makeCompactIntSpin(1, 4096, 1, bottomPane);
        minHSpin_->setObjectName("FlipbookSliceMinH");
        mergePadLbl_ = new QLabel(I18n::translate("Merge Pad"), bottomPane);
        mergePadLbl_->setProperty("muted", true);
        mergePadSpin_ = makeCompactIntSpin(0, 256, 0, bottomPane);
        mergePadSpin_->setObjectName("FlipbookSliceMergePad");

        sliceHintLabel_ = new QLabel(I18n::translate("Click to append a frame. Ctrl+click to select without appending."), bottomPane);
        sliceHintLabel_->setProperty("muted", true);
        sliceHintLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

        sliceBar2->addWidget(cellWLbl_);
        sliceBar2->addWidget(cellWSpin_);
        sliceBar2->addWidget(cellHLbl_);
        sliceBar2->addWidget(cellHSpin_);
        sliceBar2->addWidget(colsLbl_);
        sliceBar2->addWidget(colsSpin_);
        sliceBar2->addWidget(rowsLbl_);
        sliceBar2->addWidget(rowsSpin_);
        sliceBar2->addWidget(marginLbl_);
        sliceBar2->addWidget(marginSpin_);
        sliceBar2->addWidget(spacingLbl_);
        sliceBar2->addWidget(spacingSpin_);
        sliceBar2->addWidget(skipEmptyCheck_);
        sliceBar2->addWidget(alphaLbl_);
        sliceBar2->addWidget(alphaSpin_);
        sliceBar2->addWidget(minWLbl_);
        sliceBar2->addWidget(minWSpin_);
        sliceBar2->addWidget(minHLbl_);
        sliceBar2->addWidget(minHSpin_);
        sliceBar2->addWidget(mergePadLbl_);
        sliceBar2->addWidget(mergePadSpin_);
        sliceBar2->addWidget(sliceHintLabel_, 1);
        bottomLayout->addLayout(sliceBar2);

        // Canvas helper + recommended grid sizes bar (hidden in Folder Textures mode)
        canvasToolsRow_ = new QWidget(bottomPane);
        auto* canvasToolsLayout = new QHBoxLayout(canvasToolsRow_);
        canvasToolsLayout->setContentsMargins(0, 0, 0, 0);
        canvasToolsLayout->setSpacing(6);

        recommendLbl_ = new QLabel(I18n::translate("Recommended:"), canvasToolsRow_);
        recommendLbl_->setProperty("muted", true);
        canvasToolsLayout->addWidget(recommendLbl_);
        recommendPillHost_ = new QWidget(canvasToolsRow_);
        recommendPillLayout_ = new QHBoxLayout(recommendPillHost_);
        recommendPillLayout_->setContentsMargins(0, 0, 0, 0);
        recommendPillLayout_->setSpacing(4);
        canvasToolsLayout->addWidget(recommendPillHost_);
        canvasToolsLayout->addStretch(1);

        auto* snapLbl = new QLabel(I18n::translate("Snap"), canvasToolsRow_);
        snapLbl->setProperty("muted", true);
        snapCombo_ = new QComboBox(canvasToolsRow_);
        snapCombo_->setObjectName("FlipbookSliceSnap");
        Theme::configureComboBox(snapCombo_);
        snapCombo_->addItem(I18n::translate("Snap to Grid"), SpriteSheetCanvasWidget::kSnapToGrid);
        snapCombo_->addItem(I18n::translate("Off"), 0);
        snapCombo_->addItem(QStringLiteral("8px"), 8);
        snapCombo_->addItem(QStringLiteral("16px"), 16);
        snapCombo_->addItem(QStringLiteral("32px"), 32);
        snapCombo_->addItem(QStringLiteral("64px"), 64);

        mergeSlicesBtn_ = new QPushButton(I18n::translate("Merge Selected"), canvasToolsRow_);
        mergeSlicesBtn_->setObjectName("FlipbookMergeSlices");
        mergeSlicesBtn_->setEnabled(false);

        fitCanvasBtn_ = new QPushButton(I18n::translate("Fit"), canvasToolsRow_);
        fitCanvasBtn_->setObjectName("FlipbookCanvasFit");
        zoom100Btn_ = new QPushButton(QStringLiteral("1:1"), canvasToolsRow_);
        zoom100Btn_->setObjectName("FlipbookCanvasZoom100");

        canvasToolsLayout->addWidget(snapLbl);
        canvasToolsLayout->addWidget(snapCombo_);
        canvasToolsLayout->addWidget(mergeSlicesBtn_);
        canvasToolsLayout->addWidget(fitCanvasBtn_);
        canvasToolsLayout->addWidget(zoom100Btn_);
        bottomLayout->addWidget(canvasToolsRow_);

        sliceSplit_ = new QSplitter(Qt::Horizontal, bottomPane);
        sliceSplit_->setChildrenCollapsible(false);

        sheetCanvas_ = new SpriteSheetCanvasWidget(sliceSplit_);
        sheetCanvas_->setSnapPixels(SpriteSheetCanvasWidget::kSnapToGrid);
        sheetCanvas_->onEditStarted = [this] { ++sliceGeneration_; };
        sheetCanvas_->onSlicesChanged = [this](const std::vector<Assets::SpriteSlice>& updated) {
            ++sliceGeneration_;
            manualSlices_ = true;
            syncCandidatesFromCanvas(updated);
            syncSelectedSliceEditBar();
        };
        sheetCanvas_->onSelectionChanged = [this](const std::vector<int>&) {
            syncSelectedSliceEditBar();
        };
        sheetCanvas_->onSliceDoubleClicked = [this](const int idx) {
            if (loaded_ && services_.isEditing())
                appendSliceCandidate(idx);
        };

        slicePoolList_ = new FlipbookFrameListWidget(sliceSplit_);
        slicePoolList_->setObjectName("FlipbookSlicePool");
        slicePoolList_->setViewMode(QListView::IconMode);
        slicePoolList_->setResizeMode(QListView::Adjust);
        slicePoolList_->setWrapping(true);
        slicePoolList_->setFlow(QListView::LeftToRight);
        slicePoolList_->setMovement(QListView::Static);
        slicePoolList_->setAcceptDrops(true);
        if (slicePoolList_->viewport() != nullptr)
            slicePoolList_->viewport()->setAcceptDrops(true);
        slicePoolList_->setSpacing(5);
        slicePoolList_->setIconSize(QSize(52, 52));
        slicePoolList_->setGridSize(QSize(72, 78));
        sliceSelection_ = new SpriteSliceSelection(sheetCanvas_, slicePoolList_);
        slicePoolList_->setToolTip(I18n::translate("Click to append a frame. Ctrl+click to select without appending."));
        slicePoolList_->canDrop = [this]() { return loaded_; };
        slicePoolList_->hasDroppableAssets = [](const QMimeData* mime) {
            return mime != nullptr && mime->hasFormat(kFlipbookTabAssetFoldersMime);
        };
        slicePoolList_->onAssetsDropped = [this](const QMimeData* mime) {
            if (mime == nullptr || !mime->hasFormat(kFlipbookTabAssetFoldersMime))
                return;
            const QStringList folders = QString::fromUtf8(mime->data(kFlipbookTabAssetFoldersMime))
                .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            if (folders.isEmpty())
                return;
            const QString relFolder = QString::fromStdWString(
                std::filesystem::path(folders.first().trimmed().toStdWString()).generic_wstring());
            selectOrAddFolderAndShow(relFolder);
        };

        sliceSplit_->addWidget(sheetCanvas_);
        sliceSplit_->addWidget(slicePoolList_);
        sliceSplit_->setStretchFactor(0, 3);
        sliceSplit_->setStretchFactor(1, 2);
        bottomLayout->addWidget(sliceSplit_, 1);

        sliceEditBar_ = new SelectedSliceEditBar(bottomPane);
        sliceEditBar_->onSliceEdited = [this](const int idx, const Assets::SpriteSlice& updated) {
            if (sheetCanvas_ == nullptr || idx < 0 || static_cast<std::size_t>(idx) >= sliceCandidates_.size())
                return;
            ++sliceGeneration_;
            manualSlices_ = true;
            sheetCanvas_->updateSliceAt(idx, updated);
            auto& cand = sliceCandidates_[static_cast<std::size_t>(idx)];
            cand.pxX = updated.x;
            cand.pxY = updated.y;
            cand.pxWidth = updated.width;
            cand.pxHeight = updated.height;
            cand.uvRect = updated.uvRect;
            cand.name = QString::fromStdString(updated.name);
            const QString display = candidateDisplayName(cand, static_cast<std::size_t>(idx));
            cand.label = QStringLiteral("%1 (%2x%3)").arg(display).arg(cand.pxWidth).arg(cand.pxHeight);
            if (auto* item = slicePoolList_->item(idx))
            {
                const int count = (static_cast<std::size_t>(idx) < sliceAppendCounts_.size())
                    ? sliceAppendCounts_[static_cast<std::size_t>(idx)]
                    : 0;
                item->setText(count > 0 ? QStringLiteral("%1 [x%2]").arg(display).arg(count) : display);
                item->setIcon(makeCroppedIcon(loadFullTextureCached(cand.textureId), cand.uvRect, 52));
                item->setToolTip(QStringLiteral("%1 | UV(%2, %3, %4, %5)")
                    .arg(cand.label)
                    .arg(cand.uvRect.x, 0, 'f', 3)
                    .arg(cand.uvRect.y, 0, 'f', 3)
                    .arg(cand.uvRect.z, 0, 'f', 3)
                    .arg(cand.uvRect.w, 0, 'f', 3));
            }
        };
        bottomLayout->addWidget(sliceEditBar_);

        verticalSplit->addWidget(midSplit);
        verticalSplit->addWidget(bottomPane);
        verticalSplit->setStretchFactor(0, 3);
        verticalSplit->setStretchFactor(1, 2);
        root->addWidget(verticalSplit, 1);

        scrollArea->setWidget(content);
        outer->addWidget(scrollArea, 1);

        // Playback timer
        playTimer_ = new QTimer(this);
        playTimer_->setInterval(16);
        connect(playTimer_, &QTimer::timeout, this, [this]() { advancePlayback(); });

        wireSignals();
        updateSliceParameterVisibility();
        disableButtonAutoDefault(this);
    }

    void wireSignals()
    {
        connect(stateCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (rebuildingUi_)
                return;
            stopPlayback();
            syncClipHeaderControls();
            rebuildFramesList();
            rebuildMarkersTable();
            updatePreview();
        });
        connect(clipNameEdit_, &QLineEdit::editingFinished, this, [this]() {
            if (rebuildingUi_ || !services_.isEditing())
                return;
            if (auto* clip = currentClip())
            {
                const std::string next = clipNameEdit_->text().trimmed().toStdString();
                if (!next.empty() && next != clip->name)
                {
                    clip->name = next;
                    const int idx = stateCombo_->currentIndex();
                    if (idx >= 0)
                        stateCombo_->setItemText(idx, QString::fromStdString(next));
                }
            }
        });
        connect(addClipBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.size() >= 64)
                return;
            Animation::Clip clip;
            clip.name = "Clip_" + std::to_string(draft_.clips.size());
            clip.loop = true;
            if (const auto tex = firstReadyTexture(); tex.isValid())
                clip.frames.push_back(Animation::Frame{tex, 0.1F, {0.0F, 0.0F, 1.0F, 1.0F}});
            draft_.clips.push_back(std::move(clip));
            refreshAllUi(static_cast<int>(draft_.clips.size()) - 1);
            updatePreview();
        });
        connect(removeClipBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing() || draft_.clips.size() <= 1)
                return;
            const int idx = stateCombo_->currentIndex();
            if (idx < 0 || static_cast<std::size_t>(idx) >= draft_.clips.size())
                return;
            draft_.clips.erase(draft_.clips.begin() + idx);
            refreshAllUi(std::max(0, idx - 1));
            updatePreview();
        });
        connect(loopCheck_, &QCheckBox::toggled, this, [this](const bool checked) {
            if (rebuildingUi_ || !services_.isEditing())
                return;
            if (auto* clip = currentClip())
                clip->loop = checked;
            updatePreview();
        });
        connect(applyBtn_, &QPushButton::clicked, this, [this]() { applyChanges(); });

        connect(applyFpsBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing())
                return;
            auto* clip = currentClip();
            if (clip == nullptr || clip->frames.empty())
                return;
            const float dur = std::clamp(static_cast<float>(1.0 / std::max(0.1, fpsSpin_->value())), 0.001F, 60.0F);
            for (auto& f : clip->frames)
                f.duration = dur;
            rebuildFramesList();
            syncSelectedFrameDuration();
            updatePreview();
        });
        connect(frameDurSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](const double val) {
            if (rebuildingUi_ || !services_.isEditing())
                return;
            auto* clip = currentClip();
            const int row = framesList_->currentRow();
            if (clip == nullptr || row < 0 || static_cast<std::size_t>(row) >= clip->frames.size())
                return;
            clip->frames[static_cast<std::size_t>(row)].duration = static_cast<float>(val);
            if (auto* item = framesList_->item(row))
                item->setText(QStringLiteral("#%1  %2s").arg(row).arg(val, 0, 'f', 2));
            updatePreview();
        });

        connect(addFrameBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing())
                return;
            auto* clip = currentClip();
            if (clip == nullptr)
                return;
            if (clip->frames.size() >= 4096 || totalDraftFrames() >= 16384)
            {
                setStatusMessage(I18n::translate("Animation frame limit exceeded"), true);
                return;
            }
            Core::Uuid tex = firstReadyTexture();
            if (!clip->frames.empty())
                tex = clip->frames.back().texture;
            const float dur = std::clamp(static_cast<float>(1.0 / std::max(0.1, fpsSpin_->value())), 0.001F, 60.0F);
            clip->frames.push_back(Animation::Frame{tex, dur, {0.0F, 0.0F, 1.0F, 1.0F}});
            rebuildFramesList(static_cast<int>(clip->frames.size()) - 1);
            updatePreview();
        });
        connect(removeFrameBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing())
                return;
            auto* clip = currentClip();
            const int row = framesList_->currentRow();
            if (clip == nullptr || row < 0 || static_cast<std::size_t>(row) >= clip->frames.size())
                return;
            clip->frames.erase(clip->frames.begin() + row);
            rebuildFramesList(std::min(row, static_cast<int>(clip->frames.size()) - 1));
            updatePreview();
        });
        connect(moveFrameUpBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing())
                return;
            auto* clip = currentClip();
            const int row = framesList_->currentRow();
            if (clip == nullptr || row <= 0 || static_cast<std::size_t>(row) >= clip->frames.size())
                return;
            std::swap(clip->frames[static_cast<std::size_t>(row)], clip->frames[static_cast<std::size_t>(row - 1)]);
            rebuildFramesList(row - 1);
            updatePreview();
        });
        connect(moveFrameDownBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing())
                return;
            auto* clip = currentClip();
            const int row = framesList_->currentRow();
            if (clip == nullptr || row < 0 || static_cast<std::size_t>(row + 1) >= clip->frames.size())
                return;
            std::swap(clip->frames[static_cast<std::size_t>(row)], clip->frames[static_cast<std::size_t>(row + 1)]);
            rebuildFramesList(row + 1);
            updatePreview();
        });
        connect(clearFramesBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing())
                return;
            if (auto* clip = currentClip())
            {
                clip->frames.clear();
                rebuildFramesList(-1);
                updatePreview();
            }
        });
        connect(importFolderBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing())
                return;
            const QString dir = QFileDialog::getExistingDirectory(
                this,
                I18n::translate("Select Texture Folder Inside Project Assets"),
                QString::fromStdWString(project_.assetsPath().wstring()));
            if (!dir.isEmpty())
                appendTexturesFromFolder(std::filesystem::path(dir.toStdWString()));
        });

        connect(framesList_, &QListWidget::currentRowChanged, this, [this](const int row) {
            if (rebuildingUi_)
                return;
            syncSelectedFrameDuration();
            if (row >= 0)
                seekToFrameIndex(static_cast<std::size_t>(row));
        });

        connect(addMarkerBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing())
                return;
            auto* clip = currentClip();
            if (clip == nullptr)
                return;
            clip->markers.push_back(Animation::Marker{static_cast<float>(timeSpin_->value()), "Event", ""});
            rebuildMarkersTable();
        });
        connect(removeMarkerBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing())
                return;
            auto* clip = currentClip();
            const int row = markersTable_->currentRow();
            if (clip == nullptr || row < 0 || static_cast<std::size_t>(row) >= clip->markers.size())
                return;
            clip->markers.erase(clip->markers.begin() + row);
            rebuildMarkersTable();
        });
        connect(sortMarkersBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_ || !services_.isEditing())
                return;
            if (auto* clip = currentClip())
            {
                std::stable_sort(clip->markers.begin(), clip->markers.end(),
                    [](const Animation::Marker& a, const Animation::Marker& b) { return a.time < b.time; });
                rebuildMarkersTable();
            }
        });

        connect(playBtn_, &QPushButton::clicked, this, [this]() { startPlayback(); });
        connect(pauseBtn_, &QPushButton::clicked, this, [this]() { pausePlayback(); });
        connect(stopBtn_, &QPushButton::clicked, this, [this]() { stopPlayback(); });
        connect(prevFrameBtn_, &QPushButton::clicked, this, [this]() {
            const int row = framesList_->currentRow();
            if (row > 0)
                framesList_->setCurrentRow(row - 1);
        });
        connect(nextFrameBtn_, &QPushButton::clicked, this, [this]() {
            const int row = framesList_->currentRow();
            if (row >= 0 && row + 1 < framesList_->count())
                framesList_->setCurrentRow(row + 1);
            else if (row < 0 && framesList_->count() > 0)
                framesList_->setCurrentRow(0);
        });
        connect(timeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) {
            if (!rebuildingUi_)
                updatePreview();
        });
        connect(pixelCrispCheck_, &QCheckBox::toggled, this, [this](const bool crisp) {
            if (previewCanvas_ != nullptr)
                previewCanvas_->setPixelCrisp(crisp);
            rebuildFramesList(framesList_->currentRow());
            renderSlicePool();
        });

        connect(sheetSourceCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            refreshCanvasTextureAndRecommendations();
        });
        connect(sliceModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            ++sliceGeneration_;
            updateSliceParameterVisibility();
            updateCanvasGridPreview();
            if (sliceModeCombo_->currentData().toInt() == 3)
                executeSlicing();
            else if (folderCandidates_)
            {
                folderCandidates_ = false;
                syncCandidatesFromCanvas(sheetCanvas_->slices());
                syncSelectedSliceEditBar();
            }
        });
        auto connectGridSpin = [this](QSpinBox* spin) {
            connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
                ++sliceGeneration_;
                updateCanvasGridPreview();
            });
        };
        connectGridSpin(cellWSpin_);
        connectGridSpin(cellHSpin_);
        connectGridSpin(colsSpin_);
        connectGridSpin(rowsSpin_);
        connectGridSpin(marginSpin_);
        connectGridSpin(spacingSpin_);
        connect(importAtlasBtn_, &QPushButton::clicked, this, [this]() { importAtlasDescription(); });
        connect(saveAtlasSlicesBtn_, &QPushButton::clicked, this, [this]() { saveSlicesToAtlasMeta(); });
        connect(snapCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (sheetCanvas_ != nullptr)
                sheetCanvas_->setSnapPixels(snapCombo_->currentData().toInt());
        });
        connect(mergeSlicesBtn_, &QPushButton::clicked, this, [this]() { mergeSelectedSlices(); });
        connect(fitCanvasBtn_, &QPushButton::clicked, this, [this]() {
            if (sheetCanvas_ != nullptr)
                sheetCanvas_->fitToView();
        });
        connect(zoom100Btn_, &QPushButton::clicked, this, [this]() {
            if (sheetCanvas_ != nullptr)
                sheetCanvas_->resetZoom100();
        });
        connect(folderSourceCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (sliceModeCombo_->currentData().toInt() == 3)
                executeSlicing();
        });
        connect(folderBrowseBtn_, &QPushButton::clicked, this, [this]() {
            if (!loaded_)
                return;
            const QString dir = QFileDialog::getExistingDirectory(
                this,
                I18n::translate("Select Texture Folder Inside Project Assets"),
                QString::fromStdWString(project_.assetsPath().wstring()));
            if (dir.isEmpty())
                return;
            std::error_code ec;
            const auto relDir = std::filesystem::relative(std::filesystem::path(dir.toStdWString()), project_.assetsPath(), ec);
            if (ec || (!relDir.empty() && *relDir.begin() == ".."))
            {
                setStatusMessage(I18n::translate("Target directory is outside the project Assets folder."), true);
                return;
            }
            const QString norm = (relDir == ".") ? QString{} : QString::fromStdWString(relDir.generic_wstring());
            selectOrAddFolderAndShow(norm);
        });
        connect(sliceApplyBtn_, &QPushButton::clicked, this, [this]() { executeSlicing(); });
        connect(addAllSlicesBtn_, &QPushButton::clicked, this, [this]() { appendAllSlices(); });
        connect(slicePoolList_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
            if (item == nullptr || !loaded_ || !services_.isEditing() || !sliceSelection_->plainClick())
                return;
            const int idx = item->data(Qt::UserRole).toInt();
            appendSliceCandidate(idx);
        });
    }

    void updateSliceParameterVisibility()
    {
        const int mode = sliceModeCombo_->currentData().toInt();
        const bool isCellSize = (mode == 0);
        const bool isRowsCols = (mode == 1);
        const bool isGrid = isCellSize || isRowsCols;
        const bool isAuto = (mode == 2);
        const bool isFolder = (mode == 3);

        if (sliceSelection_) sliceSelection_->setFolder(isFolder);
        if (sliceHintLabel_) sliceHintLabel_->setVisible(!isFolder);
        if (sliceApplyBtn_) sliceApplyBtn_->setText(I18n::translate(isFolder ? "Slice" : "Reslice"));
        srcLbl_->setVisible(!isFolder);
        sheetSourceCombo_->setVisible(!isFolder);
        if (importAtlasBtn_ != nullptr)
            importAtlasBtn_->setVisible(!isFolder);
        if (saveAtlasSlicesBtn_ != nullptr)
            saveAtlasSlicesBtn_->setVisible(!isFolder);
        folderLbl_->setVisible(isFolder);
        folderSourceCombo_->setVisible(isFolder);
        folderBrowseBtn_->setVisible(isFolder);

        cellWLbl_->setVisible(isCellSize);
        cellWSpin_->setVisible(isCellSize);
        cellHLbl_->setVisible(isCellSize);
        cellHSpin_->setVisible(isCellSize);

        colsLbl_->setVisible(isRowsCols);
        colsSpin_->setVisible(isRowsCols);
        rowsLbl_->setVisible(isRowsCols);
        rowsSpin_->setVisible(isRowsCols);

        marginLbl_->setVisible(isGrid);
        marginSpin_->setVisible(isGrid);
        spacingLbl_->setVisible(isGrid);
        spacingSpin_->setVisible(isGrid);
        skipEmptyCheck_->setVisible(isGrid);

        alphaLbl_->setVisible(isGrid || isAuto);
        alphaSpin_->setVisible(isGrid || isAuto);

        if (minWLbl_ != nullptr)
            minWLbl_->setVisible(isAuto);
        if (minWSpin_ != nullptr)
            minWSpin_->setVisible(isAuto);
        if (minHLbl_ != nullptr)
            minHLbl_->setVisible(isAuto);
        if (minHSpin_ != nullptr)
            minHSpin_->setVisible(isAuto);
        if (mergePadLbl_ != nullptr)
            mergePadLbl_->setVisible(isAuto);
        if (mergePadSpin_ != nullptr)
            mergePadSpin_->setVisible(isAuto);
        if (canvasToolsRow_ != nullptr)
            canvasToolsRow_->setVisible(!isFolder);
        if (sheetCanvas_ != nullptr)
            sheetCanvas_->setVisible(!isFolder);
        if (sliceEditBar_ != nullptr)
            sliceEditBar_->setVisible(!isFolder);
    }

    void populateFolderSourceCombo()
    {
        if (folderSourceCombo_ == nullptr)
            return;
        const QString prevData = folderSourceCombo_->currentData().toString();
        const QSignalBlocker b(folderSourceCombo_);
        folderSourceCombo_->clear();
        folderSourceCombo_->addItem(I18n::translate("All Project Textures"), QStringLiteral("*"));

        std::vector<QString> dirs;
        bool hasRootTextures = false;
        for (const auto* rec : assets_.findByType(Assets::AssetType::Texture))
        {
            if (rec == nullptr || rec->status != Assets::AssetImportStatus::Ready)
                continue;
            const auto parent = rec->relativePath.parent_path();
            if (parent.empty())
            {
                hasRootTextures = true;
            }
            else
            {
                const QString d = QString::fromStdWString(parent.generic_wstring());
                if (std::find(dirs.begin(), dirs.end(), d) == dirs.end())
                    dirs.push_back(d);
            }
        }
        QCollator collator;
        collator.setNumericMode(true);
        std::sort(dirs.begin(), dirs.end(), [&](const QString& a, const QString& bStr) {
            return collator.compare(a, bStr) < 0;
        });
        if (hasRootTextures)
            folderSourceCombo_->addItem(QStringLiteral("(Assets/)"), QString{});
        for (const QString& d : dirs)
            folderSourceCombo_->addItem(d, d);

        if (!prevData.isEmpty())
        {
            if (const int idx = folderSourceCombo_->findData(prevData); idx >= 0)
                folderSourceCombo_->setCurrentIndex(idx);
        }
    }

    void selectOrAddFolderAndShow(const QString& normFolder)
    {
        if (sliceModeCombo_ != nullptr)
        {
            const QSignalBlocker b(sliceModeCombo_);
            const int folderModeIdx = sliceModeCombo_->findData(3);
            if (folderModeIdx >= 0)
                sliceModeCombo_->setCurrentIndex(folderModeIdx);
            updateSliceParameterVisibility();
        }
        if (folderSourceCombo_ != nullptr)
        {
            const QSignalBlocker b(folderSourceCombo_);
            int idx = folderSourceCombo_->findData(normFolder);
            if (idx < 0)
            {
                const QString label = normFolder.isEmpty() ? QStringLiteral("(Assets/)") : normFolder;
                folderSourceCombo_->addItem(label, normFolder);
                idx = folderSourceCombo_->count() - 1;
            }
            folderSourceCombo_->setCurrentIndex(idx);
        }
        executeSlicing();
    }

    [[nodiscard]] Core::Uuid firstReadyTexture() const
    {
        for (const auto* rec : assets_.findByType(Assets::AssetType::Texture))
        {
            if (rec != nullptr && rec->status == Assets::AssetImportStatus::Ready)
                return rec->id;
        }
        return {};
    }

    void populateSheetSourceCombo()
    {
        if (sheetSourceCombo_ == nullptr)
            return;
        const QString prevData = sheetSourceCombo_->currentData().toString();
        const QSignalBlocker b(sheetSourceCombo_);
        sheetSourceCombo_->clear();
        QCollator collator;
        collator.setNumericMode(true);
        std::vector<const Assets::AssetRecord*> textures;
        for (const auto* rec : assets_.findByType(Assets::AssetType::Texture))
        {
            if (canPreviewSheet(rec))
                textures.push_back(rec);
        }
        std::sort(textures.begin(), textures.end(), [&](const auto* a, const auto* bRec) {
            return collator.compare(
                QString::fromStdWString(a->relativePath.wstring()),
                QString::fromStdWString(bRec->relativePath.wstring())) < 0;
        });
        for (const auto* rec : textures)
        {
            sheetSourceCombo_->addItem(
                QString::fromStdWString(rec->relativePath.wstring()),
                QString::fromStdString(rec->id.toString()));
        }
        if (!prevData.isEmpty())
        {
            if (const int idx = sheetSourceCombo_->findData(prevData); idx >= 0)
                sheetSourceCombo_->setCurrentIndex(idx);
        }
        else if (const auto* clip = currentClip(); clip != nullptr && !clip->frames.empty())
        {
            if (const int idx = sheetSourceCombo_->findData(QString::fromStdString(clip->frames.front().texture.toString())); idx >= 0)
                sheetSourceCombo_->setCurrentIndex(idx);
        }
    }

    void loadFromDisk()
    {
        loaded_ = false;
        const auto* rec = assets_.find(assetId_);
        if (rec == nullptr || rec->type != Assets::AssetType::Flipbook)
        {
            setStatusMessage(I18n::translate("Flipbook resource is missing"), true);
            return;
        }
        pathPill_->setText(QString::fromStdWString(rec->relativePath.wstring()));
        const std::filesystem::path absPath = project_.assetsPath() / rec->relativePath;
        std::ifstream input(absPath, std::ios::binary);
        if (!input)
        {
            setStatusMessage(I18n::translate("Cannot read flipbook source"), true);
            return;
        }
        const std::string raw(std::istreambuf_iterator<char>{input}, {});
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
        savedDraft_ = Assets::serializeFlipbook(draft_);
        loaded_ = true;
        if (!services_.isEditing())
            setStatusMessage(I18n::translate("Read-only preview in Play/Pause mode. Stop Play to edit."), false);
        else
            setStatusMessage(I18n::translate("Editing local copy. Click Apply Changes to save and record undo history."), false);
    }

    [[nodiscard]] QImage loadFullTextureCached(const Core::Uuid id)
    {
        if (!id.isValid())
            return {};
        if (const auto it = textureCache_.find(id); it != textureCache_.end())
            return it->second;
        QImage img;
        if (const auto* rec = assets_.find(id); rec != nullptr && rec->type == Assets::AssetType::Texture)
            img = flipbookDecodeFullTexture(project_.assetsPath() / rec->relativePath);
        if (img.isNull())
            return {};

        constexpr std::size_t kMaxCacheEntries = 48;
        constexpr std::size_t kMaxCacheBytes = 96ULL * 1024ULL * 1024ULL;
        const std::size_t imgBytes = static_cast<std::size_t>(img.sizeInBytes());
        while (!textureCacheOrder_.empty()
            && (textureCache_.size() >= kMaxCacheEntries || textureCacheBytes_ + imgBytes > kMaxCacheBytes))
        {
            const Core::Uuid oldest = textureCacheOrder_.front();
            textureCacheOrder_.pop_front();
            if (const auto oldIt = textureCache_.find(oldest); oldIt != textureCache_.end())
            {
                const std::size_t oldBytes = static_cast<std::size_t>(oldIt->second.sizeInBytes());
                textureCacheBytes_ = textureCacheBytes_ >= oldBytes ? (textureCacheBytes_ - oldBytes) : 0ULL;
                textureCache_.erase(oldIt);
            }
        }
        textureCache_[id] = img;
        textureCacheOrder_.push_back(id);
        textureCacheBytes_ += imgBytes;
        return img;
    }

    [[nodiscard]] QIcon makeCroppedIcon(const QImage& fullImg, const glm::vec4& uvRect, const int sizePx) const
    {
        if (fullImg.isNull())
            return Icons::icon(Icons::Id::TextureAsset, sizePx);
        const QRect crop = flipbookUvToPixelRect(fullImg, uvRect);
        const QImage sub = crop.isValid() ? fullImg.copy(crop) : fullImg;
        const bool crisp = (pixelCrispCheck_ == nullptr || pixelCrispCheck_->isChecked());
        const QImage scaled = sub.scaled(
            sizePx, sizePx, Qt::KeepAspectRatio,
            crisp ? Qt::FastTransformation : Qt::SmoothTransformation);
        QPixmap canvas(sizePx, sizePx);
        canvas.fill(Theme::color(Theme::Colors::bgPanel));
        QPainter p(&canvas);
        p.drawImage((sizePx - scaled.width()) / 2, (sizePx - scaled.height()) / 2, scaled);
        return QIcon(canvas);
    }

    void refreshAllUi(const int selectClipIndex = 0)
    {
        rebuildingUi_ = true;
        stateCombo_->clear();
        for (const auto& clip : draft_.clips)
            stateCombo_->addItem(QString::fromStdString(clip.name));
        if (!draft_.clips.empty())
            stateCombo_->setCurrentIndex(std::clamp(selectClipIndex, 0, static_cast<int>(draft_.clips.size()) - 1));
        syncClipHeaderControls();
        rebuildingUi_ = false;
        rebuildFramesList(0);
        rebuildMarkersTable();
        updateEditingAvailability();
    }

    void syncClipHeaderControls()
    {
        const QSignalBlocker bName(clipNameEdit_);
        const QSignalBlocker bLoop(loopCheck_);
        if (const auto* clip = currentClip())
        {
            clipNameEdit_->setText(QString::fromStdString(clip->name));
            loopCheck_->setChecked(clip->loop);
        }
        else
        {
            clipNameEdit_->clear();
            loopCheck_->setChecked(false);
        }
    }

    void syncSelectedFrameDuration()
    {
        const QSignalBlocker b(frameDurSpin_);
        const auto* clip = currentClip();
        const int row = framesList_->currentRow();
        if (clip != nullptr && row >= 0 && static_cast<std::size_t>(row) < clip->frames.size())
        {
            frameDurSpin_->setValue(static_cast<double>(clip->frames[static_cast<std::size_t>(row)].duration));
            frameDurSpin_->setEnabled(loaded_ && services_.isEditing());
        }
        else
        {
            frameDurSpin_->setEnabled(false);
        }
    }

    void rebuildFramesList(const int selectRow = -1)
    {
        rebuildingUi_ = true;
        framesList_->clear();
        if (const auto* clip = currentClip())
        {
            for (std::size_t i = 0; i < clip->frames.size(); ++i)
            {
                const auto& frame = clip->frames[i];
                const QImage img = loadFullTextureCached(frame.texture);
                auto* item = new QListWidgetItem(
                    makeCroppedIcon(img, frame.uvRect, 56),
                    QStringLiteral("#%1  %2s").arg(static_cast<qulonglong>(i)).arg(frame.duration, 0, 'f', 2),
                    framesList_);
                item->setData(Qt::UserRole, static_cast<int>(i));
                item->setToolTip(QStringLiteral("#%1 | UV(%2, %3, %4, %5) | %6s")
                    .arg(static_cast<qulonglong>(i))
                    .arg(frame.uvRect.x, 0, 'f', 3)
                    .arg(frame.uvRect.y, 0, 'f', 3)
                    .arg(frame.uvRect.z, 0, 'f', 3)
                    .arg(frame.uvRect.w, 0, 'f', 3)
                    .arg(frame.duration, 0, 'f', 3));
            }
            if (selectRow >= 0 && selectRow < framesList_->count())
                framesList_->setCurrentRow(selectRow);
            else if (framesList_->count() > 0)
                framesList_->setCurrentRow(0);
        }
        rebuildingUi_ = false;
        syncSelectedFrameDuration();
    }

    void rebuildMarkersTable()
    {
        rebuildingUi_ = true;
        for (int r = 0; r < markersTable_->rowCount(); ++r)
        {
            for (int c = 0; c < markersTable_->columnCount(); ++c)
            {
                if (QWidget* w = markersTable_->cellWidget(r, c))
                    w->setObjectName(QString());
            }
        }
        markersTable_->setRowCount(0);
        const bool editable = loaded_ && services_.isEditing();
        if (auto* clip = currentClip())
        {
            markersTable_->setRowCount(static_cast<int>(clip->markers.size()));
            for (std::size_t row = 0; row < clip->markers.size(); ++row)
            {
                const auto& m = clip->markers[row];
                auto* tSpin = new QDoubleSpinBox(markersTable_);
                tSpin->setObjectName(QStringLiteral("FlipbookMarkerTime_%1").arg(static_cast<qulonglong>(row)));
                tSpin->setProperty("noButtons", true);
                tSpin->setDecimals(3);
                tSpin->setRange(0.0, 3600.0);
                tSpin->setSingleStep(0.05);
                tSpin->setValue(static_cast<double>(m.time));
                tSpin->setEnabled(editable);
                connect(tSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, row](const double v) {
                    if (rebuildingUi_)
                        return;
                    if (auto* c = currentClip(); c != nullptr && row < c->markers.size())
                        c->markers[row].time = static_cast<float>(v);
                });
                markersTable_->setCellWidget(static_cast<int>(row), 0, tSpin);

                auto* nameEdit = new QLineEdit(QString::fromStdString(m.name), markersTable_);
                nameEdit->setObjectName(QStringLiteral("FlipbookMarkerName_%1").arg(static_cast<qulonglong>(row)));
                nameEdit->setEnabled(editable);
                connect(nameEdit, &QLineEdit::textChanged, this, [this, row](const QString& text) {
                    if (rebuildingUi_)
                        return;
                    if (auto* c = currentClip(); c != nullptr && row < c->markers.size())
                        c->markers[row].name = text.toStdString();
                });
                markersTable_->setCellWidget(static_cast<int>(row), 1, nameEdit);

                auto* payloadEdit = new QLineEdit(QString::fromStdString(m.payload), markersTable_);
                payloadEdit->setObjectName(QStringLiteral("FlipbookMarkerPayload_%1").arg(static_cast<qulonglong>(row)));
                payloadEdit->setEnabled(editable);
                connect(payloadEdit, &QLineEdit::textChanged, this, [this, row](const QString& text) {
                    if (rebuildingUi_)
                        return;
                    if (auto* c = currentClip(); c != nullptr && row < c->markers.size())
                        c->markers[row].payload = text.toStdString();
                });
                markersTable_->setCellWidget(static_cast<int>(row), 2, payloadEdit);
            }
        }
        rebuildingUi_ = false;
    }

    void updateEditingAvailability()
    {
        const bool editable = loaded_ && services_.isEditing();
        clipNameEdit_->setEnabled(editable);
        addClipBtn_->setEnabled(editable);
        removeClipBtn_->setEnabled(editable && draft_.clips.size() > 1);
        loopCheck_->setEnabled(editable);
        applyBtn_->setEnabled(editable);
        fpsSpin_->setEnabled(editable);
        applyFpsBtn_->setEnabled(editable);
        addFrameBtn_->setEnabled(editable);
        removeFrameBtn_->setEnabled(editable);
        moveFrameUpBtn_->setEnabled(editable);
        moveFrameDownBtn_->setEnabled(editable);
        clearFramesBtn_->setEnabled(editable);
        importFolderBtn_->setEnabled(editable);
        addMarkerBtn_->setEnabled(editable);
        removeMarkerBtn_->setEnabled(editable);
        sortMarkersBtn_->setEnabled(editable);
        addAllSlicesBtn_->setEnabled(editable && !sliceCandidates_.empty());
        if (!editable) ++sliceGeneration_;
        sheetCanvas_->setEditable(editable);
        sliceApplyBtn_->setEnabled(editable);
        saveAtlasSlicesBtn_->setEnabled(editable);
        importAtlasBtn_->setEnabled(editable);
        sliceEditBar_->setEnabled(editable);
        syncSelectedSliceEditBar();
        syncSelectedFrameDuration();
        for (int r = 0; r < markersTable_->rowCount(); ++r)
        {
            for (int c = 0; c < markersTable_->columnCount(); ++c)
            {
                if (QWidget* w = markersTable_->cellWidget(r, c))
                    w->setEnabled(editable);
            }
        }
        if (loaded_ && !services_.isEditing())
            setStatusMessage(I18n::translate("Read-only preview in Play/Pause mode. Stop Play to edit."), false);
    }

    void seekToFrameIndex(const std::size_t frameIdx)
    {
        const auto* clip = currentClip();
        if (clip == nullptr || frameIdx >= clip->frames.size())
            return;
        double t = 0.0;
        for (std::size_t i = 0; i < frameIdx; ++i)
            t += static_cast<double>(clip->frames[i].duration);
        const QSignalBlocker b(timeSpin_);
        timeSpin_->setValue(t + 0.0005);
        updatePreview();
    }

    void startPlayback()
    {
        if (!loaded_ || currentClip() == nullptr || currentClip()->frames.empty())
            return;
        playClock_.restart();
        playTimer_->start();
    }

    void pausePlayback()
    {
        playTimer_->stop();
    }

    void stopPlayback()
    {
        playTimer_->stop();
        const QSignalBlocker b(timeSpin_);
        timeSpin_->setValue(0.0);
        updatePreview();
    }

    void advancePlayback()
    {
        const auto* clip = currentClip();
        if (clip == nullptr || clip->frames.empty())
        {
            playTimer_->stop();
            return;
        }
        const double dt = static_cast<double>(playClock_.restart()) / 1000.0;
        double totalDur = 0.0;
        for (const auto& f : clip->frames)
            totalDur += static_cast<double>(f.duration);
        if (totalDur <= 0.0)
            return;
        double nextTime = timeSpin_->value() + dt;
        if (clip->loop)
            nextTime = std::fmod(nextTime, totalDur);
        else if (nextTime >= totalDur)
        {
            nextTime = totalDur;
            playTimer_->stop();
        }
        {
            const QSignalBlocker b(timeSpin_);
            timeSpin_->setValue(nextTime);
        }
        updatePreview();
    }

    void updatePreview()
    {
        if (previewCanvas_ == nullptr)
            return;
        const auto* clip = currentClip();
        if (!loaded_ || clip == nullptr || clip->frames.empty())
        {
            frameReadoutLabel_->setText(QStringLiteral("0 / 0"));
            previewCanvas_->setSample({}, {0.0F, 0.0F, 1.0F, 1.0F}, std::nullopt, I18n::translate("No preview texture"));
            return;
        }
        double totalDur = 0.0;
        for (const auto& f : clip->frames)
            totalDur += static_cast<double>(f.duration);
        const int stateIdx = std::max(0, stateCombo_->currentIndex());
        const float clampedTime = static_cast<float>(std::clamp(timeSpin_->value(), 0.0, std::max(0.0, totalDur)));

        auto snapshot = std::make_shared<const Animation::Flipbook>(draft_);
        auto sample = previewFlipbook(std::move(snapshot), static_cast<std::size_t>(stateIdx), static_cast<double>(clampedTime));
        if (sample.has_value())
        {
            const QImage img = loadFullTextureCached(sample->texture);
            previewCanvas_->setSample(img, sample->uvRect, sample, {});
            frameReadoutLabel_->setText(
                QStringLiteral("Frame %1/%2 (%3s)")
                    .arg(static_cast<qulonglong>(sample->frame + 1))
                    .arg(static_cast<qulonglong>(clip->frames.size()))
                    .arg(totalDur, 0, 'f', 2));
            return;
        }

        // Draft temporarily invalid -> safely fall back to selected frame's texture + uvRect
        const int row = std::clamp(framesList_->currentRow(), 0, static_cast<int>(clip->frames.size()) - 1);
        const auto& fallbackFrame = clip->frames[static_cast<std::size_t>(row)];
        const QImage img = loadFullTextureCached(fallbackFrame.texture);
        previewCanvas_->setSample(img, fallbackFrame.uvRect, std::nullopt, {});
        frameReadoutLabel_->setText(
            QStringLiteral("Frame %1/%2 (%3s)")
                .arg(row + 1)
                .arg(static_cast<qulonglong>(clip->frames.size()))
                .arg(totalDur, 0, 'f', 2));
    }

    void executeSlicing()
    {
        const int mode = sliceModeCombo_->currentData().toInt();
        if (!loaded_ || !services_.isEditing()) return;
        ++sliceGeneration_;
        if (mode == 3)
        {
            folderCandidates_ = true;
            sliceCandidates_.clear();
            sliceAppendCounts_.clear();
            const QString folderData = folderSourceCombo_ != nullptr
                ? folderSourceCombo_->currentData().toString()
                : QStringLiteral("*");
            const bool allTextures = (folderData == QStringLiteral("*"));
            const std::filesystem::path targetRel(folderData.toStdWString());
            QCollator collator;
            collator.setNumericMode(true);
            std::vector<const Assets::AssetRecord*> list;
            for (const auto* r : assets_.findByType(Assets::AssetType::Texture))
            {
                if (r == nullptr || r->status != Assets::AssetImportStatus::Ready)
                    continue;
                bool match = allTextures;
                if (!match)
                {
                    if (targetRel.empty())
                    {
                        match = r->relativePath.parent_path().empty();
                    }
                    else
                    {
                        const auto rel = r->relativePath.lexically_relative(targetRel);
                        match = (!rel.empty() && !rel.is_absolute() && *rel.begin() != "..");
                    }
                }
                if (match)
                    list.push_back(r);
            }
            std::sort(list.begin(), list.end(), [&](const auto* a, const auto* bRec) {
                return collator.compare(
                    QString::fromStdWString(a->relativePath.wstring()),
                    QString::fromStdWString(bRec->relativePath.wstring())) < 0;
            });
            for (const auto* r : list)
            {
                const QImage img = loadFullTextureCached(r->id);
                sliceCandidates_.push_back(SliceCandidate{
                    r->id,
                    {0.0F, 0.0F, 1.0F, 1.0F},
                    0,
                    0,
                    static_cast<std::uint32_t>(std::max(0, img.width())),
                    static_cast<std::uint32_t>(std::max(0, img.height())),
                    QString{},
                    QString::fromStdWString(r->relativePath.filename().wstring())});
            }
            sliceAppendCounts_.assign(sliceCandidates_.size(), 0);
            renderSlicePool();
            setStatusMessage(
                QString(I18n::translate("Loaded %1 folder texture(s). Click any item to append."))
                    .arg(static_cast<qulonglong>(sliceCandidates_.size())),
                false);
            return;
        }

        const auto texId = Core::Uuid::parse(sheetSourceCombo_->currentData().toString().toStdString());
        if (!texId.has_value() || !isReadyTexture(*texId))
        {
            setStatusMessage(I18n::translate("Select a valid imported texture asset."), true);
            renderSlicePool();
            return;
        }
        const QImage fullImg = loadFullTextureCached(*texId);
        if (fullImg.isNull() || fullImg.width() <= 0 || fullImg.height() <= 0)
        {
            setStatusMessage(I18n::translate("Failed to decode SpriteSheet texture."), true);
            renderSlicePool();
            return;
        }

        if (manualSlices_ && !confirmReslice(this)) return;
        if (*texId != canvasTextureId_) return;
        // Convert to tight RGBA8888 (top-left origin, width * height * 4 bytes)
        const QImage rgbaImg = (fullImg.format() == QImage::Format_RGBA8888)
            ? fullImg
            : fullImg.convertToFormat(QImage::Format_RGBA8888);
        const std::uint32_t w = static_cast<std::uint32_t>(rgbaImg.width());
        const std::uint32_t h = static_cast<std::uint32_t>(rgbaImg.height());
        std::vector<std::uint8_t> tightBytes(static_cast<std::size_t>(w) * h * 4ULL);
        for (std::uint32_t y = 0; y < h; ++y)
        {
            std::memcpy(
                tightBytes.data() + static_cast<std::size_t>(y) * w * 4ULL,
                rgbaImg.constScanLine(static_cast<int>(y)),
                static_cast<std::size_t>(w) * 4ULL);
        }

        const int cellW = cellWSpin_->value();
        const int cellH = cellHSpin_->value();
        const int cols = colsSpin_->value();
        const int rows = rowsSpin_->value();
        const int margin = marginSpin_->value();
        const int spacing = spacingSpin_->value();
        const bool skipEmpty = skipEmptyCheck_->isChecked();
        const std::uint8_t alphaThr = static_cast<std::uint8_t>(alphaSpin_->value());
        const std::uint32_t minW = static_cast<std::uint32_t>(minWSpin_ != nullptr ? minWSpin_->value() : 1);
        const std::uint32_t minH = static_cast<std::uint32_t>(minHSpin_ != nullptr ? minHSpin_->value() : 1);
        const std::uint32_t mergePad = static_cast<std::uint32_t>(mergePadSpin_ != nullptr ? mergePadSpin_->value() : 0);

        auto runSlice = [mode, w, h, cellW, cellH, cols, rows, margin, spacing, skipEmpty, alphaThr, minW, minH, mergePad](
                            const std::vector<std::uint8_t>& buf) -> Assets::SpriteSliceResult {
            Assets::SpriteSheetImage sheet{w, h, std::span<const std::uint8_t>(buf.data(), buf.size())};
            if (mode == 2)
            {
                Assets::SpriteAutomaticOptions opts;
                opts.alphaThreshold = alphaThr;
                opts.maxSlices = 4096;
                opts.minWidth = minW;
                opts.minHeight = minH;
                opts.mergePadding = mergePad;
                return Assets::sliceSpriteSheetAutomatic(sheet, opts);
            }
            Assets::SpriteGridOptions opts;
            opts.mode = (mode == 1) ? Assets::SpriteGridMode::RowsColumns : Assets::SpriteGridMode::CellSize;
            opts.cellWidth = static_cast<std::uint32_t>(cellW);
            opts.cellHeight = static_cast<std::uint32_t>(cellH);
            opts.columns = static_cast<std::uint32_t>(cols);
            opts.rows = static_cast<std::uint32_t>(rows);
            opts.margin = static_cast<std::uint32_t>(margin);
            opts.spacing = static_cast<std::uint32_t>(spacing);
            opts.skipEmpty = skipEmpty;
            opts.alphaThreshold = alphaThr;
            opts.maxSlices = 4096;
            return Assets::sliceSpriteSheetGrid(sheet, opts);
        };

        const auto applySliceResult = [this, texId = *texId](const Assets::SpriteSliceResult& res) {
            if (!services_.isEditing() || canvasTextureId_ != texId || !isReadyTexture(texId))
                return;
            if (!res)
            {
                setStatusMessage(I18n::translate(res.error.c_str()), true);
                return;
            }
            manualSlices_ = false;
            sliceCandidates_.clear();
            sliceCandidates_.reserve(res.slices.size());
            for (std::size_t i = 0; i < res.slices.size(); ++i)
            {
                const auto& s = res.slices[i];
                const QString name = QString::fromStdString(s.name);
                const QString display = !name.isEmpty() ? name : QStringLiteral("#%1").arg(static_cast<qulonglong>(i));
                sliceCandidates_.push_back(SliceCandidate{
                    texId,
                    s.uvRect,
                    s.x,
                    s.y,
                    s.width,
                    s.height,
                    name,
                    QStringLiteral("%1 (%2x%3)").arg(display).arg(s.width).arg(s.height)});
            }
            sliceAppendCounts_.assign(sliceCandidates_.size(), 0);
            syncSlicesToCanvas();
            renderSlicePool();
            setStatusMessage(
                QString(I18n::translate("Sliced %1 sprite(s). Click any slice to append to current clip."))
                    .arg(static_cast<qulonglong>(sliceCandidates_.size())),
                false);
        };

        // Run large sheets on a background thread while keeping buffer alive & verifying doc freshness on return
        if (static_cast<std::uint64_t>(w) * h > 512ULL * 512ULL)
        {
            const std::uint64_t reqGen = sliceGeneration_;
            const Core::Uuid capDocId = services_.documentId();
            const std::size_t capDocGen = services_.documentGeneration();
            QPointer<FlipbookEditorWidget> guard(this);
            setStatusMessage(I18n::translate("Slicing SpriteSheet..."), false);
            auto sharedBuf = std::make_shared<std::vector<std::uint8_t>>(std::move(tightBytes));
            std::thread([guard, reqGen, capDocId, capDocGen, sharedBuf, runSlice, applySliceResult]() {
                Assets::SpriteSliceResult res = runSlice(*sharedBuf);
                QMetaObject::invokeMethod(qApp, [guard, reqGen, capDocId, capDocGen, res = std::move(res), applySliceResult]() {
                    if (guard.isNull() || guard->sliceGeneration_ != reqGen)
                        return;
                    if (guard->services_.documentId() != capDocId || guard->services_.documentGeneration() != capDocGen)
                        return;
                    applySliceResult(res);
                }, Qt::QueuedConnection);
            }).detach();
        }
        else
        {
            const Assets::SpriteSliceResult res = runSlice(tightBytes);
            applySliceResult(res);
        }
    }

    void refreshCanvasTextureAndRecommendations()
    {
        if (sheetCanvas_ == nullptr || sheetSourceCombo_ == nullptr)
            return;
        ++sliceGeneration_;

        // Clear previous recommendation pills
        if (recommendPillLayout_ != nullptr)
        {
            while (QLayoutItem* item = recommendPillLayout_->takeAt(0))
            {
                if (QWidget* w = item->widget())
                    w->deleteLater();
                delete item;
            }
        }

        const auto texId = Core::Uuid::parse(sheetSourceCombo_->currentData().toString().toStdString());
        const Core::Uuid nextTexId = (texId.has_value() && canPreviewSheet(assets_.find(*texId))) ? *texId : Core::Uuid{};
        const bool texChanged = (nextTexId != canvasTextureId_);
        if (texChanged)
        {
            manualSlices_ = false;
            canvasTextureId_ = nextTexId;
            if (sliceModeCombo_ == nullptr || sliceModeCombo_->currentData().toInt() != 3)
            {
                sliceCandidates_.clear();
                sliceAppendCounts_.clear();
                sheetCanvas_->setSlices({});
                if (mergeSlicesBtn_ != nullptr)
                    mergeSlicesBtn_->setEnabled(false);
                syncSelectedSliceEditBar();
                renderSlicePool();
            }
        }
        if (!nextTexId.isValid())
        {
            sheetCanvas_->setImage({});
            sheetCanvas_->setSlices({});
            if (recommendLbl_ != nullptr)
                recommendLbl_->setVisible(false);
            updateCanvasGridPreview();
            return;
        }

        const QImage fullImg = loadFullTextureCached(nextTexId);
        sheetCanvas_->setImage(fullImg);
        if (fullImg.isNull() || fullImg.width() <= 0 || fullImg.height() <= 0)
        {
            if (recommendLbl_ != nullptr)
                recommendLbl_->setVisible(false);
            updateCanvasGridPreview();
            return;
        }

        // Auto-load saved slices from texture .meta when switching to a texture
        if (texChanged && (sliceModeCombo_ == nullptr || sliceModeCombo_->currentData().toInt() != 3))
        {
            if (const auto* rec = assets_.find(nextTexId); rec != nullptr)
            {
                const Assets::SpriteSheetImage sheet{
                    static_cast<std::uint32_t>(fullImg.width()),
                    static_cast<std::uint32_t>(fullImg.height()),
                    {}};
                const Assets::SpriteSliceResult saved = Assets::loadTextureSpriteSlices(rec->importSettings, sheet);
                if (saved && !saved.slices.empty())
                {
                    sliceCandidates_.clear();
                    sliceCandidates_.reserve(saved.slices.size());
                    for (std::size_t i = 0; i < saved.slices.size(); ++i)
                    {
                        const auto& s = saved.slices[i];
                        const QString name = QString::fromStdString(s.name);
                        const QString display = !name.isEmpty() ? name : QStringLiteral("#%1").arg(static_cast<qulonglong>(i));
                        sliceCandidates_.push_back(SliceCandidate{
                            nextTexId,
                            s.uvRect,
                            s.x,
                            s.y,
                            s.width,
                            s.height,
                            name,
                            QStringLiteral("%1 (%2x%3)").arg(display).arg(s.width).arg(s.height)});
                    }
                    sliceAppendCounts_.assign(sliceCandidates_.size(), 0);
                    syncSlicesToCanvas();
                    renderSlicePool();
                    setStatusMessage(
                        QString(I18n::translate("Loaded %1 saved slice(s) from texture metadata."))
                            .arg(static_cast<qulonglong>(sliceCandidates_.size())),
                        false);
                }
            }
        }

        const auto recs = Assets::recommendSpriteGridSizes(
            static_cast<std::uint32_t>(fullImg.width()),
            static_cast<std::uint32_t>(fullImg.height()));
        const std::size_t maxPills = std::min<std::size_t>(recs.size(), 5);
        if (recommendLbl_ != nullptr)
            recommendLbl_->setVisible(maxPills > 0);
        if (recommendPillLayout_ != nullptr)
        {
            for (std::size_t i = 0; i < maxPills; ++i)
            {
                const auto& r = recs[i];
                auto* pill = new QPushButton(
                    QStringLiteral("%1x%2").arg(r.cellWidth).arg(r.cellHeight),
                    recommendPillHost_);
                pill->setAutoDefault(false);
                pill->setDefault(false);
                pill->setToolTip(QStringLiteral("%1x%2 (%3x%4)")
                    .arg(r.cellWidth).arg(r.cellHeight).arg(r.columns).arg(r.rows));
                connect(pill, &QPushButton::clicked, this, [this, cw = static_cast<int>(r.cellWidth), ch = static_cast<int>(r.cellHeight)]() {
                    ++sliceGeneration_;
                    if (sliceModeCombo_ != nullptr && sliceModeCombo_->currentData().toInt() != 0)
                    {
                        const QSignalBlocker b(sliceModeCombo_);
                        if (const int idx = sliceModeCombo_->findData(0); idx >= 0)
                            sliceModeCombo_->setCurrentIndex(idx);
                        updateSliceParameterVisibility();
                    }
                    {
                        const QSignalBlocker bW(cellWSpin_);
                        const QSignalBlocker bH(cellHSpin_);
                        cellWSpin_->setValue(cw);
                        cellHSpin_->setValue(ch);
                    }
                    updateCanvasGridPreview();
                });
                recommendPillLayout_->addWidget(pill);
            }
        }
        updateCanvasGridPreview();
    }

    void updateCanvasGridPreview()
    {
        if (sheetCanvas_ == nullptr || sliceModeCombo_ == nullptr)
            return;
        const int mode = sliceModeCombo_->currentData().toInt();
        const bool showGrid = (mode == 0 || mode == 1);
        sheetCanvas_->setGridPreview(
            showGrid,
            mode,
            cellWSpin_->value(),
            cellHSpin_->value(),
            colsSpin_->value(),
            rowsSpin_->value(),
            marginSpin_->value(),
            spacingSpin_->value());
    }

    void syncSlicesToCanvas()
    {
        if (sheetCanvas_ == nullptr)
            return;
        std::vector<Assets::SpriteSlice> slices;
        slices.reserve(sliceCandidates_.size());
        for (const auto& cand : sliceCandidates_)
        {
            Assets::SpriteSlice s;
            s.x = cand.pxX;
            s.y = cand.pxY;
            s.width = cand.pxWidth;
            s.height = cand.pxHeight;
            s.uvRect = cand.uvRect;
            s.name = cand.name.toStdString();
            slices.push_back(std::move(s));
        }
        sheetCanvas_->setSlices(slices);
        if (mergeSlicesBtn_ != nullptr)
            mergeSlicesBtn_->setEnabled(false);
        syncSelectedSliceEditBar();
    }

    void syncSelectedSliceEditBar()
    {
        if (sliceEditBar_ == nullptr || sheetCanvas_ == nullptr)
            return;
        const bool sheet = sliceModeCombo_->currentData().toInt() != 3;
        sliceSelection_->sync();
        mergeSlicesBtn_->setEnabled(sheet && loaded_ && services_.isEditing() && sheetCanvas_->canMerge());
        const auto& sel = sheetCanvas_->selectedIndices();
        const auto& slices = sheetCanvas_->slices();
        const QImage& img = sheetCanvas_->image();
        if (sel.size() == 1 && sel.front() >= 0 && static_cast<std::size_t>(sel.front()) < slices.size()
            && !img.isNull() && img.width() > 0 && img.height() > 0)
        {
            sliceEditBar_->bindSlice(sel.front(), &slices[static_cast<std::size_t>(sel.front())], img.width(), img.height());
        }
        else
        {
            sliceEditBar_->bindSlice(-1, nullptr, 0, 0);
        }
    }

    void saveSlicesToAtlasMeta()
    {
        if (!loaded_)
            return;
        if (services_.projectContext() == nullptr
            || services_.projectContext()->sessionId() != capturedSessionId_)
        {
            setStatusMessage(I18n::translate("Project session is no longer active."), true);
            return;
        }
        const auto texId = Core::Uuid::parse(sheetSourceCombo_->currentData().toString().toStdString());
        if (!texId.has_value() || !isReadyTexture(*texId))
        {
            setStatusMessage(I18n::translate("Select a valid imported texture asset."), true);
            return;
        }
        const QImage fullImg = loadFullTextureCached(*texId);
        if (fullImg.isNull() || fullImg.width() <= 0 || fullImg.height() <= 0)
        {
            setStatusMessage(I18n::translate("Failed to decode SpriteSheet texture."), true);
            return;
        }
        const Assets::SpriteSheetImage sheet{
            static_cast<std::uint32_t>(fullImg.width()),
            static_cast<std::uint32_t>(fullImg.height()),
            {}};
        const auto slices = sheetCanvas_ != nullptr ? sheetCanvas_->slices() : std::vector<Assets::SpriteSlice>{};
        std::string error;
        if (scanPauseHandler_)
            scanPauseHandler_(true);
        const bool ok = Assets::saveTextureSpriteSlices(project_.assetsPath(), assets_, *texId, sheet, slices, error);
        if (scanPauseHandler_)
            scanPauseHandler_(false);
        if (!ok)
        {
            setStatusMessage(I18n::translate(error.c_str()), true);
            return;
        }
        ++sliceGeneration_;
        manualSlices_ = false;
        if (slices.empty())
        {
            setStatusMessage(I18n::translate("Removed saved slices from texture metadata."), false);
        }
        else
        {
            setStatusMessage(
                QString(I18n::translate("Saved %1 slice(s) to texture metadata."))
                    .arg(static_cast<qulonglong>(slices.size())),
                false);
        }
    }

    void syncCandidatesFromCanvas(const std::vector<Assets::SpriteSlice>& updated)
    {
        const auto texId = Core::Uuid::parse(sheetSourceCombo_->currentData().toString().toStdString());
        if (!texId.has_value())
            return;
        sliceCandidates_.clear();
        sliceCandidates_.reserve(updated.size());
        for (std::size_t i = 0; i < updated.size(); ++i)
        {
            const auto& s = updated[i];
            const QString name = QString::fromStdString(s.name);
            const QString display = !name.isEmpty() ? name : QStringLiteral("#%1").arg(static_cast<qulonglong>(i));
            sliceCandidates_.push_back(SliceCandidate{
                *texId,
                s.uvRect,
                s.x,
                s.y,
                s.width,
                s.height,
                name,
                QStringLiteral("%1 (%2x%3)").arg(display).arg(s.width).arg(s.height)});
        }
        sliceAppendCounts_.assign(sliceCandidates_.size(), 0);
        renderSlicePool();
    }

    void importAtlasDescription()
    {
        if (!loaded_)
            return;
        const auto texId = Core::Uuid::parse(sheetSourceCombo_->currentData().toString().toStdString());
        if (!texId.has_value() || !isReadyTexture(*texId))
        {
            setStatusMessage(I18n::translate("Select a valid imported texture asset."), true);
            return;
        }
        const QImage fullImg = loadFullTextureCached(*texId);
        if (fullImg.isNull() || fullImg.width() <= 0 || fullImg.height() <= 0)
        {
            setStatusMessage(I18n::translate("Failed to decode SpriteSheet texture."), true);
            return;
        }

        std::filesystem::path startDir = project_.assetsPath();
        if (const auto* rec = assets_.find(*texId); rec != nullptr && !rec->relativePath.parent_path().empty())
            startDir = project_.assetsPath() / rec->relativePath.parent_path();

        const QString filePath = QFileDialog::getOpenFileName(
            this,
            I18n::translate("Import SpriteSheet Atlas"),
            QString::fromStdWString(startDir.wstring()),
            I18n::translate("Atlas Files (*.xml *.json);;All Files (*.*)"));
        if (filePath.isEmpty())
            return;

        std::ifstream input(std::filesystem::path(filePath.toStdWString()), std::ios::binary);
        if (!input)
        {
            setStatusMessage(I18n::translate("Cannot read atlas file."), true);
            return;
        }
        const std::string raw(std::istreambuf_iterator<char>{input}, {});
        const Assets::SpriteSheetImage sheet{
            static_cast<std::uint32_t>(fullImg.width()),
            static_cast<std::uint32_t>(fullImg.height()),
            {}};
        const Assets::SpriteSliceResult res = Assets::parseSpriteSheetAtlas(raw, sheet);
        if (!res)
        {
            setStatusMessage(I18n::translate(res.error.c_str()), true);
            return;
        }

        ++sliceGeneration_;
        manualSlices_ = true;
        sliceCandidates_.clear();
        sliceCandidates_.reserve(res.slices.size());
        for (std::size_t i = 0; i < res.slices.size(); ++i)
        {
            const auto& s = res.slices[i];
            const QString name = QString::fromStdString(s.name);
            const QString display = !name.isEmpty() ? name : QStringLiteral("#%1").arg(static_cast<qulonglong>(i));
            sliceCandidates_.push_back(SliceCandidate{
                *texId,
                s.uvRect,
                s.x,
                s.y,
                s.width,
                s.height,
                name,
                QStringLiteral("%1 (%2x%3)").arg(display).arg(s.width).arg(s.height)});
        }
        sliceAppendCounts_.assign(sliceCandidates_.size(), 0);
        syncSlicesToCanvas();
        renderSlicePool();
        setStatusMessage(
            QString(I18n::translate("Imported %1 slice(s) from atlas."))
                .arg(static_cast<qulonglong>(sliceCandidates_.size())),
            false);
    }

    void mergeSelectedSlices()
    {
        if (!loaded_ || !services_.isEditing() || sliceModeCombo_->currentData().toInt() == 3)
            return;
        const auto count = sheetCanvas_->selectedIndices().size();
        if (sheetCanvas_->mergeSelection())
            setStatusMessage(QString(I18n::translate("Merged %1 slices.")).arg(static_cast<qulonglong>(count)), false);
    }

    void renderSlicePool()
    {
        if (slicePoolList_ == nullptr)
            return;
        const QSignalBlocker block(slicePoolList_);
        slicePoolList_->clear();
        for (std::size_t i = 0; i < sliceCandidates_.size(); ++i)
        {
            const auto& cand = sliceCandidates_[i];
            const QImage img = loadFullTextureCached(cand.textureId);
            const int count = (i < sliceAppendCounts_.size()) ? sliceAppendCounts_[i] : 0;
            const QString baseName = candidateDisplayName(cand, i);
            const QString text = count > 0
                ? QStringLiteral("%1 [x%2]").arg(baseName).arg(count)
                : baseName;
            auto* item = new QListWidgetItem(makeCroppedIcon(img, cand.uvRect, 52), text, slicePoolList_);
            item->setData(Qt::UserRole, static_cast<int>(i));
            item->setToolTip(QStringLiteral("%1 | UV(%2, %3, %4, %5)")
                .arg(cand.label)
                .arg(cand.uvRect.x, 0, 'f', 3)
                .arg(cand.uvRect.y, 0, 'f', 3)
                .arg(cand.uvRect.z, 0, 'f', 3)
                .arg(cand.uvRect.w, 0, 'f', 3));
        }
        sliceSelection_->sync();
        addAllSlicesBtn_->setEnabled(loaded_ && services_.isEditing() && !sliceCandidates_.empty());
    }

    void appendSliceCandidate(const int idx)
    {
        if (!loaded_ || !services_.isEditing() || idx < 0 || static_cast<std::size_t>(idx) >= sliceCandidates_.size())
            return;
        if (!isReadyTexture(sliceCandidates_[static_cast<std::size_t>(idx)].textureId))
        {
            setStatusMessage(I18n::translate("Wait for texture import to finish before appending frames."), true);
            return;
        }
        auto* clip = currentClip();
        if (clip == nullptr)
            return;
        if (clip->frames.size() >= 4096 || totalDraftFrames() >= 16384)
        {
            setStatusMessage(I18n::translate("Animation frame limit exceeded"), true);
            return;
        }
        const auto& cand = sliceCandidates_[static_cast<std::size_t>(idx)];
        const float dur = std::clamp(static_cast<float>(1.0 / std::max(0.1, fpsSpin_->value())), 0.001F, 60.0F);
        clip->frames.push_back(Animation::Frame{cand.textureId, dur, cand.uvRect});
        if (static_cast<std::size_t>(idx) < sliceAppendCounts_.size())
        {
            ++sliceAppendCounts_[static_cast<std::size_t>(idx)];
            if (auto* item = slicePoolList_->item(idx))
            {
                item->setText(QStringLiteral("%1 [x%2]")
                    .arg(candidateDisplayName(cand, static_cast<std::size_t>(idx)))
                    .arg(sliceAppendCounts_[static_cast<std::size_t>(idx)]));
            }
        }
        rebuildFramesList(static_cast<int>(clip->frames.size()) - 1);
        seekToFrameIndex(clip->frames.size() - 1);
    }

    void appendAllSlices()
    {
        if (!loaded_ || !services_.isEditing() || sliceCandidates_.empty())
            return;
        // Check the whole batch before changing the clip or any append counters.
        if (std::any_of(sliceCandidates_.begin(), sliceCandidates_.end(),
                        [this](const auto& item) { return !isReadyTexture(item.textureId); }))
        {
            setStatusMessage(I18n::translate("Wait for texture import to finish before appending frames."), true);
            return;
        }
        auto* clip = currentClip();
        if (clip == nullptr)
            return;
        const float dur = std::clamp(static_cast<float>(1.0 / std::max(0.1, fpsSpin_->value())), 0.001F, 60.0F);
        std::size_t added = 0;
        for (std::size_t i = 0; i < sliceCandidates_.size(); ++i)
        {
            if (clip->frames.size() >= 4096 || totalDraftFrames() >= 16384)
            {
                setStatusMessage(I18n::translate("Animation frame limit exceeded"), true);
                break;
            }
            const auto& cand = sliceCandidates_[i];
            clip->frames.push_back(Animation::Frame{cand.textureId, dur, cand.uvRect});
            if (i < sliceAppendCounts_.size())
                ++sliceAppendCounts_[i];
            ++added;
        }
        if (added > 0)
        {
            renderSlicePool();
            rebuildFramesList(static_cast<int>(clip->frames.size()) - 1);
            updatePreview();
        }
    }

    [[nodiscard]] std::vector<Core::Uuid> extractDroppedTextures(const QMimeData* mime) const
    {
        std::vector<Core::Uuid> out;
        if (mime == nullptr)
            return out;
        auto tryPush = [&](const Core::Uuid id) {
            if (isReadyTexture(id))
                out.push_back(id);
        };
        if (mime->hasFormat(kFlipbookTabAssetUuidsMime))
        {
            const QStringList lines = QString::fromUtf8(mime->data(kFlipbookTabAssetUuidsMime))
                .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            for (const QString& line : lines)
            {
                if (const auto id = Core::Uuid::parse(line.trimmed().toStdString()); id.has_value())
                    tryPush(*id);
            }
        }
        else if (mime->hasFormat(kFlipbookTabAssetUuidMime))
        {
            if (const auto id = Core::Uuid::parse(QString::fromUtf8(mime->data(kFlipbookTabAssetUuidMime)).trimmed().toStdString()); id.has_value())
                tryPush(*id);
        }
        if (mime->hasFormat(kFlipbookTabAssetFoldersMime))
        {
            const QStringList folders = QString::fromUtf8(mime->data(kFlipbookTabAssetFoldersMime))
                .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            QCollator collator;
            collator.setNumericMode(true);
            for (const QString& f : folders)
            {
                const std::filesystem::path relDir(f.trimmed().toStdWString());
                std::vector<const Assets::AssetRecord*> found;
                for (const auto* r : assets_.findByType(Assets::AssetType::Texture))
                {
                    if (r != nullptr && r->status == Assets::AssetImportStatus::Ready)
                    {
                        const auto rel = r->relativePath.lexically_relative(relDir);
                        if (!rel.empty() && !rel.is_absolute() && *rel.begin() != "..")
                            found.push_back(r);
                    }
                }
                std::sort(found.begin(), found.end(), [&](const auto* a, const auto* bRec) {
                    return collator.compare(
                        QString::fromStdWString(a->relativePath.wstring()),
                        QString::fromStdWString(bRec->relativePath.wstring())) < 0;
                });
                for (const auto* r : found)
                    out.push_back(r->id);
            }
        }
        return out;
    }

    void appendDroppedTextures(const QMimeData* mime)
    {
        auto* clip = currentClip();
        if (clip == nullptr)
            return;
        const auto ids = extractDroppedTextures(mime);
        const float dur = std::clamp(static_cast<float>(1.0 / std::max(0.1, fpsSpin_->value())), 0.001F, 60.0F);
        for (const Core::Uuid id : ids)
        {
            if (clip->frames.size() >= 4096 || totalDraftFrames() >= 16384)
            {
                setStatusMessage(I18n::translate("Animation frame limit exceeded"), true);
                break;
            }
            clip->frames.push_back(Animation::Frame{id, dur, {0.0F, 0.0F, 1.0F, 1.0F}});
        }
        rebuildFramesList(static_cast<int>(clip->frames.size()) - 1);
        updatePreview();
    }

    void appendTexturesFromFolder(const std::filesystem::path& absDir)
    {
        auto* clip = currentClip();
        if (clip == nullptr)
            return;
        std::error_code ec;
        const auto relDir = std::filesystem::relative(absDir, project_.assetsPath(), ec);
        if (ec || relDir.empty() || *relDir.begin() == "..")
        {
            setStatusMessage(I18n::translate("Target directory is outside the project Assets folder."), true);
            return;
        }
        QCollator collator;
        collator.setNumericMode(true);
        std::vector<const Assets::AssetRecord*> found;
        for (const auto* r : assets_.findByType(Assets::AssetType::Texture))
        {
            if (r != nullptr && r->status == Assets::AssetImportStatus::Ready)
            {
                const auto rel = r->relativePath.lexically_relative(relDir);
                if (!rel.empty() && !rel.is_absolute() && *rel.begin() != "..")
                    found.push_back(r);
            }
        }
        std::sort(found.begin(), found.end(), [&](const auto* a, const auto* bRec) {
            return collator.compare(
                QString::fromStdWString(a->relativePath.wstring()),
                QString::fromStdWString(bRec->relativePath.wstring())) < 0;
        });
        const float dur = std::clamp(static_cast<float>(1.0 / std::max(0.1, fpsSpin_->value())), 0.001F, 60.0F);
        for (const auto* r : found)
        {
            if (clip->frames.size() >= 4096 || totalDraftFrames() >= 16384)
            {
                setStatusMessage(I18n::translate("Animation frame limit exceeded"), true);
                break;
            }
            clip->frames.push_back(Animation::Frame{r->id, dur, {0.0F, 0.0F, 1.0F, 1.0F}});
        }
        rebuildFramesList(static_cast<int>(clip->frames.size()) - 1);
        updatePreview();
    }

    void applyChanges()
    {
        if (!loaded_ || !services_.isEditing())
            return;
        if (services_.projectContext() == nullptr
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
            savedDraft_ = Assets::serializeFlipbook(draft_);
            expectedSourceHash_ = Assets::AssetCache::hashText(savedDraft_);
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
    std::function<void(bool)> scanPauseHandler_;

    Animation::Flipbook draft_;
    std::string expectedSourceHash_;
    bool loaded_ = false;
    bool applied_ = false;
    bool rebuildingUi_ = false;
    SpriteSliceSelection* sliceSelection_ = nullptr;
    bool manualSlices_ = false;
    bool folderCandidates_ = false;
    std::uint64_t sliceGeneration_ = 0;
    Core::Uuid canvasTextureId_;
    std::vector<SliceCandidate> sliceCandidates_;
    std::vector<int> sliceAppendCounts_;

    std::map<Core::Uuid, QImage> textureCache_;
    std::deque<Core::Uuid> textureCacheOrder_;
    std::size_t textureCacheBytes_ = 0;
    EditorServices::ListenerId modeListener_ = 0;

    QLabel* pathPill_ = nullptr;
    QComboBox* stateCombo_ = nullptr;
    QLineEdit* clipNameEdit_ = nullptr;
    QPushButton* addClipBtn_ = nullptr;
    QPushButton* removeClipBtn_ = nullptr;
    QCheckBox* loopCheck_ = nullptr;
    QPushButton* applyBtn_ = nullptr;
    QLabel* statusLabel_ = nullptr;

    QDoubleSpinBox* fpsSpin_ = nullptr;
    QPushButton* applyFpsBtn_ = nullptr;
    QDoubleSpinBox* frameDurSpin_ = nullptr;
    QPushButton* addFrameBtn_ = nullptr;
    QPushButton* removeFrameBtn_ = nullptr;
    QPushButton* moveFrameUpBtn_ = nullptr;
    QPushButton* moveFrameDownBtn_ = nullptr;
    QPushButton* clearFramesBtn_ = nullptr;
    QPushButton* importFolderBtn_ = nullptr;
    FlipbookFrameListWidget* framesList_ = nullptr;

    QPushButton* addMarkerBtn_ = nullptr;
    QPushButton* removeMarkerBtn_ = nullptr;
    QPushButton* sortMarkersBtn_ = nullptr;
    QTableWidget* markersTable_ = nullptr;

    QPushButton* playBtn_ = nullptr;
    QPushButton* pauseBtn_ = nullptr;
    QPushButton* stopBtn_ = nullptr;
    QPushButton* prevFrameBtn_ = nullptr;
    QPushButton* nextFrameBtn_ = nullptr;
    QDoubleSpinBox* timeSpin_ = nullptr;
    QLabel* frameReadoutLabel_ = nullptr;
    QCheckBox* pixelCrispCheck_ = nullptr;
    FlipbookWorkbenchPreviewCanvas* previewCanvas_ = nullptr;
    QTimer* playTimer_ = nullptr;
    QElapsedTimer playClock_;

    QLabel* srcLbl_ = nullptr;
    FlipbookSheetDropCombo* sheetSourceCombo_ = nullptr;
    QLabel* folderLbl_ = nullptr;
    QComboBox* folderSourceCombo_ = nullptr;
    QPushButton* folderBrowseBtn_ = nullptr;
    QComboBox* sliceModeCombo_ = nullptr;
    QPushButton* sliceApplyBtn_ = nullptr;
    QPushButton* importAtlasBtn_ = nullptr;
    QPushButton* saveAtlasSlicesBtn_ = nullptr;
    QPushButton* addAllSlicesBtn_ = nullptr;
    QLabel* cellWLbl_ = nullptr;
    QSpinBox* cellWSpin_ = nullptr;
    QLabel* cellHLbl_ = nullptr;
    QSpinBox* cellHSpin_ = nullptr;
    QLabel* colsLbl_ = nullptr;
    QSpinBox* colsSpin_ = nullptr;
    QLabel* rowsLbl_ = nullptr;
    QSpinBox* rowsSpin_ = nullptr;
    QLabel* marginLbl_ = nullptr;
    QSpinBox* marginSpin_ = nullptr;
    QLabel* spacingLbl_ = nullptr;
    QSpinBox* spacingSpin_ = nullptr;
    QCheckBox* skipEmptyCheck_ = nullptr;
    QLabel* alphaLbl_ = nullptr;
    QSpinBox* alphaSpin_ = nullptr;
    QLabel* minWLbl_ = nullptr;
    QSpinBox* minWSpin_ = nullptr;
    QLabel* minHLbl_ = nullptr;
    QSpinBox* minHSpin_ = nullptr;
    QLabel* mergePadLbl_ = nullptr;
    QSpinBox* mergePadSpin_ = nullptr;
    QLabel* sliceHintLabel_ = nullptr;
    QWidget* canvasToolsRow_ = nullptr;
    QLabel* recommendLbl_ = nullptr;
    QWidget* recommendPillHost_ = nullptr;
    QHBoxLayout* recommendPillLayout_ = nullptr;
    QComboBox* snapCombo_ = nullptr;
    QPushButton* mergeSlicesBtn_ = nullptr;
    QPushButton* fitCanvasBtn_ = nullptr;
    QPushButton* zoom100Btn_ = nullptr;
    QSplitter* sliceSplit_ = nullptr;
    SpriteSheetCanvasWidget* sheetCanvas_ = nullptr;
    FlipbookFrameListWidget* slicePoolList_ = nullptr;
    SelectedSliceEditBar* sliceEditBar_ = nullptr;
};

} // namespace Arc::Editor
