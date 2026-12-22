#pragma once

#include "EditorLanguage.h"
#include "EditorTheme.h"

#include <Arc/Animation/AnimationGraph.h>
#include <Arc/Animation/CharacterSkinning.h>
#include <Arc/Animation/JointTransformSpace.h>
#include <Arc/Animation/Skeleton.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/Model.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Scene/TransformSpace.h>

#include <QCheckBox>
#include "SkeletonWheel.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QStyle>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QWidget>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Arc::Editor
{

inline QString transformSpaceErrorText(const Scene::TransformSpaceError error)
{
    using E = Scene::TransformSpaceError;
    switch (error)
    {
    case E::None:
    case E::NoChange:
        return {};
    case E::InvalidTarget:
        return I18n::translate("Transform target is invalid or no longer alive.");
    case E::InvalidInput:
        return I18n::translate("Transform input value is invalid or non-finite.");
    case E::MissingInstance:
        return I18n::translate("World space requires a scene character instance.");
    case E::StalePose:
        return I18n::translate("Skeleton pose is stale (revision mismatch); reset to reference pose.");
    case E::SingularParent:
        return I18n::translate("Parent transform is singular (zero scale); World editing is read-only. Switch to Local to fix.");
    case E::DegenerateBasis:
        return I18n::translate("Transform has degenerate (zero-length) axis; World rotation/scale is read-only.");
    case E::Shear:
        return I18n::translate("Transform contains shear from non-uniform parent scale; rotation/scale is read-only (position remains editable).");
    case E::Unrepresentable:
        return I18n::translate("Target transform cannot be accurately represented in local TRS.");
    }
    return {};
}

struct SkeletonInspectorModelResult
{
    bool ok = false;
    Core::Uuid modelAsset;
    std::string contentHash;
    std::shared_ptr<const Assets::ModelAsset> model;
    std::string error;
};

struct SkeletonInspectorPoseState
{
    std::shared_ptr<Animation::SkeletonPose> pose;
    std::uint64_t skeletonRevision = 0;
    bool showInViewport = false;
    std::optional<std::uint32_t> selectedNode;
};

struct SkeletonInspectorBridge
{
    using Expansion = std::unordered_map<std::string, std::unordered_map<unsigned,bool>>;
    std::shared_ptr<Expansion> expansion = std::make_shared<Expansion>();
    std::function<bool()> isSessionValid;
    std::function<std::shared_ptr<const Assets::ModelAsset>(Core::Uuid resourceId)> cachedModelSnapshot;
    std::function<void(Core::Uuid resourceId,
                       Core::Uuid docId,
                       std::size_t docGen,
                       std::function<void(SkeletonInspectorModelResult)> callback)> requestModelSnapshot;
    std::function<std::optional<SkeletonInspectorPoseState>(Core::Uuid owner, Core::Uuid skeleton)> loadPoseState;
    std::function<bool(Core::Uuid owner,
                       Core::Uuid skeleton,
                       const std::shared_ptr<const Assets::ModelAsset>& model,
                       std::shared_ptr<Animation::SkeletonPose> pose,
                       bool showInViewport,
                       std::optional<std::uint32_t> selectedNode,
                       std::string& outError)> applyPoseState;
    std::function<Scene::TransformSpaceError(
        Core::Uuid owner,
        Core::Uuid skeleton,
        const std::shared_ptr<const Assets::ModelAsset>& model,
        std::uint32_t node,
        Animation::JointTransformSpace space,
        const Scene::TransformFieldsEdit& fields,
        bool showInViewport,
        std::optional<std::uint32_t> selectedNode,
        std::string& outError)> editJointPose;
    std::function<bool(Core::Uuid owner, Core::Uuid skeleton)> undoJointPose;
    std::function<bool(Core::Uuid owner, Core::Uuid skeleton)> redoJointPose;
    std::function<bool(Core::Uuid owner, Core::Uuid skeleton)> canUndoJointPose;
    std::function<bool(Core::Uuid owner, Core::Uuid skeleton)> canRedoJointPose;
    std::function<void(Core::Uuid owner, Core::Uuid skeleton)> clearPoseState;
    std::function<void(Core::Uuid owner, Core::Uuid skeleton, std::optional<std::uint32_t> node)> setSelectedViewportJoint;
    std::function<bool()> skinningNormalDebug;
    std::function<void(bool)> setSkinningNormalDebug;
    std::function<void(Scene::Entity)> selectEntity;
};

// Header-only (NO Q_OBJECT) inline Skeleton component widget embedded inside InspectorPanel.
// Zero-popup workflow: displays compact summary, show-in-viewport & normal-debug toggles,
// searchable SkeletonTree (~195px fixed height), single-channel SkeletonPosePreview
// (1e-5..10000.0 scale, 6 decimals, noButtons), Direct/Indirect affected bound meshes list,
// and SkeletonPreviewStatus. All pose edits are strictly read-only (no Scene/Undo writes,
// no InspectorPanel rebuild).
class SkeletonInspectorWidget final : public QWidget
{
public:
    enum class PoseEditChannel { Translation, Rotation, Scale };

    SkeletonInspectorWidget(
        EditorServices& services,
        const Assets::AssetRegistry& assets,
        const Scene::Entity ownerEntity,
        SkeletonInspectorBridge bridge,
        QWidget* parent = nullptr)
        : QWidget(parent)
        , services_(services)
        , assets_(assets)
        , owner_(ownerEntity)
        , bridge_(std::move(bridge))
        , capturedDocId_(services.documentId())
        , capturedDocGen_(services.documentGeneration())
    {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
        buildUi();
        modeListener_ = services_.onModeChanged([this](const EditorMode mode) {
            if (mode != EditorMode::Edit)
                stopAndReleaseClipPreview(false);
            updateClipControlsEnabled();
        });
        loadFromOwner();
    }

    ~SkeletonInspectorWidget() override
    {
        stopAndReleaseClipPreview(false);
        if (modeListener_ != 0)
        {
            services_.removeListener(modeListener_);
            modeListener_ = 0;
        }
    }

    [[nodiscard]] Core::Uuid ownerEntityId() const noexcept { return owner_.id; }
    [[nodiscard]] Core::Uuid activeSkeletonId() const noexcept { return activeSkeletonId_; }
    [[nodiscard]] bool hasLoadedModel() const noexcept { return static_cast<bool>(model_); }

    void selectNodeInPlace(const Core::Uuid skeletonId, const std::optional<std::uint32_t> nodeIdx)
    {
        if (!model_)
            return;
        if (skeletonId.isValid() && skeletonId != activeSkeletonId_)
        {
            if (skeletonCombo_ != nullptr)
            {
                const int idx = skeletonCombo_->findData(QString::fromStdString(skeletonId.toString()));
                if (idx >= 0)
                {
                    const QSignalBlocker b(skeletonCombo_);
                    skeletonCombo_->setCurrentIndex(idx);
                    activeSkeletonId_ = skeletonId;
                    rebuildTree();
                }
            }
        }
        selectedNode_ = nodeIdx;
        if (tree_ && !allNodes_->isChecked() && revealPath() != revealed_)
            rebuildTree();
        if (tree_ != nullptr)
        {
            const QSignalBlocker b(tree_);
            tree_->clearSelection();
            if (nodeIdx.has_value())
            {
                QTreeWidgetItemIterator it(tree_);
                while (*it != nullptr)
                {
                    if ((*it)->data(0, Qt::UserRole).toUInt() == *nodeIdx)
                    {
                        for(auto* p=(*it)->parent();p;p=p->parent()) p->setExpanded(true);
                        tree_->setCurrentItem(*it);
                        (*it)->setSelected(true);
                        tree_->scrollToItem(*it);
                        break;
                    }
                    ++it;
                }
            }
        }
        syncNodeEditorsFromCurrentPose();
        refreshAffectedMeshes();
    }

    void syncPoseInPlace(const Core::Uuid skeletonId, const Animation::SkeletonPose& pose)
    {
        if (!model_ || skeletonId != activeSkeletonId_)
            return;
        currentPose_ = std::make_shared<Animation::SkeletonPose>(pose);
        syncNodeEditorsFromCurrentPose();
        refreshHistoryButtons();
    }

    void syncShowInViewportInPlace(const bool visible)
    {
        if (showCheck_ == nullptr)
            return;
        const QSignalBlocker b(showCheck_);
        showCheck_->setChecked(visible);
    }

    void syncNormalDebugInPlace(const bool enabled)
    {
        if (normalDebugCheck_ == nullptr)
            return;
        const QSignalBlocker b(normalDebugCheck_);
        normalDebugCheck_->setChecked(enabled);
    }

    bool applyPoseSnapshot(const Animation::SkeletonPose& pose)
    {
        if (!model_ || !activeSkeletonId_.isValid() || !isContextFresh())
            return false;
        currentPose_ = std::make_shared<Animation::SkeletonPose>(pose);
        syncNodeEditorsFromCurrentPose();
        return commitCurrentPose();
    }

private:
    static QDoubleSpinBox* makeCompactSpin(
        const double minVal,
        const double maxVal,
        const double step,
        const int decimals,
        QWidget* parent)
    {
        auto* spin = new QDoubleSpinBox(parent);
        spin->setDecimals(decimals);
        spin->setRange(minVal, maxVal);
        spin->setSingleStep(step);
        spin->setProperty("noButtons", true);
        spin->setKeyboardTracking(false);
        spin->setMinimumWidth(0);
        spin->setMaximumWidth(84);
        spin->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        return spin;
    }

    static bool isFinitePose(const Animation::JointTransform& tr) noexcept
    {
        const auto ok3 = [](const glm::vec3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        };
        return ok3(tr.translation) && ok3(tr.scale)
            && std::isfinite(tr.rotation.w) && std::isfinite(tr.rotation.x)
            && std::isfinite(tr.rotation.y) && std::isfinite(tr.rotation.z);
    }

    [[nodiscard]] bool isContextFresh() const
    {
        if (!services_.isEditing())
            return false;
        if (bridge_.isSessionValid && !bridge_.isSessionValid())
            return false;
        if (services_.documentId() != capturedDocId_ || services_.documentGeneration() != capturedDocGen_)
            return false;
        return services_.editScene().isAlive(owner_)
            && services_.editScene().hasComponent<Scene::SkeletonComponent>(owner_);
    }

    [[nodiscard]] const Animation::Skeleton* activeSkeleton() const
    {
        if (!model_ || !activeSkeletonId_.isValid())
            return nullptr;
        for (const auto& skel : model_->skeletons)
        {
            if (skel.id == activeSkeletonId_)
                return &skel;
        }
        return nullptr;
    }

    void setStatus(const QString& text, const bool isWarning)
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
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(5);

        summaryLabel_ = new QLabel(I18n::translate("Loading skeleton asset..."), this);
        summaryLabel_->setWordWrap(true);
        summaryLabel_->setProperty("muted", true);
        summaryLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
        root->addWidget(summaryLabel_);

        skeletonRow_ = new QWidget(this);
        auto* skelRowLayout = new QHBoxLayout(skeletonRow_);
        skelRowLayout->setContentsMargins(0, 0, 0, 0);
        skelRowLayout->setSpacing(4);
        auto* skelLbl = new QLabel(I18n::translate("Skeleton"), skeletonRow_);
        skelLbl->setProperty("muted", true);
        skeletonCombo_ = new QComboBox(skeletonRow_);
        skeletonCombo_->setMinimumWidth(0);
        skeletonCombo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        skelRowLayout->addWidget(skelLbl);
        skelRowLayout->addWidget(skeletonCombo_, 1);
        skeletonRow_->setVisible(false);
        root->addWidget(skeletonRow_);

        connect(skeletonCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](const int idx) {
            if (idx < 0 || skeletonCombo_ == nullptr)
                return;
            stopAndReleaseClipPreview(false);
            const auto parsed = Core::Uuid::parse(skeletonCombo_->itemData(idx).toString().toStdString());
            if (!parsed.has_value() || *parsed == activeSkeletonId_)
                return;
            activeSkeletonId_ = *parsed;
            syncStateForActiveSkeleton();
        });

        auto* toggleRow = new QHBoxLayout();
        toggleRow->setContentsMargins(0, 0, 0, 0);
        toggleRow->setSpacing(8);

        showCheck_ = new QCheckBox(I18n::translate("Show skeleton"), this);
        showCheck_->setToolTip(I18n::translate("Show Skeleton in Viewport"));
        showCheck_->setObjectName("SkeletonShowInViewport");
        showCheck_->setEnabled(services_.isEditing());
        connect(showCheck_, &QCheckBox::toggled, this, [this](const bool checked) {
            if (!isContextFresh() || !model_ || !activeSkeletonId_.isValid())
                return;
            ensurePoseInitialized();
            if (!checked)
            {
                if (bridge_.setSelectedViewportJoint)
                    bridge_.setSelectedViewportJoint(owner_.id, activeSkeletonId_, std::nullopt);
            }
            static_cast<void>(commitCurrentPose());
        });
        toggleRow->addWidget(showCheck_);

        normalDebugCheck_ = new QCheckBox(I18n::translate("Normal Debug"), this);
        normalDebugCheck_->setObjectName("SkeletonNormalDebug");
        normalDebugCheck_->setChecked(bridge_.skinningNormalDebug && bridge_.skinningNormalDebug());
        normalDebugCheck_->setEnabled(services_.isEditing() && static_cast<bool>(bridge_.setSkinningNormalDebug));
        connect(normalDebugCheck_, &QCheckBox::toggled, this, [this](const bool checked) {
            if (bridge_.setSkinningNormalDebug)
                bridge_.setSkinningNormalDebug(checked);
        });
        toggleRow->addWidget(normalDebugCheck_);
        toggleRow->addStretch(1);
        root->addLayout(toggleRow);

        auto* actionRow = new QHBoxLayout();
        actionRow->setContentsMargins(0, 0, 0, 0);
        actionRow->setSpacing(4);
        resetBtn_ = new QPushButton(I18n::translate("Reset Reference Pose"), this);
        resetBtn_->setAutoDefault(false);
        resetBtn_->setDefault(false);
        resetBtn_->setEnabled(false);
        connect(resetBtn_, &QPushButton::clicked, this, [this]() {
            stopAndReleaseClipPreview(false);
            resetToReferencePose();
        });
        actionRow->addWidget(resetBtn_);
        actionRow->addStretch(1);
        root->addLayout(actionRow);

        filterEdit_ = new QLineEdit(this);
        filterEdit_->setObjectName("SkeletonFilter");
        filterEdit_->setPlaceholderText(I18n::translate("Filter joints..."));
        filterEdit_->setClearButtonEnabled(true);
        filterEdit_->setMinimumWidth(0);
        connect(filterEdit_, &QLineEdit::textChanged, this, [this](const QString& text) {
            applyTreeFilter(text);
        });
        auto* filterRow = new QHBoxLayout;
        filterRow->addWidget(filterEdit_,1);
        allNodes_ = new QCheckBox(I18n::translate("All nodes"), this);
        allNodes_->setObjectName("SkeletonAllNodes");
        filterRow->addWidget(allNodes_);
        root->addLayout(filterRow);
        connect(allNodes_, &QCheckBox::toggled, this, [this]{
            rebuildTree();
            selectNodeInPlace(activeSkeletonId_,selectedNode_);
        });

        tree_ = new QTreeWidget(this);
        tree_->setObjectName("SkeletonTree");
        tree_->setColumnCount(1);
        tree_->setHeaderHidden(true);
        tree_->setIndentation(10);
        tree_->setTextElideMode(Qt::ElideMiddle);
        tree_->setFixedHeight(166);
        new SkeletonWheel(tree_);
        tree_->setUniformRowHeights(true);
        tree_->setRootIsDecorated(true);
        tree_->setSelectionMode(QAbstractItemView::SingleSelection);
        tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        tree_->header()->setStretchLastSection(false);
        tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        const auto remember = [this](QTreeWidgetItem* item) {
            if (filterEdit_->text().trimmed().isEmpty())
                expansion()[item->data(0,Qt::UserRole).toUInt()]=item->isExpanded();
        };
        connect(tree_, &QTreeWidget::itemExpanded, this, remember);
        connect(tree_, &QTreeWidget::itemCollapsed, this, remember);
        connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* current, QTreeWidgetItem*) {
            if (current == nullptr)
            {
                selectedNode_.reset();
            }
            else
            {
                selectedNode_ = current->data(0, Qt::UserRole).toUInt();
            }
            syncNodeEditorsFromCurrentPose();
            refreshAffectedMeshes();
            if (isContextFresh() && activeSkeletonId_.isValid() && bridge_.setSelectedViewportJoint)
            {
                const bool show = (showCheck_ != nullptr && showCheck_->isChecked());
                bridge_.setSelectedViewportJoint(owner_.id, activeSkeletonId_, show ? selectedNode_ : std::nullopt);
            }
        });
        root->addWidget(tree_);

        posePreviewBox_ = new QWidget(this);
        posePreviewBox_->setObjectName("SkeletonPosePreview");
        posePreviewBox_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
        auto* poseLayout = new QVBoxLayout(posePreviewBox_);
        poseLayout->setContentsMargins(0, 2, 0, 2);
        poseLayout->setSpacing(3);

        auto* spaceRow = new QHBoxLayout();
        spaceRow->setContentsMargins(0, 0, 0, 0);
        spaceRow->setSpacing(4);
        auto* spaceLbl = new QLabel(I18n::translate("Space"), posePreviewBox_);
        spaceLbl->setProperty("muted", true);
        spaceCombo_ = new QComboBox(posePreviewBox_);
        spaceCombo_->setObjectName("SkeletonTransformSpace");
        Theme::configureComboBox(spaceCombo_);
        spaceCombo_->addItem(I18n::translate("Local (Parent Joint)"), static_cast<int>(Animation::JointTransformSpace::Local));
        spaceCombo_->addItem(I18n::translate("Model (Model Root)"), static_cast<int>(Animation::JointTransformSpace::Model));
        spaceCombo_->addItem(I18n::translate("World (Scene)"), static_cast<int>(Animation::JointTransformSpace::World));
        spaceCombo_->setToolTip(I18n::translate("Local: relative to parent skeleton node; Model: relative to imported model space; World: relative to scene space via character root"));
        spaceCombo_->setCurrentIndex(0);
        spaceCombo_->setMinimumWidth(0);
        spaceCombo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        if (!owner_.id.isValid() || !services_.editScene().isAlive(owner_))
        {
            if (auto* model = qobject_cast<QStandardItemModel*>(spaceCombo_->model()))
            {
                if (auto* worldItem = model->item(2))
                    worldItem->setEnabled(false);
            }
        }
        connect(spaceCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](const int idx) {
            if (idx < 0 || spaceCombo_ == nullptr)
                return;
            const auto nextSpace = static_cast<Animation::JointTransformSpace>(spaceCombo_->itemData(idx).toInt());
            if (nextSpace == currentSpace_)
                return;
            currentSpace_ = nextSpace;
            syncNodeEditorsFromCurrentPose();
        });
        spaceRow->addWidget(spaceLbl);
        spaceRow->addWidget(spaceCombo_, 1);
        poseLayout->addLayout(spaceRow);

        auto* historyRow = new QHBoxLayout();
        historyRow->setContentsMargins(0, 0, 0, 0);
        historyRow->setSpacing(4);
        undoBtn_ = new QPushButton(I18n::translate("Preview Undo"), posePreviewBox_);
        undoBtn_->setObjectName("SkeletonPoseUndo");
        undoBtn_->setAutoDefault(false);
        undoBtn_->setDefault(false);
        undoBtn_->setEnabled(false);
        connect(undoBtn_, &QPushButton::clicked, this, [this]() {
            if (!isContextFresh() || !activeSkeletonId_.isValid() || !bridge_.undoJointPose)
                return;
            if (bridge_.undoJointPose(owner_.id, activeSkeletonId_))
            {
                if (bridge_.loadPoseState)
                {
                    if (const auto st = bridge_.loadPoseState(owner_.id, activeSkeletonId_); st && st->pose)
                        currentPose_ = st->pose;
                }
                syncNodeEditorsFromCurrentPose();
                refreshHistoryButtons();
                setStatus(I18n::translate("Preview pose undone (scene & undo untouched)"), false);
            }
        });
        redoBtn_ = new QPushButton(I18n::translate("Preview Redo"), posePreviewBox_);
        redoBtn_->setObjectName("SkeletonPoseRedo");
        redoBtn_->setAutoDefault(false);
        redoBtn_->setDefault(false);
        redoBtn_->setEnabled(false);
        connect(redoBtn_, &QPushButton::clicked, this, [this]() {
            if (!isContextFresh() || !activeSkeletonId_.isValid() || !bridge_.redoJointPose)
                return;
            if (bridge_.redoJointPose(owner_.id, activeSkeletonId_))
            {
                if (bridge_.loadPoseState)
                {
                    if (const auto st = bridge_.loadPoseState(owner_.id, activeSkeletonId_); st && st->pose)
                        currentPose_ = st->pose;
                }
                syncNodeEditorsFromCurrentPose();
                refreshHistoryButtons();
                setStatus(I18n::translate("Preview pose redone (scene & undo untouched)"), false);
            }
        });
        historyRow->addWidget(undoBtn_);
        historyRow->addWidget(redoBtn_);
        historyRow->addStretch(1);
        poseLayout->addLayout(historyRow);

        selectedNodeLabel_ = new QLabel(I18n::translate("Select a joint/node to preview local pose"), posePreviewBox_);
        selectedNodeLabel_->setProperty("muted", true);
        selectedNodeLabel_->setWordWrap(true);
        selectedNodeLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
        poseLayout->addWidget(selectedNodeLabel_);

        auto* grid = new QGridLayout();
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(3);
        grid->setVerticalSpacing(3);

        const std::array<QString, 3> rowLabels = {
            I18n::translate("Pos"),
            I18n::translate("Rot"),
            I18n::translate("Scale")
        };
        for (int r = 0; r < 3; ++r)
        {
            auto* lbl = new QLabel(rowLabels[static_cast<std::size_t>(r)], posePreviewBox_);
            lbl->setProperty("muted", true);
            lbl->setMinimumWidth(34);
            grid->addWidget(lbl, r, 0);
        }

        const auto wireSpin = [this](QDoubleSpinBox* spin, const PoseEditChannel channel) {
            connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, channel](double) {
                if (!syncingEditors_)
                    applyEditedNodeTransform(channel);
            });
        };

        static constexpr const char* kPosSpinNames[3] = {
            "SkeletonPosePosX", "SkeletonPosePosY", "SkeletonPosePosZ"};
        static constexpr const char* kRotSpinNames[3] = {
            "SkeletonPoseRotX", "SkeletonPoseRotY", "SkeletonPoseRotZ"};
        static constexpr const char* kScaleSpinNames[3] = {
            "SkeletonPoseScaleX", "SkeletonPoseScaleY", "SkeletonPoseScaleZ"};
        for (int i = 0; i < 3; ++i)
        {
            posSpins_[static_cast<std::size_t>(i)] = makeCompactSpin(-10000.0, 10000.0, 0.05, 4, posePreviewBox_);
            posSpins_[static_cast<std::size_t>(i)]->setObjectName(QString::fromLatin1(kPosSpinNames[i]));
            rotSpins_[static_cast<std::size_t>(i)] = makeCompactSpin(-360.0, 360.0, 1.0, 2, posePreviewBox_);
            rotSpins_[static_cast<std::size_t>(i)]->setObjectName(QString::fromLatin1(kRotSpinNames[i]));
            scaleSpins_[static_cast<std::size_t>(i)] = makeCompactSpin(0.00001, 10000.0, 0.01, 6, posePreviewBox_);
            scaleSpins_[static_cast<std::size_t>(i)]->setObjectName(QString::fromLatin1(kScaleSpinNames[i]));
            wireSpin(posSpins_[static_cast<std::size_t>(i)], PoseEditChannel::Translation);
            wireSpin(rotSpins_[static_cast<std::size_t>(i)], PoseEditChannel::Rotation);
            wireSpin(scaleSpins_[static_cast<std::size_t>(i)], PoseEditChannel::Scale);
            grid->addWidget(posSpins_[static_cast<std::size_t>(i)], 0, i + 1);
            grid->addWidget(rotSpins_[static_cast<std::size_t>(i)], 1, i + 1);
            grid->addWidget(scaleSpins_[static_cast<std::size_t>(i)], 2, i + 1);
            grid->setColumnStretch(i + 1, 1);
        }
        poseLayout->addLayout(grid);
        setPoseEditorsEnabled(false);
        root->addWidget(posePreviewBox_);

        // ===== Stage 9J / A3: Lightweight In-Memory 3D Animation Clip Read-Only Preview =====
        clipPreviewBox_ = new QWidget(this);
        auto* clipLayout = new QVBoxLayout(clipPreviewBox_);
        clipLayout->setContentsMargins(0, 2, 0, 2);
        clipLayout->setSpacing(4);

        auto* clipRow1 = new QHBoxLayout();
        clipRow1->setContentsMargins(0, 0, 0, 0);
        clipRow1->setSpacing(4);
        auto* clipLbl = new QLabel(I18n::translate("Clip"), clipPreviewBox_);
        clipLbl->setProperty("muted", true);
        clipCombo_ = new QComboBox(clipPreviewBox_);
        clipCombo_->setObjectName("SkeletonClipCombo");
        Theme::configureComboBox(clipCombo_);
        clipCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        clipCombo_->setMinimumContentsLength(8);
        clipCombo_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        connect(clipCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (syncingClipUi_)
                return;
            stopAndReleaseClipPreview(false);
            syncClipDurationRange();
        });
        clipRow1->addWidget(clipLbl);
        clipRow1->addWidget(clipCombo_, 1);
        clipLayout->addLayout(clipRow1);

        auto* clipRow2 = new QHBoxLayout();
        clipRow2->setContentsMargins(0, 0, 0, 0);
        clipRow2->setSpacing(3);
        clipPlayBtn_ = new QPushButton(I18n::translate("Play"), clipPreviewBox_);
        clipPlayBtn_->setObjectName("SkeletonClipPlay");
        clipPlayBtn_->setAutoDefault(false);
        clipPlayBtn_->setDefault(false);
        connect(clipPlayBtn_, &QPushButton::clicked, this, [this]() { startClipPlayback(); });

        clipPauseBtn_ = new QPushButton(I18n::translate("Pause"), clipPreviewBox_);
        clipPauseBtn_->setObjectName("SkeletonClipPause");
        clipPauseBtn_->setAutoDefault(false);
        clipPauseBtn_->setDefault(false);
        connect(clipPauseBtn_, &QPushButton::clicked, this, [this]() { pauseClipPlayback(); });

        clipStopBtn_ = new QPushButton(I18n::translate("Stop"), clipPreviewBox_);
        clipStopBtn_->setObjectName("SkeletonClipStop");
        clipStopBtn_->setAutoDefault(false);
        clipStopBtn_->setDefault(false);
        connect(clipStopBtn_, &QPushButton::clicked, this, [this]() { stopAndReleaseClipPreview(true); });

        clipTimeSpin_ = makeCompactSpin(0.0, 60.0, 0.05, 3, clipPreviewBox_);
        clipTimeSpin_->setObjectName("SkeletonClipTime");
        clipTimeSpin_->setMaximumWidth(64);
        connect(clipTimeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](const double seconds) {
            if (syncingClipUi_)
                return;
            seekClipPreview(seconds);
        });

        clipLoopCheck_ = new QCheckBox(I18n::translate("Loop"), clipPreviewBox_);
        clipLoopCheck_->setObjectName("SkeletonClipLoop");
        clipLoopCheck_->setChecked(true);
        connect(clipLoopCheck_, &QCheckBox::toggled, this, [this](bool) {
            if (syncingClipUi_ || !clipPlayer_)
                return;
            const bool wasPlaying = clipPlayTimer_ != nullptr && clipPlayTimer_->isActive();
            const double curTime = clipPlayer_->playback().time;
            stopAndReleaseClipPreview(false);
            if (ensureClipPlayerBound())
            {
                clipPlayer_->seek(curTime);
                sampleAndSubmitClipPose();
                if (wasPlaying)
                {
                    clipPlayer_->setPaused(false);
                    clipElapsed_.restart();
                    clipPlayTimer_->start();
                }
            }
        });

        clipRow2->addWidget(clipPlayBtn_);
        clipRow2->addWidget(clipPauseBtn_);
        clipRow2->addWidget(clipStopBtn_);
        clipRow2->addWidget(clipTimeSpin_);
        clipRow2->addWidget(clipLoopCheck_);
        clipRow2->addStretch(1);
        clipLayout->addLayout(clipRow2);

        clipPreviewBox_->setVisible(false);
        root->addWidget(clipPreviewBox_);

        clipPlayTimer_ = new QTimer(this);
        clipPlayTimer_->setInterval(16);
        connect(clipPlayTimer_, &QTimer::timeout, this, [this]() { advanceClipPlayback(); });

        meshToggle_ = new QPushButton(I18n::translate("Affected meshes (%1)").arg(0), this);
        meshToggle_->setObjectName("SkeletonMeshesToggle");
        meshToggle_->setAutoDefault(false);
        meshToggle_->setDefault(false);
        meshToggle_->setCheckable(true);
        meshToggle_->setFlat(true);
        meshToggle_->setToolTip(I18n::translate("Affected Bound Meshes (Direct / Indirect)"));
        root->addWidget(meshToggle_);
        affectedMeshesList_ = new QListWidget(this);
        affectedMeshesList_->hide();
        new SkeletonWheel(affectedMeshesList_);
        connect(meshToggle_, &QPushButton::toggled, affectedMeshesList_, &QWidget::setVisible);
        affectedMeshesList_->setObjectName("SkeletonAffectedMeshes");
        affectedMeshesList_->setMaximumHeight(88);
        affectedMeshesList_->setMinimumHeight(40);
        affectedMeshesList_->setSelectionMode(QAbstractItemView::SingleSelection);
        affectedMeshesList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        connect(affectedMeshesList_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
            if (item == nullptr)
                return;
            const auto meshEntId = Core::Uuid::parse(item->data(Qt::UserRole).toString().toStdString());
            if (!meshEntId.has_value())
                return;
            highlightWeightedNodesForMeshEntity(*meshEntId);
        });
        connect(affectedMeshesList_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
            if (item == nullptr || !bridge_.selectEntity)
                return;
            const auto meshEntId = Core::Uuid::parse(item->data(Qt::UserRole).toString().toStdString());
            if (!meshEntId.has_value())
                return;
            const Scene::Entity target{*meshEntId};
            if (services_.editScene().isAlive(target))
                bridge_.selectEntity(target);
        });
        root->addWidget(affectedMeshesList_);

        statusLabel_ = new QLabel(I18n::translate("Ready (read-only pose preview; scene & undo untouched)"), this);
        statusLabel_->setObjectName("SkeletonPreviewStatus");
        statusLabel_->setWordWrap(true);
        statusLabel_->setProperty("muted", true);
        statusLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
        root->addWidget(statusLabel_);
    }

    void setPoseEditorsEnabled(const bool enabled)
    {
        for (auto* s : posSpins_) if (s != nullptr) s->setEnabled(enabled);
        for (auto* s : rotSpins_) if (s != nullptr) s->setEnabled(enabled);
        for (auto* s : scaleSpins_) if (s != nullptr) s->setEnabled(enabled);
    }

    void loadFromOwner()
    {
        if (!services_.editScene().isAlive(owner_)
            || !services_.editScene().hasComponent<Scene::SkeletonComponent>(owner_))
        {
            setStatus(I18n::translate("Skeleton component unavailable."), true);
            return;
        }
        const auto& skelComp = services_.editScene().getComponent<Scene::SkeletonComponent>(owner_);
        modelAssetId_ = skelComp.modelAsset;
        const Core::Uuid lookupId = skelComp.skeletonAssets.empty()
            ? skelComp.modelAsset
            : skelComp.skeletonAssets.front();

        QString modelName = QString::fromStdString(skelComp.modelAsset.toString());
        if (const auto* rec = assets_.find(skelComp.modelAsset))
            modelName = QString::fromStdWString(rec->relativePath.wstring());
        summaryLabel_->setText(
            QString(I18n::translate("Model: %1 | Skeletons: %2"))
                .arg(modelName)
                .arg(static_cast<qulonglong>(skelComp.skeletonAssets.size())));

        if (bridge_.cachedModelSnapshot && lookupId.isValid())
        {
            if (auto cached = bridge_.cachedModelSnapshot(lookupId))
            {
                std::string hash;
                if (const auto* ownerRec = Assets::modelResourceOwner(assets_, lookupId))
                    hash = ownerRec->contentHash;
                onModelLoaded(SkeletonInspectorModelResult{true, cached->id, std::move(hash), std::move(cached), {}});
                return;
            }
        }

        if (bridge_.requestModelSnapshot && lookupId.isValid())
        {
            setStatus(I18n::translate("Loading skeleton asset..."), false);
            QPointer<QWidget> self(this);
            const Core::Uuid capDocId = capturedDocId_;
            const std::size_t capDocGen = capturedDocGen_;
            bridge_.requestModelSnapshot(lookupId, capDocId, capDocGen, [self, this](SkeletonInspectorModelResult res) {
                if (self.isNull())
                    return;
                onModelLoaded(std::move(res));
            });
        }
    }

    void onModelLoaded(SkeletonInspectorModelResult res)
    {
        if (!isContextFresh())
        {
            setStatus(I18n::translate("Stale skeleton inspection result discarded."), true);
            return;
        }
        if (!res.ok || !res.model)
        {
            setStatus(
                res.error.empty()
                    ? I18n::translate("Failed to inspect skeleton asset.")
                    : QString::fromStdString(res.error),
                true);
            return;
        }

        const auto& skelComp = services_.editScene().getComponent<Scene::SkeletonComponent>(owner_);
        if (skelComp.modelAsset.isValid() && res.model->id != skelComp.modelAsset)
        {
            setStatus(I18n::translate("Stale skeleton model identity discarded."), true);
            return;
        }

        model_ = std::move(res.model);
        modelHash_ = std::move(res.contentHash);

        {
            const QSignalBlocker b(skeletonCombo_);
            skeletonCombo_->clear();
            for (const auto& skel : model_->skeletons)
            {
                if (!skelComp.skeletonAssets.empty()
                    && std::ranges::find(skelComp.skeletonAssets, skel.id) == skelComp.skeletonAssets.end())
                {
                    continue;
                }
                QString name = QString::fromStdString(skel.id.toString().substr(0, 8));
                if (const auto* skelRec = assets_.find(skel.id))
                    name = QString::fromStdWString(skelRec->relativePath.filename().wstring());
                skeletonCombo_->addItem(name, QString::fromStdString(skel.id.toString()));
            }
            skeletonRow_->setVisible(skeletonCombo_->count() > 1);
        }

        if (skeletonCombo_->count() > 0)
        {
            const auto parsed = Core::Uuid::parse(skeletonCombo_->itemData(0).toString().toStdString());
            activeSkeletonId_ = parsed.value_or(Core::Uuid{});
        }
        else if (!model_->skeletons.empty())
        {
            activeSkeletonId_ = model_->skeletons.front().id;
        }

        syncStateForActiveSkeleton();
    }

    void syncStateForActiveSkeleton()
    {
        stopAndReleaseClipPreview(false);
        const Animation::Skeleton* skel = activeSkeleton();
        if (skel == nullptr)
        {
            setPoseEditorsEnabled(false);
            resetBtn_->setEnabled(false);
            populateMatchingClips();
            setStatus(I18n::translate("No compatible skeleton found in model."), true);
            return;
        }

        const auto& scene = services_.editScene();
        const auto influences = Animation::characterSkinInfluences(scene, owner_, *model_, *skel);
        QString modelName = QString::fromStdString(model_->id.toString().substr(0, 8));
        if (const auto* rec = assets_.find(model_->id))
            modelName = QString::fromStdWString(rec->relativePath.wstring());
        summaryLabel_->setText(
            QString(I18n::translate("Model: %1 | Joints: %2 | Meshes: %3 | Clips: %4"))
                .arg(modelName)
                .arg(static_cast<qulonglong>(skel->joints.size()))
                .arg(static_cast<qulonglong>(influences.size()))
                .arg(static_cast<qulonglong>(model_->animations.size())));

        currentPose_.reset();
        selectedNode_.reset();
        bool show = false;
        bool staleRevRejected = false;
        if (bridge_.loadPoseState)
        {
            if (const auto saved = bridge_.loadPoseState(owner_.id, skel->id))
            {
                const std::uint64_t expectedRev = Animation::skeletonRevision(*skel);
                if (saved->pose && saved->pose->skeleton == skel->id
                    && saved->skeletonRevision == expectedRev
                    && saved->pose->revision == expectedRev
                    && saved->pose->local.size() == skel->nodes.size())
                {
                    currentPose_ = saved->pose;
                    show = saved->showInViewport;
                    selectedNode_ = saved->selectedNode;
                }
                else
                {
                    staleRevRejected = true;
                    if (bridge_.clearPoseState)
                        bridge_.clearPoseState(owner_.id, skel->id);
                }
            }
        }

        if (!currentPose_)
            currentPose_ = std::make_shared<Animation::SkeletonPose>(Animation::referencePose(*skel));

        if (!selectedNode_.has_value())
        {
            if (!skel->joints.empty())
                selectedNode_ = skel->joints.front();
            else if (!skel->nodes.empty())
                selectedNode_ = 0U;
        }

        {
            const QSignalBlocker b(showCheck_);
            showCheck_->setChecked(show);
            showCheck_->setEnabled(services_.isEditing());
        }
        resetBtn_->setEnabled(services_.isEditing());

        rebuildTree();
        populateMatchingClips();
        if (selectedNode_.has_value())
            selectNodeInPlace(skel->id, selectedNode_);
        else
        {
            syncNodeEditorsFromCurrentPose();
            refreshAffectedMeshes();
        }

        if (staleRevRejected)
        {
            setStatus(
                I18n::translate("Skeleton revision changed after reimport; cleared stale pose override and rebound reference pose."),
                true);
        }
        else
        {
            setStatus(I18n::translate("Ready (read-only pose preview; scene & undo untouched)"), false);
        }
    }

    std::unordered_map<unsigned,bool>& expansion()
    {
        const auto key = std::to_string(capturedDocGen_) + owner_.id.toString() + activeSkeletonId_.toString()
            + (allNodes_->isChecked() ? ":all" : ":joints");
        return (*bridge_.expansion)[key];
    }

    std::unordered_set<unsigned> revealPath() const
    {
        std::unordered_set<unsigned> result;
        const auto* s = activeSkeleton();
        if (!s || !selectedNode_ || *selectedNode_ >= s->nodes.size() || s->joints.empty()
            || std::find(s->joints.begin(),s->joints.end(),*selectedNode_)!=s->joints.end()) return result;
        for (int i=static_cast<int>(*selectedNode_);i>=0;i=s->nodes[i].parent) result.insert(i);
        return result;
    }

    void rebuildTree()
    {
        if (tree_ == nullptr)
            return;
        const QSignalBlocker b(tree_);
        tree_->clear();
        const Animation::Skeleton* skel = activeSkeleton();
        if (skel == nullptr)
            return;

        std::unordered_map<std::uint32_t, std::size_t> nodeToJoint;
        for (std::size_t j = 0; j < skel->joints.size(); ++j)
            nodeToJoint[skel->joints[j]] = j;

        revealed_ = revealPath();
        const bool jointsOnly = !allNodes_->isChecked() && !skel->joints.empty();
        std::vector<QTreeWidgetItem*> items(skel->nodes.size(), nullptr);
        for (std::size_t i = 0; i < skel->nodes.size(); ++i)
        {
            const auto& node = skel->nodes[i];
            if (jointsOnly && !nodeToJoint.contains(static_cast<unsigned>(i)) && !revealed_.contains(static_cast<unsigned>(i))) continue;
            auto* item = new QTreeWidgetItem();
            item->setSizeHint(0,QSize(0,22));
            const QString label = node.name.empty()
                ? I18n::translate("Node %1").arg(static_cast<qulonglong>(i))
                : QString::fromStdString(node.name);
            const auto jit = nodeToJoint.find(static_cast<std::uint32_t>(i));
            const QString displayText = (jit != nodeToJoint.end())
                ? QStringLiteral("[J%1] %2").arg(static_cast<qulonglong>(jit->second)).arg(label)
                : label;
            item->setText(0, displayText);
            item->setData(0, Qt::UserRole, static_cast<unsigned int>(i));

            QString meta;
            if (jit != nodeToJoint.end())
                meta = QStringLiteral("[J%1] ").arg(static_cast<qulonglong>(jit->second));
            const auto& rest = node.rest;
            const glm::vec3 deg = glm::degrees(glm::eulerAngles(glm::normalize(rest.rotation)));
            meta += QStringLiteral("T(%1,%2,%3) R(%4,%5,%6) S(%7,%8,%9)")
                .arg(rest.translation.x, 0, 'f', 2)
                .arg(rest.translation.y, 0, 'f', 2)
                .arg(rest.translation.z, 0, 'f', 2)
                .arg(deg.x, 0, 'f', 1)
                .arg(deg.y, 0, 'f', 1)
                .arg(deg.z, 0, 'f', 1)
                .arg(rest.scale.x, 0, 'g', 4)
                .arg(rest.scale.y, 0, 'g', 4)
                .arg(rest.scale.z, 0, 'g', 4);
            QStringList path{label};
            for(int p=node.parent;p>=0;p=skel->nodes[p].parent)
                path.prepend(QString::fromStdString(skel->nodes[p].name));
            item->setToolTip(0, path.join("/") + "\n" + meta);
            items[i] = item;
        }

        for (std::size_t i = 0; i < skel->nodes.size(); ++i)
        {
            if (!items[i]) continue;
            int parent = skel->nodes[i].parent;
            while (parent>=0 && !items[parent]) parent=skel->nodes[parent].parent;
            if (parent >= 0 && static_cast<std::size_t>(parent) < items.size() && items[static_cast<std::size_t>(parent)] != nullptr)
                items[static_cast<std::size_t>(parent)]->addChild(items[i]);
            else
                tree_->addTopLevelItem(items[i]);
        }
        applyTreeFilter(filterEdit_->text());
    }

    void applyTreeFilter(const QString& filterText)
    {
        if (tree_ == nullptr)
            return;
        const QSignalBlocker blocker(tree_);
        const auto& saved = expansion();
        const QString needle = filterText.trimmed();
        std::function<bool(QTreeWidgetItem*)> filterRec = [&](QTreeWidgetItem* item) -> bool {
            if (item == nullptr)
                return false;
            bool anyChildVisible = false;
            for (int c = 0; c < item->childCount(); ++c)
                anyChildVisible = filterRec(item->child(c)) || anyChildVisible;
            const bool selfMatch = needle.isEmpty()
                || item->text(0).contains(needle, Qt::CaseInsensitive);
            const bool visible = selfMatch || anyChildVisible;
            item->setHidden(!visible);
            const unsigned idx = item->data(0,Qt::UserRole).toUInt();
            item->setExpanded(needle.isEmpty() ? (saved.contains(idx) ? saved.at(idx) : !item->parent()) : anyChildVisible);
            return visible;
        };
        for (int i = 0; i < tree_->topLevelItemCount(); ++i)
            filterRec(tree_->topLevelItem(i));
    }

    void ensurePoseInitialized()
    {
        const Animation::Skeleton* skel = activeSkeleton();
        if (skel == nullptr)
            return;
        if (!currentPose_ || currentPose_->skeleton != skel->id || currentPose_->local.size() != skel->nodes.size())
            currentPose_ = std::make_shared<Animation::SkeletonPose>(Animation::referencePose(*skel));
    }

    [[nodiscard]] std::optional<glm::mat4> ownerInstanceWorld() const
    {
        if (!owner_.id.isValid() || !services_.editScene().isAlive(owner_))
            return std::nullopt;
        return services_.editScene().worldTransform(owner_);
    }

    void refreshHistoryButtons()
    {
        const bool canEdit = services_.isEditing() && activeSkeletonId_.isValid();
        if (undoBtn_ != nullptr)
            undoBtn_->setEnabled(canEdit && bridge_.canUndoJointPose && bridge_.canUndoJointPose(owner_.id, activeSkeletonId_));
        if (redoBtn_ != nullptr)
            redoBtn_->setEnabled(canEdit && bridge_.canRedoJointPose && bridge_.canRedoJointPose(owner_.id, activeSkeletonId_));
    }

    void syncNodeEditorsFromCurrentPose()
    {
        const Animation::Skeleton* skel = activeSkeleton();
        if (skel == nullptr || !selectedNode_.has_value() || *selectedNode_ >= skel->nodes.size())
        {
            setPoseEditorsEnabled(false);
            refreshHistoryButtons();
            if (selectedNodeLabel_ != nullptr)
                selectedNodeLabel_->setText(I18n::translate("Select a joint/node to preview local pose"));
            return;
        }
        ensurePoseInitialized();
        const std::uint32_t idx = *selectedNode_;
        const auto& node = skel->nodes[idx];

        if (selectedNodeLabel_ != nullptr)
        {
            QString name = node.name.empty()
                ? I18n::translate("Node %1").arg(idx)
                : QString::fromStdString(node.name);
            const auto jit = std::ranges::find(skel->joints, idx);
            if (jit != skel->joints.end())
            {
                name += QStringLiteral(" [J%1]").arg(
                    static_cast<qulonglong>(std::distance(skel->joints.begin(), jit)));
            }
            selectedNodeLabel_->setText(name);
        }

        const auto instanceWorld = ownerInstanceWorld();
        if (spaceCombo_ != nullptr)
        {
            if (auto* model = qobject_cast<QStandardItemModel*>(spaceCombo_->model()))
            {
                if (auto* worldItem = model->item(2))
                    worldItem->setEnabled(instanceWorld.has_value());
            }
        }

        const auto read = Animation::inspectJointTransform(*skel, *currentPose_, idx, currentSpace_, instanceWorld);
        const bool posEditable = services_.isEditing() && read.positionEditError == Scene::TransformSpaceError::None;
        const bool basisEditable = services_.isEditing() && read.basisEditError == Scene::TransformSpaceError::None;

        syncingEditors_ = true;
        const auto fillSpins = [](const std::array<QDoubleSpinBox*, 3>& spins, const std::optional<glm::vec3>& val, const bool editable) {
            for (std::size_t i = 0; i < 3; ++i)
            {
                if (spins[i] == nullptr)
                    continue;
                const QSignalBlocker b(spins[i]);
                if (val.has_value())
                {
                    if (!spins[i]->specialValueText().isEmpty())
                        spins[i]->setSpecialValueText(QString{});
                    spins[i]->setValue(static_cast<double>((*val)[static_cast<glm::length_t>(i)]));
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
        if (read.fields.rotation.has_value())
            rotDeg = glm::degrees(glm::eulerAngles(glm::normalize(*read.fields.rotation)));
        fillSpins(posSpins_, read.fields.position, posEditable);
        fillSpins(rotSpins_, rotDeg, basisEditable);
        fillSpins(scaleSpins_, read.fields.scale, basisEditable);
        syncingEditors_ = false;
        refreshHistoryButtons();

        if (read.positionEditError != Scene::TransformSpaceError::None)
            setStatus(transformSpaceErrorText(read.positionEditError), true);
        else if (read.basisEditError != Scene::TransformSpaceError::None)
            setStatus(transformSpaceErrorText(read.basisEditError), true);
    }

    void applyEditedNodeTransform(const PoseEditChannel channel)
    {
        if (!isContextFresh())
        {
            setStatus(I18n::translate("Pose preview is available only in Edit mode for the active document."), true);
            return;
        }
        const Animation::Skeleton* skel = activeSkeleton();
        if (skel == nullptr || !selectedNode_.has_value() || *selectedNode_ >= skel->nodes.size())
            return;
        ensurePoseInitialized();

        Scene::TransformFieldsEdit fields;
        switch (channel)
        {
        case PoseEditChannel::Translation:
            fields.position = glm::vec3(
                static_cast<float>(posSpins_[0]->value()),
                static_cast<float>(posSpins_[1]->value()),
                static_cast<float>(posSpins_[2]->value()));
            break;
        case PoseEditChannel::Rotation:
        {
            const glm::vec3 a = glm::radians(glm::vec3(
                static_cast<float>(rotSpins_[0]->value()),
                static_cast<float>(rotSpins_[1]->value()),
                static_cast<float>(rotSpins_[2]->value())));
            fields.rotation = glm::normalize(
                glm::angleAxis(a.z, glm::vec3(0.0F, 0.0F, 1.0F))
                * glm::angleAxis(a.y, glm::vec3(0.0F, 1.0F, 0.0F))
                * glm::angleAxis(a.x, glm::vec3(1.0F, 0.0F, 0.0F)));
            break;
        }
        case PoseEditChannel::Scale:
            fields.scale = glm::vec3(
                static_cast<float>(scaleSpins_[0]->value()),
                static_cast<float>(scaleSpins_[1]->value()),
                static_cast<float>(scaleSpins_[2]->value()));
            break;
        }

        if (bridge_.editJointPose)
        {
            const bool show = (showCheck_ != nullptr && showCheck_->isChecked());
            std::string errMsg;
            const auto err = bridge_.editJointPose(
                owner_.id,
                activeSkeletonId_,
                model_,
                *selectedNode_,
                currentSpace_,
                fields,
                show,
                selectedNode_,
                errMsg);
            if (err == Scene::TransformSpaceError::None)
            {
                if (bridge_.loadPoseState)
                {
                    if (const auto st = bridge_.loadPoseState(owner_.id, activeSkeletonId_); st && st->pose)
                        currentPose_ = st->pose;
                }
                refreshHistoryButtons();
                setStatus(I18n::translate("Pose preview active (read-only; scene & undo untouched)"), false);
            }
            else if (err != Scene::TransformSpaceError::NoChange)
            {
                syncNodeEditorsFromCurrentPose();
                const QString msg = errMsg.empty() ? transformSpaceErrorText(err) : QString::fromStdString(errMsg);
                setStatus(msg.isEmpty() ? I18n::translate("Pose preview validation failed.") : msg, true);
            }
            return;
        }

        // Fallback when bridge_.editJointPose is not wired
        auto nextPose = std::make_shared<Animation::SkeletonPose>(*currentPose_);
        Animation::JointTransform next = nextPose->local[*selectedNode_];
        if (fields.position) next.translation = *fields.position;
        if (fields.rotation) next.rotation = *fields.rotation;
        if (fields.scale) next.scale = *fields.scale;
        nextPose->local[*selectedNode_] = next;
        currentPose_ = std::move(nextPose);
        static_cast<void>(commitCurrentPose());
    }

    void resetToReferencePose()
    {
        if (!isContextFresh())
            return;
        const Animation::Skeleton* skel = activeSkeleton();
        if (skel == nullptr)
            return;
        currentPose_ = std::make_shared<Animation::SkeletonPose>(Animation::referencePose(*skel));
        syncNodeEditorsFromCurrentPose();
        static_cast<void>(commitCurrentPose());
    }

    bool commitCurrentPose()
    {
        if (!isContextFresh() || !model_ || !activeSkeletonId_.isValid() || !currentPose_)
            return false;
        if (!bridge_.applyPoseState)
            return false;
        const bool show = (showCheck_ != nullptr && showCheck_->isChecked());
        std::string err;
        const bool ok = bridge_.applyPoseState(
            owner_.id,
            activeSkeletonId_,
            model_,
            currentPose_,
            show,
            selectedNode_,
            err);
        if (!ok)
        {
            setStatus(
                err.empty()
                    ? I18n::translate("Pose preview validation failed.")
                    : QString::fromStdString(err),
                true);
            return false;
        }
        setStatus(I18n::translate("Pose preview active (read-only; scene & undo untouched)"), false);
        return true;
    }

    void refreshAffectedMeshes()
    {
        if (affectedMeshesList_ == nullptr)
            return;
        affectedMeshesList_->clear();
        meshToggle_->setText(I18n::translate("Affected meshes (%1)").arg(0));
        const Animation::Skeleton* skel = activeSkeleton();
        if (skel == nullptr || !model_ || !services_.editScene().isAlive(owner_))
            return;
        const auto& scene = services_.editScene();
        const auto influences = Animation::characterSkinInfluences(scene, owner_, *model_, *skel);
        if (influences.empty())
        {
            auto* emptyItem = new QListWidgetItem(I18n::translate("(No bound skinned meshes)"), affectedMeshesList_);
            emptyItem->setFlags(Qt::NoItemFlags);
            return;
        }
        for (const auto& inf : influences)
        {
            const std::string_view nameView = scene.entityName(inf.entity);
            const QString meshName = QString::fromUtf8(nameView.data(), static_cast<qsizetype>(nameView.size()));
            QString badge;
            if (selectedNode_.has_value())
            {
                const auto kind = Animation::jointMeshInfluence(*skel, *selectedNode_, inf);
                if (kind == Animation::JointMeshInfluence::Direct)
                    badge = I18n::translate("[Direct] ");
                else if (kind == Animation::JointMeshInfluence::Indirect)
                    badge = I18n::translate("[Indirect] ");
                else
                    continue;
            }
            auto* item = new QListWidgetItem(badge + meshName, affectedMeshesList_);
            item->setData(Qt::UserRole, QString::fromStdString(inf.entity.id.toString()));
            item->setToolTip(I18n::translate("Click to highlight weighted joints; double-click to select mesh"));
        }
        meshToggle_->setText(I18n::translate("Affected meshes (%1)").arg(affectedMeshesList_->count()));
        if (affectedMeshesList_->count() == 0)
        {
            auto* noneItem = new QListWidgetItem(I18n::translate("(Selected node does not influence bound meshes)"), affectedMeshesList_);
            noneItem->setFlags(Qt::NoItemFlags);
        }
    }

    void highlightWeightedNodesForMeshEntity(const Core::Uuid meshEntityId)
    {
        const Animation::Skeleton* skel = activeSkeleton();
        if (skel == nullptr || !model_ || tree_ == nullptr || !services_.editScene().isAlive(owner_))
            return;
        const auto influences = Animation::characterSkinInfluences(services_.editScene(), owner_, *model_, *skel);
        std::unordered_set<std::uint32_t> weighted;
        for (const auto& inf : influences)
        {
            if (inf.entity.id == meshEntityId)
            {
                weighted.insert(inf.weightedNodes.begin(), inf.weightedNodes.end());
                break;
            }
        }
        QTreeWidgetItemIterator it(tree_);
        while (*it != nullptr)
        {
            const std::uint32_t nodeIdx = (*it)->data(0, Qt::UserRole).toUInt();
            QFont f = (*it)->font(0);
            f.setBold(weighted.contains(nodeIdx));
            (*it)->setFont(0, f);
            ++it;
        }
    }

    void populateMatchingClips()
    {
        if (clipPreviewBox_ == nullptr || clipCombo_ == nullptr)
            return;
        syncingClipUi_ = true;
        clipCombo_->clear();
        const Animation::Skeleton* skel = activeSkeleton();
        if (model_ && skel != nullptr)
        {
            for (const auto& clip : model_->animations)
            {
                const bool matches = std::find(clip.skeletons.begin(), clip.skeletons.end(), skel->id) != clip.skeletons.end();
                if (!matches)
                    continue;
                const QString displayName = clip.name.empty()
                    ? QString::fromStdString(clip.id.toString().substr(0, 8))
                    : QString::fromStdString(clip.name);
                const QString label = QStringLiteral("%1 (%2s)")
                    .arg(displayName)
                    .arg(QString::number(static_cast<double>(clip.duration), 'f', 2));
                const int idx = clipCombo_->count();
                clipCombo_->addItem(label, QString::fromStdString(clip.id.toString()));
                clipCombo_->setItemData(idx, static_cast<double>(clip.duration), Qt::UserRole + 1);
            }
        }
        const bool hasClips = clipCombo_->count() > 0;
        clipPreviewBox_->setVisible(hasClips);
        syncingClipUi_ = false;
        syncClipDurationRange();
        updateClipControlsEnabled();
    }

    void syncClipDurationRange()
    {
        if (clipTimeSpin_ == nullptr || clipCombo_ == nullptr)
            return;
        double duration = 0.0;
        if (clipCombo_->currentIndex() >= 0)
            duration = std::max(0.0, clipCombo_->currentData(Qt::UserRole + 1).toDouble());
        syncingClipUi_ = true;
        clipTimeSpin_->setRange(0.0, std::max(0.001, duration));
        clipTimeSpin_->setValue(0.0);
        syncingClipUi_ = false;
    }

    void updateClipControlsEnabled()
    {
        const bool canPreview = services_.isEditing() && clipCombo_ != nullptr && clipCombo_->count() > 0;
        if (clipCombo_ != nullptr) clipCombo_->setEnabled(canPreview);
        if (clipPlayBtn_ != nullptr) clipPlayBtn_->setEnabled(canPreview);
        if (clipPauseBtn_ != nullptr) clipPauseBtn_->setEnabled(canPreview);
        if (clipStopBtn_ != nullptr) clipStopBtn_->setEnabled(canPreview);
        if (clipTimeSpin_ != nullptr) clipTimeSpin_->setEnabled(canPreview);
        if (clipLoopCheck_ != nullptr) clipLoopCheck_->setEnabled(canPreview);
    }

    bool ensureClipPlayerBound()
    {
        if (!isContextFresh() || !services_.isEditing() || !model_ || clipCombo_ == nullptr || clipCombo_->currentIndex() < 0)
            return false;
        const Animation::Skeleton* skel = activeSkeleton();
        if (skel == nullptr)
            return false;
        const auto clipId = Core::Uuid::parse(clipCombo_->currentData().toString().toStdString());
        if (!clipId.has_value())
            return false;
        const bool loop = clipLoopCheck_ != nullptr && clipLoopCheck_->isChecked();
        const std::uint64_t expectedRev = Animation::skeletonRevision(*skel);
        if (clipPlayer_
            && boundClipModel_.get() == model_.get()
            && boundClipSkeleton_ == skel->id
            && boundClipId_ == *clipId
            && boundClipLoop_ == loop
            && boundClipRevision_ == expectedRev)
        {
            return true;
        }

        const Core::Uuid stateId = Core::Uuid::generate();
        Animation::AnimationGraph graph;
        graph.defaultState = stateId;
        Animation::GraphState state;
        state.id = stateId;
        state.name = clipCombo_->currentText().toStdString();
        Animation::SkeletalState skelState;
        skelState.clip = *clipId;
        state.clip = std::move(skelState);
        state.speed = 1.0;
        state.loop = loop;
        graph.states.push_back(std::move(state));

        auto player = std::make_unique<Animation::AnimationGraphPlayer>();
        std::string err;
        if (!player->bind(std::move(graph), model_, skel->id, std::nullopt, err))
        {
            setStatus(
                QString(I18n::translate("Clip preview bind failed: %1"))
                    .arg(QString::fromStdString(err)),
                true);
            return false;
        }
        clipPlayer_ = std::move(player);
        boundClipModel_ = model_;
        boundClipSkeleton_ = skel->id;
        boundClipId_ = *clipId;
        boundClipLoop_ = loop;
        boundClipRevision_ = expectedRev;
        return true;
    }

    void sampleAndSubmitClipPose()
    {
        if (!clipPlayer_ || !isContextFresh() || !services_.isEditing() || !model_)
            return;
        const Animation::Skeleton* skel = activeSkeleton();
        if (skel == nullptr || Animation::skeletonRevision(*skel) != boundClipRevision_)
        {
            stopAndReleaseClipPreview(false);
            return;
        }
        std::string err;
        auto sampled = clipPlayer_->pose(err);
        if (!sampled.has_value())
        {
            stopAndReleaseClipPreview(false);
            setStatus(
                QString(I18n::translate("Clip preview pose failed: %1"))
                    .arg(QString::fromStdString(err)),
                true);
            return;
        }
        currentPose_ = std::make_shared<Animation::SkeletonPose>(std::move(*sampled));
        if (bridge_.applyPoseState)
        {
            std::string applyErr;
            if (!bridge_.applyPoseState(
                    owner_.id,
                    skel->id,
                    model_,
                    currentPose_,
                    showCheck_ != nullptr && showCheck_->isChecked(),
                    selectedNode_,
                    applyErr))
            {
                stopAndReleaseClipPreview(false);
                setStatus(QString::fromStdString(applyErr), true);
                return;
            }
        }
        if (clipTimeSpin_ != nullptr)
        {
            syncingClipUi_ = true;
            clipTimeSpin_->setValue(clipPlayer_->playback().time);
            syncingClipUi_ = false;
        }
        syncNodeEditorsFromCurrentPose();
    }

    void startClipPlayback()
    {
        if (!ensureClipPlayerBound())
            return;
        if (clipPlayer_->playback().finished)
            clipPlayer_->seek(0.0);
        clipPlayer_->setPaused(false);
        sampleAndSubmitClipPose();
        clipElapsed_.restart();
        if (clipPlayTimer_ != nullptr)
            clipPlayTimer_->start();
        setStatus(I18n::translate("Playing 3D clip preview (read-only; scene & undo untouched)"), false);
    }

    void pauseClipPlayback()
    {
        if (clipPlayTimer_ != nullptr)
            clipPlayTimer_->stop();
        if (clipPlayer_)
            clipPlayer_->setPaused(true);
        setStatus(I18n::translate("Clip preview paused (read-only; scene & undo untouched)"), false);
    }

    void seekClipPreview(const double seconds)
    {
        if (!ensureClipPlayerBound())
            return;
        clipPlayer_->seek(seconds);
        sampleAndSubmitClipPose();
    }

    void advanceClipPlayback()
    {
        if (!clipPlayer_ || !isContextFresh() || !services_.isEditing())
        {
            stopAndReleaseClipPreview(false);
            return;
        }
        const Animation::Skeleton* skel = activeSkeleton();
        if (skel == nullptr || Animation::skeletonRevision(*skel) != boundClipRevision_)
        {
            stopAndReleaseClipPreview(false);
            return;
        }
        const double dt = std::clamp(static_cast<double>(clipElapsed_.restart()) / 1000.0, 0.0, 0.1);
        if (dt > 0.0)
            clipPlayer_->advance(dt);
        sampleAndSubmitClipPose();
        if (clipPlayer_ && clipPlayer_->playback().finished)
        {
            if (clipPlayTimer_ != nullptr)
                clipPlayTimer_->stop();
        }
    }

    void stopAndReleaseClipPreview(const bool restoreReference)
    {
        if (clipPlayTimer_ != nullptr)
            clipPlayTimer_->stop();
        clipPlayer_.reset();
        boundClipModel_.reset();
        boundClipSkeleton_ = {};
        boundClipId_ = {};
        boundClipRevision_ = 0;
        if (clipTimeSpin_ != nullptr)
        {
            syncingClipUi_ = true;
            clipTimeSpin_->setValue(0.0);
            syncingClipUi_ = false;
        }
        if (restoreReference && isContextFresh() && services_.isEditing())
            resetToReferencePose();
    }

    EditorServices& services_;
    const Assets::AssetRegistry& assets_;
    Scene::Entity owner_;
    SkeletonInspectorBridge bridge_;
    EditorServices::ListenerId modeListener_ = 0;
    Core::Uuid capturedDocId_;
    std::size_t capturedDocGen_ = 0;

    Core::Uuid modelAssetId_;
    std::string modelHash_;
    std::shared_ptr<const Assets::ModelAsset> model_;
    Core::Uuid activeSkeletonId_;
    std::shared_ptr<Animation::SkeletonPose> currentPose_;
    std::optional<std::uint32_t> selectedNode_;
    bool syncingEditors_ = false;
    bool syncingClipUi_ = false;

    std::unique_ptr<Animation::AnimationGraphPlayer> clipPlayer_;
    std::shared_ptr<const Assets::ModelAsset> boundClipModel_;
    Core::Uuid boundClipSkeleton_;
    Core::Uuid boundClipId_;
    bool boundClipLoop_ = true;
    std::uint64_t boundClipRevision_ = 0;
    QTimer* clipPlayTimer_ = nullptr;
    QElapsedTimer clipElapsed_;

    QLabel* summaryLabel_ = nullptr;
    QWidget* skeletonRow_ = nullptr;
    QComboBox* skeletonCombo_ = nullptr;
    QCheckBox* showCheck_ = nullptr;
    QCheckBox* normalDebugCheck_ = nullptr;
    QPushButton* resetBtn_ = nullptr;
    QLineEdit* filterEdit_ = nullptr;
    QCheckBox* allNodes_{};
    QPushButton* meshToggle_{};
    std::unordered_set<unsigned> revealed_;
    QTreeWidget* tree_ = nullptr;
    QWidget* posePreviewBox_ = nullptr;
    QComboBox* spaceCombo_ = nullptr;
    QPushButton* undoBtn_ = nullptr;
    QPushButton* redoBtn_ = nullptr;
    Animation::JointTransformSpace currentSpace_ = Animation::JointTransformSpace::Local;
    QLabel* selectedNodeLabel_ = nullptr;
    std::array<QDoubleSpinBox*, 3> posSpins_{};
    std::array<QDoubleSpinBox*, 3> rotSpins_{};
    std::array<QDoubleSpinBox*, 3> scaleSpins_{};
    QWidget* clipPreviewBox_ = nullptr;
    QComboBox* clipCombo_ = nullptr;
    QPushButton* clipPlayBtn_ = nullptr;
    QPushButton* clipPauseBtn_ = nullptr;
    QPushButton* clipStopBtn_ = nullptr;
    QDoubleSpinBox* clipTimeSpin_ = nullptr;
    QCheckBox* clipLoopCheck_ = nullptr;
    QListWidget* affectedMeshesList_ = nullptr;
    QLabel* statusLabel_ = nullptr;
};

} // namespace Arc::Editor
