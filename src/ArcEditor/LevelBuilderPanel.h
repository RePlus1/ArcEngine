#pragma once
#include "BgfxViewport.h"
#include "SmokeScreenshots.h"
#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Core/Path.h>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <array>
#include <fstream>
#include <nlohmann/json.hpp>

class LevelBuilderPanel final : public QWidget
{
    using Json = nlohmann::json;
    using Entity = Arc::Scene::Entity;

    class ElidedFieldLabel final : public QLabel
    {
    public:
        explicit ElidedFieldLabel(const QString& text, QWidget* parent = nullptr, const QString& tooltip = {})
            : QLabel(text, parent)
        {
            setToolTip(tooltip.isEmpty() ? text : tooltip);
            setFixedWidth(64);
            setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
            setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter painter(this);
            painter.setPen(palette().color(QPalette::WindowText));
            const QString elided = fontMetrics().elidedText(text(), Qt::ElideRight, std::max(0, width() - 2));
            painter.drawText(rect(), alignment(), elided);
        }
    };

    static void addCompactRow(QFormLayout* form, const QString& label, QWidget* field, const QString& tooltip = {})
    {
        auto* lbl = new ElidedFieldLabel(label, form->parentWidget(), tooltip);
        form->addRow(lbl, field);
    }

    class CollapsibleSection final : public QGroupBox
    {
    public:
        static constexpr int HeaderHeight = 24;

        explicit CollapsibleSection(const QString& title, QWidget* parent = nullptr, const QString& helpTooltip = {})
            : QGroupBox(title, parent)
        {
            setProperty("collapsible", true);
            setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            setMinimumWidth(0);
            outerLayout_ = new QVBoxLayout(this);
            outerLayout_->setContentsMargins(6, HeaderHeight + 4, 6, 6);
            outerLayout_->setSpacing(4);
            body_ = new QWidget(this);
            body_->setMinimumWidth(0);
            form_ = new QFormLayout(body_);
            form_->setContentsMargins(0, 0, 0, 0);
            form_->setHorizontalSpacing(6);
            form_->setVerticalSpacing(4);
            form_->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            form_->setRowWrapPolicy(QFormLayout::DontWrapRows);
            form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
            outerLayout_->addWidget(body_);

            if (!helpTooltip.isEmpty())
            {
                helpBtn_ = new QToolButton(this);
                helpBtn_->setText(QStringLiteral("?"));
                helpBtn_->setProperty("helpIcon", true);
                helpBtn_->setToolTip(helpTooltip);
                helpBtn_->setFocusPolicy(Qt::NoFocus);
                helpBtn_->setCursor(Qt::WhatsThisCursor);
                positionHelpButton();
            }
        }

        [[nodiscard]] QFormLayout* form() const { return form_; }
        [[nodiscard]] QWidget* body() const { return body_; }

    protected:
        void resizeEvent(QResizeEvent* event) override
        {
            QGroupBox::resizeEvent(event);
            positionHelpButton();
        }

        void mousePressEvent(QMouseEvent* event) override
        {
            if (event->button() == Qt::LeftButton && event->position().y() <= static_cast<qreal>(HeaderHeight))
            {
                if (helpBtn_ != nullptr && helpBtn_->geometry().contains(event->position().toPoint()))
                {
                    event->accept();
                    return;
                }
                collapsed_ = !collapsed_;
                body_->setVisible(!collapsed_);
                if (collapsed_)
                {
                    outerLayout_->setContentsMargins(6, HeaderHeight, 6, 0);
                    setMinimumHeight(HeaderHeight);
                    setMaximumHeight(HeaderHeight);
                }
                else
                {
                    outerLayout_->setContentsMargins(6, HeaderHeight + 4, 6, 6);
                    setMinimumHeight(0);
                    setMaximumHeight(QWIDGETSIZE_MAX);
                }
                updateGeometry();
                update();
                event->accept();
                return;
            }
            QGroupBox::mousePressEvent(event);
        }

        void paintEvent(QPaintEvent*) override
        {
            using namespace Arc::Editor;
            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing, true);

            const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
            painter.setPen(QPen(Theme::color(Theme::Colors::borderSubtle), 1.0));
            painter.setBrush(Theme::color(Theme::Colors::bgPanel));
            painter.drawRoundedRect(bounds, 4.0, 4.0);

            const QRectF headerRect(1.0, 1.0, std::max(0.0, width() - 2.0), static_cast<qreal>(HeaderHeight - 1));
            painter.fillRect(headerRect, Theme::color(Theme::Colors::bgElevated));
            if (!collapsed_)
            {
                painter.setPen(QPen(Theme::color(Theme::Colors::borderSubtle), 1.0));
                painter.drawLine(
                    QPointF(1.0, static_cast<qreal>(HeaderHeight)),
                    QPointF(width() - 1.0, static_cast<qreal>(HeaderHeight)));
            }

            const QRectF chevronRect(7.0, 7.0, 12.0, 12.0);
            Icons::paintIcon(
                painter,
                collapsed_ ? Icons::Id::ChevronRight : Icons::Id::ChevronDown,
                chevronRect,
                Theme::color(Theme::Colors::textSecondary));

            QFont headerFont = font();
            headerFont.setWeight(QFont::DemiBold);
            painter.setFont(headerFont);
            painter.setPen(Theme::color(Theme::Colors::textBright));
            const int rightReserve = helpBtn_ != nullptr ? 28 : 8;
            const QRect textRect(24, 0, std::max(0, width() - 24 - rightReserve), HeaderHeight);
            const QString elidedTitle = QFontMetrics(headerFont).elidedText(title(), Qt::ElideRight, textRect.width());
            painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, elidedTitle);
        }

    private:
        void positionHelpButton()
        {
            if (helpBtn_ == nullptr)
                return;
            helpBtn_->move(std::max(4, width() - helpBtn_->width() - 6), (HeaderHeight - helpBtn_->height()) / 2);
            helpBtn_->raise();
        }

        QVBoxLayout* outerLayout_ = nullptr;
        QWidget* body_ = nullptr;
        QFormLayout* form_ = nullptr;
        QToolButton* helpBtn_ = nullptr;
        bool collapsed_ = false;
    };

