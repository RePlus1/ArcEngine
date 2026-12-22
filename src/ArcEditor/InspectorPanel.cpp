#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"
#include "LightingInspector.h"
#include "MaterialBindingEditor.h"
#include <QMenu>
#include <QToolButton>
#include <QResizeEvent>
#include "InspectorPanel.h"
#include <Arc/Editor/LevelEditing.h>

#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/Model.h>
#include <Arc/Editor/AnimationGraphEditing.h>
#include <Arc/Editor/Collider2DProperties.h>
#include <Arc/Editor/Collider3DProperties.h>
#include <Arc/Animation/BoneAttachment.h>
#include <Arc/Animation/CharacterSkinning.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Editor/SkeletonBindingCommand.h>
#include <Arc/Physics/Collider2DGeometry.h>
#include <Arc/Physics/PhysicsAttachment.h>
#include <Arc/Physics/ScenePhysics.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Scripting/ScriptParameterSchema.h>

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>

namespace
{
constexpr auto AssetUuidMimeType = "application/x-arc-asset-uuid";
constexpr auto EntityUuidMimeType = "application/x-arc-hierarchy-entity";

class EntityReferenceCombo final : public QComboBox
{
public:
    explicit EntityReferenceCombo(QWidget* parent) : QComboBox(parent) { setAcceptDrops(true); }
    std::function<bool(Arc::Core::Uuid)> entityDropped;
protected:
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event->mimeData()->hasFormat(EntityUuidMimeType)) event->acceptProposedAction();
        else event->ignore();
    }
    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (event->mimeData()->hasFormat(EntityUuidMimeType)) event->acceptProposedAction();
        else event->ignore();
    }
    void dropEvent(QDropEvent* event) override
    {
        const auto id = Arc::Core::Uuid::parse(event->mimeData()->data(EntityUuidMimeType).toStdString());
        if (isEnabled() && id && entityDropped && entityDropped(*id)) event->acceptProposedAction();
        else event->ignore();
    }
};

class AssetReferenceCombo final : public QComboBox
{
public:
    explicit AssetReferenceCombo(QWidget* parent = nullptr)
        : QComboBox(parent)
    {
        setAcceptDrops(true);
    }

    std::function<void(Arc::Core::Uuid)> assetDropped;

protected:
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event->mimeData()->hasFormat(AssetUuidMimeType))
            event->acceptProposedAction();
        else
            QComboBox::dragEnterEvent(event);
    }

    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (event->mimeData()->hasFormat(AssetUuidMimeType))
            event->acceptProposedAction();
        else
            QComboBox::dragMoveEvent(event);
    }

    void dropEvent(QDropEvent* event) override
    {
        const auto id = Arc::Core::Uuid::parse(
            event->mimeData()->data(AssetUuidMimeType).toStdString());
        if (!id.has_value() || !assetDropped)
        {
            event->ignore();
            return;
        }
        assetDropped(*id);
        event->acceptProposedAction();
    }
};

class CompactDoubleSpinBox final : public QDoubleSpinBox
{
public:
    using QDoubleSpinBox::QDoubleSpinBox;

    [[nodiscard]] QString textFromValue(double value) const override
    {
        if (std::abs(value) < 1e-9)
            value = 0.0;
        QString text = QString::number(value, 'f', decimals());
        if (text.contains(QLatin1Char('.')))
        {
            while (text.endsWith(QLatin1Char('0')))
                text.chop(1);
            if (text.endsWith(QLatin1Char('.')))
                text.chop(1);
        }
        if (text == QLatin1String("-0"))
            text = QStringLiteral("0");
        return text;
    }
};

QDoubleSpinBox* makeFloatSpin(QWidget* parent, const double value)
{
    auto* spin = new CompactDoubleSpinBox(parent);
    spin->setProperty("noButtons", true);
    spin->setRange(-1'000'000.0, 1'000'000.0);
    spin->setDecimals(3);
    spin->setSingleStep(0.1);
    spin->setValue(value);
    spin->setMinimumWidth(36);
    spin->setMaximumWidth(112);
    spin->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return spin;
}

class AxisScrubLabel final : public QLabel
{
public:
    AxisScrubLabel(const QString& text, QDoubleSpinBox* spin, QWidget* parent = nullptr)
        : QLabel(text, parent)
        , spin_(spin)
    {
        setAlignment(Qt::AlignCenter);
        setFixedWidth(14);
        setToolTip(Arc::Editor::I18n::translate("Drag horizontally to adjust value"));
    }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && spin_ != nullptr && spin_->isEnabled())
        {
            scrubbing_ = true;
            moved_ = false;
            pressX_ = QCursor::pos().x();
            startValue_ = spin_->value();
            grabMouse();
            event->accept();
            return;
        }
        QLabel::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (scrubbing_ && spin_ != nullptr && spin_->isEnabled())
        {
            const int dx = QCursor::pos().x() - pressX_;
            if (std::abs(dx) >= 2)
                moved_ = true;
            if (moved_)
            {
                double step = spin_->singleStep();
                if (event->modifiers() & Qt::ShiftModifier)
                    step *= 0.1;
                else if (event->modifiers() & Qt::ControlModifier)
                    step *= 10.0;
                spin_->setValue(startValue_ + static_cast<double>(dx) * step);
            }
            event->accept();
            return;
        }
        QLabel::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (scrubbing_ && event->button() == Qt::LeftButton)
        {
            releaseMouse();
            scrubbing_ = false;
            if (moved_ && spin_ != nullptr && spin_->value() != startValue_)
                QMetaObject::invokeMethod(spin_, "editingFinished", Qt::DirectConnection);
            event->accept();
            return;
        }
        QLabel::mouseReleaseEvent(event);
    }

private:
    QDoubleSpinBox* spin_ = nullptr;
    bool scrubbing_ = false;
    bool moved_ = false;
    int pressX_ = 0;
    double startValue_ = 0.0;
};

QWidget* makeAxisSpinCell(
    QWidget* parent,
    const char axisLabel,
    const char* axisProp,
    QDoubleSpinBox* spin)
{
    auto* cell = new QFrame(parent);
    cell->setProperty("axisCapsule", true);
    cell->setFixedHeight(24);
    cell->setMinimumWidth(0);
    cell->setMaximumWidth(130);
    cell->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    auto* cellLayout = new QHBoxLayout(cell);
    cellLayout->setContentsMargins(0, 0, 0, 0);
    cellLayout->setSpacing(0);

    auto* tag = new AxisScrubLabel(QString(QLatin1Char(axisLabel)), spin, cell);
    tag->setProperty("axisTag", axisProp);
    cellLayout->addWidget(tag);

    spin->setParent(cell);
    spin->setMinimumWidth(20);
    spin->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    cellLayout->addWidget(spin, 1);
    return cell;
}

class ElidedPropertyLabel final : public QLabel
{
public:
    explicit ElidedPropertyLabel(const QString& text, QWidget* parent = nullptr)
        : QLabel(text, parent)
    {
        setToolTip(text);
        setFixedWidth(52);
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

void configureInspectorForm(QFormLayout* form)
{
    form->setRowWrapPolicy(QFormLayout::DontWrapRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    form->setHorizontalSpacing(6);
    form->setVerticalSpacing(4);
}

#include "SpriteProjectionFields.inl"

class CollapsibleGroupBox final : public QGroupBox
{
public:
    static constexpr int HeaderHeight = 24;

    CollapsibleGroupBox(
        const QString& title,
        bool initiallyCollapsed,
        std::function<void(bool)> onToggled,
        QWidget* parent = nullptr)
        : QGroupBox(title, parent)
        , collapsed_(initiallyCollapsed)
        , onToggled_(std::move(onToggled))
    {
        highlight_.setSingleShot(true);
        connect(&highlight_, &QTimer::timeout, this, [this]{ update(); });
        setProperty("collapsible", true);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        outerLayout_ = new QVBoxLayout(this);
        outerLayout_->setSpacing(4);

        body_ = new QWidget(this);
        bodyLayout_ = new QVBoxLayout(body_);
        bodyLayout_->setContentsMargins(0, 0, 0, 0);
        bodyLayout_->setSpacing(4);
        outerLayout_->addWidget(body_);

        applyCollapsedLayout();
    }

    [[nodiscard]] QWidget* bodyWidget() const { return body_; }
    [[nodiscard]] QVBoxLayout* bodyLayout() const { return bodyLayout_; }

    void setCollapsed(bool value)
    {
        if (collapsed_ == value) return;
        collapsed_ = value;
        applyCollapsedLayout();
        if (onToggled_) onToggled_(value);
        update();
    }

    void pulse()
    {
        highlight_.start(1200);
        update();
    }

    void setRemove(Arc::Editor::EditorServices& services, Arc::Scene::Entity entity, std::function<void()> remove)
    {
        using namespace Arc::Editor;
        more_ = new QToolButton(this);
        more_->setObjectName("InspectorComponentMore");
        more_->setAutoRaise(true);
        more_->setFixedSize(22,22);
        more_->setIcon(Icons::icon(Icons::Id::MoreDots, 14, Theme::color(Theme::Colors::textSecondary)));
        more_->setPopupMode(QToolButton::InstantPopup);
        more_->setToolTip(I18n::translate("Component actions"));
        auto* menu = new QMenu(more_);
        more_->setMenu(menu);
        auto* action = menu->addAction(Icons::icon(Icons::Id::Trash, 14, Theme::color(Theme::Colors::textSecondary)),
                                      I18n::translate("Remove Component"));
        more_->setEnabled(services.isEditing() && services.selectedEntities().size()==1);
        connect(action, &QAction::triggered, this, [&services, entity, remove=std::move(remove),
                                                   context=LightingUi::Context(services)] {
            if (context.current(services) && services.isEditing() && services.selectedEntities().size()==1
                && services.selectedEntity()==entity && services.editScene().isAlive(entity))
                remove();
        });
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QGroupBox::resizeEvent(event);
        if (more_) more_->move(width()-25,1);
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && event->position().y() <= HeaderHeight
            && (!more_ || event->position().x() < more_->x()))
        {
            setCollapsed(!collapsed_);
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
        painter.drawRoundedRect(bounds, 3.0, 3.0);

        const QRectF headerRect(1.0, 1.0, std::max(0.0, width() - 2.0), static_cast<qreal>(HeaderHeight - 1));
        painter.fillRect(headerRect, Theme::color(Theme::Colors::bgElevated));
        if (!collapsed_)
        {
            painter.setPen(QPen(Theme::color(Theme::Colors::borderSubtle), 1.0));
            painter.drawLine(
                QPointF(1.0, static_cast<qreal>(HeaderHeight)),
                QPointF(width() - 1.0, static_cast<qreal>(HeaderHeight)));
        }

        const QRectF chevronRect(7.0, 6.0, 12.0, 12.0);
        Icons::paintIcon(
            painter,
            collapsed_ ? Icons::Id::ChevronRight : Icons::Id::ChevronDown,
            chevronRect,
            Theme::color(Theme::Colors::textSecondary));

        QFont headerFont = font();
        headerFont.setWeight(QFont::DemiBold);
        painter.setFont(headerFont);
        painter.setPen(Theme::color(Theme::Colors::textBright));
        const QRect textRect(24, 0, std::max(0, width() - (more_ ? 54 : 32)), HeaderHeight);
        const QString elidedTitle = QFontMetrics(headerFont).elidedText(highlight_.isActive() ? I18n::translate("Added · %1").arg(title()) : title(), Qt::ElideRight, textRect.width());
        painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, elidedTitle);
        if (highlight_.isActive()) painter.fillRect(0, 1, 2, height()-2, Theme::color(Theme::Colors::accentPrimary));
    }

private:
    QToolButton* more_{};
    QTimer highlight_;
    void applyCollapsedLayout()
    {
        body_->setVisible(!collapsed_);
        if (collapsed_)
        {
            outerLayout_->setContentsMargins(0, HeaderHeight, 0, 0);
            setMinimumHeight(HeaderHeight);
            setMaximumHeight(HeaderHeight);
        }
        else
        {
            outerLayout_->setContentsMargins(5, HeaderHeight + 5, 5, 5);
            setMinimumHeight(0);
            setMaximumHeight(QWIDGETSIZE_MAX);
        }
        updateGeometry();
    }

    QVBoxLayout* outerLayout_ = nullptr;
    QWidget* body_ = nullptr;
    QVBoxLayout* bodyLayout_ = nullptr;
    bool collapsed_ = false;
    std::function<void(bool)> onToggled_;
};

QPixmap inspectorEntityPixmap(const Arc::Scene::Scene& scene, const Arc::Scene::Entity entity)
{
    using namespace Arc::Editor;
    if (scene.hasComponent<Arc::Scene::CameraComponent>(entity))
        return Icons::pixmap(Icons::Id::SceneView, 18, Theme::color(Theme::Colors::accentPrimary));
    if (scene.hasComponent<Arc::Scene::MeshRendererComponent>(entity))
        return Icons::pixmap(Icons::Id::Cube3D, 18, Theme::color(Theme::Colors::accentSecondary));
    if (scene.hasComponent<Arc::Scene::SpriteComponent>(entity))
        return Icons::pixmap(Icons::Id::TextureAsset, 18, Theme::color(Theme::Colors::axisY));
    return Icons::pixmap(Icons::Id::Entity, 18, Theme::color(Theme::Colors::accentPrimary));
}

std::size_t countAttachedChildColliders(
    const Arc::Scene::Scene& scene,
    const Arc::Scene::Entity bodyEntity,
    const Arc::Scene::PhysicsBackend backend)
{
    std::size_t count = 0;
    for (const auto candidate : scene.borrowEntities())
    {
        if (candidate == bodyEntity)
            continue;
        const bool hasCol = backend == Arc::Scene::PhysicsBackend::Jolt
            ? scene.hasComponent<Arc::Scene::Collider3DComponent>(candidate)
            : scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(candidate);
        if (!hasCol)
            continue;
        std::string err;
        if (const auto attached = Arc::Physics::resolveColliderAttachment(scene, candidate, backend, err);
            attached.has_value() && attached->body == bodyEntity)
        {
            ++count;
        }
    }
    return count;
}

bool isUsableScriptRecord(
    const Arc::Assets::AssetRecord* record,
    const std::filesystem::path& assetRoot)
{
    if (record == nullptr)
        return false;
    if (record->status == Arc::Assets::AssetImportStatus::Missing
        || record->status == Arc::Assets::AssetImportStatus::Failed)
    {
        return false;
    }
    std::error_code ec;
    return std::filesystem::is_regular_file(assetRoot / record->relativePath, ec);
}

Arc::Assets::AssetType editorAssetType(
    const Arc::Scripting::ScriptParameterAssetType type)
{
    using ParameterType = Arc::Scripting::ScriptParameterAssetType;
    switch (type)
    {
    case ParameterType::Texture: return Arc::Assets::AssetType::Texture;
    case ParameterType::Audio: return Arc::Assets::AssetType::Audio;
    case ParameterType::Font: return Arc::Assets::AssetType::Font;
    case ParameterType::Script: return Arc::Assets::AssetType::Script;
    case ParameterType::Prefab: return Arc::Assets::AssetType::Prefab;
    case ParameterType::Scene: return Arc::Assets::AssetType::Scene;
    case ParameterType::Any: return Arc::Assets::AssetType::Unknown;
    }
    return Arc::Assets::AssetType::Unknown;
}
}

InspectorPanel::InspectorPanel(
    Arc::Editor::EditorServices& services,
    Arc::Assets::AssetRegistry& assets,
    std::filesystem::path assetRoot,
    QWidget* parent)
    : QWidget(parent)
    , services_(services)
    , assets_(assets)
    , assetRoot_(std::move(assetRoot))
{
    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);
    outerLayout->setSpacing(0);
    buildComponentBar(outerLayout);
    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setMinimumWidth(0);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    content_ = new QWidget(scroll_);
    content_->setMinimumWidth(0);
    contentLayout_ = new QVBoxLayout(content_);
    contentLayout_->setContentsMargins(6, 6, 6, 6);
    contentLayout_->setSpacing(6);
    scroll_->setWidget(content_);
    outerLayout->addWidget(scroll_);

    sceneListener_ = services_.onEditSceneChanged(
        [this](const Arc::Scene::Scene&) {
            if (suppressNextSceneRefresh_)
            {
                suppressNextSceneRefresh_ = false;
                return;
            }
            scheduleRefresh();
        });
    selectionListener_ = services_.onSelectionChanged(
        [this](std::optional<Arc::Scene::Entity>) { populateComponents_(); scheduleRefresh(); });
    modeListener_ = services_.onModeChanged(
        [this](Arc::Editor::EditorMode) { scheduleRefresh(); });
    refresh();
}

namespace
{
bool syncComboItemsInPlace(
    QComboBox* combo,
    const std::vector<std::pair<QString, QString>>& desiredItems,
    const QString& targetData,
    const bool formatAssetLabels,
    const int formatStartIndex = 1,
    const QString& firstItemTooltip = {})
{
    if (combo == nullptr)
        return false;
    if (combo->view() != nullptr && combo->view()->isVisible())
        return false;

    QString key;
    for (const auto& [label, data] : desiredItems)
    {
        key += label;
        key += QChar(0x1F);
        key += data;
        key += QChar('\n');
    }
    if (!firstItemTooltip.isEmpty())
    {
        key += QChar(0x1E);
        key += firstItemTooltip;
    }

    const QString prevKey = combo->property("arcRawItemsKey").toString();
    if (!prevKey.isEmpty() && prevKey == key && combo->currentData().toString() == targetData)
        return false;

    const QSignalBlocker blocker(combo);
    combo->clear();
    int selectedIndex = targetData.isEmpty() ? 0 : -1;
    for (const auto& [label, data] : desiredItems)
    {
        combo->addItem(label, data);
        if (!targetData.isEmpty() && data == targetData)
            selectedIndex = combo->count() - 1;
    }
    if (!firstItemTooltip.isEmpty() && combo->count() > 0)
        combo->setItemData(0, firstItemTooltip, Qt::ToolTipRole);
    if (selectedIndex >= 0 && selectedIndex < combo->count())
        combo->setCurrentIndex(selectedIndex);
    else if (combo->count() > 0)
        combo->setCurrentIndex(0);

    if (formatAssetLabels)
        Arc::Editor::Theme::formatAssetComboLabels(combo, formatStartIndex);

    combo->setProperty("arcRawItemsKey", key);
    return true;
}
} // namespace

void InspectorPanel::refreshAssets()
{
    ++assetsRevision_;
    if (shapeSetupDialogOpen_)
    {
        services_.refreshScriptComponents();
        layoutSignature_.clear();
        scheduleRefresh();
        return;
    }
    if (assetsRefreshTimer_ == nullptr)
    {
        assetsRefreshTimer_ = new QTimer(this);
        assetsRefreshTimer_->setSingleShot(true);
        assetsRefreshTimer_->setInterval(100);
        connect(assetsRefreshTimer_, &QTimer::timeout, this, [this]() { flushRefreshAssets(); });
    }
    if (!assetsRefreshClock_.isValid() || assetsRefreshClock_.hasExpired(100))
    {
        assetsRefreshTimer_->stop();
        flushRefreshAssets();
        return;
    }
    if (!assetsRefreshTimer_->isActive())
        assetsRefreshTimer_->start();
}

void InspectorPanel::flushRefreshAssets()
{
    assetsRefreshClock_.restart();
    services_.refreshScriptComponents();
    if (!refreshPending_
        && content_ != nullptr
        && !layoutSignature_.empty()
        && computeLayoutSignature() == layoutSignature_)
    {
        for (const auto& sync : assetSyncers_)
        {
            if (sync)
                sync();
        }
        return;
    }
    scheduleRefresh();
}

InspectorPanel::~InspectorPanel()
{
    services_.removeListener(sceneListener_);
    services_.removeListener(selectionListener_);
    services_.removeListener(modeListener_);
}

