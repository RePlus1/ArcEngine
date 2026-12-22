#pragma once

#include "EditorLanguage.h"
#include "EditorTheme.h"
#include "SpriteSliceSelection.h"

#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/SpriteSheet.h>

#include <bimg/bimg.h>
#include <bimg/decode.h>
#include <bx/allocator.h>
#include <bx/error.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStyle>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Arc::Editor
{

[[nodiscard]] inline QImage decodeAtlasTextureImage(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return {};
    const std::string bytes(std::istreambuf_iterator<char>{input}, {});
    if (bytes.empty())
        return {};
    bx::DefaultAllocator allocator;
    bx::Error err;
    bimg::ImageContainer* raw = bimg::imageParse(&allocator, bytes.data(), static_cast<std::uint32_t>(bytes.size()), bimg::TextureFormat::Count, &err);
    if (raw == nullptr)
        return QImage(QString::fromStdWString(path.wstring()));
    bimg::ImageContainer* rgba = raw;
    if (raw->m_format != bimg::TextureFormat::RGBA8)
    {
        rgba = bimg::imageConvert(&allocator, bimg::TextureFormat::RGBA8, *raw);
        bimg::imageFree(raw);
        if (rgba == nullptr)
            return QImage(QString::fromStdWString(path.wstring()));
    }
    QImage out(static_cast<int>(rgba->m_width), static_cast<int>(rgba->m_height), QImage::Format_RGBA8888);
    if (!out.isNull())
    {
        const std::size_t rowBytes = static_cast<std::size_t>(rgba->m_width) * 4ULL;
        const auto* src = static_cast<const std::uint8_t*>(rgba->m_data);
        for (std::uint32_t y = 0; y < rgba->m_height; ++y)
            std::memcpy(out.scanLine(static_cast<int>(y)), src + static_cast<std::size_t>(y) * rowBytes, rowBytes);
    }
    bimg::imageFree(rgba);
    return out;
}

// Header-only (NO Q_OBJECT) standalone Sprite Atlas Slicer & Sprite Slice Picker dialog.
class SpriteAtlasEditorDialog final : public QDialog
{
public:
    enum class Mode
    {
        EditAndSave,
        PickForSprite
    };

    SpriteAtlasEditorDialog(
        const std::filesystem::path& assetsRoot,
        Assets::AssetRegistry& registry,
        const Core::Uuid textureId,
        const Mode mode,
        std::function<bool()> sessionCheck = {},
        std::function<void(bool)> scanPause = {},
        const std::optional<glm::vec4> initialUvRect = std::nullopt,
        QWidget* parent = nullptr)
        : QDialog(parent)
        , assetsRoot_(assetsRoot)
        , registry_(registry)
        , textureId_(textureId)
        , mode_(mode)
        , sessionCheck_(std::move(sessionCheck))
        , scanPause_(std::move(scanPause))
        , initialUvRect_(initialUvRect)
    {
        setObjectName(mode_ == Mode::PickForSprite ? "SpriteSlicePickerDialog" : "SpriteAtlasEditorDialog");
        setWindowTitle(mode_ == Mode::PickForSprite
            ? I18n::translate("Pick Sprite Slice")
            : I18n::translate("Edit Sprite Slices"));
        resize(980, 660);
        setMinimumSize(680, 480);

        buildUi();
        loadTextureAndSavedSlices();
        disableButtonAutoDefault(this);
    }

    [[nodiscard]] const std::optional<Assets::SpriteSlice>& pickedSlice() const noexcept { return pickedSlice_; }
    [[nodiscard]] bool adjustSpriteAspect() const noexcept
    {
        return adjustAspectCheck_ != nullptr && adjustAspectCheck_->isChecked();
    }
    [[nodiscard]] bool slicesSaved() const noexcept { return slicesSaved_; }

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

    static QSpinBox* makeCompactSpin(const int minVal, const int maxVal, const int val, QWidget* parent)
    {
        auto* sp = new QSpinBox(parent);
        sp->setRange(minVal, maxVal);
        sp->setValue(val);
        sp->setProperty("noButtons", true);
        sp->setFixedWidth(56);
        return sp;
    }

    [[nodiscard]] static QIcon makeSliceThumb(const QImage& fullImg, const glm::vec4& uvRect, const int sizePx = 52)
    {
        QPixmap canvas(sizePx, sizePx);
        canvas.fill(Theme::color(Theme::Colors::bgPanel));
        if (fullImg.isNull() || fullImg.width() <= 0 || fullImg.height() <= 0)
            return QIcon(canvas);
        const int x0 = std::clamp(static_cast<int>(std::floor(uvRect.x * fullImg.width())), 0, fullImg.width() - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor(uvRect.y * fullImg.height())), 0, fullImg.height() - 1);
        const int x1 = std::clamp(static_cast<int>(std::ceil(uvRect.z * fullImg.width())), x0 + 1, fullImg.width());
        const int y1 = std::clamp(static_cast<int>(std::ceil(uvRect.w * fullImg.height())), y0 + 1, fullImg.height());
        const QImage cropped = fullImg.copy(x0, y0, x1 - x0, y1 - y0);
        const QImage scaled = cropped.scaled(sizePx, sizePx, Qt::KeepAspectRatio, Qt::FastTransformation);
        QPainter p(&canvas);
        p.drawImage((sizePx - scaled.width()) / 2, (sizePx - scaled.height()) / 2, scaled);
        return QIcon(canvas);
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
        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(10, 8, 10, 8);
        root->setSpacing(6);

        // Header: texture path + status
        auto* headerRow = new QHBoxLayout();
        headerRow->setSpacing(8);
        texPathLabel_ = new QLabel(this);
        texPathLabel_->setProperty("muted", true);
        statusLabel_ = new QLabel(this);
        statusLabel_->setProperty("muted", true);
        statusLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        headerRow->addWidget(texPathLabel_);
        headerRow->addWidget(statusLabel_, 1);
        root->addLayout(headerRow);

        // Slicer mode & action bar
        auto* bar1 = new QHBoxLayout();
        bar1->setSpacing(6);
        auto* modeLbl = new QLabel(I18n::translate("Slice Mode"), this);
        modeLbl->setProperty("muted", true);
        modeCombo_ = new QComboBox(this);
        modeCombo_->setObjectName("SpriteAtlasSliceMode");
        Theme::configureComboBox(modeCombo_);
        modeCombo_->addItem(I18n::translate("Grid: Cell Size"), 0);
        modeCombo_->addItem(I18n::translate("Grid: Rows x Cols"), 1);
        modeCombo_->addItem(I18n::translate("Automatic (Alpha)"), 2);

        sliceBtn_ = new QPushButton(I18n::translate("Reslice"), this);
        sliceBtn_->setObjectName("SpriteAtlasSliceBtn");
        importAtlasBtn_ = new QPushButton(I18n::translate("Import Atlas..."), this);
        importAtlasBtn_->setObjectName("SpriteAtlasImportBtn");
        clearSlicesBtn_ = new QPushButton(I18n::translate("Clear"), this);
        clearSlicesBtn_->setObjectName("SpriteAtlasClearBtn");

        bar1->addWidget(modeLbl);
        bar1->addWidget(modeCombo_);
        bar1->addWidget(sliceBtn_);
        bar1->addWidget(importAtlasBtn_);
        bar1->addWidget(clearSlicesBtn_);
        bar1->addStretch(1);
        root->addLayout(bar1);

        // Slicer parameters bar
        auto* bar2 = new QHBoxLayout();
        bar2->setSpacing(6);
        cellWLbl_ = new QLabel(I18n::translate("Cell W"), this);
        cellWLbl_->setProperty("muted", true);
        cellWSpin_ = makeCompactSpin(1, 16384, 32, this);
        cellHLbl_ = new QLabel(I18n::translate("Cell H"), this);
        cellHLbl_->setProperty("muted", true);
        cellHSpin_ = makeCompactSpin(1, 16384, 32, this);

        colsLbl_ = new QLabel(I18n::translate("Cols"), this);
        colsLbl_->setProperty("muted", true);
        colsSpin_ = makeCompactSpin(1, 4096, 4, this);
        rowsLbl_ = new QLabel(I18n::translate("Rows"), this);
        rowsLbl_->setProperty("muted", true);
        rowsSpin_ = makeCompactSpin(1, 4096, 1, this);

        marginLbl_ = new QLabel(I18n::translate("Margin"), this);
        marginLbl_->setProperty("muted", true);
        marginSpin_ = makeCompactSpin(0, 4096, 0, this);
        spacingLbl_ = new QLabel(I18n::translate("Spacing"), this);
        spacingLbl_->setProperty("muted", true);
        spacingSpin_ = makeCompactSpin(0, 4096, 0, this);
        skipEmptyCheck_ = new QCheckBox(I18n::translate("Skip Empty"), this);
        skipEmptyCheck_->setChecked(true);

        alphaLbl_ = new QLabel(I18n::translate("Alpha >"), this);
        alphaLbl_->setProperty("muted", true);
        alphaSpin_ = makeCompactSpin(0, 254, 0, this);
        minWLbl_ = new QLabel(I18n::translate("Min W"), this);
        minWLbl_->setProperty("muted", true);
        minWSpin_ = makeCompactSpin(1, 4096, 1, this);
        minHLbl_ = new QLabel(I18n::translate("Min H"), this);
        minHLbl_->setProperty("muted", true);
        minHSpin_ = makeCompactSpin(1, 4096, 1, this);
        mergePadLbl_ = new QLabel(I18n::translate("Merge Pad"), this);
        mergePadLbl_->setProperty("muted", true);
        mergePadSpin_ = makeCompactSpin(0, 256, 0, this);

        bar2->addWidget(cellWLbl_);
        bar2->addWidget(cellWSpin_);
        bar2->addWidget(cellHLbl_);
        bar2->addWidget(cellHSpin_);
        bar2->addWidget(colsLbl_);
        bar2->addWidget(colsSpin_);
        bar2->addWidget(rowsLbl_);
        bar2->addWidget(rowsSpin_);
        bar2->addWidget(marginLbl_);
        bar2->addWidget(marginSpin_);
        bar2->addWidget(spacingLbl_);
        bar2->addWidget(spacingSpin_);
        bar2->addWidget(skipEmptyCheck_);
        bar2->addWidget(alphaLbl_);
        bar2->addWidget(alphaSpin_);
        bar2->addWidget(minWLbl_);
        bar2->addWidget(minWSpin_);
        bar2->addWidget(minHLbl_);
        bar2->addWidget(minHSpin_);
        bar2->addWidget(mergePadLbl_);
        bar2->addWidget(mergePadSpin_);
        bar2->addStretch(1);
        root->addLayout(bar2);

        // Recommended grid sizes + canvas tools bar
        auto* toolsRow = new QHBoxLayout();
        toolsRow->setSpacing(6);
        recommendLbl_ = new QLabel(I18n::translate("Recommended:"), this);
        recommendLbl_->setProperty("muted", true);
        toolsRow->addWidget(recommendLbl_);
        recommendHost_ = new QWidget(this);
        recommendLayout_ = new QHBoxLayout(recommendHost_);
        recommendLayout_->setContentsMargins(0, 0, 0, 0);
        recommendLayout_->setSpacing(4);
        toolsRow->addWidget(recommendHost_);
        toolsRow->addStretch(1);

        auto* snapLbl = new QLabel(I18n::translate("Snap"), this);
        snapLbl->setProperty("muted", true);
        snapCombo_ = new QComboBox(this);
        snapCombo_->setObjectName("SpriteAtlasSnapCombo");
        Theme::configureComboBox(snapCombo_);
        snapCombo_->addItem(I18n::translate("Snap to Grid"), SpriteSheetCanvasWidget::kSnapToGrid);
        snapCombo_->addItem(I18n::translate("Off"), 0);
        snapCombo_->addItem(QStringLiteral("8px"), 8);
        snapCombo_->addItem(QStringLiteral("16px"), 16);
        snapCombo_->addItem(QStringLiteral("32px"), 32);
        snapCombo_->addItem(QStringLiteral("64px"), 64);

        mergeBtn_ = new QPushButton(I18n::translate("Merge Selected"), this);
        mergeBtn_->setObjectName("SpriteAtlasMergeBtn");
        mergeBtn_->setEnabled(false);
        fitBtn_ = new QPushButton(I18n::translate("Fit"), this);
        zoom100Btn_ = new QPushButton(QStringLiteral("1:1"), this);

        toolsRow->addWidget(snapLbl);
        toolsRow->addWidget(snapCombo_);
        toolsRow->addWidget(mergeBtn_);
        toolsRow->addWidget(fitBtn_);
        toolsRow->addWidget(zoom100Btn_);
        root->addLayout(toolsRow);

        // Main splitter: Canvas (left, 3) + Slice Pool (right, 2)
        auto* splitter = new QSplitter(Qt::Horizontal, this);
        splitter->setChildrenCollapsible(false);

        canvas_ = new SpriteSheetCanvasWidget(splitter);
        canvas_->setSnapPixels(SpriteSheetCanvasWidget::kSnapToGrid);
        canvas_->setHighlightUvRect(initialUvRect_);

        poolList_ = new QListWidget(splitter);
        poolList_->setObjectName("SpriteAtlasSlicePool");
        poolList_->setViewMode(QListView::IconMode);
        poolList_->setResizeMode(QListView::Adjust);
        poolList_->setWrapping(true);
        poolList_->setFlow(QListView::LeftToRight);
        poolList_->setMovement(QListView::Static);
        poolList_->setSpacing(5);
        poolList_->setIconSize(QSize(52, 52));
        poolList_->setGridSize(QSize(74, 78));
        selection_ = new SpriteSliceSelection(canvas_, poolList_);
        poolList_->setToolTip(I18n::translate("Ctrl+click on the canvas or thumbnails to toggle slices."));

        splitter->addWidget(canvas_);
        splitter->addWidget(poolList_);
        splitter->setStretchFactor(0, 3);
        splitter->setStretchFactor(1, 2);
        root->addWidget(splitter, 1);

        // Selected Slice 1px precision & naming bar
        sliceEditBar_ = new SelectedSliceEditBar(this);
        root->addWidget(sliceEditBar_);

        // Footer actions
        auto* footer = new QHBoxLayout();
        footer->setSpacing(8);
        if (mode_ == Mode::PickForSprite)
        {
            adjustAspectCheck_ = new QCheckBox(I18n::translate("Adjust sprite size to slice aspect ratio"), this);
            adjustAspectCheck_->setObjectName("SpriteAtlasAdjustAspect");
            adjustAspectCheck_->setChecked(true);
            footer->addWidget(adjustAspectCheck_);
            footer->addStretch(1);

            saveBtn_ = new QPushButton(I18n::translate("Save Slices to Atlas"), this);
            saveBtn_->setObjectName("SpriteAtlasSaveBtn");
            applyBtn_ = new QPushButton(I18n::translate("Apply to Sprite"), this);
            applyBtn_->setObjectName("SpriteAtlasApplyBtn");
            applyBtn_->setProperty("variant", "primary");
            applyBtn_->setEnabled(false);
            auto* cancelBtn = new QPushButton(I18n::translate("Cancel"), this);

            footer->addWidget(saveBtn_);
            footer->addWidget(applyBtn_);
            footer->addWidget(cancelBtn);

            connect(applyBtn_, &QPushButton::clicked, this, [this]() { applySelectedAndAccept(); });
            connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
        }
        else
        {
            footer->addStretch(1);
            saveBtn_ = new QPushButton(I18n::translate("Save Slices"), this);
            saveBtn_->setObjectName("SpriteAtlasSaveBtn");
            saveBtn_->setProperty("variant", "primary");
            auto* closeBtn = new QPushButton(I18n::translate("Close"), this);

            footer->addWidget(saveBtn_);
            footer->addWidget(closeBtn);

            connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
        }
        root->addLayout(footer);

        wireSignals();
        updateParameterVisibility();
    }

    void wireSignals()
    {
        connect(modeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            updateParameterVisibility();
            updateGridPreview();
        });
        auto wireGridSpin = [this](QSpinBox* sp) {
            connect(sp, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { updateGridPreview(); });
        };
        wireGridSpin(cellWSpin_);
        wireGridSpin(cellHSpin_);
        wireGridSpin(colsSpin_);
        wireGridSpin(rowsSpin_);
        wireGridSpin(marginSpin_);
        wireGridSpin(spacingSpin_);

        connect(snapCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            canvas_->setSnapPixels(snapCombo_->currentData().toInt());
        });
        connect(fitBtn_, &QPushButton::clicked, this, [this]() { canvas_->fitToView(); });
        connect(zoom100Btn_, &QPushButton::clicked, this, [this]() { canvas_->resetZoom100(); });
        connect(sliceBtn_, &QPushButton::clicked, this, [this]() { executeSlicing(); });
        connect(importAtlasBtn_, &QPushButton::clicked, this, [this]() { importAtlasFile(); });
        connect(clearSlicesBtn_, &QPushButton::clicked, this, [this]() {
            manualSlices_ = true;
            canvas_->setSlices({});
            rebuildPool();
            syncSelectionUi({});
            setStatusMessage(I18n::translate("Cleared all slices. Save to remove saved slices from texture metadata."), false);
        });
        connect(mergeBtn_, &QPushButton::clicked, this, [this]() { mergeSelected(); });
        connect(saveBtn_, &QPushButton::clicked, this, [this]() { saveSlicesToMeta(); });

        canvas_->onSlicesChanged = [this](const std::vector<Assets::SpriteSlice>&) {
            manualSlices_ = true;
            rebuildPool();
            syncSelectionUi(canvas_->selectedIndices());
        };
        canvas_->onSelectionChanged = [this](const std::vector<int>& sel) {
            syncSelectionUi(sel);
        };
        canvas_->onSliceDoubleClicked = [this](const int idx) {
            if (mode_ == Mode::PickForSprite && idx >= 0)
            {
                canvas_->setSelectedIndices({idx});
                syncSelectionUi({idx});
                applySelectedAndAccept();
            }
        };

        sliceEditBar_->onSliceEdited = [this](const int idx, const Assets::SpriteSlice& updated) {
            manualSlices_ = true;
            canvas_->updateSliceAt(idx, updated);
            updatePoolItemAt(idx);
        };

        connect(poolList_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
            if (item == nullptr || !selection_->plainClick() || mode_ != Mode::PickForSprite)
                return;
            const int idx = item->data(Qt::UserRole).toInt();
            canvas_->setSelectedIndices({idx});
            syncSelectionUi({idx});
            applySelectedAndAccept();
        });
    }

    void updateParameterVisibility()
    {
        const int mode = modeCombo_->currentData().toInt();
        const bool isCell = (mode == 0);
        const bool isRowsCols = (mode == 1);
        const bool isGrid = isCell || isRowsCols;
        const bool isAuto = (mode == 2);

        cellWLbl_->setVisible(isCell);
        cellWSpin_->setVisible(isCell);
        cellHLbl_->setVisible(isCell);
        cellHSpin_->setVisible(isCell);
        colsLbl_->setVisible(isRowsCols);
        colsSpin_->setVisible(isRowsCols);
        rowsLbl_->setVisible(isRowsCols);
        rowsSpin_->setVisible(isRowsCols);
        marginLbl_->setVisible(isGrid);
        marginSpin_->setVisible(isGrid);
        spacingLbl_->setVisible(isGrid);
        spacingSpin_->setVisible(isGrid);
        skipEmptyCheck_->setVisible(isGrid);
        minWLbl_->setVisible(isAuto);
        minWSpin_->setVisible(isAuto);
        minHLbl_->setVisible(isAuto);
        minHSpin_->setVisible(isAuto);
        mergePadLbl_->setVisible(isAuto);
        mergePadSpin_->setVisible(isAuto);
    }

    void updateGridPreview()
    {
        const int mode = modeCombo_->currentData().toInt();
        const bool showGrid = (mode == 0 || mode == 1);
        canvas_->setGridPreview(
            showGrid, mode,
            cellWSpin_->value(), cellHSpin_->value(),
            colsSpin_->value(), rowsSpin_->value(),
            marginSpin_->value(), spacingSpin_->value());
    }

    void loadTextureAndSavedSlices()
    {
        const auto* rec = registry_.find(textureId_);
        if (rec == nullptr || rec->type != Assets::AssetType::Texture)
        {
            setStatusMessage(I18n::translate("Select a valid imported texture asset."), true);
            saveBtn_->setEnabled(false);
            return;
        }
        texPathLabel_->setText(QString::fromStdWString(rec->relativePath.wstring()));
        textureAbsPath_ = assetsRoot_ / rec->relativePath;
        image_ = decodeAtlasTextureImage(textureAbsPath_);
        if (image_.isNull() || image_.width() <= 0 || image_.height() <= 0)
        {
            setStatusMessage(I18n::translate("Failed to decode SpriteSheet texture."), true);
            saveBtn_->setEnabled(false);
            return;
        }
        canvas_->setImage(image_);

        // Populate recommended grid sizes (up to 5)
        const auto recs = Assets::recommendSpriteGridSizes(
            static_cast<std::uint32_t>(image_.width()),
            static_cast<std::uint32_t>(image_.height()));
        const std::size_t count = std::min<std::size_t>(recs.size(), 5);
        recommendLbl_->setVisible(count > 0);
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& r = recs[i];
            auto* pill = new QPushButton(QStringLiteral("%1x%2").arg(r.cellWidth).arg(r.cellHeight), recommendHost_);
            pill->setAutoDefault(false);
            pill->setDefault(false);
            pill->setToolTip(QStringLiteral("%1x%2 (%3x%4)").arg(r.cellWidth).arg(r.cellHeight).arg(r.columns).arg(r.rows));
            connect(pill, &QPushButton::clicked, this, [this, cw = static_cast<int>(r.cellWidth), ch = static_cast<int>(r.cellHeight)]() {
                if (modeCombo_->currentData().toInt() != 0)
                {
                    const QSignalBlocker bm(modeCombo_);
                    modeCombo_->setCurrentIndex(0);
                    updateParameterVisibility();
                }
                {
                    const QSignalBlocker bw(cellWSpin_), bh(cellHSpin_);
                    cellWSpin_->setValue(cw);
                    cellHSpin_->setValue(ch);
                }
                updateGridPreview();
            });
            recommendLayout_->addWidget(pill);
        }
        if (count > 0)
        {
            const QSignalBlocker bw(cellWSpin_), bh(cellHSpin_);
            cellWSpin_->setValue(static_cast<int>(recs.front().cellWidth));
            cellHSpin_->setValue(static_cast<int>(recs.front().cellHeight));
        }
        updateGridPreview();

        // Load saved slices from texture .meta importSettings
        const Assets::SpriteSheetImage sheet{
            static_cast<std::uint32_t>(image_.width()),
            static_cast<std::uint32_t>(image_.height()),
            {}};
        const Assets::SpriteSliceResult saved = Assets::loadTextureSpriteSlices(rec->importSettings, sheet);
        if (!saved)
        {
            setStatusMessage(I18n::translate(saved.error.c_str()), true);
            return;
        }
        canvas_->setSlices(saved.slices);
        rebuildPool();
        syncSelectionUi({});

        // In PickForSprite mode, auto-select slice matching initialUvRect if present
        if (mode_ == Mode::PickForSprite && initialUvRect_.has_value() && !saved.slices.empty())
        {
            const auto& target = *initialUvRect_;
            for (std::size_t i = 0; i < saved.slices.size(); ++i)
            {
                const auto& u = saved.slices[i].uvRect;
                if (std::abs(u.x - target.x) < 1e-4F && std::abs(u.y - target.y) < 1e-4F
                    && std::abs(u.z - target.z) < 1e-4F && std::abs(u.w - target.w) < 1e-4F)
                {
                    canvas_->setSelectedIndices({static_cast<int>(i)});
                    syncSelectionUi({static_cast<int>(i)});
                    break;
                }
            }
        }
        if (!saved.slices.empty())
        {
            setStatusMessage(
                QString(I18n::translate("Loaded %1 saved slice(s) from texture metadata."))
                    .arg(static_cast<qulonglong>(saved.slices.size())),
                false);
        }
        else
        {
            setStatusMessage(I18n::translate("Drag on the canvas or use Reslice to generate slices."), false);
        }
    }

    void executeSlicing()
    {
        if (manualSlices_ && !confirmReslice(this)) return;
        if (image_.isNull() || image_.width() <= 0 || image_.height() <= 0)
            return;
        const QImage rgbaImg = (image_.format() == QImage::Format_RGBA8888)
            ? image_
            : image_.convertToFormat(QImage::Format_RGBA8888);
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

        const Assets::SpriteSheetImage sheet{w, h, std::span<const std::uint8_t>(tightBytes.data(), tightBytes.size())};
        const int mode = modeCombo_->currentData().toInt();
        Assets::SpriteSliceResult res;
        if (mode == 2)
        {
            Assets::SpriteAutomaticOptions opts;
            opts.alphaThreshold = static_cast<std::uint8_t>(alphaSpin_->value());
            opts.minWidth = static_cast<std::uint32_t>(minWSpin_->value());
            opts.minHeight = static_cast<std::uint32_t>(minHSpin_->value());
            opts.mergePadding = static_cast<std::uint32_t>(mergePadSpin_->value());
            opts.maxSlices = 4096;
            res = Assets::sliceSpriteSheetAutomatic(sheet, opts);
        }
        else
        {
            Assets::SpriteGridOptions opts;
            opts.mode = (mode == 1) ? Assets::SpriteGridMode::RowsColumns : Assets::SpriteGridMode::CellSize;
            opts.cellWidth = static_cast<std::uint32_t>(cellWSpin_->value());
            opts.cellHeight = static_cast<std::uint32_t>(cellHSpin_->value());
            opts.columns = static_cast<std::uint32_t>(colsSpin_->value());
            opts.rows = static_cast<std::uint32_t>(rowsSpin_->value());
            opts.margin = static_cast<std::uint32_t>(marginSpin_->value());
            opts.spacing = static_cast<std::uint32_t>(spacingSpin_->value());
            opts.skipEmpty = skipEmptyCheck_->isChecked();
            opts.alphaThreshold = static_cast<std::uint8_t>(alphaSpin_->value());
            opts.maxSlices = 4096;
            res = Assets::sliceSpriteSheetGrid(sheet, opts);
        }

        if (!res)
        {
            setStatusMessage(I18n::translate(res.error.c_str()), true);
            return;
        }
        manualSlices_ = false;
        canvas_->setSlices(res.slices);
        rebuildPool();
        syncSelectionUi({});
        setStatusMessage(
            QString(I18n::translate("Sliced %1 sprite(s). Edit freely on canvas or save to texture metadata."))
                .arg(static_cast<qulonglong>(res.slices.size())),
            false);
    }

    void importAtlasFile()
    {
        if (image_.isNull() || image_.width() <= 0 || image_.height() <= 0)
            return;
        const std::filesystem::path startDir = textureAbsPath_.empty() ? assetsRoot_ : textureAbsPath_.parent_path();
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
            static_cast<std::uint32_t>(image_.width()),
            static_cast<std::uint32_t>(image_.height()),
            {}};
        const Assets::SpriteSliceResult res = Assets::parseSpriteSheetAtlas(raw, sheet);
        if (!res)
        {
            setStatusMessage(I18n::translate(res.error.c_str()), true);
            return;
        }
        manualSlices_ = true;
        canvas_->setSlices(res.slices);
        rebuildPool();
        syncSelectionUi({});
        setStatusMessage(
            QString(I18n::translate("Imported %1 slice(s) from atlas."))
                .arg(static_cast<qulonglong>(res.slices.size())),
            false);
    }

    void mergeSelected()
    {
        const auto count = canvas_->selectedIndices().size();
        if (canvas_->mergeSelection())
            setStatusMessage(QString(I18n::translate("Merged %1 slices.")).arg(static_cast<qulonglong>(count)), false);
    }

    void saveSlicesToMeta()
    {
        if (sessionCheck_ && !sessionCheck_())
        {
            setStatusMessage(I18n::translate("Project session is no longer active."), true);
            return;
        }
        if (image_.isNull() || image_.width() <= 0 || image_.height() <= 0)
            return;
        const Assets::SpriteSheetImage sheet{
            static_cast<std::uint32_t>(image_.width()),
            static_cast<std::uint32_t>(image_.height()),
            {}};
        const auto& slices = canvas_->slices();
        std::string error;
        if (scanPause_)
            scanPause_(true);
        const bool ok = Assets::saveTextureSpriteSlices(assetsRoot_, registry_, textureId_, sheet, slices, error);
        if (scanPause_)
            scanPause_(false);
        if (!ok)
        {
            setStatusMessage(I18n::translate(error.c_str()), true);
            return;
        }
        manualSlices_ = false;
        slicesSaved_ = true;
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

    void rebuildPool()
    {
        const QSignalBlocker b(poolList_);
        poolList_->clear();
        const auto& slices = canvas_->slices();
        for (std::size_t i = 0; i < slices.size(); ++i)
        {
            const auto& s = slices[i];
            const QString label = !s.name.empty()
                ? QString::fromStdString(s.name)
                : QStringLiteral("#%1").arg(static_cast<qulonglong>(i));
            auto* item = new QListWidgetItem(makeSliceThumb(image_, s.uvRect, 52), label, poolList_);
            item->setData(Qt::UserRole, static_cast<int>(i));
            item->setToolTip(QStringLiteral("%1 (%2, %3) %4x%5")
                .arg(label).arg(s.x).arg(s.y).arg(s.width).arg(s.height));
        }
    }

    void updatePoolItemAt(const int idx)
    {
        const auto& slices = canvas_->slices();
        if (idx < 0 || static_cast<std::size_t>(idx) >= slices.size())
            return;
        if (auto* item = poolList_->item(idx))
        {
            const auto& s = slices[static_cast<std::size_t>(idx)];
            const QString label = !s.name.empty()
                ? QString::fromStdString(s.name)
                : QStringLiteral("#%1").arg(idx);
            item->setText(label);
            item->setIcon(makeSliceThumb(image_, s.uvRect, 52));
            item->setToolTip(QStringLiteral("%1 (%2, %3) %4x%5")
                .arg(label).arg(s.x).arg(s.y).arg(s.width).arg(s.height));
        }
    }

    void syncSelectionUi(const std::vector<int>& selected)
    {
        selection_->sync();
        mergeBtn_->setEnabled(canvas_->canMerge());
        const auto& slices = canvas_->slices();
        const bool single = (selected.size() == 1
            && selected.front() >= 0
            && static_cast<std::size_t>(selected.front()) < slices.size());
        if (single)
        {
            const int idx = selected.front();
            sliceEditBar_->bindSlice(idx, &slices[static_cast<std::size_t>(idx)], image_.width(), image_.height());
        }
        else
            sliceEditBar_->bindSlice(-1, nullptr, image_.width(), image_.height());
        if (applyBtn_) applyBtn_->setEnabled(single);
    }

    void applySelectedAndAccept()
    {
        const auto selected = canvas_->selectedIndices();
        const auto& slices = canvas_->slices();
        if (selected.size() != 1)
            return;
        const int idx = selected.back();
        if (idx < 0 || static_cast<std::size_t>(idx) >= slices.size())
            return;
        pickedSlice_ = slices[static_cast<std::size_t>(idx)];
        accept();
    }

    std::filesystem::path assetsRoot_;
    Assets::AssetRegistry& registry_;
    Core::Uuid textureId_;
    Mode mode_ = Mode::EditAndSave;
    std::function<bool()> sessionCheck_;
    std::function<void(bool)> scanPause_;
    std::optional<glm::vec4> initialUvRect_;

    std::filesystem::path textureAbsPath_;
    QImage image_;
    std::optional<Assets::SpriteSlice> pickedSlice_;
    bool slicesSaved_ = false;

    QLabel* texPathLabel_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QComboBox* modeCombo_ = nullptr;
    QPushButton* sliceBtn_ = nullptr;
    QPushButton* importAtlasBtn_ = nullptr;
    QPushButton* clearSlicesBtn_ = nullptr;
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
    QLabel* recommendLbl_ = nullptr;
    QWidget* recommendHost_ = nullptr;
    QHBoxLayout* recommendLayout_ = nullptr;
    QComboBox* snapCombo_ = nullptr;
    QPushButton* mergeBtn_ = nullptr;
    QPushButton* fitBtn_ = nullptr;
    QPushButton* zoom100Btn_ = nullptr;
    SpriteSheetCanvasWidget* canvas_ = nullptr;
    SpriteSliceSelection* selection_ = nullptr;
    bool manualSlices_ = false;
    QListWidget* poolList_ = nullptr;
    SelectedSliceEditBar* sliceEditBar_ = nullptr;
    QCheckBox* adjustAspectCheck_ = nullptr;
    QPushButton* saveBtn_ = nullptr;
    QPushButton* applyBtn_ = nullptr;
};

} // namespace Arc::Editor