public:
    LevelBuilderPanel(const Arc::Project::ProjectContext& project, Arc::Editor::EditorServices& services,
        Arc::Assets::AssetRegistry& assets, BgfxViewport& viewport, QWidget* parent = nullptr)
        : QWidget(parent), project_(project), services_(services), assets_(assets), viewport_(viewport)
    {
        using namespace Arc::Editor;

        setObjectName("LevelBuilderPanel");
        setMinimumWidth(220);
        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(6, 6, 6, 6);
        outer->setSpacing(6);

        // Compact single-line status card + '?' help tooltip
        auto* statusBar = new QFrame(this);
        statusBar->setProperty("inspectorCard", true);
        auto* statusLayout = new QHBoxLayout(statusBar);
        statusLayout->setContentsMargins(8, 4, 6, 4);
        statusLayout->setSpacing(6);
        auto* statusDot = new QLabel(statusBar);
        statusDot->setProperty("statusDot", true);
        status_ = new QLabel(statusBar);
        status_->setObjectName("LevelBuilderStatus");
        status_->setProperty("muted", true);
        status_->setWordWrap(false);
        status_->setTextFormat(Qt::PlainText);
        status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        status_->setText(I18n::translate("Ready"));
        status_->setToolTip(I18n::translate("Ready"));
        auto* topHelpBtn = new QToolButton(statusBar);
        topHelpBtn->setText(QStringLiteral("?"));
        topHelpBtn->setProperty("helpIcon", true);
        topHelpBtn->setFocusPolicy(Qt::NoFocus);
        topHelpBtn->setCursor(Qt::WhatsThisCursor);
        topHelpBtn->setToolTip(I18n::translate("Ctrl-click: toggle selection. Shift-drag: select origins in a rectangle. Hierarchy: Ctrl/Shift range selection. Last selected is primary."));
        statusLayout->addWidget(statusDot);
        statusLayout->addWidget(status_, 1);
        statusLayout->addWidget(topHelpBtn);
        outer->addWidget(statusBar);

        auto* scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setMinimumWidth(0);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        outer->addWidget(scroll, 1);

        auto* content = new QWidget(scroll);
        content->setMinimumWidth(0);
        auto* layout = new QVBoxLayout(content);
        layout->setContentsMargins(0, 0, 6, 0);
        layout->setSpacing(6);
        scroll->setWidget(content);

        // Card 1: Transform & Snap
        auto* transformSection = new CollapsibleSection(I18n::translate("Selection transform"), content);
        auto* form = transformSection->form();
        layout->addWidget(transformSection);

        coordinate_ = new QComboBox(transformSection->body());
        Theme::configureComboBox(coordinate_);
        coordinate_->setMinimumWidth(0);
        coordinate_->setMinimumContentsLength(4);
        coordinate_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        coordinate_->addItems({I18n::translate("World axes"), I18n::translate("Primary local axes")});
        addCompactRow(form, I18n::translate("Space"), coordinate_);

        pivot_ = new QComboBox(transformSection->body());
        Theme::configureComboBox(pivot_);
        pivot_->setMinimumWidth(0);
        pivot_->setMinimumContentsLength(4);
        pivot_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        pivot_->addItems({I18n::translate("Shared center"), I18n::translate("Individual origins")});
        addCompactRow(form, I18n::translate("Pivot"), pivot_);

        auto* axes = new QWidget(transformSection->body());
        axes->setMinimumWidth(0);
        auto* axesLayout = new QHBoxLayout(axes);
        axesLayout->setContentsMargins(0, 0, 0, 0);
        axesLayout->setSpacing(4);
        constexpr const char* axisProps[3] = {"x", "y", "z"};
        const QStringList axisLabels = {QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
        for (int i = 0; i < 3; ++i)
        {
            axes_[i] = new QPushButton(axisLabels[i], axes);
            axes_[i]->setCheckable(true);
            axes_[i]->setChecked(true);
            axes_[i]->setAutoDefault(false);
            axes_[i]->setDefault(false);
            axes_[i]->setMinimumWidth(0);
            axes_[i]->setProperty("axisToggle", axisProps[i]);
            axes_[i]->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            axesLayout->addWidget(axes_[i], 1);
            connect(axes_[i], &QPushButton::toggled, this, [this] { syncOptions(); });
        }
        addCompactRow(form, I18n::translate("Axes"), axes, I18n::translate("Enable or lock transform per axis"));

        grid_ = number(0, 0, 10000);
        angle_ = number(0, 0, 360);
        addCompactRow(form, I18n::translate("Grid snap"), grid_, I18n::translate("Grid snap step (0 = off)"));
        addCompactRow(form, I18n::translate("Angle snap"), angle_, I18n::translate("Rotation angle snap (degrees)"));
        for (auto* spin : {grid_, angle_}) connect(spin, &QDoubleSpinBox::valueChanged, this, [this] { syncOptions(); });
        for (auto* combo : {coordinate_, pivot_}) connect(combo, &QComboBox::currentIndexChanged, this, [this] { syncOptions(); });
        connect(&viewport_, &BgfxViewport::gizmoSpaceChanged, this, [this](const bool local) {
            const int targetIndex = local ? 1 : 0;
            if (coordinate_->currentIndex() == targetIndex)
                return;
            const QSignalBlocker blocker(coordinate_);
            coordinate_->setCurrentIndex(targetIndex);
        });

        vectorRow(*form, I18n::translate("Move delta"), move_, 0);
        vectorRow(*form, I18n::translate("Rotate degrees"), rotate_, 0);
        vectorRow(*form, I18n::translate("Scale factor"), scale_, 1);
        auto* applyTransformBtn = button(*form, I18n::translate("Apply transform"), "LevelApplyTransform", [this] { applyTransform(); });
        applyTransformBtn->setProperty("variant", "primary");

        // Card 2: Duplicate & Arrange
        auto* arraySection = new CollapsibleSection(I18n::translate("Duplicate & arrange"), content);
        auto* arrayForm = arraySection->form();
        layout->addWidget(arraySection);

        copies_ = new QSpinBox(arraySection->body());
        copies_->setRange(1, 128);
        copies_->setValue(1);
        copies_->setMinimumWidth(0);
        copies_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        addCompactRow(arrayForm, I18n::translate("Copies"), copies_);

        vectorRow(*arrayForm, I18n::translate("Copy step"), step_, 0, I18n::translate("Copy step / last move"));
        step_[0]->setValue(1.2);
        button(*arrayForm, I18n::translate("Duplicate / repeat step"), "LevelDuplicate", [this] { duplicate(); });

        axis_ = new QComboBox(arraySection->body());
        Theme::configureComboBox(axis_);
        axis_->setMinimumWidth(0);
        axis_->setMinimumContentsLength(2);
        axis_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        axis_->addItems({"X", "Y", "Z"});
        addCompactRow(arrayForm, I18n::translate("Arrange axis"), axis_);

        auto* arrangeRow = new QWidget(arraySection->body());
        arrangeRow->setMinimumWidth(0);
        auto* arrangeLayout = new QHBoxLayout(arrangeRow);
        arrangeLayout->setContentsMargins(0, 0, 0, 0);
        arrangeLayout->setSpacing(4);
        auto* alignBtn = new QPushButton(I18n::translate("Align to primary"), arrangeRow);
        alignBtn->setObjectName("LevelAlign");
        alignBtn->setAutoDefault(false);
        alignBtn->setDefault(false);
        alignBtn->setMinimumWidth(0);
        alignBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        alignBtn->setToolTip(alignBtn->text());
        alignBtn->setProperty("levelAction", true);
        connect(alignBtn, &QPushButton::clicked, this, [this] { arrange(false); });
        auto* distributeBtn = new QPushButton(I18n::translate("Distribute origins equally"), arrangeRow);
        distributeBtn->setObjectName("LevelDistribute");
        distributeBtn->setAutoDefault(false);
        distributeBtn->setDefault(false);
        distributeBtn->setMinimumWidth(0);
        distributeBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        distributeBtn->setToolTip(distributeBtn->text());
        distributeBtn->setProperty("levelAction", true);
        connect(distributeBtn, &QPushButton::clicked, this, [this] { arrange(true); });
        arrangeLayout->addWidget(alignBtn, 1);
        arrangeLayout->addWidget(distributeBtn, 1);
        arrayForm->addRow(arrangeRow);

        // Card 3: Selection Groups
        auto* groupSection = new CollapsibleSection(I18n::translate("Selection group"), content);
        auto* groupForm = groupSection->form();
        layout->addWidget(groupSection);

        group_ = new QComboBox(groupSection->body());
        Theme::configureComboBox(group_);
        group_->setMinimumWidth(0);
        group_->setMinimumContentsLength(4);
        group_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        addCompactRow(groupForm, I18n::translate("Selection group"), group_);

        auto* groupBtnRow = new QWidget(groupSection->body());
        groupBtnRow->setMinimumWidth(0);
        auto* groupBtnLayout = new QHBoxLayout(groupBtnRow);
        groupBtnLayout->setContentsMargins(0, 0, 0, 0);
        groupBtnLayout->setSpacing(4);
        auto* saveGroupBtn = new QPushButton(I18n::translate("Save selection group..."), groupBtnRow);
        saveGroupBtn->setObjectName("LevelSaveGroup");
        saveGroupBtn->setAutoDefault(false);
        saveGroupBtn->setDefault(false);
        saveGroupBtn->setMinimumWidth(0);
        saveGroupBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        saveGroupBtn->setToolTip(saveGroupBtn->text());
        saveGroupBtn->setProperty("levelAction", true);
        connect(saveGroupBtn, &QPushButton::clicked, this, [this] {
            bool ok = false;
            auto name = QInputDialog::getText(this, I18n::translate("Selection group"), I18n::translate("Name"), QLineEdit::Normal, {}, &ok).trimmed();
            if (!ok || name.isEmpty() || services_.selectedEntities().empty()) return;
            Json ids = Json::array();
            for (auto e : services_.selectedEntities()) ids.push_back(e.id.toString());
            settings_["groups"][documentKey()][name.toStdString()] = ids;
            saveSettings();
            refreshGroups();
        });
        auto* selectGroupBtn = new QPushButton(I18n::translate("Select group"), groupBtnRow);
        selectGroupBtn->setObjectName("LevelSelectGroup");
        selectGroupBtn->setAutoDefault(false);
        selectGroupBtn->setDefault(false);
        selectGroupBtn->setMinimumWidth(0);
        selectGroupBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        selectGroupBtn->setToolTip(selectGroupBtn->text());
        selectGroupBtn->setProperty("levelAction", true);
        connect(selectGroupBtn, &QPushButton::clicked, this, [this] {
            std::vector<Entity> entities;
            const auto key = documentKey(), name = group_->currentText().toStdString();
            if (!settings_["groups"][key].contains(name)) return;
            for (const auto& text : settings_["groups"][key][name])
                if (text.is_string())
                    if (auto id = Arc::Core::Uuid::parse(text.get<std::string>()); id && services_.editScene().isAlive({*id}))
                        entities.push_back({*id});
            static_cast<void>(services_.selectEntities(std::move(entities)));
        });
        groupBtnLayout->addWidget(saveGroupBtn, 1);
        groupBtnLayout->addWidget(selectGroupBtn, 1);
        groupForm->addRow(groupBtnRow);

        // Card 4: Prefab Palette & Fixed-Plane Brush
        auto* brushSection = new CollapsibleSection(
            I18n::translate("Prefab palette / fixed-plane brush"),
            content,
            I18n::translate("Markers preview placement origins. Release paints one undoable stroke. Erase only targets the chosen set and asks for confirmation. Limit: 128 placements / 2048 new entities. Prefabs use snapshots; painting does not create GPU instances."));
        auto* brushForm = brushSection->form();
        layout->addWidget(brushSection);

        palette_ = new QTreeWidget(brushSection->body());
        palette_->setObjectName("LevelPrefabPalette");
        palette_->setHeaderLabels({I18n::translate("Prefab (check to include)"), I18n::translate("Weight")});
        palette_->setIndentation(0);
        palette_->setRootIsDecorated(false);
        palette_->setMinimumHeight(110);
        palette_->setMinimumWidth(0);
        palette_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        palette_->header()->setStretchLastSection(false);
        palette_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        palette_->header()->setSectionResizeMode(1, QHeaderView::Fixed);
        palette_->setColumnWidth(1, 52);
        brushForm->addRow(palette_);

        auto* refreshPaletteBtn = button(*brushForm, I18n::translate("Refresh Prefab resources"), "LevelRefreshPalette", [this] { refreshPalette(); });
        refreshPaletteBtn->setIcon(Icons::icon(Icons::Id::Refresh, 13, Theme::color(Theme::Colors::textSecondary)));

        plane_ = new QComboBox(brushSection->body());
        Theme::configureComboBox(plane_);
        plane_->setMinimumWidth(0);
        plane_->setMinimumContentsLength(2);
        plane_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        plane_->addItems({"XY", "XZ", "YZ"});
        addCompactRow(brushForm, I18n::translate("Plane"), plane_);

        offset_ = number(0, -100000, 100000);
        spacing_ = number(1, .01, 10000);
        addCompactRow(brushForm, I18n::translate("Plane offset"), offset_);
        addCompactRow(brushForm, I18n::translate("Spacing"), spacing_, I18n::translate("Spacing / erase radius"));

        auto makeRangeRow = [](QDoubleSpinBox* lo, QDoubleSpinBox* hi, QWidget* parent) -> QWidget* {
            auto* row = new QWidget(parent);
            row->setMinimumWidth(0);
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            h->setSpacing(4);
            lo->setParent(row);
            hi->setParent(row);
            lo->setDecimals(2);
            hi->setDecimals(2);
            lo->setMinimumWidth(0);
            hi->setMinimumWidth(0);
            lo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            hi->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            lo->setProperty("noButtons", true);
            hi->setProperty("noButtons", true);
            auto* tilde = new QLabel(QStringLiteral("~"), row);
            tilde->setProperty("muted", true);
            tilde->setAlignment(Qt::AlignCenter);
            h->addWidget(lo, 1);
            h->addWidget(tilde);
            h->addWidget(hi, 1);
            return row;
        };

        rotationMin_ = number(0, -360, 360);
        rotationMax_ = number(0, -360, 360);
        addCompactRow(brushForm, I18n::translate("Rotation range"), makeRangeRow(rotationMin_, rotationMax_, brushSection->body()));

        sizeMin_ = number(1, .01, 1000);
        sizeMax_ = number(1, .01, 1000);
        addCompactRow(brushForm, I18n::translate("Scale range"), makeRangeRow(sizeMin_, sizeMax_, brushSection->body()));

        seed_ = new QSpinBox(brushSection->body());
        seed_->setRange(0, 2147483647);
        seed_->setValue(1);
        seed_->setMinimumWidth(0);
        seed_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        addCompactRow(brushForm, I18n::translate("Seed"), seed_);

        mode_ = new QComboBox(brushSection->body());
        mode_->setObjectName("LevelBrushMode");
        Theme::configureComboBox(mode_);
        mode_->setMinimumWidth(0);
        mode_->setMinimumContentsLength(4);
        mode_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        mode_->addItems({
            I18n::translate("Select / transform"),
            I18n::translate("Paint checked Prefabs"),
            I18n::translate("Erase brush-created roots"),
            I18n::translate("Erase selected roots")});
        addCompactRow(brushForm, I18n::translate("Tool"), mode_);
        connect(mode_, &QComboBox::currentIndexChanged, this, [this] { cancel(); saveSettings(); });

        auto* cancelStrokeBtn = button(*brushForm, I18n::translate("Cancel stroke (Esc)"), "LevelCancelStroke", [this] { cancel(); });
        cancelStrokeBtn->setProperty("variant", "ghost");

        layout->addStretch();
        loadSettings();
        refreshPalette();
        refreshGroups();
        syncOptions();

        viewport_.setLevelPointerHandler([this](int phase, QPointF p) {
            try { return pointer(phase, p); }
            catch (const std::exception&) { cancel(); status_->setText(I18n::translate("Brush resource or settings changed; stroke cancelled")); return true; }
        });
        viewport_.setLevelMoveHandler([this](glm::vec3 delta) { for (int i = 0; i < 3; ++i) step_[i]->setValue(delta[i]); });
        modeListener_ = services_.onModeChanged([this](auto) { cancel(); setEnabled(services_.isEditing()); });
        settingsDocumentKey_ = documentKey();
        documentListener_ = services_.onDocumentChanged([this] {
            const auto key = documentKey();
            const bool sameDocument = document_ == services_.documentId() && generation_ == services_.documentGeneration();
            if (sameDocument && key != settingsDocumentKey_ && settingsDocumentKey_.starts_with("unsaved:"))
            {
                for (const auto section : {"groups", "painted"})
                    if (settings_[section].contains(settingsDocumentKey_))
                    {
                        settings_[section][key] = settings_[section][settingsDocumentKey_];
                        settings_[section].erase(settingsDocumentKey_);
                    }
                saveSettings();
            }
            if (!sameDocument)
            {
                cancel();
                document_ = services_.documentId();
                generation_ = services_.documentGeneration();
            }
            settingsDocumentKey_ = key;
            refreshGroups();
        });
        document_ = services_.documentId();
        generation_ = services_.documentGeneration();
    }

    ~LevelBuilderPanel() override
    {
        try { saveSettings(); } catch (...) {}
        cancel();
        viewport_.setLevelPointerHandler({});
        viewport_.setLevelMoveHandler({});
        services_.removeListener(modeListener_);
        services_.removeListener(documentListener_);
    }

    void cancel()
    {
        drawing_ = false;
        path_.clear();
        placements_.clear();
        targets_.clear();
        cache_.clear();
        viewport_.setLevelPreview({});
    }

    bool runSmoke(std::string& error)
    {
        using namespace Arc;
        Scene::Scene workshop("Level workshop");
        auto camera = workshop.createEntity("Camera");
        workshop.addComponent<Scene::CameraComponent>(camera);
        // Keep the camera icon inside the 2D editor's [-1, 1] depth range for the four-entity marquee.
        workshop.getComponent<Scene::TransformComponent>(camera).translation.z = 0;
        auto platform = workshop.createEntity("Platform"), wall = workshop.createEntity("Wall"), child = workshop.createEntity("Decoration");
        workshop.addComponent<Scene::SpriteComponent>(platform);
        workshop.addComponent<Scene::RigidBody2DComponent>(platform);
        workshop.addComponent<Scene::BoxCollider2DComponent>(platform);
        workshop.addComponent<Scene::SpriteComponent>(wall).tint = {.3, .8, .4, 1};
        workshop.getComponent<Scene::TransformComponent>(wall).translation.x = 3;
        workshop.addComponent<Scene::SpriteComponent>(child);
        if (!workshop.setParent(child, platform)) return false;
        auto prefab = Scene::Prefab::capture(workshop, platform, error);
        if (!prefab) return false;
        const auto file = project_.assetsPath() / "LevelBrush.arcprefab";
        if (!Scene::PrefabSerializer::save(*prefab, file, error)) return false;
        const auto id = assets_.registerAsset(Assets::AssetType::Prefab, "LevelBrush.arcprefab");
        if (!id) return false;
        Assets::AssetMetadata metadata;
        metadata.id = *id;
        metadata.type = Assets::AssetType::Prefab;
        metadata.importer = Assets::AssetScanner::defaultImporterName(metadata.type);
        metadata.importerVersion = 1;
        if (!assets_.updateMetadata(metadata)) return false;
        if (!services_.replaceEditScene(std::move(workshop)) || !services_.selectEntities({platform, child, wall})) return false;
        viewport_.setSpatialEditing(false);
        const QPointF corner(viewport_.width() * .1, viewport_.height() * .12), opposite(viewport_.width() * .85, viewport_.height() * .88);
        const auto checkMarquee = [&](int projection, bool cleared) {
            const auto directory = qEnvironmentVariable("ARC_SCREENSHOT_DIR");
            if (directory.isEmpty()) return true;
            const auto name = QString(cleared ? "view-%1-marquee-cleared-%2" : "view-%1-marquee-%2")
                                  .arg(viewport_.viewportId()).arg(projection);
            const Arc::Editor::SmokeScreenshots captures;
            QImage image;
            QElapsedTimer deadline;
            deadline.start();
            while (deadline.elapsed() < 3000)
            {
                QApplication::processEvents();
                image = captures.image(name);
                if (!image.isNull()) break;
                QThread::msleep(10);
            }
            if (image.isNull()) { error = "missing GPU marquee capture"; return false; }
            int visibleEdges = 0;
            const std::array<QPointF, 4> samples{{{.475, .12}, {.475, .88}, {.1, .5}, {.85, .5}}};
            for (auto sample : samples)
            {
                bool cyan = false;
                const auto x = qRound(sample.x() * image.width()), y = qRound(sample.y() * image.height());
                for (int dy = -5; dy <= 5; ++dy)
                    for (int dx = -5; dx <= 5; ++dx)
                        if (image.rect().contains(x + dx, y + dy))
                        {
                            const auto color = image.pixelColor(x + dx, y + dy);
                            cyan |= color.blue() > 160 && color.green() > 90 && color.red() < 150 && color.blue() > color.red() + 60;
                        }
                visibleEdges += cyan;
            }
            if (cleared ? visibleEdges != 0 : visibleEdges != 4) { error = "GPU marquee edge pixels differ from expected visibility"; return false; }
            return true;
        };
        QMouseEvent boxStart(QEvent::MouseButtonPress, corner, Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(&viewport_, &boxStart);
        QMouseEvent boxMove(QEvent::MouseMove, opposite, Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(&viewport_, &boxMove);
        if (!checkMarquee(0, false)) return false;
        QMouseEvent boxEnd(QEvent::MouseButtonRelease, opposite, Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
        QApplication::sendEvent(&viewport_, &boxEnd);
        if (services_.selectedEntities().size() != 4) { error = "marquee selection"; return false; }
        if (!checkMarquee(0, true)) return false;
        // Restore the workshop camera before the spatial probe and scene export.
        services_.editScene().getComponent<Scene::TransformComponent>(camera).translation.z = 10;
        viewport_.setSpatialEditing(true);
        QApplication::processEvents();
        viewport_.setFocus(Qt::OtherFocusReason);
        QApplication::processEvents();
        QMouseEvent reverseStart(QEvent::MouseButtonPress, opposite, Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(&viewport_, &reverseStart);
        QMouseEvent reverseMove(QEvent::MouseMove, corner, Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(&viewport_, &reverseMove);
        if (!checkMarquee(1, false)) return false;
        const auto selectedBeforeCancel = services_.selectedEntities();
        QKeyEvent cancelBox(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&viewport_, &cancelBox);
        if (services_.selectedEntities() != selectedBeforeCancel || !checkMarquee(1, true)) return false;
        viewport_.setSpatialEditing(false);
        if (!services_.selectEntities({platform, child, wall})) return false;
        QApplication::processEvents();
        copies_->setValue(2);
        findChild<QPushButton*>("LevelDuplicate")->click();
        if (services_.editScene().entityCount() != 10 || !services_.undo() || services_.editScene().entityCount() != 4 || !services_.redo()) return false;
        if (!services_.selectEntities({platform, child, wall})) return false;
        move_[0]->setValue(2.4);
        grid_->setValue(1);
        findChild<QPushButton*>("LevelApplyTransform")->click();
        if (std::abs(services_.editScene().getComponent<Scene::TransformComponent>(platform).translation.x - 2) > 1e-4F) return false;
        refreshPalette();
        for (int i = 0; i < palette_->topLevelItemCount(); ++i)
            palette_->topLevelItem(i)->setCheckState(0, palette_->topLevelItem(i)->data(0, Qt::UserRole).toString() == QString::fromStdString(id->toString()) ? Qt::Checked : Qt::Unchecked);
        mode_->setCurrentIndex(1);
        plane_->setCurrentIndex(0);
        spacing_->setValue(1);
        grid_->setValue(0);
        viewport_.setSpatialEditing(false);
        viewport_.setFocus();
        QApplication::processEvents();
        const QPointF start(viewport_.width() * .3, viewport_.height() * .5), end(viewport_.width() * .7, viewport_.height() * .5);
        const auto send = [&](QEvent::Type type, QPointF p) {
            QMouseEvent event(type, p, Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&viewport_, &event);
        };
        const auto count = services_.editScene().entityCount();
        const auto from = viewport_.levelPlanePoint(start, 0, 0), to = viewport_.levelPlanePoint(end, 0, 0);
        if (!from || !to) return false;
        const auto minimumSlots = static_cast<std::size_t>(std::floor(glm::distance(*from, *to) / spacing_->value())) + 1;
        send(QEvent::MouseButtonPress, start);
        for (int i = 1; i <= 50; ++i)
            send(QEvent::MouseMove, {start.x() + (end.x() - start.x()) * i / 50., start.y() + (i % 2 ? .3 : -.3)});
        if (placements_.size() < minimumSlots || placements_.size() > minimumSlots + 1) { error = "straight brush jitter skipped placements"; return false; }
        QKeyEvent cancelJitter(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&viewport_, &cancelJitter);
        if (services_.editScene().entityCount() != count) { error = "jitter preview mutated scene"; return false; }
        send(QEvent::MouseButtonPress, start);
        send(QEvent::MouseMove, end);
        if (services_.editScene().entityCount() != count || placements_.empty()) { error = "paint preview: " + status_->text().toStdString(); return false; }
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&viewport_, &escape);
        if (drawing_ || services_.editScene().entityCount() != count) { error = "cancel stroke"; return false; }
        send(QEvent::MouseButtonPress, start);
        send(QEvent::MouseMove, end);
        send(QEvent::MouseButtonRelease, end);
        if (services_.editScene().entityCount() <= count) { error = "paint commit: " + status_->text().toStdString(); return false; }
        const auto paintedCount = services_.editScene().entityCount();
        if (!services_.undo() || services_.editScene().entityCount() != count || !services_.redo() || services_.editScene().entityCount() != paintedCount) return false;
        mode_->setCurrentIndex(2);
        QTimer::singleShot(0, this, [] {
            if (auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                dialog->button(QMessageBox::Yes)->click();
        });
        send(QEvent::MouseButtonPress, start);
        send(QEvent::MouseMove, end);
        send(QEvent::MouseButtonRelease, end);
        if (services_.editScene().entityCount() != count || !services_.undo() || services_.editScene().entityCount() != paintedCount) { error = "erase commit: " + status_->text().toStdString(); return false; }
        mode_->setCurrentIndex(0);
        const auto sceneFile = project_.assetsPath() / "Scenes/Workshop.arcscene";
        settings_["groups"][documentKey()]["Workshop"] = Json::array({platform.id.toString(), wall.id.toString()});
        saveSettings();
        if (!services_.saveSceneAs(sceneFile, &error) || !services_.openScene(sceneFile, &error)) return false;
        LevelBuilderPanel reopened(project_, services_, assets_, viewport_);
        if (reopened.group_->findText("Workshop") < 0 || reopened.paintedRoots().empty()) { error = "palette/group persistence"; return false; }
        bool checked = false;
        for (int i = 0; i < reopened.palette_->topLevelItemCount(); ++i)
            checked |= reopened.palette_->topLevelItem(i)->checkState(0) == Qt::Checked;
        if (!checked) { error = "palette persistence"; return false; }
        if (!services_.selectEntity(wall)) return false;
        services_.editScene().getComponent<Arc::Scene::TransformComponent>(wall).scale = glm::vec3(100);
        for (int i = 0; i < 3; ++i) { reopened.move_[i]->setValue(0); reopened.rotate_[i]->setValue(i == 0 ? 45 : 0); reopened.scale_[i]->setValue(1); }
        reopened.angle_->setValue(0);
        reopened.grid_->setValue(0);
        for (int i = 0; i < 16; ++i)
        {
            const auto before = services_.editScene().getComponent<Arc::Scene::TransformComponent>(wall).rotation;
            reopened.findChild<QPushButton*>("LevelApplyTransform")->click();
            const auto after = services_.editScene().getComponent<Arc::Scene::TransformComponent>(wall).rotation;
            if (std::abs(glm::dot(before, after)) >= .99F) { error = "repeated X45 button: " + reopened.status_->text().toStdString(); return false; }
        }
        for (int i = 0; i < 16; ++i)
            if (!services_.undo()) { error = "repeated rotation undo"; return false; }
        return true;
    }

private:
    static QDoubleSpinBox* number(double value, double low, double high, int decimals = 3)
    {
        auto* spin = new QDoubleSpinBox;
        spin->setRange(low, high);
        spin->setDecimals(decimals);
        spin->setValue(value);
        spin->setMinimumWidth(0);
        spin->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        return spin;
    }

    void vectorRow(QFormLayout& form, const QString& label, std::array<QDoubleSpinBox*, 3>& fields, double value, const QString& tooltip = {})
    {
        auto* block = new QWidget;
        block->setMinimumWidth(0);
        auto* blockLayout = new QVBoxLayout(block);
        blockLayout->setContentsMargins(0, 0, 0, 0);
        blockLayout->setSpacing(3);

        auto* titleLbl = new QLabel(label, block);
        titleLbl->setProperty("muted", true);
        if (!tooltip.isEmpty())
            titleLbl->setToolTip(tooltip);
        blockLayout->addWidget(titleLbl);

        auto* rowWidget = new QWidget(block);
        rowWidget->setMinimumWidth(0);
        auto* rowLayout = new QHBoxLayout(rowWidget);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(4);
        constexpr char axisChars[3] = {'X', 'Y', 'Z'};
        constexpr const char* axisProps[3] = {"x", "y", "z"};
        for (int i = 0; i < 3; ++i)
        {
            auto* cell = new QFrame(rowWidget);
            cell->setProperty("axisCapsule", true);
            cell->setFixedHeight(24);
            cell->setMinimumWidth(0);
            cell->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            auto* cellLayout = new QHBoxLayout(cell);
            cellLayout->setContentsMargins(0, 0, 0, 0);
            cellLayout->setSpacing(0);
            auto* tag = new QLabel(QString(QLatin1Char(axisChars[i])), cell);
            tag->setProperty("axisTag", axisProps[i]);
            tag->setAlignment(Qt::AlignCenter);
            tag->setFixedWidth(18);
            auto*& spin = fields[i];
            spin = number(value, -100000, 100000, 3);
            spin->setParent(cell);
            spin->setProperty("noButtons", true);
            spin->setMinimumWidth(18);
            spin->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            cellLayout->addWidget(tag);
            cellLayout->addWidget(spin, 1);
            rowLayout->addWidget(cell, 1);
        }
        blockLayout->addWidget(rowWidget);
        form.addRow(block);
    }

    QPushButton* button(QFormLayout& form, const QString& label, const char* name, std::function<void()> callback)
    {
        auto* b = new QPushButton(label);
        b->setObjectName(name);
        b->setAutoDefault(false);
        b->setDefault(false);
        b->setMinimumWidth(0);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setToolTip(label);
        b->setProperty("levelAction", true);
        connect(b, &QPushButton::clicked, this, [cb = std::move(callback)] { cb(); });
        form.addRow(b);
        return b;
    }

    static glm::vec3 vector(const std::array<QDoubleSpinBox*, 3>& fields) { return {fields[0]->value(), fields[1]->value(), fields[2]->value()}; }
    Arc::Editor::LevelTransform options() const
    {
        Arc::Editor::LevelTransform op;
        op.local = coordinate_->currentIndex() == 1;
        op.individual = pivot_->currentIndex() == 1;
        op.grid = grid_->value();
        op.angle = angle_->value();
        for (int i = 0; i < 3; ++i) op.axes[i] = axes_[i]->isChecked();
        return op;
    }
    void syncOptions() { viewport_.setLevelTransformOptions(options()); }
    void report(bool ok, const std::string& error)
    {
        const QString msg = ok ? Arc::Editor::I18n::translate("Applied as one operation; Undo is available.") : QString::fromStdString(error);
        status_->setText(msg);
        status_->setToolTip(msg);
    }
    void applyTransform()
    {
        auto op = options();
        op.translation = vector(move_);
        op.eulerDegrees = vector(rotate_);
        op.scale = vector(scale_);
        const auto selected = services_.selectedEntities();
        std::string error;
        const auto before = selected.empty() ? glm::vec3(0) : glm::vec3(services_.editScene().worldTransform(selected.back())[3]);
        const bool ok = Arc::Editor::executeLevelEdit(services_, "Transform Selection", [&](auto& s, auto&, auto& e) { return Arc::Editor::transformSelection(s, selected, op, e); }, error);
        if (ok && glm::length(op.translation) > 0)
        {
            const auto delta = glm::vec3(services_.editScene().worldTransform(selected.back())[3]) - before;
            for (int i = 0; i < 3; ++i) step_[i]->setValue(delta[i]);
        }
        report(ok, error);
    }
    void duplicate()
    {
        const auto selected = services_.selectedEntities();
        std::string error;
        report(Arc::Editor::executeLevelEdit(services_, "Duplicate Selection", [&](auto& s, auto& selection, auto& e) { selection.clear(); return Arc::Editor::duplicateSelection(s, selected, copies_->value(), vector(step_), selection, e); }, error), error);
    }
    void arrange(bool distribute)
    {
        const auto selected = services_.selectedEntities();
        std::string error;
        report(Arc::Editor::executeLevelEdit(services_, distribute ? "Distribute Selection" : "Align Selection", [&](auto& s, auto&, auto& e) { return Arc::Editor::arrangeSelection(s, selected, axis_->currentIndex(), distribute, e); }, error), error);
    }
    static std::string pathText(const std::filesystem::path& path) { const auto u8 = path.generic_u8string(); return {u8.begin(), u8.end()}; }
    std::string documentKey() const { return services_.scenePath() ? pathText(services_.scenePath()->lexically_relative(project_.root())) : "unsaved:" + services_.documentId().toString() + ":" + std::to_string(services_.documentGeneration()); }
    std::filesystem::path settingsPath() const { return project_.settingsPath() / "LevelBuilder.json"; }
    void loadSettings()
    {
        try
        {
            if (std::filesystem::file_size(settingsPath()) > 65536) return;
            std::ifstream file(settingsPath());
            Json value;
            file >> value;
            if (value.value("version", 0) == 1 && value.value("project", std::string{}) == project_.definition().projectId.toString()) settings_ = std::move(value);
            auto& brush = settings_["brush"];
            if (brush.is_object())
            {
                plane_->setCurrentIndex(std::clamp(brush.value("plane", 0), 0, 2));
                offset_->setValue(brush.value("offset", 0.0));
                spacing_->setValue(brush.value("spacing", 1.0));
                seed_->setValue(brush.value("seed", 1));
                rotationMin_->setValue(brush.value("rotationMin", 0.0));
                rotationMax_->setValue(brush.value("rotationMax", 0.0));
                sizeMin_->setValue(brush.value("scaleMin", 1.0));
                sizeMax_->setValue(brush.value("scaleMax", 1.0));
            }
        }
        catch (...) {}
        if (!settings_.is_object()) settings_ = Json::object();
        for (const auto key : {"groups", "painted"})
            if (!settings_[key].is_object()) settings_[key] = Json::object();
        if (!settings_["palette"].is_array()) settings_["palette"] = Json::array();
    }
    void saveSettings()
    {
        settings_["version"] = 1;
        settings_["project"] = project_.definition().projectId.toString();
        settings_["brush"] = {{"plane", plane_->currentIndex()}, {"offset", offset_->value()}, {"spacing", spacing_->value()}, {"seed", seed_->value()},
            {"rotationMin", rotationMin_->value()}, {"rotationMax", rotationMax_->value()}, {"scaleMin", sizeMin_->value()}, {"scaleMax", sizeMax_->value()}};
        settings_["palette"] = Json::array();
        for (int i = 0; i < palette_->topLevelItemCount(); ++i)
        {
            auto* item = palette_->topLevelItem(i);
            if (item->checkState(0) == Qt::Checked)
                settings_["palette"].push_back({{"uuid", item->data(0, Qt::UserRole).toString().toStdString()}, {"weight", item->text(1).toStdString()}});
        }
        std::string error;
        const auto text = settings_.dump(2);
        if (text.size() > 65536 || !Arc::Core::writeTextFileAtomic(settingsPath(), text, &error))
            status_->setText("Unable to save Level Builder settings: " + QString::fromStdString(error));
    }
    void refreshGroups()
    {
        group_->clear();
        const auto key = documentKey();
        auto& groups = settings_["groups"][key];
        if (groups.is_object())
            for (const auto& [name, value] : groups.items()) group_->addItem(QString::fromStdString(name));
    }
    void refreshPalette()
    {
        palette_->clear();
        for (auto id : assets_.assetIds())
            if (const auto* asset = assets_.find(id); asset && asset->type == Arc::Assets::AssetType::Prefab)
            {
                auto* item = new QTreeWidgetItem(palette_, {QString::fromStdString(pathText(asset->relativePath)), "1"});
                item->setData(0, Qt::UserRole, QString::fromStdString(id.toString()));
                item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEditable);
                item->setCheckState(0, Qt::Unchecked);
                if (settings_["palette"].is_array())
                    for (const auto& entry : settings_["palette"])
                        if (entry.is_object() && entry.contains("uuid") && entry["uuid"] == id.toString())
                        {
                            item->setCheckState(0, Qt::Checked);
                            if (entry.contains("weight") && entry["weight"].is_string())
                                item->setText(1, QString::fromStdString(entry["weight"].get<std::string>()));
                        }
            }
    }
    bool pointer(int phase, QPointF point)
    {
        if (phase == 3) { if (!confirming_) cancel(); return false; }
        if (mode_->currentIndex() == 0 || !services_.isEditing()) return false;
        if (phase == 0)
        {
            cancel();
            epoch_ = services_.editEpoch();
            document_ = services_.documentId();
            drawing_ = true;
            brush_ = {};
            brush_.spacing = spacing_->value();
            brush_.plane = plane_->currentIndex();
            brush_.seed = seed_->value();
            brush_.rotationMin = rotationMin_->value();
            brush_.rotationMax = rotationMax_->value();
            brush_.scaleMin = sizeMin_->value();
            brush_.scaleMax = sizeMax_->value();
            if (mode_->currentIndex() == 1)
            {
                for (int i = 0; i < palette_->topLevelItemCount(); ++i)
                {
                    const auto* item = palette_->topLevelItem(i);
                    if (item->checkState(0) != Qt::Checked) continue;
                    if (cache_.size() >= 64) { status_->setText(Arc::Editor::I18n::translate("Select at most 64 Prefabs per stroke")); cancel(); return true; }
                    const auto id = Arc::Core::Uuid::parse(item->data(0, Qt::UserRole).toString().toStdString());
                    const auto* asset = id ? assets_.find(*id) : nullptr;
                    std::string error;
                    if (!asset || asset->type != Arc::Assets::AssetType::Prefab || asset->status == Arc::Assets::AssetImportStatus::Missing || asset->status == Arc::Assets::AssetImportStatus::Failed)
                    { status_->setText(Arc::Editor::I18n::translate("Palette resource is unavailable")); cancel(); return true; }
                    const auto path = project_.assetsPath() / asset->relativePath;
                    auto prefab = Arc::Scene::PrefabSerializer::load(path, error);
                    if (!prefab) { status_->setText(QString::fromStdString(error)); cancel(); return true; }
                    std::size_t cachedEntities = prefab->scene.entityCount();
                    for (const auto& cached : cache_) cachedEntities += cached.prefab.scene.entityCount();
                    if (cachedEntities > Arc::Editor::maxBatchEntities) { status_->setText(Arc::Editor::I18n::translate("Palette snapshot exceeds 2048 entities; use a smaller selection")); cancel(); return true; }
                    cache_.push_back({*id, path, std::filesystem::last_write_time(path), std::move(*prefab)});
                    bool valid = false;
                    const float weight = item->text(1).toFloat(&valid);
                    brush_.weights.push_back(valid ? weight : -1);
                }
                if (cache_.empty()) { status_->setText(Arc::Editor::I18n::translate("Check at least one Prefab in the palette")); cancel(); return true; }
            }
            else
                eraseScope_ = mode_->currentIndex() == 2 ? paintedRoots() : Arc::Editor::selectionRoots(services_.editScene(), services_.selectedEntities());
            saveSettings();
        }
        if (!drawing_) return phase == 0;
        if (epoch_ != services_.editEpoch() || document_ != services_.documentId()) { cancel(); status_->setText(Arc::Editor::I18n::translate("Scene changed; stroke cancelled")); return true; }
        if (auto p = viewport_.levelPlanePoint(point, brush_.plane, offset_->value()))
        {
            if (grid_->value() > 0)
                for (int i = 0; i < 3; ++i)
                    if (i != (brush_.plane == 0 ? 2 : brush_.plane == 1 ? 1 : 0))
                        (*p)[i] = std::round((*p)[i] / grid_->value()) * grid_->value();
            if (path_.empty() || glm::distance(path_.back(), *p) > .001F) path_.push_back(*p);
            if (path_.size() > 2048) { cancel(); status_->setText(Arc::Editor::I18n::translate("Stroke path limit reached; split the stroke")); return true; }
        }
        std::vector<glm::vec3> preview;
        if (mode_->currentIndex() == 1)
        {
            std::string error;
            placements_ = Arc::Editor::sampleBrush(path_, brush_, cache_.size(), error);
            if (!error.empty()) { cancel(); status_->setText(QString::fromStdString(error)); return true; }
            for (const auto& p : placements_) preview.push_back(p.position);
        }
        else
        {
            for (auto root : eraseScope_)
                if (services_.editScene().isAlive(root) && std::find(targets_.begin(), targets_.end(), root) == targets_.end())
                {
                    const auto position = glm::vec3(services_.editScene().worldTransform(root)[3]);
                    bool hit = false;
                    for (std::size_t i = 0; i < path_.size(); ++i)
                    {
                        const auto a = path_[i ? i - 1 : 0], b = path_[i], d = b - a;
                        const float length = glm::dot(d, d);
                        const float t = length > 1e-8F ? std::clamp(glm::dot(position - a, d) / length, 0.F, 1.F) : 0.F;
                        if (glm::distance(a + t * d, position) <= brush_.spacing) { hit = true; break; }
                    }
                    if (hit) targets_.push_back(root);
                }
            for (auto e : targets_) preview.push_back(glm::vec3(services_.editScene().worldTransform(e)[3]));
        }
        viewport_.setLevelPreview(preview, mode_->currentIndex() != 1);
        status_->setText(QString(Arc::Editor::I18n::translate("Preview: %1 %2; Esc cancels")).arg(preview.size()).arg(mode_->currentIndex() == 1 ? "placements" : "target roots (including descendants)"));
        if (phase != 2) return true;
        const auto tool = mode_->currentIndex();
        drawing_ = false;
        if (preview.empty()) { cancel(); return true; }
        if (tool != 1)
        {
            confirming_ = true;
            const auto answer = QMessageBox::question(this, Arc::Editor::I18n::translate("Erase preview"),
                QString(Arc::Editor::I18n::translate("Erase %1 target roots and their descendants? Other roots are excluded.")).arg(targets_.size()),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
            confirming_ = false;
            if (answer != QMessageBox::Yes) { cancel(); return true; }
        }
        if (epoch_ != services_.editEpoch() || document_ != services_.documentId() || !services_.isEditing()) { cancel(); return true; }
        for (const auto& cached : cache_)
            if (const auto* record = assets_.find(cached.id); !record || record->type != Arc::Assets::AssetType::Prefab
                || project_.assetsPath() / record->relativePath != cached.path || std::filesystem::last_write_time(cached.path) != cached.stamp)
            { cancel(); status_->setText(Arc::Editor::I18n::translate("Prefab changed; stroke cancelled")); return true; }
        std::string error;
        std::vector<Entity> added;
        const bool ok = Arc::Editor::executeLevelEdit(services_, tool == 1 ? "Paint Prefab Stroke" : "Erase Target Stroke", [&](auto& scene, auto& selection, auto& reason) {
            if (tool == 1)
            {
                std::vector<Arc::Scene::Prefab> prefabs;
                for (const auto& cached : cache_) prefabs.push_back(cached.prefab);
                if (!Arc::Editor::placePrefabs(scene, prefabs, placements_, added, reason)) return false;
                selection = added;
                return true;
            }
            selection.clear();
            return Arc::Editor::eraseTargets(scene, targets_, reason);
        }, error);
        if (ok && tool == 1)
        {
            for (auto e : added) settings_["painted"][documentKey()].push_back(e.id.toString());
            saveSettings();
        }
        cancel();
        report(ok, error);
        return true;
    }
    std::vector<Entity> paintedRoots() const
    {
        std::vector<Entity> result;
        const auto key = documentKey();
        if (!settings_.contains("painted") || !settings_["painted"].contains(key) || !settings_["painted"][key].is_array()) return result;
        for (const auto& text : settings_["painted"][key])
            if (text.is_string())
                if (auto id = Arc::Core::Uuid::parse(text.get<std::string>()); id && services_.editScene().isAlive({*id}))
                    result.push_back({*id});
        return result;
    }
    struct Cached { Arc::Core::Uuid id; std::filesystem::path path; std::filesystem::file_time_type stamp; Arc::Scene::Prefab prefab; };
    const Arc::Project::ProjectContext& project_;
    Arc::Editor::EditorServices& services_;
    Arc::Assets::AssetRegistry& assets_;
    BgfxViewport& viewport_;
    QComboBox *coordinate_, *pivot_, *axis_, *group_, *plane_, *mode_;
    QTreeWidget* palette_;
    QLabel* status_;
    QSpinBox *copies_, *seed_;
    QDoubleSpinBox *grid_, *angle_, *offset_, *spacing_, *rotationMin_, *rotationMax_, *sizeMin_, *sizeMax_;
    std::array<QDoubleSpinBox*, 3> move_, rotate_, scale_, step_;
    std::array<QPushButton*, 3> axes_;
    Json settings_ = Json::object();
    bool drawing_ = false, confirming_ = false;
    std::size_t epoch_ = 0, generation_ = 0;
    Arc::Core::Uuid document_;
    std::string settingsDocumentKey_;
    Arc::Editor::EditorServices::ListenerId modeListener_ = 0, documentListener_ = 0;
    Arc::Editor::BrushSettings brush_;
    std::vector<glm::vec3> path_;
    std::vector<Arc::Editor::PrefabPlacement> placements_;
    std::vector<Cached> cache_;
    std::vector<Entity> targets_, eraseScope_;
};