std::string InspectorPanel::computeLayoutSignature(Shapes* shapes) const
{
    std::ostringstream sig;
    sig << "session=" << Arc::Editor::LightingUi::Context(services_).session.toString()
        << ";doc=" << services_.documentId().toString() << ":" << services_.documentGeneration() << ";e=" << (services_.isEditing() ? 1 : 0)
        << ";s=";
    const auto& selectedList = services_.selectedEntities();
    sig << selectedList.size();
    for (const auto e : selectedList)
        sig << ',' << e.id.toString();

    const auto selected = services_.selectedEntity();
    const auto& scene = services_.editScene();
    if (!selected.has_value() || !scene.isAlive(*selected))
        return sig.str();

    const Arc::Scene::Entity entity = *selected;
    if (shapes) (*shapes)["header"] = {};
    if (selectedList.size() <= 1)
    {
        const bool box = scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(entity);
        const bool jolt = scene.hasComponent<Arc::Scene::Collider3DComponent>(entity);
        const bool hasBody = scene.hasComponent<Arc::Scene::RigidBody2DComponent>(entity)
            || scene.hasComponent<Arc::Scene::RigidBody3DComponent>(entity);
        const bool planar = jolt && scene.hasComponent<Arc::Scene::RigidBody3DComponent>(entity)
            && scene.getComponent<Arc::Scene::RigidBody3DComponent>(entity).planar;
        sig << ";pc=" << (box ? 1 : 0) << (jolt ? 1 : 0) << (hasBody ? 1 : 0) << (planar ? 1 : 0);
    }

    sig << ";c=";
    for (const auto& component : Arc::Editor::ReflectionRegistry::components())
    {
        if (component.id == "Script")
            continue;
        const bool present = component.contains(scene, entity)
            && std::all_of(selectedList.begin(), selectedList.end(),
                [&](const auto e) { return component.contains(scene, e); });
        if (!present)
            continue;
        const auto start = sig.tellp();
        sig << component.id << '{';
        if (component.id == "RigidBody3D")
        {
            const bool planar = scene.getComponent<Arc::Scene::RigidBody3DComponent>(entity).planar;
            const bool missingCol = !scene.hasComponent<Arc::Scene::Collider3DComponent>(entity);
            const std::size_t childCols = selectedList.size() == 1
                ? countAttachedChildColliders(scene, entity, Arc::Scene::PhysicsBackend::Jolt)
                : 0;
            sig << "p=" << (planar ? 1 : 0) << ",m=" << (missingCol ? 1 : 0) << ",cc=" << childCols;
        }
        else if (component.id == "RigidBody2D")
        {
            const bool missingCol = !scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(entity);
            const std::size_t childCols = selectedList.size() == 1
                ? countAttachedChildColliders(scene, entity, Arc::Scene::PhysicsBackend::Box2D)
                : 0;
            sig << "m=" << (missingCol ? 1 : 0) << ",cc=" << childCols;
        }
        else if ((component.id == "Collider3D" || component.id == "BoxCollider2D") && selectedList.size() == 1)
        {
            const auto backend = component.id == "Collider3D"
                ? Arc::Scene::PhysicsBackend::Jolt
                : Arc::Scene::PhysicsBackend::Box2D;
            std::string attachErr;
            if (const auto attached = Arc::Physics::resolveColliderAttachment(scene, entity, backend, attachErr))
                sig << "ao=" << attached->body.id.toString() << ':' << scene.entityName(attached->body);
            else
                sig << "ae=" << attachErr;
        }
        if (component.id == "Collider3D")
        {
            sig << ",sh=";
            for (const auto e : selectedList)
                sig << scene.getComponent<Arc::Scene::Collider3DComponent>(e).shape << ',';
        }
        else if (component.id == "BoxCollider2D")
        {
            sig << ",sh=";
            for (const auto e : selectedList)
                sig << scene.getComponent<Arc::Scene::BoxCollider2DComponent>(e).shape << ',';
            if (selectedList.size() == 1)
            {
                const auto& col2d = scene.getComponent<Arc::Scene::BoxCollider2DComponent>(entity);
                if (col2d.shape == 1 || col2d.shape == 2)
                {
                    std::string roundErr;
                    const bool ok = Arc::Physics::roundCollider2DGeometry(col2d, scene.worldTransform(entity), roundErr).has_value();
                    sig << ",rg=" << (ok ? 1 : 0) << ':' << roundErr;
                }
            }
        }
        else if (component.id == "CharacterController")
        {
            sig << ",sh=";
            for (const auto e : selectedList)
                sig << scene.getComponent<Arc::Scene::CharacterControllerComponent>(e).shape << ',';
        }
        else if (component.id == "MeshRenderer")
        {
            const auto& mr = scene.getComponent<Arc::Scene::MeshRendererComponent>(entity);
            sig << "mesh=" << mr.meshAsset.toString() << ",sl=" << Arc::Editor::LightingUi::meshSlots(assets_, modelSnapshotProvider_, mr.meshAsset).size()
                << ",so=" << mr.skeletonOwner.toString();
            if (modelSnapshotProvider_ && mr.meshAsset.isValid())
            {
                const auto model = modelSnapshotProvider_(mr.meshAsset);
                sig << ",ms=" << (model ? static_cast<int>(Arc::Animation::inspectSkinBinding(scene, entity, *model).status) : -1);
            }
        }
        else if (component.id == "Animator")
        {
            const auto& anim = scene.getComponent<Arc::Scene::AnimatorComponent>(entity);
            const auto* animRec = anim.animationAsset.isValid() ? assets_.find(anim.animationAsset) : nullptr;
            sig << "anim=" << anim.animationAsset.toString()
                << ",at=" << (animRec != nullptr ? static_cast<int>(animRec->type) : -1)
                << ",as=" << (animRec != nullptr ? static_cast<int>(animRec->status) : -1)
                << ",bo=" << anim.boolOverrides.size()
                << ",no=" << anim.numberOverrides.size()
                << ",ae=" << (!animatorLastError_.isEmpty() ? 1 : 0)
                << ",fh=" << (flipbookOpenHandler_ ? 1 : 0)
                << ",agh=" << (animationGraphOpenHandler_ ? 1 : 0);
        }
        else if (component.id == "Sprite")
        {
            sig << "sph=" << static_cast<bool>(spriteSlicePickHandler_);
        }
        if (selectedList.size() > 1)
        {
            const void* instance = component.read(scene, entity);
            sig << ",mx=";
            for (const auto& property : component.properties)
            {
                const auto initial = property.read(instance);
                const bool mixed = std::any_of(selectedList.begin(), selectedList.end(),
                    [&](const auto e) { return property.read(component.read(scene, e)) != initial; });
                sig << (mixed ? '1' : '0');
            }
        }
        sig << "};";
        if (shapes) (*shapes)["builtin:"+component.id] = sig.view().substr(start);
    }

    if (shapes && selectedList.size()==1 && (shapes->contains("builtin:BoxCollider2D") || shapes->contains("builtin:Collider3D"))) {
        auto& physics = (*shapes)["physics"];
        for (const auto key : {"builtin:BoxCollider2D", "builtin:Collider3D", "builtin:RigidBody2D", "builtin:RigidBody3D"})
            if (shapes->contains(key)) physics += shapes->at(key);
    }
    if (selectedList.size() == 1 && scene.hasComponent<Arc::Scene::ScriptComponent>(entity))
    {
        const auto& scripts = scene.getComponent<Arc::Scene::ScriptComponent>(entity);
        sig << ";sc=" << scene.entities().size() << ':';
        const auto appendScript = [this, &sig, shapes, &scene](const Arc::Scene::ScriptInstance& inst) {
            const auto start = sig.tellp();
            const auto* scriptRec = inst.scriptAsset.isValid() ? assets_.find(inst.scriptAsset) : nullptr;
            sig << inst.instanceId.toString() << '@' << inst.scriptAsset.toString()
                << '#' << (scriptRec != nullptr ? scriptRec->contentHash : std::string{}) << ':';
            if (inst.fields.has_value())
            {
                sig << 'F' << inst.fields->type;
            }
            else
            {
                sig << 'S' << inst.parameters.size();
                for (const auto& [k, v] : inst.parameters)
                {
                    sig << '[' << k << '=' << v.index() << ']';
                }
            }
            sig << '|';
            if (shapes) (*shapes)["ext:"+inst.instanceId.toString()] = sig.str().substr(start)
                + std::to_string(scene.entities().size());
        };
        appendScript(scripts);
        for (const auto& extra : scripts.additional)
            appendScript(extra);
    }

    if (selectedList.size() == 1)
    {
        if (scene.hasComponent<Arc::Scene::SkeletonComponent>(entity))
        {
            const auto& skel = scene.getComponent<Arc::Scene::SkeletonComponent>(entity);
            const auto* modelRec = skel.modelAsset.isValid() ? assets_.find(skel.modelAsset) : nullptr;
            const auto start = sig.tellp();
            sig << ";sk=" << skel.modelAsset.toString() << ':' << skel.skeletonAssets.size()
                << ':' << (modelRec != nullptr ? modelRec->contentHash : std::string{});
            for (const auto id : skel.skeletonAssets) sig << id.toString();
            if (shapes) (*shapes)["builtin:Skeleton"] = sig.str().substr(start);
        }
        if (scene.hasComponent<Arc::Scene::BoneAttachmentComponent>(entity))
        {
            const auto& ba = scene.getComponent<Arc::Scene::BoneAttachmentComponent>(entity);
            const auto parentId = scene.getComponent<Arc::Scene::TransformComponent>(entity).parent;
            const bool parentSkel = parentId.has_value()
                && scene.isAlive(Arc::Scene::Entity{*parentId})
                && scene.hasComponent<Arc::Scene::SkeletonComponent>(Arc::Scene::Entity{*parentId});
            const auto start = sig.tellp();
            sig << ";ba=" << ba.skeletonAsset.toString()
                << ",jp=" << ba.jointPath.size()
                << ",ps=" << (parentSkel ? 1 : 0);
            if (parentId) sig << parentId->toString();
            for (const auto& name : ba.jointPath) sig << name.size() << ":" << name;
            if (shapes) (*shapes)["builtin:BoneAttachment"] = sig.str().substr(start);
        }
        sig << ";mc=" << (modelCollisionHandler_ ? 1 : 0)
            << (scene.hasComponent<Arc::Scene::Collider3DComponent>(entity) ? 1 : 0);
        const bool hasAnyPhysics = scene.hasComponent<Arc::Scene::RigidBody3DComponent>(entity)
            || scene.hasComponent<Arc::Scene::RigidBody2DComponent>(entity)
            || scene.hasComponent<Arc::Scene::Collider3DComponent>(entity)
            || scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(entity)
            || scene.hasComponent<Arc::Scene::CharacterControllerComponent>(entity);
        if (hasAnyPhysics)
        {
            std::string preflightErr;
            const bool preflightOk = Arc::Physics::ScenePhysics::preflight(
                services_.editScene(), preflightErr, services_.physicsMeshProvider());
            sig << ";pf=" << (preflightOk ? "1" : ("0:" + preflightErr));
        }
    }

    return sig.str();
}

void InspectorPanel::syncLiveValues()
{
    if (content_ == nullptr)
        return;
    for (const auto& sync : valueSyncers_)
    {
        if (sync)
            sync();
    }
}

void InspectorPanel::refresh()
{
    refreshPending_ = false;
    if (colliderEditTarget_ != Arc::Editor::ColliderEditTarget::None)
    {
        bool canEditCollider = services_.isEditing()
            && services_.selectedEntities().size() == 1
            && services_.selectedEntity().has_value()
            && services_.editScene().isAlive(*services_.selectedEntity());
        if (canEditCollider)
        {
            const auto e = *services_.selectedEntity();
            if (colliderEditTarget_ == Arc::Editor::ColliderEditTarget::Collider3D)
                canEditCollider = services_.editScene().hasComponent<Arc::Scene::Collider3DComponent>(e);
            else if (colliderEditTarget_ == Arc::Editor::ColliderEditTarget::BoxCollider2D)
                canEditCollider = services_.editScene().hasComponent<Arc::Scene::BoxCollider2DComponent>(e);
            else if (colliderEditTarget_ == Arc::Editor::ColliderEditTarget::CharacterController)
                canEditCollider = services_.editScene().hasComponent<Arc::Scene::CharacterControllerComponent>(e);
        }
        if (!canEditCollider)
        {
            colliderEditTarget_ = Arc::Editor::ColliderEditTarget::None;
            if (colliderEditTargetHandler_)
                colliderEditTargetHandler_(Arc::Editor::ColliderEditTarget::None);
        }
    }
    shapes_.clear();
    const std::string signature = computeLayoutSignature(&shapes_);
    if (content_ != nullptr && !layoutSignature_.empty() && signature == layoutSignature_)
    {
        for (const auto& sync : valueSyncers_)
        {
            if (sync)
                sync();
        }
        return;
    }

    std::ostringstream selSigStream;
    const auto& selectedForScroll = services_.selectedEntities();
    selSigStream << Arc::Editor::LightingUi::Context(services_).session.toString() << ":" << services_.documentId().toString() << ":" << services_.documentGeneration() << ":" << services_.isEditing() << ":" << selectedForScroll.size();
    for (const auto e : selectedForScroll)
        selSigStream << ',' << e.id.toString();
    const std::string currentSelectedSignature = selSigStream.str();
    const bool sameSelection = (!lastSelectedSignature_.empty() && lastSelectedSignature_ == currentSelectedSignature);
    lastSelectedSignature_ = currentSelectedSignature;

    QPointer<QWidget> anchor;
    int offset = 0;
    int previousOffset = 0;
    QPointer<QWidget> preceding;
    if (sameSelection && !layoutSignature_.empty())
    {
        QWidget* previous = nullptr;
        bool removed = false;
        for (int i=0; i<contentLayout_->count(); ++i)
        {
            auto* w = contentLayout_->itemAt(i)->widget();
            if (!w) continue;
            const auto key = w->property("componentKey").toString().toStdString();
            if (!cards_.contains(key) || key=="physics") continue;
            if (!shapes_.contains(key)) removed = true;
            else if (removed) { anchor = w; break; }
            else previous = w;
        }
        if (removed && previous) {
            preceding = previous;
            previousOffset = previous->y() - scroll_->verticalScrollBar()->value();
        }
        if (removed && !anchor) anchor = previous;
        if (anchor) offset = anchor->y() - scroll_->verticalScrollBar()->value();
    }
    else
    {
        cards_.clear();
        pendingAdd_.clear();
    }
    struct FreezeGuard
    {
        QWidget* panel;
        QScrollArea* scroll;
        QWidget* viewport;
        QWidget* content;
        QLayout* contentLayout;
        QScrollBar* vbar;
        bool preserveScroll = false;
        int scrollPos = 0;
        std::function<void()> position;

        FreezeGuard(QWidget* p, QScrollArea* s, QWidget* c, QLayout* cl, const bool keepScroll)
            : panel(p)
            , scroll(s)
            , viewport(s != nullptr ? s->viewport() : nullptr)
            , content(c)
            , contentLayout(cl)
            , vbar(s != nullptr ? s->verticalScrollBar() : nullptr)
            , preserveScroll(keepScroll)
        {
            if (vbar != nullptr && preserveScroll)
                scrollPos = vbar->value();
            if (panel != nullptr)
                panel->setUpdatesEnabled(false);
            if (viewport != nullptr)
                viewport->setUpdatesEnabled(false);
            if (content != nullptr)
                content->setUpdatesEnabled(false);
        }

        ~FreezeGuard()
        {
            if (contentLayout != nullptr) {
                if (content->isVisible()) {
                    for(int i=0;i<contentLayout->count();++i)
                        if(auto* widget=contentLayout->itemAt(i)->widget(); widget && widget->isHidden())
                            widget->show();
                }
                contentLayout->activate();
            }
            if (content != nullptr)
            {
                content->updateGeometry();
                if (viewport != nullptr && viewport->width() > 0)
                {
                    const int targetW = std::max(viewport->width(), content->minimumSizeHint().width());
                    const int targetH = content->hasHeightForWidth()
                        ? content->heightForWidth(targetW)
                        : content->sizeHint().height();
                    content->resize(targetW, std::max(viewport->height(), targetH));
                }
                else
                {
                    content->adjustSize();
                }
            }
            if (panel != nullptr && panel->layout() != nullptr)
                panel->layout()->activate();
            if (position) position();
            else if (vbar != nullptr)
                vbar->setValue(preserveScroll ? std::min(scrollPos, vbar->maximum()) : 0);
            if (content != nullptr)
                content->setUpdatesEnabled(true);
            if (viewport != nullptr)
                viewport->setUpdatesEnabled(true);
            if (panel != nullptr)
                panel->setUpdatesEnabled(true);
        }
    };

    FreezeGuard freeze(this, scroll_, content_, contentLayout_, sameSelection);
    freeze.position = [&] {
        const auto key = std::exchange(pendingAdd_, {});
        if (cards_.contains(key)) jumpTo(cards_.at(key).widget, true);
        else {
            int target = anchor ? anchor->y()-offset : freeze.scrollPos;
            if (target < 0 && preceding) target = preceding->y()-previousOffset;
            scroll_->verticalScrollBar()->setValue(target);
        }
    };
    clearContent();
    populateComponents_();
    assetSyncers_.push_back(populateComponents_);
    layoutSignature_ = signature;

    const auto selected = services_.selectedEntity();
    if (!selected.has_value())
    {
        auto* emptyCard = new QFrame(content_);
        emptyCard->setProperty("inspectorCard", true);
        auto* emptyLayout = new QVBoxLayout(emptyCard);
        emptyLayout->setContentsMargins(12, 18, 12, 18);
        emptyLayout->setSpacing(8);

        auto* emptyIcon = new QLabel(emptyCard);
        emptyIcon->setAlignment(Qt::AlignCenter);
        emptyIcon->setPixmap(Arc::Editor::Icons::pixmap(
            Arc::Editor::Icons::Id::Entity,
            24,
            Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::textMuted)));
        emptyLayout->addWidget(emptyIcon);

        auto* empty = new QLabel(Arc::Editor::I18n::translate("Select an entity in Hierarchy"), emptyCard);
        empty->setProperty("muted", true);
        empty->setAlignment(Qt::AlignCenter);
        empty->setWordWrap(true);
        emptyLayout->addWidget(empty);

        contentLayout_->insertWidget(cardIndex_++,emptyCard);
        contentLayout_->addStretch(1);
        return;
    }

    const Arc::Scene::Entity entity = *selected;
    if (!reuseCard("header"))
    {
        auto* headerCard = new QFrame(content_);
        headerCard->setProperty("inspectorCard", true);
        auto* headerVLayout = new QVBoxLayout(headerCard);
        headerVLayout->setContentsMargins(8, 8, 8, 8);
        headerVLayout->setSpacing(4);

        auto* headerRow = new QHBoxLayout();
        headerRow->setContentsMargins(0, 0, 0, 0);
        headerRow->setSpacing(6);

        auto* entityIcon = new QLabel(headerCard);
        entityIcon->setFixedSize(20, 20);
        entityIcon->setAlignment(Qt::AlignCenter);
        entityIcon->setObjectName("InspectorEntityIcon");
        entityIcon->setPixmap(inspectorEntityPixmap(services_.editScene(), entity));
        headerRow->addWidget(entityIcon);

        auto* nameEdit = new QLineEdit(
            QString::fromStdString(std::string(services_.editScene().entityName(entity))),
            headerCard);
        nameEdit->setEnabled(services_.isEditing());
        nameEdit->setPlaceholderText(Arc::Editor::I18n::translate("Entity name"));
        headerRow->addWidget(nameEdit, 1);

        if (services_.selectedEntities().size() > 1)
        {
            nameEdit->setEnabled(false);
            auto* countBadge = new QLabel(
                QStringLiteral("%1").arg(services_.selectedEntities().size()),
                headerCard);
            countBadge->setProperty("badge", "ai");
            headerRow->addWidget(countBadge);
        }
        headerVLayout->addLayout(headerRow);

        if (services_.selectedEntities().size() > 1)
        {
            auto* multiLabel = new QLabel(
                QString(Arc::Editor::I18n::translate("%1 entities selected; common fields below (Mixed values may differ)"))
                    .arg(services_.selectedEntities().size()),
                headerCard);
            multiLabel->setProperty("muted", true);
            multiLabel->setWordWrap(true);
            headerVLayout->addWidget(multiLabel);
        }
        connect(nameEdit, &QLineEdit::editingFinished, this, [this, entity, nameEdit]() {
            const std::string name = nameEdit->text().trimmed().toStdString();
            if (services_.editScene().isAlive(entity)
                && services_.editScene().entityName(entity) != name)
            {
                suppressNextSceneRefresh_ = true;
                const bool changed = services_.executeCommand(
                    std::make_unique<Arc::Editor::RenameEntityCommand>(entity, name));
                if (!changed)
                    suppressNextSceneRefresh_ = false;
            }
        });
        valueSyncers_.push_back([this, entity, nameEdit]() {
            if (!services_.editScene().isAlive(entity))
                return;
            const QString target = QString::fromStdString(std::string(services_.editScene().entityName(entity)));
            if (nameEdit->text() == target)
                return;
            const QSignalBlocker blocker(nameEdit);
            nameEdit->setText(target);
        });

        finishCard("header",headerCard);
    }
    else if (auto* icon = cards_.at("header").widget->findChild<QLabel*>("InspectorEntityIcon"))
        icon->setPixmap(inspectorEntityPixmap(services_.editScene(), entity));

    for (const auto& component : Arc::Editor::ReflectionRegistry::components())
    {
        if(component.id=="Script")continue;
        if (!component.contains(services_.editScene(), entity))
            continue;
        if (!std::all_of(services_.selectedEntities().begin(),services_.selectedEntities().end(),[&](auto e){return component.contains(services_.editScene(),e);})) continue;

        const std::string sectionKey = "builtin:" + component.id;
        if (reuseCard(sectionKey)) continue;
        auto* group = new CollapsibleGroupBox(
            Arc::Editor::I18n::displayName(component.displayName),
            collapsedSections_.contains(sectionKey),
            [this, sectionKey](bool collapsed) {
                if (collapsed) collapsedSections_.insert(sectionKey);
                else collapsedSections_.erase(sectionKey);
            },
            content_);
        auto* groupLayout = group->bodyLayout();
        auto* form = new QFormLayout();
        configureInspectorForm(form);
        if (component.id == "Transform")
        {
            auto* spaceCombo = new QComboBox(group->bodyWidget());
            spaceCombo->setObjectName("InspectorTransformSpace");
            Arc::Editor::Theme::configureComboBox(spaceCombo);
            spaceCombo->addItem(Arc::Editor::I18n::translate("Local (Parent)"), static_cast<int>(Arc::Scene::TransformSpace::Local));
            spaceCombo->addItem(Arc::Editor::I18n::translate("World (Scene)"), static_cast<int>(Arc::Scene::TransformSpace::World));
            spaceCombo->setToolTip(Arc::Editor::I18n::translate("Switch inspector coordinate space (independent of viewport Gizmo orientation)"));
            spaceCombo->setCurrentIndex(currentTransformSpace_ == Arc::Scene::TransformSpace::World ? 1 : 0);
            spaceCombo->setMinimumWidth(0);
            spaceCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            form->addRow(new ElidedPropertyLabel(Arc::Editor::I18n::translate("Space"), group->bodyWidget()), spaceCombo);

            constexpr char axisChars[3] = {'X', 'Y', 'Z'};
            constexpr const char* axisProps[3] = {"x", "y", "z"};
            const auto makeVec3Row = [&](const char* objectName, std::array<QDoubleSpinBox*, 3>& outSpins) -> QWidget* {
                auto* row = new QWidget(group->bodyWidget());
                row->setObjectName(QString::fromLatin1(objectName));
                row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                auto* layout = new QHBoxLayout(row);
                layout->setContentsMargins(0, 0, 0, 0);
                layout->setSpacing(3);
                layout->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
                for (std::size_t i = 0; i < 3; ++i)
                {
                    outSpins[i] = makeFloatSpin(row, 0.0F);
                    layout->addWidget(makeAxisSpinCell(row, axisChars[i], axisProps[i], outSpins[i]), 1);
                }
                return row;
            };

            std::array<QDoubleSpinBox*, 3> posSpins{};
            std::array<QDoubleSpinBox*, 3> rotSpins{};
            std::array<QDoubleSpinBox*, 3> scaleSpins{};
            auto* posLabel = new ElidedPropertyLabel(Arc::Editor::I18n::translate("Position XYZ"), group->bodyWidget());
            auto* rotLabel = new ElidedPropertyLabel(Arc::Editor::I18n::translate("Rotation XYZ (degrees)"), group->bodyWidget());
            auto* scaleLabel = new ElidedPropertyLabel(Arc::Editor::I18n::translate("Scale XYZ"), group->bodyWidget());
            form->addRow(posLabel, makeVec3Row("Transform_translation3D", posSpins));
            form->addRow(rotLabel, makeVec3Row("Transform_eulerDegrees", rotSpins));
            form->addRow(scaleLabel, makeVec3Row("Transform_scale3D", scaleSpins));
            groupLayout->addLayout(form);

            auto* statusLabel = new QLabel(group->bodyWidget());
            statusLabel->setObjectName("TransformSpaceStatus");
            statusLabel->setWordWrap(true);
            statusLabel->setProperty("warningBanner", true);
            statusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
            statusLabel->setVisible(false);
            groupLayout->addWidget(statusLabel);

            const auto syncTransformUi = [this, posSpins, rotSpins, scaleSpins, posLabel, rotLabel, scaleLabel, statusLabel]() {
                const auto& selList = services_.selectedEntities();
                if (selList.empty())
                    return;
                const auto& scene = services_.editScene();
                std::vector<Arc::Scene::TransformSpaceRead> reads;
                reads.reserve(selList.size());
                Arc::Scene::TransformSpaceError posErr = Arc::Scene::TransformSpaceError::None;
                Arc::Scene::TransformSpaceError basisErr = Arc::Scene::TransformSpaceError::None;
                for (const auto e : selList)
                {
                    if (!scene.isAlive(e) || !scene.hasComponent<Arc::Scene::TransformComponent>(e))
                        return;
                    const auto r = Arc::Editor::inspectEntityTransform(scene, e, currentTransformSpace_);
                    if (posErr == Arc::Scene::TransformSpaceError::None && r.positionEditError != Arc::Scene::TransformSpaceError::None)
                        posErr = r.positionEditError;
                    if (basisErr == Arc::Scene::TransformSpaceError::None && r.basisEditError != Arc::Scene::TransformSpaceError::None)
                        basisErr = r.basisEditError;
                    reads.push_back(r);
                }
                const auto& first = reads.front();
                const bool posMixed = std::any_of(reads.begin() + 1, reads.end(), [&](const auto& r) {
                    return r.fields.position != first.fields.position;
                });
                const bool rotMixed = std::any_of(reads.begin() + 1, reads.end(), [&](const auto& r) {
                    return r.fields.rotation != first.fields.rotation;
                });
                const bool scaleMixed = std::any_of(reads.begin() + 1, reads.end(), [&](const auto& r) {
                    return r.fields.scale != first.fields.scale;
                });
                posLabel->setText(Arc::Editor::I18n::translate("Position XYZ") + (posMixed ? Arc::Editor::I18n::translate(" (Mixed)") : QString{}));
                rotLabel->setText(Arc::Editor::I18n::translate("Rotation XYZ (degrees)") + (rotMixed ? Arc::Editor::I18n::translate(" (Mixed)") : QString{}));
                scaleLabel->setText(Arc::Editor::I18n::translate("Scale XYZ") + (scaleMixed ? Arc::Editor::I18n::translate(" (Mixed)") : QString{}));

                const bool posEditable = services_.isEditing() && posErr == Arc::Scene::TransformSpaceError::None;
                const bool basisEditable = services_.isEditing() && basisErr == Arc::Scene::TransformSpaceError::None;

                const auto applySpins = [](const std::array<QDoubleSpinBox*, 3>& spins, const std::optional<glm::vec3>& val, const bool editable) {
                    for (std::size_t i = 0; i < 3; ++i)
                    {
                        const QSignalBlocker b(spins[i]);
                        if (val.has_value())
                        {
                            if (!spins[i]->specialValueText().isEmpty())
                                spins[i]->setSpecialValueText(QString{});
                            const double target = static_cast<double>((*val)[static_cast<glm::length_t>(i)]);
                            if (std::abs(spins[i]->value() - target) > 1e-6)
                                spins[i]->setValue(target);
                        }
                        else
                        {
                            spins[i]->setSpecialValueText(QStringLiteral("—"));
                            spins[i]->setValue(spins[i]->minimum());
                        }
                        spins[i]->setEnabled(editable);
                    }
                };

                std::optional<glm::vec3> rotDeg;
                if (first.fields.rotation.has_value())
                    rotDeg = glm::degrees(glm::eulerAngles(glm::normalize(*first.fields.rotation)));
                applySpins(posSpins, first.fields.position, posEditable);
                applySpins(rotSpins, rotDeg, basisEditable);
                applySpins(scaleSpins, first.fields.scale, basisEditable);

                QString msg;
                if (posErr != Arc::Scene::TransformSpaceError::None)
                    msg = Arc::Editor::transformSpaceErrorText(posErr);
                if (basisErr != Arc::Scene::TransformSpaceError::None && basisErr != posErr)
                {
                    const QString bMsg = Arc::Editor::transformSpaceErrorText(basisErr);
                    if (!bMsg.isEmpty())
                        msg = msg.isEmpty() ? bMsg : (msg + QStringLiteral("\n") + bMsg);
                }
                if (msg.isEmpty() && !transformSpaceLastError_.isEmpty())
                    msg = transformSpaceLastError_;

                statusLabel->setText(msg);
                statusLabel->setVisible(!msg.isEmpty());
            };

            const auto commitTransformField = [this, posSpins, rotSpins, scaleSpins, syncTransformUi](const int fieldKind, const int editedAxis) {
                if (!services_.isEditing())
                    return;
                const auto& selList = services_.selectedEntities();
                if (selList.empty())
                    return;
                const auto& scene = services_.editScene();
                std::vector<Arc::Editor::EntityTransformSpaceEdit> edits;
                edits.reserve(selList.size());
                const bool single = (selList.size() == 1);
                for (const auto e : selList)
                {
                    if (!scene.isAlive(e) || !scene.hasComponent<Arc::Scene::TransformComponent>(e))
                        continue;
                    const auto read = Arc::Editor::inspectEntityTransform(scene, e, currentTransformSpace_);
                    Arc::Editor::EntityTransformSpaceEdit edit;
                    edit.entity = e;
                    edit.space = currentTransformSpace_;
                    if (fieldKind == 0)
                    {
                        glm::vec3 v = read.fields.position.value_or(glm::vec3(0.0F));
                        if (single)
                            v = {static_cast<float>(posSpins[0]->value()), static_cast<float>(posSpins[1]->value()), static_cast<float>(posSpins[2]->value())};
                        else
                            v[editedAxis] = static_cast<float>(posSpins[static_cast<std::size_t>(editedAxis)]->value());
                        edit.fields.position = v;
                    }
                    else if (fieldKind == 1)
                    {
                        glm::vec3 deg = read.fields.rotation.has_value()
                            ? glm::degrees(glm::eulerAngles(glm::normalize(*read.fields.rotation)))
                            : glm::vec3(0.0F);
                        if (single)
                            deg = {static_cast<float>(rotSpins[0]->value()), static_cast<float>(rotSpins[1]->value()), static_cast<float>(rotSpins[2]->value())};
                        else
                            deg[editedAxis] = static_cast<float>(rotSpins[static_cast<std::size_t>(editedAxis)]->value());
                        const glm::vec3 a = glm::radians(deg);
                        edit.fields.rotation = glm::normalize(
                            glm::angleAxis(a.z, glm::vec3(0.0F, 0.0F, 1.0F))
                            * glm::angleAxis(a.y, glm::vec3(0.0F, 1.0F, 0.0F))
                            * glm::angleAxis(a.x, glm::vec3(1.0F, 0.0F, 0.0F)));
                    }
                    else
                    {
                        glm::vec3 v = read.fields.scale.value_or(glm::vec3(1.0F));
                        if (single)
                            v = {static_cast<float>(scaleSpins[0]->value()), static_cast<float>(scaleSpins[1]->value()), static_cast<float>(scaleSpins[2]->value())};
                        else
                            v[editedAxis] = static_cast<float>(scaleSpins[static_cast<std::size_t>(editedAxis)]->value());
                        edit.fields.scale = v;
                    }
                    edits.push_back(edit);
                }
                if (edits.empty())
                    return;

                auto failure = std::make_shared<Arc::Editor::TransformSpaceFailure>();
                const bool ok = services_.executeCommand(
                    std::make_unique<Arc::Editor::TransformSpaceCommand>(services_, std::move(edits), failure));
                if (ok)
                {
                    transformSpaceLastError_.clear();
    animatorLastError_.clear();
                }
                else if (failure->error != Arc::Scene::TransformSpaceError::None
                    && failure->error != Arc::Scene::TransformSpaceError::NoChange)
                {
                    transformSpaceLastError_ = Arc::Editor::transformSpaceErrorText(failure->error);
                }
                syncTransformUi();
            };

            for (int i = 0; i < 3; ++i)
            {
                connect(posSpins[static_cast<std::size_t>(i)], &QDoubleSpinBox::editingFinished, this, [commitTransformField, posSpin = posSpins[static_cast<std::size_t>(i)], i]() {
                    if (posSpin->isEnabled())
                        commitTransformField(0, i);
                });
                connect(rotSpins[static_cast<std::size_t>(i)], &QDoubleSpinBox::editingFinished, this, [commitTransformField, rotSpin = rotSpins[static_cast<std::size_t>(i)], i]() {
                    if (rotSpin->isEnabled())
                        commitTransformField(1, i);
                });
                connect(scaleSpins[static_cast<std::size_t>(i)], &QDoubleSpinBox::editingFinished, this, [commitTransformField, scaleSpin = scaleSpins[static_cast<std::size_t>(i)], i]() {
                    if (scaleSpin->isEnabled())
                        commitTransformField(2, i);
                });
            }

            connect(spaceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, spaceCombo, syncTransformUi](const int idx) {
                if (idx < 0)
                    return;
                const auto space = static_cast<Arc::Scene::TransformSpace>(spaceCombo->itemData(idx).toInt());
                if (space == currentTransformSpace_)
                    return;
                currentTransformSpace_ = space;
                transformSpaceLastError_.clear();
    animatorLastError_.clear();
                syncTransformUi();
            });

            syncTransformUi();
            valueSyncers_.push_back(syncTransformUi);
            finishCard(sectionKey, group);
            continue;
        }
        if (Arc::Editor::LightingUi::handles(component.id)) {
            delete form;
            auto* card = new Arc::Editor::LightingUi::Card<Arc::Scene::LightComponent>(services_,entity);
            groupLayout->addWidget(card);
            group->setRemove(services_, entity, [card]{ card->removeComponent(); });
            valueSyncers_.push_back([card]{card->reconcile();});
            assetSyncers_.push_back([card]{card->reconcile(true);});
            finishCard(sectionKey, group);
            continue;
        }
        const void* instance = component.read(services_.editScene(), entity);
        for (const auto& property : component.properties)
        {
            if (component.id=="MeshRenderer" && property.id=="materials") continue;
            if (component.id == "Sprite")
            {
                if (property.id == "billboard")
                {
                    auto* fields = new SpriteProjectionFields(services_, group->bodyWidget());
                    form->addRow(fields);
                    valueSyncers_.push_back([fields] { fields->sync(); });
                    continue;
                }
                if (property.id == "castShadows" || property.id == "receiveShadows" ||
                    property.id == "billboardLock" || property.id == "billboardAxis")
                    continue;
            }
            if(component.id=="Transform") {
                const bool spatial=property.id=="translation3D" || property.id=="scale3D" || property.id=="eulerDegrees";
                if(!spatial)continue;
            }
            if(component.id=="RigidBody3D" && property.id=="planeDepth"
                && !services_.editScene().getComponent<Arc::Scene::RigidBody3DComponent>(entity).planar)continue;
            if (component.id == "Collider3D")
            {
                const bool appliesToAll = std::all_of(
                    services_.selectedEntities().begin(),
                    services_.selectedEntities().end(),
                    [&](const auto e) {
                        return Arc::Editor::collider3DPropertyApplies(
                            services_.editScene().getComponent<Arc::Scene::Collider3DComponent>(e),
                            property.id);
                    });
                if (!appliesToAll)
                    continue;
            }
            if (component.id == "BoxCollider2D")
            {
                const bool appliesToAll = std::all_of(
                    services_.selectedEntities().begin(),
                    services_.selectedEntities().end(),
                    [&](const auto e) {
                        return Arc::Editor::collider2DPropertyApplies(
                            services_.editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(e),
                            property.id);
                    });
                if (!appliesToAll)
                    continue;
            }
            if (component.id == "CharacterController")
            {
                const bool appliesToAll = std::all_of(
                    services_.selectedEntities().begin(),
                    services_.selectedEntities().end(),
                    [&](const auto e) {
                        return Arc::Editor::characterControllerPropertyApplies(
                            services_.editScene().getComponent<Arc::Scene::CharacterControllerComponent>(e),
                            property.id);
                    });
                if (!appliesToAll)
                    continue;
            }
            if (component.id == "Animator")
            {
                const bool appliesToAll = std::all_of(
                    services_.selectedEntities().begin(),
                    services_.selectedEntities().end(),
                    [&](const auto e) {
                        const auto& anim = services_.editScene().getComponent<Arc::Scene::AnimatorComponent>(e);
                        const auto* rec = anim.animationAsset.isValid() ? assets_.find(anim.animationAsset) : nullptr;
                        const auto boundType = (rec != nullptr && rec->status != Arc::Assets::AssetImportStatus::Missing)
                            ? rec->type
                            : Arc::Assets::AssetType::Unknown;
                        return Arc::Assets::animatorFieldApplies(boundType, property.id);
                    });
                if (!appliesToAll)
                    continue;
            }
            const auto initial=property.read(instance);
            const bool mixed=std::any_of(services_.selectedEntities().begin(),services_.selectedEntities().end(),[&](auto e){return property.read(component.read(services_.editScene(),e))!=initial;});
            const QString labelText = Arc::Editor::I18n::displayName(property.displayName)
                + (mixed ? Arc::Editor::I18n::translate(" (Mixed)") : QString{});
            auto* propLabel = new ElidedPropertyLabel(labelText, group->bodyWidget());
            const QString rawName = QString::fromStdString(property.displayName);
            if (rawName != labelText)
                propLabel->setToolTip(labelText + QStringLiteral(" — ") + rawName);
            form->addRow(
                propLabel,
                createPropertyEditor(entity, component, property, property.read(instance), group->bodyWidget()));
        }
        if (component.id == "Script" && services_.selectedEntities().size()==1)
            addScriptParameterEditors(entity, *form);
        groupLayout->addLayout(form);
        if (component.id == "Collider3D")
        {
            const auto& firstCol = services_.editScene().getComponent<Arc::Scene::Collider3DComponent>(entity);
            const bool sameShape = std::all_of(
                services_.selectedEntities().begin(),
                services_.selectedEntities().end(),
                [&](const auto e) {
                    return services_.editScene().getComponent<Arc::Scene::Collider3DComponent>(e).shape == firstCol.shape;
                });
            const QString hintText = sameShape
                ? Arc::Editor::I18n::translate(Arc::Editor::collider3DGeometryHint(firstCol).data())
                : Arc::Editor::I18n::translate("Mixed collider shapes selected; showing only shared properties.");
            auto* geomInfo = new QLabel(hintText, group->bodyWidget());
            geomInfo->setObjectName("Collider3DGeometryInfo");
            geomInfo->setWordWrap(true);
            geomInfo->setProperty("muted", true);
            geomInfo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
            groupLayout->addWidget(geomInfo);
        }
        if (services_.selectedEntities().size() == 1
            && (component.id == "RigidBody3D" || component.id == "RigidBody2D"))
        {
            const auto& scene = services_.editScene();
            const auto backend = component.id == "RigidBody3D"
                ? Arc::Scene::PhysicsBackend::Jolt
                : Arc::Scene::PhysicsBackend::Box2D;
            const bool hasOwnCollider = component.id == "RigidBody3D"
                ? scene.hasComponent<Arc::Scene::Collider3DComponent>(entity)
                : scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(entity);
            const std::size_t childColliderCount = countAttachedChildColliders(scene, entity, backend);
            if (!hasOwnCollider)
            {
                const QString text = childColliderCount > 0
                    ? QString(Arc::Editor::I18n::translate("Compound body using %1 child collider(s)."))
                          .arg(static_cast<qulonglong>(childColliderCount))
                    : Arc::Editor::I18n::translate("No collision shapes attached. Body simulates motion without collisions or queries.");
                auto* info = new QLabel(text, group->bodyWidget());
                info->setObjectName(QString::fromStdString(component.id + "MissingCollider"));
                info->setProperty("muted", true);
                info->setWordWrap(true);
                groupLayout->addWidget(info);
            }
            else if (childColliderCount > 0)
            {
                auto* info = new QLabel(
                    QString(Arc::Editor::I18n::translate("Compound body: self + %1 child collider(s)."))
                        .arg(static_cast<qulonglong>(childColliderCount)),
                    group->bodyWidget());
                info->setProperty("muted", true);
                info->setWordWrap(true);
                groupLayout->addWidget(info);
            }
        }
        if (services_.selectedEntities().size() == 1
            && (component.id == "Collider3D" || component.id == "BoxCollider2D"))
        {
            const auto& scene = services_.editScene();
            const auto backend = component.id == "Collider3D"
                ? Arc::Scene::PhysicsBackend::Jolt
                : Arc::Scene::PhysicsBackend::Box2D;
            std::string attachError;
            const auto attached = Arc::Physics::resolveColliderAttachment(scene, entity, backend, attachError);
            auto* ownerLabel = new QLabel(group->bodyWidget());
            ownerLabel->setObjectName("PhysicsAttachmentOwner");
            ownerLabel->setWordWrap(true);
            if (attached.has_value())
            {
                ownerLabel->setProperty("muted", true);
                if (attached->body != entity)
                {
                    const QString parentName = QString::fromStdString(std::string(scene.entityName(attached->body)));
                    const QString shortId = QString::fromStdString(attached->body.id.toString().substr(0, 8));
                    ownerLabel->setText(
                        QString(Arc::Editor::I18n::translate("Attached to parent rigid body: %1 [%2]"))
                            .arg(parentName, shortId));
                }
                else
                {
                    const bool hasOwnBody = component.id == "Collider3D"
                        ? scene.hasComponent<Arc::Scene::RigidBody3DComponent>(entity)
                        : scene.hasComponent<Arc::Scene::RigidBody2DComponent>(entity);
                    ownerLabel->setText(hasOwnBody
                        ? Arc::Editor::I18n::translate("Attached to this entity's rigid body.")
                        : Arc::Editor::I18n::translate("Standalone static collider on this root entity."));
                }
            }
            else
            {
                ownerLabel->setProperty("warningBanner", true);
                ownerLabel->setText(
                    QString(Arc::Editor::I18n::translate("Invalid physics attachment: %1"))
                        .arg(QString::fromStdString(attachError)));
            }
            groupLayout->addWidget(ownerLabel);
        }

        if (component.id != "Transform")
        {
            const bool isSingle = services_.selectedEntities().size() == 1;
            const bool showGenerateInCollider3D = isSingle && component.id == "Collider3D";
            if (showGenerateInCollider3D)
            {
                auto* generateRow = new QHBoxLayout();
                generateRow->setContentsMargins(0, 2, 0, 0);
                generateRow->setSpacing(4);
                auto* generateBtn = new QPushButton(
                    Arc::Editor::I18n::translate("Generate from Model..."),
                    group->bodyWidget());
                generateBtn->setObjectName("Collider3DGenerateFromModel");
                generateBtn->setIcon(Arc::Editor::Icons::icon(
                    Arc::Editor::Icons::Id::Cube3D, 13, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentPrimary)));
                generateBtn->setIconSize(QSize(13, 13));
                generateBtn->setMinimumWidth(0);
                generateBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                generateBtn->setEnabled(services_.isEditing() && isSingle && static_cast<bool>(modelCollisionHandler_));
                connect(generateBtn, &QPushButton::clicked, this, [this, entity]() {
                    if (modelCollisionHandler_)
                        modelCollisionHandler_(entity);
                });
                generateRow->addWidget(generateBtn, 1);
                auto* editColliderBtn = new QPushButton(
                    Arc::Editor::I18n::translate("Edit Collider"),
                    group->bodyWidget());
                editColliderBtn->setObjectName("Collider3DEditHandles");
                editColliderBtn->setCheckable(true);
                editColliderBtn->setMinimumWidth(0);
                editColliderBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                editColliderBtn->setChecked(colliderEditTarget_ == Arc::Editor::ColliderEditTarget::Collider3D);
                editColliderBtn->setEnabled(services_.isEditing() && isSingle && static_cast<bool>(colliderEditTargetHandler_));
                connect(editColliderBtn, &QPushButton::toggled, this, [this](const bool checked) {
                    const auto next = checked
                        ? Arc::Editor::ColliderEditTarget::Collider3D
                        : (colliderEditTarget_ == Arc::Editor::ColliderEditTarget::Collider3D
                            ? Arc::Editor::ColliderEditTarget::None
                            : colliderEditTarget_);
                    if (colliderEditTarget_ == next)
                        return;
                    setColliderEditTarget(next);
                    if (colliderEditTargetHandler_)
                        colliderEditTargetHandler_(next);
                });
                generateRow->addWidget(editColliderBtn, 1);
                groupLayout->addLayout(generateRow);
            }
            if (isSingle && component.id == "BoxCollider2D")
            {
                const auto& col2d = services_.editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(entity);
                if (col2d.shape == 1 || col2d.shape == 2)
                {
                    std::string roundErr;
                    if (!Arc::Physics::roundCollider2DGeometry(col2d, services_.editScene().worldTransform(entity), roundErr).has_value())
                    {
                        auto* warn = new QLabel(
                            Arc::Editor::I18n::translate(roundErr.c_str()),
                            group->bodyWidget());
                        warn->setObjectName("BoxCollider2DGeometryError");
                        warn->setProperty("warningBanner", true);
                        warn->setWordWrap(true);
                        warn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
                        groupLayout->addWidget(warn);
                    }
                }
                auto* row = new QHBoxLayout();
                row->setContentsMargins(0, 2, 0, 0);
                row->setSpacing(4);
                auto* editBtn = new QPushButton(
                    Arc::Editor::I18n::translate("Edit Collider"),
                    group->bodyWidget());
                editBtn->setObjectName("BoxCollider2DEditHandles");
                editBtn->setCheckable(true);
                editBtn->setChecked(colliderEditTarget_ == Arc::Editor::ColliderEditTarget::BoxCollider2D);
                editBtn->setEnabled(services_.isEditing() && isSingle && static_cast<bool>(colliderEditTargetHandler_));
                connect(editBtn, &QPushButton::toggled, this, [this](const bool checked) {
                    const auto next = checked
                        ? Arc::Editor::ColliderEditTarget::BoxCollider2D
                        : (colliderEditTarget_ == Arc::Editor::ColliderEditTarget::BoxCollider2D
                            ? Arc::Editor::ColliderEditTarget::None
                            : colliderEditTarget_);
                    if (colliderEditTarget_ == next)
                        return;
                    setColliderEditTarget(next);
                    if (colliderEditTargetHandler_)
                        colliderEditTargetHandler_(next);
                });
                row->addWidget(editBtn);
                row->addStretch(1);
                groupLayout->addLayout(row);
            }
            if (isSingle && component.id == "CharacterController")
            {
                auto* row = new QHBoxLayout();
                row->setContentsMargins(0, 2, 0, 0);
                row->setSpacing(4);
                auto* editBtn = new QPushButton(
                    Arc::Editor::I18n::translate("Edit Collider"),
                    group->bodyWidget());
                editBtn->setObjectName("CharacterControllerEditHandles");
                editBtn->setCheckable(true);
                editBtn->setChecked(colliderEditTarget_ == Arc::Editor::ColliderEditTarget::CharacterController);
                editBtn->setEnabled(services_.isEditing() && isSingle && static_cast<bool>(colliderEditTargetHandler_));
                connect(editBtn, &QPushButton::toggled, this, [this](const bool checked) {
                    const auto next = checked
                        ? Arc::Editor::ColliderEditTarget::CharacterController
                        : (colliderEditTarget_ == Arc::Editor::ColliderEditTarget::CharacterController
                            ? Arc::Editor::ColliderEditTarget::None
                            : colliderEditTarget_);
                    if (colliderEditTarget_ == next)
                        return;
                    setColliderEditTarget(next);
                    if (colliderEditTargetHandler_)
                        colliderEditTargetHandler_(next);
                });
                row->addWidget(editBtn);
                row->addStretch(1);
                groupLayout->addLayout(row);
            }
            if (isSingle && component.id == "MeshRenderer")
            {
                const auto& mr = services_.editScene().getComponent<Arc::Scene::MeshRendererComponent>(entity);
                const auto* meshRec = mr.meshAsset.isValid() ? assets_.find(mr.meshAsset) : nullptr;
                const bool knownOrdinary = (meshRec != nullptr && meshRec->type == Arc::Assets::AssetType::Mesh && !mr.skeletonOwner.isValid());
                const bool maybeSkinned = !knownOrdinary && (mr.meshAsset.isValid() || mr.skeletonOwner.isValid());

                std::shared_ptr<const Arc::Assets::ModelAsset> modelSnap;
                if (maybeSkinned && modelSnapshotProvider_ && mr.meshAsset.isValid())
                    modelSnap = modelSnapshotProvider_(mr.meshAsset);

                bool showSkinBindingBar = false;
                Arc::Animation::SkinBindingInfo bindInfo{};
                if (modelSnap)
                {
                    bindInfo = Arc::Animation::inspectSkinBinding(services_.editScene(), entity, *modelSnap);
                    showSkinBindingBar = (bindInfo.status != Arc::Animation::SkinBindingStatus::OrdinaryMesh);
                }
                else if (meshRec != nullptr && meshRec->type == Arc::Assets::AssetType::SkinnedMesh)
                {
                    showSkinBindingBar = true;
                    if (!mr.skeletonOwner.isValid())
                    {
                        bindInfo.status = Arc::Animation::SkinBindingStatus::Unbound;
                    }
                    else
                    {
                        const Arc::Scene::Entity ownerEnt{mr.skeletonOwner};
                        bindInfo.owner = ownerEnt;
                        bindInfo.status = (services_.editScene().isAlive(ownerEnt)
                            && services_.editScene().hasComponent<Arc::Scene::SkeletonComponent>(ownerEnt))
                            ? Arc::Animation::SkinBindingStatus::Bound
                            : Arc::Animation::SkinBindingStatus::InvalidOwner;
                    }
                }
                else if (mr.skeletonOwner.isValid())
                {
                    showSkinBindingBar = true;
                    bindInfo.status = Arc::Animation::SkinBindingStatus::MissingMesh;
                    bindInfo.owner = Arc::Scene::Entity{mr.skeletonOwner};
                }

                if (showSkinBindingBar)
                {
                    using Status = Arc::Animation::SkinBindingStatus;
                    QString statusText;
                    bool isWarn = (bindInfo.status != Status::Bound);
                    switch (bindInfo.status)
                    {
                    case Status::Bound:
                    {
                        const QString ownerName = services_.editScene().isAlive(bindInfo.owner)
                            ? QString::fromUtf8(services_.editScene().entityName(bindInfo.owner).data(),
                                                static_cast<qsizetype>(services_.editScene().entityName(bindInfo.owner).size()))
                            : QString::fromStdString(bindInfo.owner.id.toString());
                        statusText = QString(Arc::Editor::I18n::translate("Skeleton Owner: %1 (Bound)")).arg(ownerName);
                        break;
                    }
                    case Status::Unbound:
                        statusText = Arc::Editor::I18n::translate("Skeleton Owner: Unbound (select a character)");
                        break;
                    case Status::InvalidOwner:
                        statusText = Arc::Editor::I18n::translate("Skeleton Owner: Invalid / Missing Owner");
                        break;
                    case Status::Incompatible:
                        statusText = Arc::Editor::I18n::translate("Skeleton Owner: Incompatible Skeleton");
                        break;
                    case Status::MissingMesh:
                        statusText = Arc::Editor::I18n::translate("Skeleton Owner: Missing Skinned Mesh");
                        break;
                    case Status::OrdinaryMesh:
                        break;
                    }

                    auto* ownerLabel = new QLabel(statusText, group->bodyWidget());
                    ownerLabel->setObjectName("MeshSkeletonOwner");
                    ownerLabel->setWordWrap(true);
                    ownerLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
                    if (isWarn)
                        ownerLabel->setProperty("warningBanner", true);
                    else
                        ownerLabel->setProperty("muted", true);
                    groupLayout->addWidget(ownerLabel);

                    auto* bindRow = new QHBoxLayout();
                    bindRow->setContentsMargins(0, 2, 0, 0);
                    bindRow->setSpacing(4);

                    auto* bindBtn = new QPushButton(
                        Arc::Editor::I18n::translate("Bind to Character..."),
                        group->bodyWidget());
                    bindBtn->setObjectName("MeshSkeletonBind");
                    bindBtn->setMinimumWidth(0);
                    bindBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                    bindBtn->setToolTip(bindBtn->text());
                    bindBtn->setEnabled(services_.isEditing() && (static_cast<bool>(modelSnap) || mr.skeletonOwner.isValid()));
                    const Arc::Core::Uuid capturedMeshAsset = mr.meshAsset;
                    const Arc::Core::Uuid capturedDocId = services_.documentId();
                    const std::size_t capturedDocGen = services_.documentGeneration();
                    connect(bindBtn, &QPushButton::clicked, this, [this, entity, capturedMeshAsset, capturedDocId, capturedDocGen, modelSnap, bindBtn]() {
                        QTimer::singleShot(0, this, [this, entity, capturedMeshAsset, capturedDocId, capturedDocGen, modelSnap, btnPtr = QPointer<QPushButton>(bindBtn)]() {
                            if (!services_.isEditing()
                                || (sessionCheckHandler_ && !sessionCheckHandler_())
                                || services_.documentId() != capturedDocId
                                || services_.documentGeneration() != capturedDocGen
                                || !services_.editScene().isAlive(entity)
                                || !services_.editScene().hasComponent<Arc::Scene::MeshRendererComponent>(entity))
                            {
                                return;
                            }
                            const auto& curMr = services_.editScene().getComponent<Arc::Scene::MeshRendererComponent>(entity);
                            if (curMr.meshAsset != capturedMeshAsset)
                                return;

                            QMenu menu(this);
                            const auto& scene = services_.editScene();
                            const Arc::Animation::SkinnedMesh* skinBinding = nullptr;
                            if (modelSnap)
                            {
                                const auto it = std::ranges::find(modelSnap->skinnedMeshes, capturedMeshAsset, &Arc::Animation::SkinnedMesh::id);
                                if (it != modelSnap->skinnedMeshes.end())
                                    skinBinding = &(*it);
                            }

                            int compatibleCount = 0;
                            if (modelSnap && skinBinding != nullptr)
                            {
                                for (const auto cand : scene.borrowEntities())
                                {
                                    if (!scene.isAlive(cand) || !scene.hasComponent<Arc::Scene::SkeletonComponent>(cand))
                                        continue;
                                    if (!Arc::Animation::acceptsSkin(scene, cand, *modelSnap, *skinBinding))
                                        continue;
                                    ++compatibleCount;
                                    const std::string_view nameView = scene.entityName(cand);
                                    const QString label = QString::fromUtf8(nameView.data(), static_cast<qsizetype>(nameView.size()));
                                    QAction* act = menu.addAction(label);
                                    act->setCheckable(true);
                                    act->setChecked(curMr.skeletonOwner == cand.id);
                                    connect(act, &QAction::triggered, this, [this, entity, cand, capturedMeshAsset, capturedDocId, capturedDocGen, modelSnap]() {
                                        if (!services_.isEditing()
                                            || (sessionCheckHandler_ && !sessionCheckHandler_())
                                            || services_.documentId() != capturedDocId
                                            || services_.documentGeneration() != capturedDocGen)
                                        {
                                            return;
                                        }
                                        static_cast<void>(services_.executeCommand(
                                            std::make_unique<Arc::Editor::SetSkeletonOwnerCommand>(
                                                entity, cand, capturedMeshAsset, modelSnap.get())));
                                    });
                                }
                            }
                            if (compatibleCount == 0)
                            {
                                QAction* noneAct = menu.addAction(Arc::Editor::I18n::translate("(No compatible character in scene)"));
                                noneAct->setEnabled(false);
                            }
                            if (curMr.skeletonOwner.isValid())
                            {
                                menu.addSeparator();
                                QAction* unbindAct = menu.addAction(Arc::Editor::I18n::translate("Unbind Skeleton"));
                                connect(unbindAct, &QAction::triggered, this, [this, entity, capturedMeshAsset, capturedDocId, capturedDocGen]() {
                                    if (!services_.isEditing()
                                        || (sessionCheckHandler_ && !sessionCheckHandler_())
                                        || services_.documentId() != capturedDocId
                                        || services_.documentGeneration() != capturedDocGen)
                                    {
                                        return;
                                    }
                                    static_cast<void>(services_.executeCommand(
                                        std::make_unique<Arc::Editor::SetSkeletonOwnerCommand>(
                                            entity, Arc::Scene::Entity{}, capturedMeshAsset, nullptr)));
                                });
                            }
                            const QPoint pos = btnPtr ? btnPtr->mapToGlobal(QPoint(0, btnPtr->height())) : QCursor::pos();
                            menu.exec(pos);
                        });
                    });
                    bindRow->addWidget(bindBtn, 1);

                    auto* locateBtn = new QPushButton(
                        Arc::Editor::I18n::translate("Locate Skeleton"),
                        group->bodyWidget());
                    locateBtn->setObjectName("MeshSkeletonLocate");
                    locateBtn->setMinimumWidth(0);
                    locateBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                    locateBtn->setToolTip(locateBtn->text());
                    const bool canLocate = (bindInfo.status == Status::Bound && services_.editScene().isAlive(bindInfo.owner));
                    locateBtn->setEnabled(canLocate);
                    const Arc::Scene::Entity ownerTarget = bindInfo.owner;
                    connect(locateBtn, &QPushButton::clicked, this, [this, ownerTarget]() {
                        if (services_.editScene().isAlive(ownerTarget))
                            static_cast<void>(services_.selectEntity(ownerTarget));
                    });
                    bindRow->addWidget(locateBtn, 1);
                    groupLayout->addLayout(bindRow);
                }
            }
            if (isSingle && component.id == "Animator")
            {
                const auto& anim = services_.editScene().getComponent<Arc::Scene::AnimatorComponent>(entity);
                const auto* animRec = anim.animationAsset.isValid() ? assets_.find(anim.animationAsset) : nullptr;
                const bool hasValidFlipbook = animRec != nullptr
                    && animRec->type == Arc::Assets::AssetType::Flipbook
                    && animRec->status != Arc::Assets::AssetImportStatus::Missing;
                const bool hasValidGraph = animRec != nullptr
                    && animRec->type == Arc::Assets::AssetType::AnimationGraph
                    && animRec->status != Arc::Assets::AssetImportStatus::Missing;

                if (!animatorLastError_.isEmpty())
                {
                    auto* errLbl = new QLabel(animatorLastError_, group->bodyWidget());
                    errLbl->setObjectName("AnimatorValidationError");
                    errLbl->setProperty("warningBanner", true);
                    errLbl->setWordWrap(true);
                    errLbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
                    groupLayout->addWidget(errLbl);
                }

                if (hasValidGraph)
                {
                    std::string loadErr;
                    const auto loadedGraph = Arc::Assets::loadAnimationGraph(assetRoot_, assets_, anim.animationAsset, loadErr);
                    if (loadedGraph.has_value())
                    {
                        auto* graphForm = new QFormLayout();
                        graphForm->setContentsMargins(0, 2, 0, 0);
                        graphForm->setSpacing(4);
                        if (Arc::Assets::animatorFieldApplies(Arc::Assets::AssetType::AnimationGraph, "initialGraphState"))
                        {
                            auto* initStateCombo = new QComboBox(group->bodyWidget());
                            initStateCombo->setObjectName("AnimatorInitialGraphState");
                            Arc::Editor::Theme::configureComboBox(initStateCombo);
                            initStateCombo->setMinimumWidth(0);
                            initStateCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                            initStateCombo->addItem(Arc::Editor::I18n::translate("(Graph Default)"), QString{});
                            for (const auto& st : loadedGraph->graph.states)
                                initStateCombo->addItem(QString::fromStdString(st.name), QString::fromStdString(st.id.toString()));
                            if (anim.initialGraphState.isValid())
                            {
                                if (const int idx = initStateCombo->findData(QString::fromStdString(anim.initialGraphState.toString())); idx >= 0)
                                    initStateCombo->setCurrentIndex(idx);
                            }
                            initStateCombo->setEnabled(services_.isEditing());
                            connect(initStateCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, entity, initStateCombo](int) {
                                if (!services_.isEditing() || !services_.editScene().isAlive(entity)
                                    || !services_.editScene().hasComponent<Arc::Scene::AnimatorComponent>(entity))
                                {
                                    return;
                                }
                                auto next = services_.editScene().getComponent<Arc::Scene::AnimatorComponent>(entity);
                                next.initialGraphState = Arc::Core::Uuid::parse(initStateCombo->currentData().toString().toStdString()).value_or(Arc::Core::Uuid{});
                                std::string valErr;
                                const auto g = Arc::Assets::loadAnimationGraph(assetRoot_, assets_, next.animationAsset, valErr);
                                if (!g || !Arc::Assets::validateAnimatorOverrides(*g, next, valErr))
                                {
                                    animatorLastError_ = Arc::Editor::I18n::translate(valErr.c_str());
                                    scheduleRefresh();
                                    return;
                                }
                                animatorLastError_.clear();
                                suppressNextSceneRefresh_ = true;
                                if (!services_.executeCommand(
                                        std::make_unique<Arc::Editor::SetAnimatorCommand>(entity, std::move(next))))
                                {
                                    suppressNextSceneRefresh_ = false;
                                }
                            });
                            valueSyncers_.push_back([this, entity, initStateCombo]() {
                                if (!services_.editScene().isAlive(entity)
                                    || !services_.editScene().hasComponent<Arc::Scene::AnimatorComponent>(entity))
                                    return;
                                const auto& cur = services_.editScene().getComponent<Arc::Scene::AnimatorComponent>(entity);
                                const QString target = cur.initialGraphState.isValid()
                                    ? QString::fromStdString(cur.initialGraphState.toString())
                                    : QString{};
                                const int idx = initStateCombo->findData(target);
                                if (idx >= 0 && initStateCombo->currentIndex() != idx)
                                {
                                    const QSignalBlocker b(initStateCombo);
                                    initStateCombo->setCurrentIndex(idx);
                                }
                            });
                            graphForm->addRow(Arc::Editor::I18n::translate("Initial State"), initStateCombo);
                        }
                        if (Arc::Assets::animatorFieldApplies(Arc::Assets::AssetType::AnimationGraph, "boolOverrides")
                            || Arc::Assets::animatorFieldApplies(Arc::Assets::AssetType::AnimationGraph, "numberOverrides"))
                        {
                            for (const auto& p : loadedGraph->graph.parameters)
                            {
                                if (p.type == Arc::Animation::ParameterType::Boolean)
                                {
                                    auto* cb = new QCheckBox(group->bodyWidget());
                                    const bool defVal = std::holds_alternative<bool>(p.initial) && std::get<bool>(p.initial);
                                    const auto it = anim.boolOverrides.find(p.name);
                                    cb->setChecked(it != anim.boolOverrides.end() ? it->second : defVal);
                                    cb->setEnabled(services_.isEditing());
                                    const std::string pName = p.name;
                                    connect(cb, &QCheckBox::toggled, this, [this, entity, pName](const bool checked) {
                                        if (!services_.isEditing() || !services_.editScene().isAlive(entity)
                                            || !services_.editScene().hasComponent<Arc::Scene::AnimatorComponent>(entity))
                                            return;
                                        auto next = services_.editScene().getComponent<Arc::Scene::AnimatorComponent>(entity);
                                        next.boolOverrides[pName] = checked;
                                        std::string valErr;
                                        const auto g = Arc::Assets::loadAnimationGraph(assetRoot_, assets_, next.animationAsset, valErr);
                                        if (!g || !Arc::Assets::validateAnimatorOverrides(*g, next, valErr))
                                        {
                                            animatorLastError_ = Arc::Editor::I18n::translate(valErr.c_str());
                                            scheduleRefresh();
                                            return;
                                        }
                                        animatorLastError_.clear();
                                        suppressNextSceneRefresh_ = true;
                                        if (!services_.executeCommand(
                                                std::make_unique<Arc::Editor::SetAnimatorCommand>(entity, std::move(next))))
                                        {
                                            suppressNextSceneRefresh_ = false;
                                        }
                                    });
                                    valueSyncers_.push_back([this, entity, pName, defVal, cb]() {
                                        if (!services_.editScene().isAlive(entity)
                                            || !services_.editScene().hasComponent<Arc::Scene::AnimatorComponent>(entity))
                                            return;
                                        const auto& cur = services_.editScene().getComponent<Arc::Scene::AnimatorComponent>(entity);
                                        const auto itCur = cur.boolOverrides.find(pName);
                                        const bool val = itCur != cur.boolOverrides.end() ? itCur->second : defVal;
                                        if (cb->isChecked() != val)
                                        {
                                            const QSignalBlocker b(cb);
                                            cb->setChecked(val);
                                        }
                                    });
                                    graphForm->addRow(QString::fromStdString(p.name), cb);
                                }
                                else if (p.type == Arc::Animation::ParameterType::Number)
                                {
                                    auto* sp = new QDoubleSpinBox(group->bodyWidget());
                                    sp->setRange(-10000.0, 10000.0);
                                    sp->setDecimals(2);
                                    sp->setProperty("noButtons", true);
                                    const double defVal = std::holds_alternative<double>(p.initial) ? std::get<double>(p.initial) : 0.0;
                                    const auto it = anim.numberOverrides.find(p.name);
                                    sp->setValue(it != anim.numberOverrides.end() ? it->second : defVal);
                                    sp->setEnabled(services_.isEditing());
                                    const std::string pName = p.name;
                                    connect(sp, &QDoubleSpinBox::editingFinished, this, [this, entity, pName, sp]() {
                                        if (!services_.isEditing() || !services_.editScene().isAlive(entity)
                                            || !services_.editScene().hasComponent<Arc::Scene::AnimatorComponent>(entity))
                                            return;
                                        auto next = services_.editScene().getComponent<Arc::Scene::AnimatorComponent>(entity);
                                        next.numberOverrides[pName] = sp->value();
                                        std::string valErr;
                                        const auto g = Arc::Assets::loadAnimationGraph(assetRoot_, assets_, next.animationAsset, valErr);
                                        if (!g || !Arc::Assets::validateAnimatorOverrides(*g, next, valErr))
                                        {
                                            animatorLastError_ = Arc::Editor::I18n::translate(valErr.c_str());
                                            scheduleRefresh();
                                            return;
                                        }
                                        animatorLastError_.clear();
                                        suppressNextSceneRefresh_ = true;
                                        if (!services_.executeCommand(
                                                std::make_unique<Arc::Editor::SetAnimatorCommand>(entity, std::move(next))))
                                        {
                                            suppressNextSceneRefresh_ = false;
                                        }
                                    });
                                    valueSyncers_.push_back([this, entity, pName, defVal, sp]() {
                                        if (!services_.editScene().isAlive(entity)
                                            || !services_.editScene().hasComponent<Arc::Scene::AnimatorComponent>(entity))
                                            return;
                                        if (sp->hasFocus())
                                            return;
                                        const auto& cur = services_.editScene().getComponent<Arc::Scene::AnimatorComponent>(entity);
                                        const auto itCur = cur.numberOverrides.find(pName);
                                        const double val = itCur != cur.numberOverrides.end() ? itCur->second : defVal;
                                        if (std::abs(sp->value() - val) > 1e-6)
                                        {
                                            const QSignalBlocker b(sp);
                                            sp->setValue(val);
                                        }
                                    });
                                    graphForm->addRow(QString::fromStdString(p.name), sp);
                                }
                            }
                        }
                        groupLayout->addLayout(graphForm);
                    }
                    else if (!loadErr.empty())
                    {
                        auto* errLbl = new QLabel(Arc::Editor::I18n::translate(loadErr.c_str()), group->bodyWidget());
                        errLbl->setProperty("warningBanner", true);
                        errLbl->setWordWrap(true);
                        groupLayout->addWidget(errLbl);
                    }
                }

                if (hasValidFlipbook || hasValidGraph)
                {
                    auto* flipRow = new QHBoxLayout();
                    flipRow->setContentsMargins(0, 2, 0, 0);
                    if (hasValidFlipbook)
                    {
                        auto* editFlipbookBtn = new QPushButton(
                            Arc::Editor::I18n::translate("Edit Flipbook..."),
                            group->bodyWidget());
                        editFlipbookBtn->setObjectName("AnimatorEditFlipbook");
                        editFlipbookBtn->setIcon(Arc::Editor::Icons::icon(
                            Arc::Editor::Icons::Id::Play, 13, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentPrimary)));
                        editFlipbookBtn->setIconSize(QSize(13, 13));
                        editFlipbookBtn->setEnabled(static_cast<bool>(flipbookOpenHandler_));
                        const Arc::Core::Uuid flipId = anim.animationAsset;
                        connect(editFlipbookBtn, &QPushButton::clicked, this, [this, flipId]() {
                            QTimer::singleShot(0, this, [this, flipId]() {
                                if (flipbookOpenHandler_)
                                    flipbookOpenHandler_(flipId);
                            });
                        });
                        flipRow->addWidget(editFlipbookBtn);
                    }
                    if (hasValidGraph)
                    {
                        auto* editGraphBtn = new QPushButton(
                            Arc::Editor::I18n::translate("Edit Animation Graph..."),
                            group->bodyWidget());
                        editGraphBtn->setObjectName("AnimatorEditAnimationGraph");
                        editGraphBtn->setIcon(Arc::Editor::Icons::icon(
                            Arc::Editor::Icons::Id::AnimationGraphAsset, 13, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentSecondary)));
                        editGraphBtn->setIconSize(QSize(13, 13));
                        editGraphBtn->setEnabled(static_cast<bool>(animationGraphOpenHandler_));
                        const Arc::Core::Uuid gid = anim.animationAsset;
                        connect(editGraphBtn, &QPushButton::clicked, this, [this, gid]() {
                            QTimer::singleShot(0, this, [this, gid]() {
                                if (animationGraphOpenHandler_)
                                    animationGraphOpenHandler_(gid);
                            });
                        });
                        flipRow->addWidget(editGraphBtn);
                    }
                    flipRow->addStretch(1);
                    groupLayout->addLayout(flipRow);
                }
            }
            if (isSingle && component.id == "Sprite")
            {
                {
                    auto* pickRow = new QHBoxLayout();
                    pickRow->setContentsMargins(0, 2, 0, 0);
                    auto* pickSliceBtn = new QPushButton(
                        Arc::Editor::I18n::translate("Pick Slice..."),
                        group->bodyWidget());
                    pickSliceBtn->setObjectName("SpritePickSlice");
                    pickSliceBtn->setIcon(Arc::Editor::Icons::icon(
                        Arc::Editor::Icons::Id::TextureAsset, 13, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentSecondary)));
                    pickSliceBtn->setIconSize(QSize(13, 13));
                    pickSliceBtn->setAutoDefault(false);
                    pickSliceBtn->setDefault(false);
                    auto syncPicker = [this, entity, pickSliceBtn] {
                        auto& scene = services_.editScene();
                        if (!scene.isAlive(entity) || !scene.hasComponent<Arc::Scene::SpriteComponent>(entity)) return;
                        const auto texture = scene.getComponent<Arc::Scene::SpriteComponent>(entity).textureAsset;
                        pickSliceBtn->setVisible(texture.isValid() && assets_.isValidReference(texture, Arc::Assets::AssetType::Texture));
                    };
                    syncPicker();
                    assetSyncers_.push_back(syncPicker);
                    valueSyncers_.push_back(syncPicker);
                    pickSliceBtn->setEnabled(services_.isEditing() && static_cast<bool>(spriteSlicePickHandler_));
                    connect(pickSliceBtn, &QPushButton::clicked, this, [this, entity]() {
                        QTimer::singleShot(0, this, [this, entity]() {
                            if (!spriteSlicePickHandler_ || !services_.isEditing()
                                || !services_.editScene().isAlive(entity)
                                || !services_.editScene().hasComponent<Arc::Scene::SpriteComponent>(entity))
                            {
                                return;
                            }
                            const auto& cur = services_.editScene().getComponent<Arc::Scene::SpriteComponent>(entity);
                            if (cur.textureAsset.isValid()
                                && assets_.isValidReference(cur.textureAsset, Arc::Assets::AssetType::Texture))
                            {
                                spriteSlicePickHandler_(entity, cur.textureAsset, cur.uvRect);
                            }
                        });
                    });
                    pickRow->addWidget(pickSliceBtn);
                    pickRow->addStretch(1);
                    groupLayout->addLayout(pickRow);
                }
            }
            if (isSingle && (component.id == "MeshRenderer" || component.id == "Sprite"))
            {
                auto* bindings = new Arc::Editor::LightingUi::BindingSection(
                    services_, entity, component.id == "Sprite", assets_, modelSnapshotProvider_,
                    materialOpenHandler, sessionCheckHandler_);
                groupLayout->addWidget(bindings);
                valueSyncers_.push_back([bindings]{bindings->reconcile(false);});
                assetSyncers_.push_back([bindings]{bindings->reconcile(true);});
            }
            group->setRemove(services_, entity,
                [this, entity, componentId = component.id]() {
                    static_cast<void>(services_.executeCommand(
                        std::make_unique<Arc::Editor::RemoveComponentCommand>(
                            entity, componentId)));
                });
        }
        finishCard(sectionKey, group);
    }

    if (services_.selectedEntities().size() == 1
        && services_.editScene().hasComponent<Arc::Scene::SkeletonComponent>(entity)
        && !reuseCard("builtin:Skeleton"))
    {
        const std::string sectionKey = "builtin:Skeleton";
        auto* group = new CollapsibleGroupBox(
            Arc::Editor::I18n::displayName("Skeleton"),
            collapsedSections_.contains(sectionKey),
            [this, sectionKey](bool collapsed) {
                if (collapsed) collapsedSections_.insert(sectionKey);
                else collapsedSections_.erase(sectionKey);
            },
            content_);
        auto* groupLayout = group->bodyLayout();
        auto* skelWidget = new Arc::Editor::SkeletonInspectorWidget(
            services_,
            assets_,
            entity,
            skeletonInspectorBridge_,
            group->bodyWidget());
        skelWidget->setMinimumWidth(0);
        skelWidget->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
        activeSkeletonInspector_ = skelWidget;
        groupLayout->addWidget(skelWidget);
        auto* graph = Arc::Editor::LightingUi::button("Edit Animation Graph...");
        graph->setObjectName("SkeletonEditAnimationGraph");
        graph->setIcon(Arc::Editor::Icons::icon(Arc::Editor::Icons::Id::AnimationGraphAsset, 13,
            Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentSecondary)));
        groupLayout->addWidget(graph, 0, Qt::AlignLeft);
        const auto graphId = [this, entity] {
            const auto& scene = services_.editScene();
            if (scene.isAlive(entity) && scene.hasComponent<Arc::Scene::AnimatorComponent>(entity)) {
                const auto id = scene.getComponent<Arc::Scene::AnimatorComponent>(entity).animationAsset;
                if (id.isValid() && assets_.isValidReference(id, Arc::Assets::AssetType::AnimationGraph)) return id;
            }
            return Arc::Core::Uuid{};
        };
        auto syncGraph = [this, graph, graphId] {
            graph->setVisible(graphId().isValid());
            graph->setEnabled(static_cast<bool>(animationGraphOpenHandler_));
        };
        syncGraph();
        valueSyncers_.push_back(syncGraph);
        assetSyncers_.push_back(syncGraph);
        connect(graph, &QPushButton::clicked, graph, [this, graphId, entity, context=Arc::Editor::LightingUi::Context(services_)] {
            if (context.current(services_) && services_.selectedEntity()==entity && animationGraphOpenHandler_)
                if (const auto id = graphId(); id.isValid()) animationGraphOpenHandler_(id);
        });
        finishCard(sectionKey, group);
    }

    // ===== BoneAttachment Component Card =====
    if (services_.selectedEntities().size() == 1
        && services_.editScene().hasComponent<Arc::Scene::BoneAttachmentComponent>(entity)
        && !reuseCard("builtin:BoneAttachment"))
    {
        const std::string sectionKey = "builtin:BoneAttachment";
        auto* group = new CollapsibleGroupBox(
            Arc::Editor::I18n::translate("Bone Attachment"),
            collapsedSections_.contains(sectionKey),
            [this, sectionKey](bool collapsed) {
                if (collapsed) collapsedSections_.insert(sectionKey);
                else collapsedSections_.erase(sectionKey);
            },
            content_);
        auto* groupLayout = group->bodyLayout();
        const auto& scene = services_.editScene();
        const auto ba = scene.getComponent<Arc::Scene::BoneAttachmentComponent>(entity);

        auto* jointCombo = new QComboBox(group->bodyWidget());
        jointCombo->setObjectName("BoneAttachmentJoint");
        Arc::Editor::Theme::configureComboBox(jointCombo);
        jointCombo->setMinimumWidth(0);
        jointCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        jointCombo->addItem(Arc::Editor::I18n::translate("(None)"), QString{});

        QString fallbackReason;
        std::vector<std::pair<Arc::Core::Uuid, std::vector<std::string>>> jointEntries;
        const auto parentOpt = scene.getComponent<Arc::Scene::TransformComponent>(entity).parent;
        const Arc::Scene::Entity parentEnt = parentOpt.has_value() ? Arc::Scene::Entity{*parentOpt} : Arc::Scene::Entity{};
        if (!parentOpt.has_value() || !scene.isAlive(parentEnt) || !scene.hasComponent<Arc::Scene::SkeletonComponent>(parentEnt))
        {
            fallbackReason = Arc::Editor::I18n::translate("Parent entity has no Skeleton component. Using saved Transform.");
        }
        else
        {
            const auto& skelComp = scene.getComponent<Arc::Scene::SkeletonComponent>(parentEnt);
            const auto model = (modelSnapshotProvider_ && skelComp.modelAsset.isValid())
                ? modelSnapshotProvider_(skelComp.modelAsset)
                : nullptr;
            if (!model)
            {
                fallbackReason = Arc::Editor::I18n::translate("Parent skeleton model is not loaded yet. Using saved Transform.");
            }
            else
            {
                bool resolvedCurrent = false;
                for (const auto& sk : model->skeletons)
                {
                    if (std::find(skelComp.skeletonAssets.begin(), skelComp.skeletonAssets.end(), sk.id) == skelComp.skeletonAssets.end())
                        continue;
                    if (ba.skeletonAsset == sk.id && Arc::Animation::resolveBoneAttachment(sk, ba).has_value())
                        resolvedCurrent = true;
                    for (const std::uint32_t jNode : sk.joints)
                    {
                        const auto path = Arc::Animation::boneJointPath(sk, jNode);
                        Arc::Scene::BoneAttachmentComponent probe{sk.id, path};
                        if (!Arc::Animation::resolveBoneAttachment(sk, probe).has_value())
                            continue;
                        QString display;
                        for (std::size_t pi = 0; pi < path.size(); ++pi)
                        {
                            if (pi > 0) display += QStringLiteral("/");
                            display += QString::fromStdString(path[pi]);
                        }
                        const int entryIdx = static_cast<int>(jointEntries.size());
                        jointEntries.emplace_back(sk.id, path);
                        jointCombo->addItem(display, entryIdx);
                        if (ba.skeletonAsset == sk.id && ba.jointPath == path)
                            jointCombo->setCurrentIndex(jointCombo->count() - 1);
                    }
                }
                if (ba.skeletonAsset.isValid() && !ba.jointPath.empty() && !resolvedCurrent)
                {
                    fallbackReason = Arc::Editor::I18n::translate("Joint path is missing or ambiguous in parent skeleton. Using saved Transform.");
                }
            }
        }

        // Check if attachment subtree contains any physics component
        auto subtreeHasPhysics = [&](auto&& self, const Arc::Scene::Entity node) -> bool {
            if (!scene.isAlive(node))
                return false;
            if (scene.hasComponent<Arc::Scene::RigidBody3DComponent>(node)
                || scene.hasComponent<Arc::Scene::RigidBody2DComponent>(node)
                || scene.hasComponent<Arc::Scene::Collider3DComponent>(node)
                || scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(node)
                || scene.hasComponent<Arc::Scene::CharacterControllerComponent>(node))
            {
                return true;
            }
            for (const auto other : scene.entities())
            {
                if (scene.isAlive(other) && scene.hasComponent<Arc::Scene::TransformComponent>(other))
                {
                    if (scene.getComponent<Arc::Scene::TransformComponent>(other).parent == node.id)
                    {
                        if (self(self, other))
                            return true;
                    }
                }
            }
            return false;
        };
        if (fallbackReason.isEmpty() && subtreeHasPhysics(subtreeHasPhysics, entity))
        {
            fallbackReason = Arc::Editor::I18n::translate("Attachment subtree contains physics components. Using saved Transform.");
        }

        jointCombo->setEnabled(services_.isEditing() && !jointEntries.empty());
        connect(jointCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, entity, jointCombo, entries = std::move(jointEntries)](int) {
                if (!services_.isEditing() || !services_.editScene().isAlive(entity)
                    || !services_.editScene().hasComponent<Arc::Scene::BoneAttachmentComponent>(entity))
                {
                    return;
                }
                const QVariant data = jointCombo->currentData();
                Arc::Scene::BoneAttachmentComponent next;
                if (data.isValid() && !data.toString().isEmpty())
                {
                    const int idx = data.toInt();
                    if (idx >= 0 && static_cast<std::size_t>(idx) < entries.size())
                    {
                        next.skeletonAsset = entries[static_cast<std::size_t>(idx)].first;
                        next.jointPath = entries[static_cast<std::size_t>(idx)].second;
                    }
                }
                static_cast<void>(services_.executeCommand(
                    std::make_unique<Arc::Editor::SetBoneAttachmentCommand>(entity, std::move(next))));
            });

        auto* baForm = new QFormLayout();
        baForm->setContentsMargins(0, 0, 0, 0);
        baForm->setSpacing(4);
        baForm->addRow(Arc::Editor::I18n::translate("Joint"), jointCombo);
        groupLayout->addLayout(baForm);

        if (!fallbackReason.isEmpty())
        {
            auto* warnLbl = new QLabel(fallbackReason, group->bodyWidget());
            warnLbl->setObjectName("BoneAttachmentStatus");
            warnLbl->setProperty("warningBanner", true);
            warnLbl->setWordWrap(true);
            groupLayout->addWidget(warnLbl);
        }

        group->setRemove(services_, entity, [this, entity]() {
            static_cast<void>(services_.executeCommand(
                std::make_unique<Arc::Editor::SetBoneAttachmentCommand>(entity, std::nullopt)));
        });
        finishCard(sectionKey, group);
    }

    if (services_.selectedEntities().size() == 1)
    {
        const auto& scene = services_.editScene();
        const bool hasAnyPhysics = scene.hasComponent<Arc::Scene::RigidBody3DComponent>(entity)
            || scene.hasComponent<Arc::Scene::RigidBody2DComponent>(entity)
            || scene.hasComponent<Arc::Scene::Collider3DComponent>(entity)
            || scene.hasComponent<Arc::Scene::BoxCollider2DComponent>(entity)
            || scene.hasComponent<Arc::Scene::CharacterControllerComponent>(entity);
        if (hasAnyPhysics)
        {
            std::string preflightErr;
            if (!Arc::Physics::ScenePhysics::preflight(
                    services_.editScene(), preflightErr, services_.physicsMeshProvider())
                && !preflightErr.empty())
            {
                auto* diag = new QLabel(
                    QString(Arc::Editor::I18n::translate("Physics preflight: %1"))
                        .arg(QString::fromStdString(preflightErr)),
                    content_);
                diag->setObjectName("PhysicsPreflightDiagnostic");
                diag->setProperty("warningBanner", true);
                diag->setWordWrap(true);
                contentLayout_->insertWidget(cardIndex_++,diag);
            }
        }
        addExtensionEditors(entity);
    }
    if (services_.selectedEntities().size() <= 1)
        addPhysicsControls(*contentLayout_);
    contentLayout_->addStretch(1);
    contentLayout_->activate();
}

void InspectorPanel::setScriptModuleProvider(Arc::Scripting::ScriptModuleProvider provider)
{
    ++assetsRevision_;
    moduleProvider_ = std::move(provider);
    scheduleRefresh();
}

void InspectorPanel::setModelCollisionHandler(std::function<void(Arc::Scene::Entity)> handler)
{
    modelCollisionHandler_ = std::move(handler);
    scheduleRefresh();
}

void InspectorPanel::setColliderEditTargetHandler(std::function<void(Arc::Editor::ColliderEditTarget)> handler)
{
    colliderEditTargetHandler_ = std::move(handler);
    scheduleRefresh();
}

void InspectorPanel::setColliderEditTarget(const Arc::Editor::ColliderEditTarget target)
{
    if (colliderEditTarget_ == target)
        return;
    colliderEditTarget_ = target;
    auto syncBtn = [this](const char* objName, const bool checked) {
        if (auto* btn = findChild<QPushButton*>(objName))
        {
            const QSignalBlocker blocker(btn);
            btn->setChecked(checked);
        }
    };
    syncBtn("Collider3DEditHandles", target == Arc::Editor::ColliderEditTarget::Collider3D);
    syncBtn("BoxCollider2DEditHandles", target == Arc::Editor::ColliderEditTarget::BoxCollider2D);
    syncBtn("CharacterControllerEditHandles", target == Arc::Editor::ColliderEditTarget::CharacterController);
}

void InspectorPanel::setFlipbookOpenHandler(std::function<void(Arc::Core::Uuid)> handler)
{
    flipbookOpenHandler_ = std::move(handler);
    scheduleRefresh();
}

void InspectorPanel::setAnimationGraphOpenHandler(std::function<void(Arc::Core::Uuid)> handler)
{
    animationGraphOpenHandler_ = std::move(handler);
    scheduleRefresh();
}

void InspectorPanel::setSpriteSlicePickHandler(std::function<void(Arc::Scene::Entity, Arc::Core::Uuid, glm::vec4)> handler)
{
    spriteSlicePickHandler_ = std::move(handler);
    scheduleRefresh();
}

void InspectorPanel::setSkeletonInspectHandler(std::function<void(Arc::Core::Uuid, Arc::Scene::Entity)> handler)
{
    skeletonInspectHandler_ = std::move(handler);
    scheduleRefresh();
}

void InspectorPanel::setSkeletonViewportHandlers(
    std::function<bool(Arc::Scene::Entity)> queryVisible,
    std::function<void(Arc::Scene::Entity, bool)> toggleVisible)
{
    skeletonViewportQuery_ = std::move(queryVisible);
    skeletonViewportToggle_ = std::move(toggleVisible);
    scheduleRefresh();
}

void InspectorPanel::setModelSnapshotProvider(
    std::function<std::shared_ptr<const Arc::Assets::ModelAsset>(Arc::Core::Uuid)> provider)
{
    modelSnapshotProvider_ = std::move(provider);
    scheduleRefresh();
}

void InspectorPanel::setSessionCheckHandler(std::function<bool()> handler)
{
    sessionCheckHandler_ = std::move(handler);
}

void InspectorPanel::applyScriptParameter(
    const Arc::Scene::Entity entity,
    Arc::Core::Uuid scriptId,
    std::string name,
    std::optional<Arc::Scene::ScriptParameterValue> value)
{
    if (!services_.isEditing())
        return;
    suppressNextSceneRefresh_ = value.has_value();
    const bool changed = services_.executeCommand(
        std::make_unique<Arc::Editor::SetScriptParameterCommand>(
            entity, std::move(name), std::move(value), scriptId));
    if (!changed)
        suppressNextSceneRefresh_ = false;
}

void InspectorPanel::addScriptParameterEditors(
    const Arc::Scene::Entity entity,
    QFormLayout& form, Arc::Core::Uuid scriptId)
{
    const auto& scripts = services_.editScene().getComponent<Arc::Scene::ScriptComponent>(entity);
    const auto* selected = scriptId.isValid() ? scripts.find(scriptId) : &scripts;
    if (!selected) return;
    scriptId = selected->instanceId;
    const auto& script = *selected;
    const Arc::Assets::AssetRecord* record = assets_.find(script.scriptAsset);
    if (record == nullptr || record->type != Arc::Assets::AssetType::Script)
        return;
    std::ifstream input(assetRoot_ / record->relativePath, std::ios::binary);
    const std::string source(
        std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{});
    if (!input.good() && !input.eof())
        return;
    const auto schema = Arc::Scripting::parseScriptParameterSchema(
        source, record->relativePath.generic_string(), moduleProvider_);
    QWidget* formParent = form.parentWidget() != nullptr ? form.parentWidget() : content_;
    if (!schema)
    {
        auto* error = new QLabel(QString::fromStdString(schema.error), formParent);
        error->setWordWrap(true);
        form.addRow(Arc::Editor::I18n::translate("Parameters"), error);
        return;
    }

    for (const auto& declaration : schema.declarations)
    {
        const auto override = script.parameters.find(declaration.name);
        const bool hasOverride = override != script.parameters.end()
            && Arc::Scripting::isValidScriptParameterValue(
                declaration, override->second);
        const Arc::Scene::ScriptParameterValue value = hasOverride
            ? override->second
            : declaration.defaultValue;
        auto* row = new QWidget(formParent);
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        QWidget* editor = nullptr;
        const std::string name = declaration.name;

        if (const auto* boolean = std::get_if<bool>(&value))
        {
            auto* check = new QCheckBox(row);
            check->setChecked(*boolean);
            connect(check, &QCheckBox::clicked, this,
                [this, scriptId, entity, name](const bool checked) {
                    applyScriptParameter(entity, scriptId, name, checked);
                });
            editor = check;
        }
        else if (const auto* integer = std::get_if<std::int64_t>(&value))
        {
            auto* spin = new QSpinBox(row);
            spin->setProperty("noButtons", true);
            spin->setMaximumWidth(112);
            const int minimum = declaration.minimum
                ? static_cast<int>(std::max(*declaration.minimum, -1'000'000.0))
                : -1'000'000;
            const int maximum = declaration.maximum
                ? static_cast<int>(std::min(*declaration.maximum, 1'000'000.0))
                : 1'000'000;
            spin->setRange(minimum, maximum);
            spin->setValue(static_cast<int>(*integer));
            connect(spin, &QSpinBox::editingFinished, this,
                [this, scriptId, entity, name, spin]() {
                    applyScriptParameter(entity, scriptId, name,
                        std::int64_t{spin->value()});
                });
            editor = spin;
        }
        else if (const auto* number = std::get_if<double>(&value))
        {
            auto* spin = makeFloatSpin(row, *number);
            spin->setMinimum(declaration.minimum.value_or(-1'000'000.0));
            spin->setMaximum(declaration.maximum.value_or(1'000'000.0));
            connect(spin, &QDoubleSpinBox::editingFinished, this,
                [this, scriptId, entity, name, spin]() {
                    applyScriptParameter(entity, scriptId, name, spin->value());
                });
            editor = spin;
        }
        else if (const auto* text = std::get_if<std::string>(&value))
        {
            auto* edit = new QLineEdit(QString::fromStdString(*text), row);
            connect(edit, &QLineEdit::editingFinished, this,
                [this, scriptId, entity, name, edit]() {
                    applyScriptParameter(entity, scriptId, name, edit->text().toStdString());
                });
            editor = edit;
        }
        else if (const auto* vector = std::get_if<glm::vec2>(&value))
        {
            auto* vectorRow = new QWidget(row);
            vectorRow->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            auto* vectorLayout = new QHBoxLayout(vectorRow);
            vectorLayout->setContentsMargins(0, 0, 0, 0);
            vectorLayout->setSpacing(3);
            vectorLayout->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            auto* x = makeFloatSpin(vectorRow, vector->x);
            auto* y = makeFloatSpin(vectorRow, vector->y);
            vectorLayout->addWidget(makeAxisSpinCell(vectorRow, 'X', "x", x), 1);
            vectorLayout->addWidget(makeAxisSpinCell(vectorRow, 'Y', "y", y), 1);
            const auto apply = [this, scriptId, entity, name, x, y]() {
                applyScriptParameter(entity, scriptId, name, glm::vec2{
                    static_cast<float>(x->value()), static_cast<float>(y->value())});
            };
            connect(x, &QDoubleSpinBox::editingFinished, this, apply);
            connect(y, &QDoubleSpinBox::editingFinished, this, apply);
            editor = vectorRow;
        }
        else if (const auto* vector = std::get_if<glm::vec3>(&value))
        {
            auto* row3 = new QWidget(row);
            row3->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            auto* layout3 = new QHBoxLayout(row3);
            layout3->setContentsMargins(0, 0, 0, 0);
            layout3->setSpacing(3);
            layout3->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            constexpr char axisChars[3] = {'X', 'Y', 'Z'};
            constexpr const char* axisProps[3] = {"x", "y", "z"};
            std::array<QDoubleSpinBox*, 3> spins{};
            for (int i = 0; i < 3; ++i)
            {
                spins[i] = makeFloatSpin(row3, (*vector)[i]);
                layout3->addWidget(makeAxisSpinCell(row3, axisChars[i], axisProps[i], spins[i]), 1);
            }
            const auto apply = [this, scriptId, entity, name, spins]() {
                applyScriptParameter(entity, scriptId, name, glm::vec3(spins[0]->value(), spins[1]->value(), spins[2]->value()));
            };
            for (auto* spin : spins) connect(spin, &QDoubleSpinBox::editingFinished, this, apply);
            editor = row3;
        }
        else if (const auto* reference = std::get_if<Arc::Scene::EntityReference>(&value))
        {
            auto* combo = new EntityReferenceCombo(row);
            combo->setObjectName(QString::fromStdString("EntityParameter_" + name));
            Arc::Editor::Theme::configureComboBox(combo);
            combo->setMaximumWidth(168);
            combo->setMinimumContentsLength(10);
            combo->addItem(Arc::Editor::I18n::translate("None"), QString{});
            int selected = reference->id.isValid() ? -1 : 0;
            for (const auto target : services_.editScene().entities())
            {
                const auto id = QString::fromStdString(target.id.toString());
                combo->addItem(QString::fromStdString(std::string(services_.editScene().entityName(target)))
                    + " [" + id + "]", id);
                if (target.id == reference->id) selected = combo->count() - 1;
            }
            if (selected < 0)
            {
                combo->addItem(Arc::Editor::I18n::translate("[Missing] ") + QString::fromStdString(reference->id.toString()),
                    QString::fromStdString(reference->id.toString()));
                selected = combo->count() - 1;
            }
            combo->setCurrentIndex(selected);
            connect(combo, &QComboBox::currentIndexChanged, this, [this, scriptId, entity, name, combo](int) {
                const auto text = combo->currentData().toString();
                if (text.isEmpty()) applyScriptParameter(entity, scriptId, name, Arc::Scene::EntityReference{});
                else if (const auto id = Arc::Core::Uuid::parse(text.toStdString());
                    id && services_.editScene().isAlive({*id}))
                    applyScriptParameter(entity, scriptId, name, Arc::Scene::EntityReference{*id});
            });
            combo->entityDropped = [this, scriptId, entity, name](Arc::Core::Uuid id) {
                if (!services_.isEditing() || !services_.editScene().isAlive({id})) return false;
                applyScriptParameter(entity, scriptId, name, Arc::Scene::EntityReference{id});
                return true;
            };
            editor = combo;
        }
        else if (const auto* asset = std::get_if<Arc::Core::Uuid>(&value))
        {
            auto* combo = new AssetReferenceCombo(row);
            Arc::Editor::Theme::configureComboBox(combo);
            combo->setMaximumWidth(168);
            const Arc::Assets::AssetType expected = editorAssetType(declaration.assetType);
            const auto syncScriptAssetCombo = [this, combo, expected](const Arc::Core::Uuid currentId) {
                std::vector<std::pair<QString, QString>> desired;
                desired.emplace_back(Arc::Editor::I18n::translate("None"), QString{});
                if (expected == Arc::Assets::AssetType::Unknown)
                {
                    for (const auto& item : assets_.records())
                    {
                        if (item.status == Arc::Assets::AssetImportStatus::Ready)
                            desired.emplace_back(QString::fromStdWString(item.relativePath.wstring()), QString::fromStdString(item.id.toString()));
                    }
                }
                else
                {
                    for (const auto* item : assets_.findByType(expected))
                    {
                        if (item != nullptr && item->status == Arc::Assets::AssetImportStatus::Ready)
                            desired.emplace_back(QString::fromStdWString(item->relativePath.wstring()), QString::fromStdString(item->id.toString()));
                    }
                }
                const QString targetData = currentId.isValid() ? QString::fromStdString(currentId.toString()) : QString{};
                syncComboItemsInPlace(combo, desired, targetData, true, 1);
            };
            syncScriptAssetCombo(*asset);
            assetSyncers_.push_back([combo, syncScriptAssetCombo]() {
                const QString cur = combo->currentData().toString();
                syncScriptAssetCombo(cur.isEmpty() ? Arc::Core::Uuid{} : Arc::Core::Uuid::parse(cur.toStdString()).value_or(Arc::Core::Uuid{}));
            });
            connect(combo, &QComboBox::currentIndexChanged, this,
                [this, scriptId, entity, name, combo](int) {
                    const QString text = combo->currentData().toString();
                    if (text.isEmpty())
                        applyScriptParameter(entity, scriptId, name, Arc::Core::Uuid{});
                    else if (const auto id = Arc::Core::Uuid::parse(text.toStdString()))
                        applyScriptParameter(entity, scriptId, name, *id);
                });
            combo->assetDropped = [this, scriptId, entity, name, expected](const Arc::Core::Uuid id) {
                if (assets_.isValidReference(id, expected))
                    applyScriptParameter(entity, scriptId, name, id);
            };
            editor = combo;
        }

        if (editor == nullptr)
            editor = new QLabel(Arc::Editor::I18n::translate("Unsupported"), row);
        editor->setEnabled(services_.isEditing());
        layout->addWidget(editor, 1);
        auto* reset = new QPushButton(Arc::Editor::I18n::translate("Reset"), row);
        reset->setEnabled(services_.isEditing() && hasOverride);
        connect(reset, &QPushButton::clicked, this,
            [this, scriptId, entity, name]() {
                applyScriptParameter(entity, scriptId, name, std::nullopt);
            });
        layout->addWidget(reset);
        form.addRow(new ElidedPropertyLabel(QString::fromStdString(declaration.displayName), formParent), row);
    }
}

void InspectorPanel::scheduleRefresh()
{
    if (refreshPending_)
        return;
    refreshPending_ = true;
    QTimer::singleShot(0, this, [this]() { refresh(); });
}

void InspectorPanel::clearContent()
{
    std::erase_if(cards_, [this](const auto& entry) {
        const auto match = shapes_.find(entry.first);
        return match == shapes_.end() || match->second != entry.second.shape;
    });
    transformSpaceLastError_.clear();
    animatorLastError_.clear();
    valueSyncers_.clear();
    assetSyncers_.clear();
    cardIndex_ = 0;
    for (int i=contentLayout_->count()-1; i>=0; --i) {
        auto* w = contentLayout_->itemAt(i)->widget();
        if (w && cards_.contains(w->property("componentKey").toString().toStdString())) continue;
        delete contentLayout_->takeAt(i);
        delete w;
    }
}

void InspectorPanel::setSkeletonInspectorBridge(Arc::Editor::SkeletonInspectorBridge bridge)
{
    skeletonInspectorBridge_ = std::move(bridge);
    layoutSignature_.clear();
    scheduleRefresh();
}

void InspectorPanel::syncInlineSkeletonJointSelection(
    const Arc::Core::Uuid owner,
    const Arc::Core::Uuid skeleton,
    const std::optional<std::uint32_t> node)
{
    if (activeSkeletonInspector_ != nullptr && activeSkeletonInspector_->ownerEntityId() == owner)
        activeSkeletonInspector_->selectNodeInPlace(skeleton, node);
}

void InspectorPanel::syncInlineSkeletonPose(
    const Arc::Core::Uuid owner,
    const Arc::Core::Uuid skeleton,
    const Arc::Animation::SkeletonPose& pose)
{
    if (activeSkeletonInspector_ != nullptr && activeSkeletonInspector_->ownerEntityId() == owner)
        activeSkeletonInspector_->syncPoseInPlace(skeleton, pose);
}

Arc::Editor::SkeletonInspectorWidget* InspectorPanel::activeSkeletonInspector() const noexcept
{
    return activeSkeletonInspector_.data();
}

void InspectorPanel::applyProperty(
    const Arc::Scene::Entity entity,
    const Arc::Editor::ComponentDescriptor& component,
    const Arc::Editor::PropertyDescriptor& property,
    Arc::Editor::PropertyValue value)
{
    if (services_.selectedEntities().size()>1) {
        const auto selected=services_.selectedEntities();
        std::string error;
        const bool changed=Arc::Editor::executeLevelEdit(services_,"Set Common Property",[&](auto& scene,auto&,auto& reason){
            Arc::Editor::EditorServices staged(scene);
            for (auto e:selected) if (!staged.executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(e,component.id,property.id,value))) {
                reason="A selected component rejected this value"; return false;
            }
            scene=staged.editScene(); return true;
        },error);
        if (!changed) setToolTip(QString::fromStdString(error));
        scheduleRefresh(); return;
    }
    if (!services_.isEditing() || !services_.editScene().isAlive(entity)
        || !component.contains(services_.editScene(), entity))
    {
        return;
    }
    const auto current = property.read(component.read(services_.editScene(), entity));
    if (current == value)
        return;
    if(component.id=="CharacterController"&&(property.id=="mode"||property.id=="planeOrigin"||property.id=="planeNormal"||property.id=="planeAxis")) {
        auto candidate=services_.editScene().getComponent<Arc::Scene::CharacterControllerComponent>(entity);
        if(!property.write(&candidate,value)){scheduleRefresh();return;}
        auto position=services_.editScene().getComponent<Arc::Scene::TransformComponent>(entity).translation;
        const bool enabling=property.id=="mode"&&candidate.mode==1;
        if(enabling)candidate.planeOrigin=position;
        if(candidate.mode==1)position-=candidate.planeNormal*glm::dot(position-candidate.planeOrigin,candidate.planeNormal);
        if(services_.beginTransaction("Configure Character Plane")) {
            bool ok=true;
            if(enabling)ok=services_.executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(entity,component.id,"planeOrigin",position));
            ok=ok&&services_.executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(entity,component.id,property.id,value));
            if(ok&&candidate.mode==1)ok=services_.executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(entity,"Transform","translation3D",position));
            if(ok)static_cast<void>(services_.commitTransaction());else static_cast<void>(services_.cancelTransaction());
        }
        scheduleRefresh();return;
    }
    // A different script, mesh, collider shape, or flipbook animation changes visible controls and must rebuild.
    // Ordinary property edits keep their controls alive to preserve keyboard focus.
    suppressNextSceneRefresh_ = !((component.id == "Script" && property.id == "script")
        || (component.id == "MeshRenderer" && property.id == "mesh")
        || (component.id == "Collider3D" && property.id == "shape")
        || (component.id == "BoxCollider2D" && property.id == "shape")
        || (component.id == "CharacterController" && property.id == "shape")
        || (component.id == "Animator" && property.id == "animation")
        || (component.id == "Sprite" && property.id == "texture"));
    const bool changed = services_.executeCommand(
        std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(
            entity, component.id, property.id, std::move(value)));
    if (!changed)
    { suppressNextSceneRefresh_ = false; scheduleRefresh(); }
}

QWidget* InspectorPanel::createPropertyEditor(
    const Arc::Scene::Entity entity,
    const Arc::Editor::ComponentDescriptor& component,
    const Arc::Editor::PropertyDescriptor& property,
    const Arc::Editor::PropertyValue& value,
    QWidget* editorParent)
{
    QWidget* parentWidget = editorParent != nullptr ? editorParent : content_;
    const auto readCurrent = [this, entity, &component, &property]() -> std::optional<Arc::Editor::PropertyValue> {
        if (!services_.editScene().isAlive(entity) || !component.contains(services_.editScene(), entity))
            return std::nullopt;
        return property.read(component.read(services_.editScene(), entity));
    };

    QWidget* editor = nullptr;
    if(component.id=="CharacterController"&&property.id=="planeAxis") {
        const auto formatAxis = [](const glm::vec3 v) {
            return QString(Arc::Editor::I18n::translate("(%1, %2, %3), derived from normal")).arg(v.x).arg(v.y).arg(v.z);
        };
        auto* label = new QLabel(formatAxis(std::get<glm::vec3>(value)), parentWidget);
        label->setWordWrap(true);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        label->setProperty("muted", true);
        valueSyncers_.push_back([readCurrent, formatAxis, label]() {
            const auto current = readCurrent();
            if (!current)
                return;
            if (const auto* v = std::get_if<glm::vec3>(&*current))
            {
                const QString target = formatAxis(*v);
                if (label->text() != target)
                    label->setText(target);
            }
        });
        editor = label;
    } else if(component.id=="CharacterController"&&property.id=="planeNormal") {
        auto* combo=new QComboBox(parentWidget);
        Arc::Editor::Theme::configureComboBox(combo);
        combo->setMaximumWidth(148);
        combo->addItems({"XY (+Z)","XY (-Z)","YZ (+X)","YZ (-X)"});
        const auto normalToIndex = [](const glm::vec3 n) {
            return n.z==1?0:n.z==-1?1:n.x==1?2:3;
        };
        combo->setCurrentIndex(normalToIndex(std::get<glm::vec3>(value)));
        connect(combo,&QComboBox::currentIndexChanged,this,[this,entity,&component,&property](int index){
            const glm::vec3 normals[]={{0,0,1},{0,0,-1},{1,0,0},{-1,0,0}};if(index>=0&&index<4)applyProperty(entity,component,property,normals[index]);});
        valueSyncers_.push_back([readCurrent, normalToIndex, combo]() {
            const auto current = readCurrent();
            if (!current)
                return;
            if (const auto* n = std::get_if<glm::vec3>(&*current))
            {
                const int idx = normalToIndex(*n);
                if (combo->currentIndex() != idx)
                {
                    const QSignalBlocker blocker(combo);
                    combo->setCurrentIndex(idx);
                }
            }
        });
        editor=combo;
    } else if(component.id=="CharacterController"&&property.id=="mode") {
        auto* combo=new QComboBox(parentWidget);
        Arc::Editor::Theme::configureComboBox(combo);
        combo->setMaximumWidth(148);
        combo->addItems({Arc::Editor::I18n::translate("3D walking"),Arc::Editor::I18n::translate("2.5D plane")});
        combo->setCurrentIndex(std::get<int>(value));
        connect(combo,&QComboBox::currentIndexChanged,this,[this,entity,&component,&property](int index){applyProperty(entity,component,property,index);});
        valueSyncers_.push_back([readCurrent, combo]() {
            const auto current = readCurrent();
            if (!current)
                return;
            if (const auto* idx = std::get_if<int>(&*current); idx && combo->currentIndex() != *idx)
            {
                const QSignalBlocker blocker(combo);
                combo->setCurrentIndex(*idx);
            }
        });
        editor=combo;
    } else if (const auto* boolean = std::get_if<bool>(&value))
    {
        auto* check = new QCheckBox(parentWidget);
        check->setChecked(*boolean);
        connect(check, &QCheckBox::clicked, this,
            [this, entity, &component, &property](const bool checked) {
                if(component.id=="RigidBody3D"&&property.id=="planar") {
                    static_cast<void>(services_.executeCommand(std::make_unique<Arc::Editor::ConvertPhysicsCommand>(
                        std::vector{entity},checked?Arc::Editor::PhysicsBodyMode::JoltPlanar:Arc::Editor::PhysicsBodyMode::Jolt3D)));
                    scheduleRefresh();return;
                }
                applyProperty(entity, component, property, checked);
            });
        valueSyncers_.push_back([readCurrent, check]() {
            const auto current = readCurrent();
            if (!current)
                return;
            if (const auto* b = std::get_if<bool>(&*current); b && check->isChecked() != *b)
            {
                const QSignalBlocker blocker(check);
                check->setChecked(*b);
            }
        });
        editor = check;
    }
    else if (const auto* integer = std::get_if<int>(&value))
    {
        if ((property.id=="bodyType" && component.id=="RigidBody3D")
            || (property.id=="bodyType"&&component.id=="RigidBody2D")
            || (property.id=="shape"&&component.id=="Collider3D")
            || (property.id=="shape"&&component.id=="BoxCollider2D")
            || (property.id=="shape"&&component.id=="CharacterController")
            || (property.id=="loopMode"&&component.id=="Animator")) {
            auto* combo=new QComboBox(parentWidget);
            Arc::Editor::Theme::configureComboBox(combo);
            combo->setMaximumWidth(148);
            QStringList items;
            if (property.id == "shape" && component.id == "Collider3D")
                items = {Arc::Editor::I18n::translate("Box"), Arc::Editor::I18n::translate("Sphere"), Arc::Editor::I18n::translate("Capsule (Y)"), Arc::Editor::I18n::translate("Convex"), Arc::Editor::I18n::translate("Static Mesh")};
            else if (property.id == "shape" && component.id == "BoxCollider2D")
                items = {Arc::Editor::I18n::translate("Box"), Arc::Editor::I18n::translate("Circle"), Arc::Editor::I18n::translate("Capsule")};
            else if (property.id == "shape" && component.id == "CharacterController")
                items = {Arc::Editor::I18n::translate("Capsule"), Arc::Editor::I18n::translate("Box")};
            else if (property.id == "loopMode")
                items = {Arc::Editor::I18n::translate("Follow Clip"), Arc::Editor::I18n::translate("Force Loop"), Arc::Editor::I18n::translate("Once")};
            else
                items = {Arc::Editor::I18n::translate("Static"), Arc::Editor::I18n::translate("Kinematic"), Arc::Editor::I18n::translate("Dynamic")};
            combo->addItems(items);
            combo->setCurrentIndex(*integer);
            QPointer<InspectorPanel> safePanel(this);
            QPointer<QComboBox> safeCombo(combo);
            connect(combo,&QComboBox::currentIndexChanged,this,[this,safePanel,safeCombo,entity,&component,&property](int index){
                if (!safePanel)
                    return;
                if (component.id == "Collider3D" && property.id == "shape"
                    && services_.selectedEntities().size() == 1
                    && services_.editScene().isAlive(entity)
                    && services_.editScene().hasComponent<Arc::Scene::Collider3DComponent>(entity))
                {
                    const auto initialCollider = services_.editScene().getComponent<Arc::Scene::Collider3DComponent>(entity);
                    const bool needConvexSetup = (index == 3 && initialCollider.points.size() < 4);
                    const bool needMeshSetup = (index == 4 && !initialCollider.meshAsset.isValid());
                    if (needConvexSetup || needMeshSetup)
                    {
                        // Synchronously restore the combo while it is guaranteed alive and before
                        // unwinding QComboBox::currentIndexChanged, avoiding modal re-entrancy UAF.
                        if (safeCombo)
                        {
                            const QSignalBlocker blocker(safeCombo.data());
                            safeCombo->setCurrentIndex(initialCollider.shape);
                        }
                        if (shapeSetupDialogOpen_)
                            return;

                        const int targetShape = index;
                        const auto initialProjectSession = services_.projectContext() != nullptr
                            ? std::optional<Arc::Core::Uuid>(services_.projectContext()->sessionId())
                            : std::nullopt;
                        const Arc::Core::Uuid initialDocId = services_.documentId();
                        const std::size_t initialDocGen = services_.documentGeneration();
                        const std::vector<Arc::Scene::Entity> initialSelection = services_.selectedEntities();

                        QTimer::singleShot(0, this, [this, safePanel, safeCombo, entity, targetShape,
                            initialProjectSession, initialDocId, initialDocGen, initialSelection, initialCollider]() {
                            if (!safePanel || shapeSetupDialogOpen_ || !safeCombo)
                                return;

                            const auto contextMatches = [&]() -> bool {
                                if (!safePanel || !services_.isEditing())
                                    return false;
                                const auto currentSession = services_.projectContext() != nullptr
                                    ? std::optional<Arc::Core::Uuid>(services_.projectContext()->sessionId())
                                    : std::nullopt;
                                if (currentSession != initialProjectSession
                                    || services_.documentId() != initialDocId
                                    || services_.documentGeneration() != initialDocGen
                                    || services_.selectedEntities() != initialSelection)
                                {
                                    return false;
                                }
                                const auto& s = services_.editScene();
                                if (!s.isAlive(entity) || !s.hasComponent<Arc::Scene::Collider3DComponent>(entity))
                                    return false;
                                const auto& cur = s.getComponent<Arc::Scene::Collider3DComponent>(entity);
                                return cur.shape == initialCollider.shape
                                    && cur.points == initialCollider.points
                                    && cur.meshAsset == initialCollider.meshAsset;
                            };

                            if (!contextMatches())
                                return;

                            struct DialogOpenGuard final
                            {
                                bool& flag;
                                explicit DialogOpenGuard(bool& f) : flag(f) { flag = true; }
                                ~DialogOpenGuard() { flag = false; }
                            } openGuard(shapeSetupDialogOpen_);

                            const auto showStatusError = [](QLabel* statusLabel, const QString& text) {
                                statusLabel->setProperty("muted", false);
                                statusLabel->setProperty("warningBanner", true);
                                statusLabel->setText(text);
                                statusLabel->style()->unpolish(statusLabel);
                                statusLabel->style()->polish(statusLabel);
                            };

                            bool applied = false;
                            if (targetShape == 3)
                            {
                                QDialog dialog(this);
                                dialog.setObjectName("ColliderConvexSetupDialog");
                                dialog.setWindowTitle(Arc::Editor::I18n::translate("Configure Convex Collider Points"));
                                dialog.setModal(true);
                                dialog.resize(440, 280);
                                auto* dlgLayout = new QVBoxLayout(&dialog);
                                auto* tip = new QLabel(
                                    Arc::Editor::I18n::translate("Enter 4 to 256 local-space points (one X Y Z per line, coordinates within +/-10000) before switching to Convex."),
                                    &dialog);
                                tip->setWordWrap(true);
                                tip->setProperty("muted", true);
                                auto* input = new QPlainTextEdit(&dialog);
                                input->setObjectName("ColliderConvexSetupPoints");
                                input->setPlaceholderText(Arc::Editor::I18n::translate("One point per line: X Y Z (4 to 256 points)"));
                                auto* status = new QLabel(&dialog);
                                status->setObjectName("ColliderConvexSetupStatus");
                                status->setWordWrap(true);
                                status->setProperty("muted", true);
                                auto* btnRow = new QHBoxLayout();
                                btnRow->addStretch(1);
                                auto* cancelBtn = new QPushButton(Arc::Editor::I18n::translate("Cancel"), &dialog);
                                cancelBtn->setObjectName("ColliderConvexSetupCancel");
                                auto* applyBtn = new QPushButton(Arc::Editor::I18n::translate("Apply"), &dialog);
                                applyBtn->setObjectName("ColliderConvexSetupApply");
                                applyBtn->setProperty("variant", "primary");
                                btnRow->addWidget(cancelBtn);
                                btnRow->addWidget(applyBtn);
                                dlgLayout->addWidget(tip);
                                dlgLayout->addWidget(input, 1);
                                dlgLayout->addWidget(status);
                                dlgLayout->addLayout(btnRow);

                                connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
                                connect(applyBtn, &QPushButton::clicked, &dialog, [&]() {
                                    std::vector<glm::vec3> candidate;
                                    std::istringstream lines(input->toPlainText().toStdString());
                                    std::string line;
                                    while (std::getline(lines, line))
                                    {
                                        if (line.find_first_not_of(" \t\r") == std::string::npos)
                                            continue;
                                        std::istringstream parser(line);
                                        glm::vec3 p{};
                                        std::string trailing;
                                        if (!(parser >> p.x >> p.y >> p.z) || (parser >> trailing)
                                            || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)
                                            || candidate.size() >= 256)
                                        {
                                            showStatusError(status, Arc::Editor::I18n::translate("Use exactly three finite numbers per line, up to 256 points."));
                                            return;
                                        }
                                        if (std::abs(p.x) > 10000.0F || std::abs(p.y) > 10000.0F || std::abs(p.z) > 10000.0F)
                                        {
                                            showStatusError(status, Arc::Editor::I18n::translate("Convex point coordinates must be within [-10000, 10000]."));
                                            return;
                                        }
                                        candidate.push_back(p);
                                    }
                                    if (candidate.size() < 4)
                                    {
                                        showStatusError(status, Arc::Editor::I18n::translate("Convex collider requires at least 4 valid points."));
                                        return;
                                    }
                                    if (!contextMatches())
                                    {
                                        showStatusError(status, Arc::Editor::I18n::translate("Target entity, selection, or document changed while the dialog was open. Cancel and try again."));
                                        return;
                                    }
                                    if (!services_.beginTransaction("Change Collider Shape"))
                                    {
                                        showStatusError(status, Arc::Editor::I18n::translate("Unable to start undo transaction for collider shape change."));
                                        return;
                                    }
                                    const bool okPts = services_.executeCommand(
                                        std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(entity, "Collider3D", "points", candidate));
                                    const bool okShape = okPts && services_.executeCommand(
                                        std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(entity, "Collider3D", "shape", 3));
                                    if (!okShape || !services_.commitTransaction())
                                    {
                                        static_cast<void>(services_.cancelTransaction());
                                        showStatusError(status, Arc::Editor::I18n::translate("Failed to apply convex collider points and shape."));
                                        return;
                                    }
                                    applied = true;
                                    dialog.accept();
                                });

                                dialog.exec();
                            }
                            else
                            {
                                QDialog dialog(this);
                                dialog.setObjectName("ColliderMeshSetupDialog");
                                dialog.setWindowTitle(Arc::Editor::I18n::translate("Select Static Collision Mesh"));
                                dialog.setModal(true);
                                dialog.resize(440, 190);
                                auto* dlgLayout = new QVBoxLayout(&dialog);
                                auto* tip = new QLabel(
                                    Arc::Editor::I18n::translate("Select an imported collision mesh asset before switching to Static Mesh."),
                                    &dialog);
                                tip->setWordWrap(true);
                                tip->setProperty("muted", true);
                                auto* meshPicker = new QComboBox(&dialog);
                                meshPicker->setObjectName("ColliderMeshSetupAsset");
                                Arc::Editor::Theme::configureComboBox(meshPicker);
                                meshPicker->addItem(Arc::Editor::I18n::translate("None"), QString{});
                                for (const Arc::Assets::AssetRecord* record : assets_.findByType(Arc::Assets::AssetType::CollisionMesh))
                                {
                                    if (record != nullptr && record->status == Arc::Assets::AssetImportStatus::Ready)
                                    {
                                        meshPicker->addItem(
                                            QString::fromStdWString(record->relativePath.wstring()),
                                            QString::fromStdString(record->id.toString()));
                                    }
                                }
                                Arc::Editor::Theme::formatAssetComboLabels(meshPicker, 1);
                                auto* status = new QLabel(&dialog);
                                status->setObjectName("ColliderMeshSetupStatus");
                                status->setWordWrap(true);
                                status->setProperty("muted", true);
                                auto* btnRow = new QHBoxLayout();
                                btnRow->addStretch(1);
                                auto* cancelBtn = new QPushButton(Arc::Editor::I18n::translate("Cancel"), &dialog);
                                cancelBtn->setObjectName("ColliderMeshSetupCancel");
                                auto* applyBtn = new QPushButton(Arc::Editor::I18n::translate("Apply"), &dialog);
                                applyBtn->setObjectName("ColliderMeshSetupApply");
                                applyBtn->setProperty("variant", "primary");
                                btnRow->addWidget(cancelBtn);
                                btnRow->addWidget(applyBtn);
                                dlgLayout->addWidget(tip);
                                dlgLayout->addWidget(meshPicker);
                                dlgLayout->addWidget(status);
                                dlgLayout->addLayout(btnRow);

                                connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
                                connect(applyBtn, &QPushButton::clicked, &dialog, [&]() {
                                    const auto id = Arc::Core::Uuid::parse(meshPicker->currentData().toString().toStdString());
                                    if (!id.has_value() || !assets_.isValidReference(*id, Arc::Assets::AssetType::CollisionMesh))
                                    {
                                        showStatusError(status, Arc::Editor::I18n::translate("Select a valid imported collision mesh asset."));
                                        return;
                                    }
                                    if (!contextMatches())
                                    {
                                        showStatusError(status, Arc::Editor::I18n::translate("Target entity, selection, or document changed while the dialog was open. Cancel and try again."));
                                        return;
                                    }
                                    if (!services_.beginTransaction("Change Collider Shape"))
                                    {
                                        showStatusError(status, Arc::Editor::I18n::translate("Unable to start undo transaction for collider shape change."));
                                        return;
                                    }
                                    const bool okMesh = services_.executeCommand(
                                        std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(entity, "Collider3D", "mesh", *id));
                                    const bool okShape = okMesh && services_.executeCommand(
                                        std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(entity, "Collider3D", "shape", 4));
                                    if (!okShape || !services_.commitTransaction())
                                    {
                                        static_cast<void>(services_.cancelTransaction());
                                        showStatusError(status, Arc::Editor::I18n::translate("Failed to apply static collision mesh and shape."));
                                        return;
                                    }
                                    applied = true;
                                    dialog.accept();
                                });

                                dialog.exec();
                            }

                            if (safePanel && applied)
                                safePanel->scheduleRefresh();
                        });
                        return;
                    }
                }
                applyProperty(entity,component,property,index);
            });
            valueSyncers_.push_back([readCurrent, combo]() {
                const auto current = readCurrent();
                if (!current)
                    return;
                if (const auto* idx = std::get_if<int>(&*current); idx && combo->currentIndex() != *idx)
                {
                    const QSignalBlocker blocker(combo);
                    combo->setCurrentIndex(*idx);
                }
            });
            editor=combo;
        } else {
        auto* spin = new QSpinBox(parentWidget);
        spin->setProperty("noButtons", true);
        spin->setRange(-1'000'000, 1'000'000);
        spin->setValue(*integer);
        spin->setMinimumWidth(36);
        spin->setMaximumWidth(112);
        spin->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(spin, &QSpinBox::editingFinished, this,
            [this, entity, &component, &property, spin]() {
                applyProperty(entity, component, property, spin->value());
            });
        valueSyncers_.push_back([readCurrent, spin]() {
            const auto current = readCurrent();
            if (!current)
                return;
            if (const auto* v = std::get_if<int>(&*current); v && spin->value() != *v)
            {
                const QSignalBlocker blocker(spin);
                spin->setValue(*v);
            }
        });
        editor = spin;
        }
    }
    else if (const auto* number = std::get_if<float>(&value))
    {
        auto* spin = makeFloatSpin(parentWidget, *number);
        if (component.id == "Sprite" && property.id == "alphaCutoff")
            spin->setRange(0.0, 1.0);
        if (component.id == "Animator" && property.id == "speed")
            spin->setRange(0.0, 100.0);
        connect(spin, &QDoubleSpinBox::editingFinished, this,
            [this, entity, &component, &property, spin]() {
                if(component.id=="RigidBody3D"&&property.id=="planeDepth"
                    &&services_.editScene().getComponent<Arc::Scene::RigidBody3DComponent>(entity).planar) {
                    auto position=services_.editScene().getComponent<Arc::Scene::TransformComponent>(entity).translation;
                    position.z=static_cast<float>(spin->value());
                    if(services_.beginTransaction("Set Jolt Plane Depth")) {
                        const bool moved=services_.executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(entity,"Transform","translation3D",position));
                        const bool depth=moved&&services_.executeCommand(std::make_unique<Arc::Editor::SetReflectedPropertyCommand>(entity,component.id,property.id,position.z));
                        if(depth)static_cast<void>(services_.commitTransaction());else static_cast<void>(services_.cancelTransaction());
                    }
                    scheduleRefresh();return;
                }
                applyProperty(entity, component, property, static_cast<float>(spin->value()));
            });
        valueSyncers_.push_back([readCurrent, spin]() {
            const auto current = readCurrent();
            if (!current)
                return;
            if (const auto* v = std::get_if<float>(&*current))
            {
                const double target = static_cast<double>(*v);
                if (std::abs(spin->value() - target) > 1e-6)
                {
                    const QSignalBlocker blocker(spin);
                    spin->setValue(target);
                }
            }
        });
        editor = spin;
    }
    else if (const auto* vector = std::get_if<glm::vec2>(&value))
    {
        auto* row = new QWidget(parentWidget);
        row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(3);
        layout->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        auto* x = makeFloatSpin(row, vector->x);
        auto* y = makeFloatSpin(row, vector->y);
        layout->addWidget(makeAxisSpinCell(row, 'X', "x", x), 1);
        layout->addWidget(makeAxisSpinCell(row, 'Y', "y", y), 1);
        const auto apply = [this, entity, &component, &property, x, y]() {
            applyProperty(entity, component, property,
                glm::vec2{static_cast<float>(x->value()), static_cast<float>(y->value())});
        };
        connect(x, &QDoubleSpinBox::editingFinished, this, apply);
        connect(y, &QDoubleSpinBox::editingFinished, this, apply);
        valueSyncers_.push_back([readCurrent, x, y]() {
            const auto current = readCurrent();
            if (!current)
                return;
            if (const auto* v = std::get_if<glm::vec2>(&*current))
            {
                const double tx = static_cast<double>(v->x);
                const double ty = static_cast<double>(v->y);
                if (std::abs(x->value() - tx) > 1e-6)
                {
                    const QSignalBlocker b(x);
                    x->setValue(tx);
                }
                if (std::abs(y->value() - ty) > 1e-6)
                {
                    const QSignalBlocker b(y);
                    y->setValue(ty);
                }
            }
        });
        editor = row;
    }
    else if (const auto* vector = std::get_if<glm::vec3>(&value))
    {
        auto* row = new QWidget(parentWidget);
        row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(3);
        layout->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        constexpr char axisChars[3] = {'X', 'Y', 'Z'};
        constexpr const char* axisProps[3] = {"x", "y", "z"};
        std::array<QDoubleSpinBox*, 3> spins{};
        for (std::size_t index = 0; index < spins.size(); ++index)
        {
            spins[index] = makeFloatSpin(row, (*vector)[static_cast<glm::length_t>(index)]);
            layout->addWidget(makeAxisSpinCell(row, axisChars[index], axisProps[index], spins[index]), 1);
        }
        const auto apply = [this, entity, &component, &property, spins]() {
            applyProperty(entity, component, property, glm::vec3{
                static_cast<float>(spins[0]->value()),
                static_cast<float>(spins[1]->value()),
                static_cast<float>(spins[2]->value())});
        };
        for (auto* spin : spins)
            connect(spin, &QDoubleSpinBox::editingFinished, this, apply);
        valueSyncers_.push_back([readCurrent, spins]() {
            const auto current = readCurrent();
            if (!current)
                return;
            if (const auto* v = std::get_if<glm::vec3>(&*current))
            {
                for (std::size_t i = 0; i < spins.size(); ++i)
                {
                    const double target = static_cast<double>((*v)[static_cast<glm::length_t>(i)]);
                    if (std::abs(spins[i]->value() - target) > 1e-6)
                    {
                        const QSignalBlocker b(spins[i]);
                        spins[i]->setValue(target);
                    }
                }
            }
        });
        editor = row;
    }
    else if (const auto* vector = std::get_if<glm::vec4>(&value))
    {
        auto* row = new QWidget(parentWidget);
        row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        auto* layout = new QGridLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setHorizontalSpacing(3);
        layout->setVerticalSpacing(3);
        layout->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        layout->setColumnStretch(0, 1);
        layout->setColumnStretch(1, 1);
        const auto containsInsensitive = [](std::string_view haystack, std::string_view needle) {
            return std::search(
                haystack.begin(), haystack.end(),
                needle.begin(), needle.end(),
                [](const char a, const char b) {
                    return std::tolower(static_cast<unsigned char>(a))
                        == std::tolower(static_cast<unsigned char>(b));
                }) != haystack.end();
        };
        const bool isColor = containsInsensitive(property.id, "color")
            || containsInsensitive(property.id, "tint")
            || containsInsensitive(property.displayName, "color")
            || containsInsensitive(property.displayName, "tint");
        const char axisChars[4] = {
            isColor ? 'R' : 'X',
            isColor ? 'G' : 'Y',
            isColor ? 'B' : 'Z',
            isColor ? 'A' : 'W'};
        const char* axisProps[4] = {"x", "y", "z", isColor ? "a" : "w"};
        std::array<QDoubleSpinBox*, 4> spins{};
        for (std::size_t index = 0; index < spins.size(); ++index)
        {
            spins[index] = makeFloatSpin(row, (*vector)[static_cast<glm::length_t>(index)]);
            layout->addWidget(
                makeAxisSpinCell(row, axisChars[index], axisProps[index], spins[index]),
                static_cast<int>(index / 2),
                static_cast<int>(index % 2));
        }
        const auto apply = [this, entity, &component, &property, spins]() {
            applyProperty(entity, component, property, glm::vec4{
                static_cast<float>(spins[0]->value()),
                static_cast<float>(spins[1]->value()),
                static_cast<float>(spins[2]->value()),
                static_cast<float>(spins[3]->value())});
        };
        for (auto* spin : spins)
            connect(spin, &QDoubleSpinBox::editingFinished, this, apply);
        valueSyncers_.push_back([readCurrent, spins]() {
            const auto current = readCurrent();
            if (!current)
                return;
            if (const auto* v = std::get_if<glm::vec4>(&*current))
            {
                for (std::size_t i = 0; i < spins.size(); ++i)
                {
                    const double target = static_cast<double>((*v)[static_cast<glm::length_t>(i)]);
                    if (std::abs(spins[i]->value() - target) > 1e-6)
                    {
                        const QSignalBlocker b(spins[i]);
                        spins[i]->setValue(target);
                    }
                }
            }
        });
        editor = row;
    }
    else if(const auto* points=std::get_if<std::vector<glm::vec3>>(&value)) {
        auto* row=new QWidget(parentWidget);auto* layout=new QVBoxLayout(row);layout->setContentsMargins(0,0,0,0);
        auto* input=new QPlainTextEdit(row);input->setObjectName("ColliderConvexPoints");input->setPlaceholderText(Arc::Editor::I18n::translate("One point per line: X Y Z (4 to 256 points)"));input->setMaximumHeight(110);
        const auto formatPoints = [](const std::vector<glm::vec3>& pts) {
            QString text;
            for (const auto p : pts)
                text += QString("%1 %2 %3\n").arg(p.x,0,'g',9).arg(p.y,0,'g',9).arg(p.z,0,'g',9);
            return text;
        };
        input->setPlainText(formatPoints(*points));
        auto* apply=new QPushButton(Arc::Editor::I18n::translate("Apply Points"),row);apply->setObjectName("ApplyColliderConvexPoints");
        auto* status=new QLabel(row);status->setWordWrap(true);
        layout->addWidget(input);layout->addWidget(apply);layout->addWidget(status);
        connect(apply,&QPushButton::clicked,this,[this,entity,&component,&property,input,status]{
            std::vector<glm::vec3> candidate;std::istringstream lines(input->toPlainText().toStdString());std::string line;
            while(std::getline(lines,line)) {if(line.find_first_not_of(" \t\r")==std::string::npos)continue;std::istringstream parser(line);glm::vec3 p;std::string trailing;
                if(!(parser>>p.x>>p.y>>p.z)||(parser>>trailing)||candidate.size()>=256){status->setText(Arc::Editor::I18n::translate("Use exactly three finite numbers per line, up to 256 points."));return;}candidate.push_back(p);}
            applyProperty(entity,component,property,candidate);
        });
        valueSyncers_.push_back([readCurrent, formatPoints, input]() {
            const auto current = readCurrent();
            if (!current)
                return;
            if (const auto* pts = std::get_if<std::vector<glm::vec3>>(&*current))
            {
                const QString target = formatPoints(*pts);
                if (input->toPlainText() != target)
                {
                    const QSignalBlocker b(input);
                    input->setPlainText(target);
                }
            }
        });
        editor=row;
    }
    else if (const auto* asset = std::get_if<Arc::Core::Uuid>(&value))
    {
        const bool isAnimatorAsset = (component.id == "Animator" && property.id == "animation");
        const Arc::Assets::AssetType expectedType = property.assetType.value_or(
            Arc::Assets::AssetType::Unknown);
        auto* combo = new AssetReferenceCombo(parentWidget);
        Arc::Editor::Theme::configureComboBox(combo);
        combo->setMinimumWidth(0);
        combo->setMinimumContentsLength(4);
        combo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        const auto syncAssetCombo = [this, combo, expectedType, isAnimatorAsset, readCurrent](const std::optional<Arc::Core::Uuid> initialId) {
            Arc::Core::Uuid selectedId{};
            if (initialId.has_value())
            {
                selectedId = *initialId;
            }
            else if (const auto curVal = readCurrent())
            {
                if (const auto* id = std::get_if<Arc::Core::Uuid>(&*curVal))
                    selectedId = *id;
            }
            std::vector<std::pair<QString, QString>> desired;
            desired.emplace_back(Arc::Editor::I18n::translate("None"), QString{});
            bool foundSelected = !selectedId.isValid();
            auto appendByType = [&](const Arc::Assets::AssetType type) {
                for (const Arc::Assets::AssetRecord* record : assets_.findByType(type))
                {
                    if (record == nullptr || record->status != Arc::Assets::AssetImportStatus::Ready)
                        continue;
                    desired.emplace_back(
                        QString::fromStdWString(record->relativePath.wstring()),
                        QString::fromStdString(record->id.toString()));
                    if (record->id == selectedId)
                        foundSelected = true;
                }
            };
            if (isAnimatorAsset)
            {
                appendByType(Arc::Assets::AssetType::Flipbook);
                appendByType(Arc::Assets::AssetType::AnimationGraph);
            }
            else
            {
                appendByType(expectedType);
            }
            const QString targetData = selectedId.isValid() ? QString::fromStdString(selectedId.toString()) : QString{};
            if (selectedId.isValid() && !foundSelected)
            {
                desired.emplace_back(
                    QString(Arc::Editor::I18n::translate("Missing (%1)")).arg(targetData),
                    targetData);
            }
            syncComboItemsInPlace(combo, desired, targetData, true, 1);
        };
        syncAssetCombo(*asset);
        assetSyncers_.push_back([syncAssetCombo]() { syncAssetCombo(std::nullopt); });
        const auto applyAsset = [this, entity, &component, &property, combo, expectedType, isAnimatorAsset](
                                    const Arc::Core::Uuid id) {
            if (isAnimatorAsset)
            {
                if (!services_.isEditing() || !services_.editScene().isAlive(entity)
                    || !services_.editScene().hasComponent<Arc::Scene::AnimatorComponent>(entity))
                {
                    return;
                }
                auto next = services_.editScene().getComponent<Arc::Scene::AnimatorComponent>(entity);
                if (next.animationAsset == id)
                    return;
                if (id.isValid())
                {
                    const auto* rec = assets_.find(id);
                    if (rec == nullptr || rec->status == Arc::Assets::AssetImportStatus::Missing
                        || (rec->type != Arc::Assets::AssetType::Flipbook && rec->type != Arc::Assets::AssetType::AnimationGraph))
                    {
                        animatorLastError_ = Arc::Editor::I18n::translate("Animator requires a Flipbook or an animation graph with a compatible Sprite or Skeleton");
                        scheduleRefresh();
                        return;
                    }
                    std::string valErr;
                    if (rec->type == Arc::Assets::AssetType::Flipbook)
                    {
                        if (!Arc::Assets::validateAnimatorTarget(services_.editScene(), entity, rec->type, nullptr, valErr))
                        {
                            animatorLastError_ = Arc::Editor::I18n::translate(valErr.c_str());
                            scheduleRefresh();
                            return;
                        }
                    }
                    else
                    {
                        const auto graph = Arc::Assets::loadAnimationGraph(assetRoot_, assets_, id, valErr);
                        if (!graph.has_value()
                            || !Arc::Assets::validateAnimatorTarget(services_.editScene(), entity, rec->type, &*graph, valErr))
                        {
                            animatorLastError_ = Arc::Editor::I18n::translate(valErr.c_str());
                            scheduleRefresh();
                            return;
                        }
                    }
                }
                next.animationAsset = id;
                next.initialGraphState = {};
                next.boolOverrides.clear();
                next.numberOverrides.clear();
                next.legacyGraphView = false;
                animatorLastError_.clear();
                static_cast<void>(services_.executeCommand(
                    std::make_unique<Arc::Editor::SetAnimatorCommand>(entity, std::move(next))));
                return;
            }
            if (id.isValid()
                && !assets_.isValidReference(id, expectedType))
            {
                return;
            }
            const int index = combo->findData(QString::fromStdString(id.toString()));
            if (index >= 0)
                combo->setCurrentIndex(index);
            applyProperty(entity, component, property, id);
        };
        connect(combo, &QComboBox::currentIndexChanged, this,
            [applyAsset, combo](int) {
                const QString value = combo->currentData().toString();
                if (value.isEmpty())
                {
                    applyAsset({});
                    return;
                }
                const auto id = Arc::Core::Uuid::parse(value.toStdString());
                if (id.has_value())
                    applyAsset(*id);
            });
        combo->assetDropped = applyAsset;
        valueSyncers_.push_back([readCurrent, combo]() {
            const auto current = readCurrent();
            if (!current)
                return;
            if (const auto* id = std::get_if<Arc::Core::Uuid>(&*current))
            {
                const QString target = id->isValid() ? QString::fromStdString(id->toString()) : QString{};
                const int idx = combo->findData(target);
                if (idx >= 0 && combo->currentIndex() != idx)
                {
                    const QSignalBlocker b(combo);
                    combo->setCurrentIndex(idx);
                }
            }
        });
        editor = combo;
    }

    if (editor == nullptr)
        editor = new QLabel(Arc::Editor::I18n::translate("Unsupported"), parentWidget);
    editor->setEnabled(services_.isEditing());
    editor->setObjectName(QString::fromStdString(component.id+"_"+property.id));
    return editor;
}

#include "InspectorCards.inl"
#include "InspectorPhysics.inl"

#include "ComponentEditors.inl"
