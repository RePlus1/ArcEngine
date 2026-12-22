#pragma once

#include "EditorLanguage.h"
#include "EditorRenderContext.h"
#include "EditorTheme.h"

#include <Arc/Animation/CharacterSkinning.h>
#include <Arc/Animation/JointTransformSpace.h>
#include <Arc/Animation/Skeleton.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/Model.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/SkeletonInspection.h>
#include <Arc/Physics/PhysicsTypes.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Scene/Components.h>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMetaObject>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStyle>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Arc::Editor
{
// Application-scoped single-concurrency worker for read-only skeletal model inspection.
// Deterministic shutdown() joins the worker thread before application exit.
class SkeletonPreviewExecutor final
{
public:
    struct Request final
    {
        std::optional<Project::ProjectContext> project;
        Assets::AssetRegistry assetsSnapshot;
        Core::Uuid resourceId;
        std::function<void(std::shared_ptr<const Assets::ModelAsset>, std::string)> onMainThread;
    };

    static SkeletonPreviewExecutor& instance()
    {
        static SkeletonPreviewExecutor executor;
        return executor;
    }

    SkeletonPreviewExecutor(const SkeletonPreviewExecutor&) = delete;
    SkeletonPreviewExecutor& operator=(const SkeletonPreviewExecutor&) = delete;

    [[nodiscard]] std::uint64_t submit(Request req)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (shuttingDown_)
            return 0;
        ensureThreadLocked();
        const std::uint64_t id = ++nextId_;
        pendingId_ = id;
        pendingRequest_ = std::move(req);
        cv_.notify_one();
        return id;
    }

    void cancel(const std::uint64_t requestId)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (pendingId_ == requestId)
        {
            pendingId_ = 0;
            pendingRequest_.reset();
        }
        if (activeId_ == requestId)
            activeCanceled_ = true;
    }

    void shutdown()
    {
        std::thread toJoin;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            shuttingDown_ = true;
            pendingId_ = 0;
            pendingRequest_.reset();
            activeCanceled_ = true;
            cv_.notify_all();
            toJoin = std::move(worker_);
        }
        if (toJoin.joinable())
            toJoin.join();
    }

private:
    SkeletonPreviewExecutor() = default;
    ~SkeletonPreviewExecutor() { shutdown(); }

    void ensureThreadLocked()
    {
        if (!worker_.joinable())
            worker_ = std::thread([this]() { workerLoop(); });
    }

    void workerLoop()
    {
        while (true)
        {
            Request req;
            std::uint64_t id = 0;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this]() {
                    return shuttingDown_ || pendingRequest_.has_value();
                });
                if (shuttingDown_)
                    return;
                req = std::move(*pendingRequest_);
                pendingRequest_.reset();
                id = pendingId_;
                pendingId_ = 0;
                activeId_ = id;
                activeCanceled_ = false;
            }

            std::string error;
            std::shared_ptr<const Assets::ModelAsset> model;
            if (req.project.has_value())
                model = inspectSkeletalModel(*req.project, req.assetsSnapshot, req.resourceId, error);
            else
                error = "Project context unavailable";

            bool shouldDeliver = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                shouldDeliver = !shuttingDown_ && !activeCanceled_ && (pendingId_ == 0);
                activeId_ = 0;
                activeCanceled_ = false;
            }

            if (shouldDeliver && req.onMainThread)
            {
                if (QCoreApplication* app = QCoreApplication::instance())
                {
                    auto cb = std::move(req.onMainThread);
                    QMetaObject::invokeMethod(
                        app,
                        [cb = std::move(cb), m = std::move(model), err = std::move(error)]() mutable {
                            cb(std::move(m), std::move(err));
                        },
                        Qt::QueuedConnection);
                }
            }
        }
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::thread worker_;
    bool shuttingDown_ = false;
    std::uint64_t nextId_ = 0;
    std::uint64_t pendingId_ = 0;
    std::uint64_t activeId_ = 0;
    bool activeCanceled_ = false;
    std::optional<Request> pendingRequest_;
};

// Pure header-only (no Q_OBJECT) read-only Skeleton & Skinning inspection and pose preview dialog.
class SkeletonPreviewDialog final : public QDialog
{
public:
    using BoundsPreviewCallback = std::function<void(std::vector<Physics::DebugLine>,Core::Uuid)>;

    SkeletonPreviewDialog(
        EditorServices& services,
        const Project::ProjectContext& project,
        const Assets::AssetRegistry& assets,
        std::shared_ptr<EditorRenderContext> renderContext,
        Core::Uuid resourceId,
        std::optional<Scene::Entity> preferredEntity,
        std::function<bool()> isSessionValid,
        BoundsPreviewCallback onBoundsPreview,
        QWidget* parent = nullptr)
        : QDialog(parent)
        , services_(services)
        , project_(project)
        , assets_(assets)
        , renderContext_(std::move(renderContext))
        , resourceId_(resourceId)
        , preferredEntity_(preferredEntity)
        , isSessionValid_(std::move(isSessionValid))
        , onBoundsPreview_(std::move(onBoundsPreview))
    {
        setObjectName("SkeletonPreviewDialog");
        setWindowTitle(I18n::translate("Skeleton & Skinning Inspector"));
        setModal(false);
        resize(820, 620);

        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(12, 12, 12, 12);
        root->setSpacing(8);

        statusLabel_ = new QLabel(this);
        statusLabel_->setObjectName("SkeletonPreviewStatus");
        statusLabel_->setWordWrap(true);
        statusLabel_->setText(I18n::translate("Loading skeletal model..."));
        root->addWidget(statusLabel_);

        auto* topRow = new QHBoxLayout();
        topRow->setContentsMargins(0, 0, 0, 0);
        topRow->setSpacing(8);

        topRow->addWidget(new QLabel(I18n::translate("Skeleton"), this));
        skeletonCombo_ = new QComboBox(this);
        Theme::configureComboBox(skeletonCombo_);
        topRow->addWidget(skeletonCombo_, 1);

        normalDebugCheck_ = new QCheckBox(I18n::translate("Skinning Normal Debug"), this);
        normalDebugCheck_->setObjectName("SkeletonNormalDebug");
        normalDebugCheck_->setChecked(renderContext_ ? renderContext_->skinningNormalDebug() : false);
        topRow->addWidget(normalDebugCheck_);

        reloadBtn_ = new QPushButton(I18n::translate("Reload"), this);
        topRow->addWidget(reloadBtn_);
        root->addLayout(topRow);

        auto* splitter = new QSplitter(Qt::Horizontal, this);

        // Left: Resource Summary + Skeleton Hierarchy Tree
        auto* leftWidget = new QWidget(splitter);
        auto* leftLayout = new QVBoxLayout(leftWidget);
        leftLayout->setContentsMargins(0, 0, 0, 0);
        leftLayout->setSpacing(6);

        leftLayout->addWidget(new QLabel(I18n::translate("Resource Summary"), leftWidget));
        summaryEdit_ = new QPlainTextEdit(leftWidget);
        summaryEdit_->setObjectName("SkeletonResourceSummary");
        summaryEdit_->setReadOnly(true);
        summaryEdit_->setMinimumHeight(140);
        leftLayout->addWidget(summaryEdit_, 2);

        leftLayout->addWidget(new QLabel(I18n::translate("Skeleton Hierarchy"), leftWidget));
        tree_ = new QTreeWidget(leftWidget);
        tree_->setObjectName("SkeletonTree");
        tree_->setColumnCount(3);
        tree_->setHeaderLabels({
            I18n::translate("Node"),
            I18n::translate("Joint"),
            I18n::translate("Reference TRS")});
        tree_->header()->setStretchLastSection(true);
        tree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        leftLayout->addWidget(tree_, 3);

        // Right: Read-Only Pose Preview Panel
        posePanel_ = new QWidget(splitter);
        posePanel_->setObjectName("SkeletonPosePreview");
        auto* poseLayout = new QVBoxLayout(posePanel_);
        poseLayout->setContentsMargins(6, 0, 0, 0);
        poseLayout->setSpacing(8);

        auto* poseTitle = new QLabel(I18n::translate("Read-Only Pose Preview"), posePanel_);
        poseLayout->addWidget(poseTitle);

        auto* readonlyNote = new QLabel(
            I18n::translate("Preview poses are per-character and read-only. They never modify the Scene, Prefab, Undo stack, or disk files."),
            posePanel_);
        readonlyNote->setProperty("muted", true);
        readonlyNote->setWordWrap(true);
        poseLayout->addWidget(readonlyNote);

        auto* targetForm = new QFormLayout();
        targetForm->setContentsMargins(0, 0, 0, 0);
        targetForm->setSpacing(6);

        entityCombo_ = new QComboBox(posePanel_);
        Theme::configureComboBox(entityCombo_);
        targetForm->addRow(new QLabel(I18n::translate("Target Entity"), posePanel_), entityCombo_);

        selectedNodeLabel_ = new QLabel(I18n::translate("(Select a node in Skeleton Tree)"), posePanel_);
        selectedNodeLabel_->setProperty("muted", true);
        selectedNodeLabel_->setWordWrap(true);
        targetForm->addRow(new QLabel(I18n::translate("Selected Node"), posePanel_), selectedNodeLabel_);

        auto makeVec3Row = [&](const QString& labelText, std::array<QDoubleSpinBox*, 3>& outSpins,
                               double minVal, double maxVal, double step, int decimals) {
            auto* row = new QWidget(posePanel_);
            auto* rowLayout = new QHBoxLayout(row);
            rowLayout->setContentsMargins(0, 0, 0, 0);
            rowLayout->setSpacing(4);
            for (int axis = 0; axis < 3; ++axis)
            {
                auto* spin = new QDoubleSpinBox(row);
                spin->setProperty("noButtons", true);
                spin->setDecimals(decimals);
                spin->setRange(minVal, maxVal);
                spin->setSingleStep(step);
                spin->setMaximumWidth(86);
                spin->setEnabled(false);
                rowLayout->addWidget(spin);
                outSpins[axis] = spin;
            }
            targetForm->addRow(new QLabel(labelText, posePanel_), row);
        };

        spaceCombo_ = new QComboBox(posePanel_);
        spaceCombo_->setObjectName("SkeletonTransformSpace");
        Theme::configureComboBox(spaceCombo_);
        spaceCombo_->addItem(I18n::translate("Local (Parent Joint)"), static_cast<int>(Animation::JointTransformSpace::Local));
        spaceCombo_->addItem(I18n::translate("Model (Model Root)"), static_cast<int>(Animation::JointTransformSpace::Model));
        spaceCombo_->addItem(I18n::translate("World (Scene)"), static_cast<int>(Animation::JointTransformSpace::World));
        spaceCombo_->setToolTip(I18n::translate("Local: relative to parent skeleton node; Model: relative to imported model space; World: relative to scene space via character root"));
        spaceCombo_->setCurrentIndex(0);
        targetForm->addRow(new QLabel(I18n::translate("Space"), posePanel_), spaceCombo_);
        connect(spaceCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](const int idx) {
            if (idx < 0 || spaceCombo_ == nullptr)
                return;
            const auto nextSpace = static_cast<Animation::JointTransformSpace>(spaceCombo_->itemData(idx).toInt());
            if (nextSpace == currentSpace_)
                return;
            currentSpace_ = nextSpace;
            syncNodeEditorsFromSelection();
        });

        makeVec3Row(I18n::translate("Position"), posSpins_, -10000.0, 10000.0, 0.05, 3);
        makeVec3Row(I18n::translate("Rotation"), rotSpins_, -360.0, 360.0, 5.0, 2);
        makeVec3Row(I18n::translate("Scale"), scaleSpins_, 0.00001, 10000.0, 0.01, 6);

        poseLayout->addLayout(targetForm);

        boundsPreviewCheck_ = new QCheckBox(I18n::translate("Show Conservative Bounds"), posePanel_);
        boundsPreviewCheck_->setChecked(true);
        poseLayout->addWidget(boundsPreviewCheck_);

        showSkeletonCheck_ = new QCheckBox(I18n::translate("Show Skeleton in Viewport"), posePanel_);
        showSkeletonCheck_->setObjectName("SkeletonShowInViewport");
        showSkeletonCheck_->setChecked(false);
        poseLayout->addWidget(showSkeletonCheck_);

        influenceEdit_ = new QPlainTextEdit(posePanel_);
        influenceEdit_->setObjectName("SkeletonJointInfluences");
        influenceEdit_->setReadOnly(true);
        influenceEdit_->setMaximumHeight(96);
        influenceEdit_->setPlaceholderText(I18n::translate("Select a node to inspect Direct / Indirect mesh influences."));
        poseLayout->addWidget(influenceEdit_);

        auto* poseButtons = new QHBoxLayout();
        poseButtons->setContentsMargins(0, 0, 0, 0);
        poseButtons->setSpacing(6);
        resetPoseBtn_ = new QPushButton(I18n::translate("Reset Reference Pose"), posePanel_);
        resetPoseBtn_->setEnabled(false);
        poseButtons->addWidget(resetPoseBtn_);
        poseButtons->addStretch(1);
        poseLayout->addLayout(poseButtons);

        poseLayout->addStretch(1);

        splitter->addWidget(leftWidget);
        splitter->addWidget(posePanel_);
        splitter->setStretchFactor(0, 3);
        splitter->setStretchFactor(1, 2);
        root->addWidget(splitter, 1);

        auto* bottomRow = new QHBoxLayout();
        bottomRow->setContentsMargins(0, 0, 0, 0);
        bottomRow->addStretch(1);
        closeBtn_ = new QPushButton(I18n::translate("Close"), this);
        bottomRow->addWidget(closeBtn_);
        root->addLayout(bottomRow);

        for (QPushButton* btn : findChildren<QPushButton*>())
        {
            btn->setAutoDefault(false);
            btn->setDefault(false);
        }

        connect(skeletonCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
            rebuildSkeletonTree();
            populateTargetEntities();
            syncNodeEditorsFromSelection();
            updateBoundsWireframe();
        });
        connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem*, QTreeWidgetItem*) {
            syncNodeEditorsFromSelection();
            syncSelectedJointToViewport();
            refreshJointInfluenceSummary();
        });
        connect(entityCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
            syncShowSkeletonCheckFromContext();
            syncNodeEditorsFromSelection();
            syncSelectedJointToViewport();
            refreshJointInfluenceSummary();
            updateBoundsWireframe();
        });
        connect(normalDebugCheck_, &QCheckBox::toggled, this, [this](const bool checked) {
            if (renderContext_)
                renderContext_->setSkinningNormalDebug(checked);
        });
        connect(boundsPreviewCheck_, &QCheckBox::toggled, this, [this](bool) {
            updateBoundsWireframe();
        });
        connect(showSkeletonCheck_, &QCheckBox::toggled, this, [this](const bool checked) {
            if (!updatingControls_)
                setCurrentCharacterSkeletonVisible(checked);
        });
        connect(resetPoseBtn_, &QPushButton::clicked, this, [this]() {
            resetCurrentEntityToReferencePose();
        });
        connect(reloadBtn_, &QPushButton::clicked, this, [this]() {
            reloadFromProject();
        });
        connect(closeBtn_, &QPushButton::clicked, this, [this]() {
            close();
        });

        auto wireSpin = [this](QDoubleSpinBox* spin, const PoseEditChannel channel) {
            connect(spin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, channel](double) {
                if (!updatingControls_)
                    applyEditedNodeTransform(channel);
            });
        };
        for (int i = 0; i < 3; ++i)
        {
            wireSpin(posSpins_[i], PoseEditChannel::Translation);
            wireSpin(rotSpins_[i], PoseEditChannel::Rotation);
            wireSpin(scaleSpins_[i], PoseEditChannel::Scale);
        }

        reloadFromProject();
    }

    ~SkeletonPreviewDialog() override
    {
        cancelPendingLoad();
        clearAllPreviews();
    }

    void closeEvent(QCloseEvent* event) override
    {
        closed_ = true;
        cancelPendingLoad();
        clearAllPreviews();
        QDialog::closeEvent(event);
    }

    void reject() override
    {
        closed_ = true;
        cancelPendingLoad();
        clearAllPreviews();
        QDialog::reject();
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event != nullptr && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter))
        {
            event->accept();
            return;
        }
        QDialog::keyPressEvent(event);
    }

    void setTargetResource(Core::Uuid resourceId, std::optional<Scene::Entity> preferredEntity = std::nullopt)
    {
        resourceId_ = resourceId;
        if (preferredEntity.has_value())
            preferredEntity_ = preferredEntity;
        reloadFromProject();
    }

    void reloadFromProject()
    {
        if (closed_)
            return;
        cancelPendingLoad();

        if (isSessionValid_ && !isSessionValid_())
        {
            setStatus(I18n::translate("Project session changed or editor is not in Edit mode."), true);
            clearAllPreviews();
            return;
        }

        const Assets::AssetRecord* owner = Assets::modelResourceOwner(assets_, resourceId_);
        if (owner == nullptr)
        {
            setStatus(I18n::translate("Skeletal resource is missing from this project."), true);
            loadedModel_.reset();
            clearAllPreviews();
            return;
        }

        capturedSession_ = project_.sessionId();
        capturedDocId_ = services_.documentId();
        capturedDocGen_ = services_.documentGeneration();
        capturedModelId_ = owner->id;
        capturedModelHash_ = owner->contentHash;
        loading_ = true;
        const std::uint64_t generation = ++loadGeneration_;
        setStatus(I18n::translate("Loading skeletal model..."), false);

        SkeletonPreviewExecutor::Request req;
        req.project = project_;
        req.assetsSnapshot = assets_;
        req.resourceId = resourceId_;
        QPointer<QDialog> guard(this);
        req.onMainThread = [this, guard, generation,
                            capSession = capturedSession_,
                            capDocId = capturedDocId_,
                            capDocGen = capturedDocGen_,
                            capModelId = capturedModelId_,
                            capModelHash = capturedModelHash_](
                               std::shared_ptr<const Assets::ModelAsset> model,
                               std::string error) {
            if (!guard || closed_ || generation != loadGeneration_)
                return;
            loading_ = false;
            activeRequestId_ = 0;

            const bool sessionOk = (!isSessionValid_ || isSessionValid_())
                && project_.sessionId() == capSession
                && services_.documentId() == capDocId
                && services_.documentGeneration() == capDocGen;
            const Assets::AssetRecord* currentOwner = assets_.find(capModelId);
            const bool assetOk = (currentOwner != nullptr && currentOwner->contentHash == capModelHash);
            if (!sessionOk || !assetOk)
            {
                clearAllPreviews();
                setStatus(I18n::translate("Stale skeleton inspection result discarded (session, document, or source model changed)."), true);
                return;
            }

            if (!model)
            {
                loadedModel_.reset();
                clearAllPreviews();
                setStatus(QString(I18n::translate("Failed to inspect skeletal model: %1"))
                              .arg(QString::fromStdString(error.empty() ? "Unknown error" : error)),
                          true);
                return;
            }

            applyLoadedModel(std::move(model));
        };

        activeRequestId_ = SkeletonPreviewExecutor::instance().submit(std::move(req));
        if (activeRequestId_ == 0)
        {
            loading_ = false;
            setStatus(I18n::translate("Preview executor is shutting down."), true);
        }
    }

    void clearAllPreviews()
    {
        entityPoses_.clear();
        characterPoses_.clear();
        if (renderContext_)
        {
            renderContext_->clearAllSkinPoseOverrides();
            renderContext_->clearAllCharacterPosePreviews();
            renderContext_->setSkinningNormalDebug(false);
        }
        if (normalDebugCheck_ != nullptr)
        {
            const QSignalBlocker blocker(normalDebugCheck_);
            normalDebugCheck_->setChecked(false);
        }
        if (showSkeletonCheck_ != nullptr)
        {
            const QSignalBlocker blocker(showSkeletonCheck_);
            showSkeletonCheck_->setChecked(false);
        }
        if (onBoundsPreview_)
            onBoundsPreview_({},{});
    }

    // Validates and applies a read-only pose for a specific entity (character root with SkeletonComponent or standalone skinned entity).
    bool applyPoseForEntity(const Core::Uuid entityId, const Animation::SkeletonPose& pose, std::string* outError = nullptr)
    {
        if (!loadedModel_ || !entityId.isValid())
        {
            if (outError) *outError = "No loaded skeletal model or invalid entity";
            return false;
        }
        const auto* skel = currentSkeleton();
        if (skel == nullptr)
        {
            if (outError) *outError = "No skeleton selected";
            return false;
        }
        const Scene::Entity ent{entityId};
        if (services_.editScene().isAlive(ent) && services_.editScene().hasComponent<Scene::SkeletonComponent>(ent))
        {
            const auto posePtr = std::make_shared<const Animation::SkeletonPose>(pose);
            std::string err;
            auto prepared = Animation::prepareCharacterPosePreview(
                services_.editScene(), ent, *loadedModel_, posePtr, err);
            if (!prepared)
            {
                characterPoses_.erase({entityId, skel->id});
                if (renderContext_)
                    renderContext_->clearCharacterPosePreview(entityId, skel->id);
                setStatus(QString(I18n::translate("Pose rejected (%1). Stale override cleared; rebind to reference pose."))
                              .arg(QString::fromStdString(err)),
                          true);
                if (outError) *outError = err;
                return false;
            }
            characterPoses_.insert_or_assign({entityId, skel->id}, pose);
            const bool showInVp = (showSkeletonCheck_ != nullptr && currentEntityUuid() == entityId)
                ? showSkeletonCheck_->isChecked()
                : (renderContext_ && renderContext_->isCharacterSkeletonVisible(entityId, skel->id));
            if (renderContext_)
            {
                QPointer<QDialog> guard(this);
                const Core::Uuid skelId = skel->id;
                renderContext_->setCharacterPosePreview(
                    entityId,
                    skelId,
                    std::move(prepared->skinPoses),
                    std::move(prepared->joints),
                    showInVp,
                    [this, guard, entityId, skelId]() {
                        if (!guard || closed_)
                            return;
                        refreshCharacterBatchFromScene(entityId, skelId);
                    });
            }
            if (!updatingControls_ && currentEntityUuid() == entityId)
                syncNodeEditorsFromSelection();
            refreshJointInfluenceSummary();
            updateBoundsWireframe();
            setStatus(I18n::translate("Read-only pose preview active (no scene or file writes)."), false);
            if (outError) outError->clear();
            return true;
        }

        const Animation::SkinnedMesh* skinned = findSkinnedMeshForEntity(entityId, skel->id);
        if (skinned == nullptr)
        {
            if (outError) *outError = "Entity does not reference a SkinnedMesh for this skeleton";
            return false;
        }

        Animation::SkinningPalette palette;
        std::string err;
        if (!Animation::skinningPalette(*skel, *skinned, pose, palette, err))
        {
            entityPoses_.erase(entityId);
            if (renderContext_)
                renderContext_->clearSkinPoseOverride(entityId);
            if (onBoundsPreview_)
                onBoundsPreview_({},{});
            setStatus(QString(I18n::translate("Pose rejected (%1). Stale override cleared; rebind to reference pose."))
                          .arg(QString::fromStdString(err)),
                      true);
            if (outError) *outError = err;
            return false;
        }

        entityPoses_.insert_or_assign(entityId, pose);
        if (renderContext_)
            renderContext_->setSkinPoseOverride(entityId, std::make_shared<const Animation::SkeletonPose>(pose));
        if (!updatingControls_ && currentEntityUuid() == entityId)
            syncNodeEditorsFromSelection();
        updateBoundsWireframe();
        setStatus(I18n::translate("Read-only pose preview active (no scene or file writes)."), false);
        if (outError) outError->clear();
        return true;
    }

    void setCharacterSkeletonVisible(const Core::Uuid ownerId, const bool visible)
    {
        if (!loadedModel_ || !ownerId.isValid())
            return;
        const auto* skel = currentSkeleton();
        if (skel == nullptr)
            return;
        const Scene::Entity ownerEnt{ownerId};
        if (!services_.editScene().isAlive(ownerEnt) || !services_.editScene().hasComponent<Scene::SkeletonComponent>(ownerEnt))
            return;
        if (currentEntityUuid() == ownerId && showSkeletonCheck_ != nullptr)
        {
            const QSignalBlocker blocker(showSkeletonCheck_);
            showSkeletonCheck_->setChecked(visible);
        }
        if (visible)
        {
            Animation::SkeletonPose pose = Animation::referencePose(*skel);
            if (const auto it = characterPoses_.find({ownerId, skel->id});
                it != characterPoses_.end() && it->second.revision == pose.revision)
            {
                pose = it->second;
            }
            const auto posePtr = std::make_shared<const Animation::SkeletonPose>(pose);
            std::string err;
            if (auto prepared = Animation::prepareCharacterPosePreview(services_.editScene(), ownerEnt, *loadedModel_, posePtr, err))
            {
                characterPoses_.insert_or_assign({ownerId, skel->id}, pose);
                if (renderContext_)
                {
                    QPointer<QDialog> guard(this);
                    const Core::Uuid skelId = skel->id;
                    renderContext_->setCharacterPosePreview(
                        ownerId,
                        skelId,
                        std::move(prepared->skinPoses),
                        std::move(prepared->joints),
                        true,
                        [this, guard, ownerId, skelId]() {
                            if (!guard || closed_)
                                return;
                            refreshCharacterBatchFromScene(ownerId, skelId);
                        });
                }
                syncSelectedJointToViewport();
            }
        }
        else if (renderContext_)
        {
            renderContext_->setCharacterSkeletonVisible(ownerId, skel->id, false);
        }
    }

    void selectJointFromViewport(const Core::Uuid owner, const Core::Uuid skeleton, const std::uint32_t node)
    {
        if (!loadedModel_ || tree_ == nullptr)
            return;
        if (skeletonCombo_ != nullptr)
        {
            const int sIdx = skeletonCombo_->findData(QString::fromStdString(skeleton.toString()));
            if (sIdx >= 0 && skeletonCombo_->currentIndex() != sIdx)
                skeletonCombo_->setCurrentIndex(sIdx);
        }
        if (entityCombo_ != nullptr)
        {
            const int eIdx = entityCombo_->findData(QString::fromStdString(owner.toString()));
            if (eIdx >= 0 && entityCombo_->currentIndex() != eIdx)
                entityCombo_->setCurrentIndex(eIdx);
        }
        QTreeWidgetItemIterator it(tree_);
        while (*it != nullptr)
        {
            if ((*it)->data(0, Qt::UserRole).toULongLong() == static_cast<qulonglong>(node))
            {
                tree_->setCurrentItem(*it);
                tree_->scrollToItem(*it);
                break;
            }
            ++it;
        }
        syncNodeEditorsFromSelection();
        refreshJointInfluenceSummary();
    }

    void highlightWeightedNodesForMesh(const Scene::Entity meshEntity)
    {
        if (!loadedModel_ || tree_ == nullptr)
            return;
        const auto* skel = currentSkeleton();
        const auto ownerId = currentEntityUuid();
        if (skel == nullptr || !ownerId.has_value())
            return;
        const Scene::Entity ownerEnt{*ownerId};
        if (!services_.editScene().isAlive(ownerEnt) || !services_.editScene().hasComponent<Scene::SkeletonComponent>(ownerEnt))
            return;
        const auto influences = Animation::characterSkinInfluences(services_.editScene(), ownerEnt, *loadedModel_, *skel);
        std::vector<std::uint32_t> weighted;
        for (const auto& inf : influences)
        {
            if (inf.entity == meshEntity)
            {
                weighted = inf.weightedNodes;
                break;
            }
        }
        QTreeWidgetItem* firstMatch = nullptr;
        QTreeWidgetItemIterator it(tree_);
        while (*it != nullptr)
        {
            const std::uint32_t nodeIdx = static_cast<std::uint32_t>((*it)->data(0, Qt::UserRole).toULongLong());
            const bool isWeighted = std::ranges::find(weighted, nodeIdx) != weighted.end();
            QFont f = (*it)->font(0);
            f.setBold(isWeighted);
            (*it)->setFont(0, f);
            if (isWeighted && firstMatch == nullptr)
                firstMatch = *it;
            ++it;
        }
        if (firstMatch != nullptr)
        {
            tree_->setCurrentItem(firstMatch);
            tree_->scrollToItem(firstMatch);
        }
    }

    [[nodiscard]] std::optional<Animation::SkeletonPose> previewPoseForEntity(const Core::Uuid entityId) const
    {
        if (const auto* skel = currentSkeleton())
        {
            if (const auto it = characterPoses_.find({entityId, skel->id}); it != characterPoses_.end())
                return it->second;
        }
        if (const auto it = entityPoses_.find(entityId); it != entityPoses_.end())
            return it->second;
        return std::nullopt;
    }

    bool applyJointTransformForPreview(
        const Core::Uuid ownerId,
        const Core::Uuid skeletonId,
        const std::uint32_t nodeIdx,
        const Animation::JointTransform& nextLocal)
    {
        if (!loadedModel_)
            return false;
        const auto skelIt = std::ranges::find(loadedModel_->skeletons, skeletonId, &Animation::Skeleton::id);
        if (skelIt == loadedModel_->skeletons.end() || nodeIdx >= skelIt->nodes.size())
            return false;
        Animation::SkeletonPose pose = Animation::referencePose(*skelIt);
        if (const auto it = characterPoses_.find({ownerId, skeletonId});
            it != characterPoses_.end() && it->second.revision == pose.revision && it->second.local.size() == skelIt->nodes.size())
        {
            pose = it->second;
        }
        pose.local[nodeIdx] = nextLocal;
        return applyPoseForEntity(ownerId, pose);
    }

    [[nodiscard]] bool isBusy() const noexcept { return loading_; }
    [[nodiscard]] bool hasLoadedModel() const noexcept { return static_cast<bool>(loadedModel_); }
    [[nodiscard]] std::uint64_t loadedSkeletonRevision() const noexcept
    {
        const auto* skel = currentSkeleton();
        return skel ? Animation::skeletonRevision(*skel) : 0;
    }
    [[nodiscard]] Core::Uuid resourceId() const noexcept { return resourceId_; }

private:
    enum class PoseEditChannel
    {
        Translation,
        Rotation,
        Scale,
    };

    void cancelPendingLoad()
    {
        ++loadGeneration_;
        loading_ = false;
        if (activeRequestId_ != 0)
        {
            SkeletonPreviewExecutor::instance().cancel(activeRequestId_);
            activeRequestId_ = 0;
        }
    }

    void setStatus(const QString& text, const bool warning)
    {
        if (statusLabel_ == nullptr)
            return;
        statusLabel_->setText(text);
        statusLabel_->setProperty("warningBanner", warning);
        statusLabel_->style()->unpolish(statusLabel_);
        statusLabel_->style()->polish(statusLabel_);
    }

    [[nodiscard]] const Animation::Skeleton* currentSkeleton() const
    {
        if (!loadedModel_ || skeletonCombo_ == nullptr)
            return nullptr;
        const int idx = skeletonCombo_->currentIndex();
        if (idx < 0 || static_cast<std::size_t>(idx) >= loadedModel_->skeletons.size())
            return nullptr;
        return &loadedModel_->skeletons[static_cast<std::size_t>(idx)];
    }

    [[nodiscard]] const Animation::SkinnedMesh* findSkinnedMeshForEntity(
        const Core::Uuid entityId,
        const Core::Uuid skeletonId) const
    {
        if (!loadedModel_)
            return nullptr;
        const Scene::Entity entity{entityId};
        if (services_.editScene().isAlive(entity)
            && services_.editScene().hasComponent<Scene::MeshRendererComponent>(entity))
        {
            const auto& mr = services_.editScene().getComponent<Scene::MeshRendererComponent>(entity);
            for (const auto& sm : loadedModel_->skinnedMeshes)
            {
                if (sm.id == mr.meshAsset && sm.skeleton == skeletonId)
                    return &sm;
            }
        }
        for (const auto& sm : loadedModel_->skinnedMeshes)
        {
            if (sm.skeleton == skeletonId)
                return &sm;
        }
        return nullptr;
    }

    void applyLoadedModel(std::shared_ptr<const Assets::ModelAsset> model)
    {
        loadedModel_ = std::move(model);

        // Validate any previously cached preview poses against the freshly loaded skeletons;
        // reject and clear stale revisions immediately (never silently reuse after reimport).
        bool staleDetected = false;
        std::vector<Core::Uuid> staleEntities;
        for (const auto& [entId, pose] : entityPoses_)
        {
            bool validMatch = false;
            for (const auto& skel : loadedModel_->skeletons)
            {
                if (skel.id == pose.skeleton && Animation::skeletonRevision(skel) == pose.revision
                    && pose.local.size() == skel.nodes.size())
                {
                    validMatch = true;
                    break;
                }
            }
            if (!validMatch)
            {
                staleDetected = true;
                staleEntities.push_back(entId);
            }
        }
        for (const Core::Uuid entId : staleEntities)
        {
            entityPoses_.erase(entId);
            if (renderContext_)
                renderContext_->clearSkinPoseOverride(entId);
        }

        // Populate skeleton selector
        {
            const QSignalBlocker blocker(skeletonCombo_);
            skeletonCombo_->clear();
            for (std::size_t i = 0; i < loadedModel_->skeletons.size(); ++i)
            {
                const auto& skel = loadedModel_->skeletons[i];
                const QString label = QString(I18n::translate("Skeleton #%1 (%2 nodes, %3 joints)"))
                    .arg(i)
                    .arg(static_cast<qulonglong>(skel.nodes.size()))
                    .arg(static_cast<qulonglong>(skel.joints.size()));
                skeletonCombo_->addItem(label, QString::fromStdString(skel.id.toString()));
            }
        }

        rebuildSummary();
        rebuildSkeletonTree();
        populateTargetEntities();
        syncShowSkeletonCheckFromContext();
        syncNodeEditorsFromSelection();
        refreshJointInfluenceSummary();
        updateBoundsWireframe();

        if (staleDetected)
        {
            setStatus(I18n::translate("Skeleton revision changed after reimport; stale preview poses were cleared. Rebind to reference pose."), true);
        }
        else if (loadedModel_->skeletons.empty())
        {
            setStatus(I18n::translate("This model contains no Skeleton resources."), false);
        }
        else
        {
            setStatus(I18n::translate("Skeletal model ready (read-only inspection)."), false);
        }
    }

    void rebuildSummary()
    {
        if (!loadedModel_)
        {
            summaryEdit_->clear();
            return;
        }
        QStringList lines;
        lines << QString(I18n::translate("Model UUID: %1"))
                     .arg(QString::fromStdString(loadedModel_->id.toString()));
        lines << QString(I18n::translate("Skeletons: %1 (limits: %2 nodes / %3 joints)"))
                     .arg(static_cast<qulonglong>(loadedModel_->skeletons.size()))
                     .arg(static_cast<qulonglong>(Animation::MaxSkeletonNodes))
                     .arg(static_cast<qulonglong>(Animation::MaxSkinJoints));
        for (std::size_t i = 0; i < loadedModel_->skeletons.size(); ++i)
        {
            const auto& s = loadedModel_->skeletons[i];
            lines << QStringLiteral("  [%1] %2 | nodes=%3, joints=%4, rev=%5")
                         .arg(i)
                         .arg(QString::fromStdString(s.id.toString()))
                         .arg(static_cast<qulonglong>(s.nodes.size()))
                         .arg(static_cast<qulonglong>(s.joints.size()))
                         .arg(static_cast<qulonglong>(Animation::skeletonRevision(s)));
        }

        lines << QString(I18n::translate("Skinned Meshes: %1"))
                     .arg(static_cast<qulonglong>(loadedModel_->skinnedMeshes.size()));
        for (std::size_t i = 0; i < loadedModel_->skinnedMeshes.size(); ++i)
        {
            const auto& sm = loadedModel_->skinnedMeshes[i];
            lines << QStringLiteral("  [%1] %2 | vertices=%3, skeleton=%4")
                         .arg(i)
                         .arg(QString::fromStdString(sm.id.toString()))
                         .arg(static_cast<qulonglong>(sm.influences.size()))
                         .arg(QString::fromStdString(sm.skeleton.toString()));
        }

        lines << QString(I18n::translate("Animation Clips: %1 (read-only; playback belongs to A3)"))
                     .arg(static_cast<qulonglong>(loadedModel_->animations.size()));
        for (std::size_t i = 0; i < loadedModel_->animations.size(); ++i)
        {
            const auto& clip = loadedModel_->animations[i];
            const QString name = clip.name.empty()
                ? QStringLiteral("Clip #%1").arg(i)
                : QString::fromStdString(clip.name);
            QStringList skelIds;
            for (const auto& sid : clip.skeletons)
                skelIds << QString::fromStdString(sid.toString());
            lines << QStringLiteral("  [%1] %2 | duration=%3s, channels=%4, skeletons=[%5]")
                         .arg(i)
                         .arg(name)
                         .arg(static_cast<double>(clip.duration), 0, 'f', 3)
                         .arg(static_cast<qulonglong>(clip.channels.size()))
                         .arg(skelIds.join(QStringLiteral(", ")));
        }

        summaryEdit_->setPlainText(lines.join('\n'));
    }

    void rebuildSkeletonTree()
    {
        const QSignalBlocker blocker(tree_);
        tree_->clear();
        const auto* skel = currentSkeleton();
        if (skel == nullptr)
            return;

        std::unordered_map<std::uint32_t, std::size_t> nodeToJoint;
        for (std::size_t j = 0; j < skel->joints.size(); ++j)
            nodeToJoint.emplace(skel->joints[j], j);

        std::vector<QTreeWidgetItem*> items(skel->nodes.size(), nullptr);
        for (std::size_t i = 0; i < skel->nodes.size(); ++i)
        {
            const auto& node = skel->nodes[i];
            const QString nodeName = node.name.empty()
                ? QStringLiteral("Node #%1").arg(i)
                : QString::fromStdString(node.name);
            QString jointCol = QStringLiteral("-");
            if (const auto it = nodeToJoint.find(static_cast<std::uint32_t>(i)); it != nodeToJoint.end())
                jointCol = QStringLiteral("Joint #%1").arg(it->second);

            const glm::vec3 eulerDeg = glm::degrees(glm::eulerAngles(node.rest.rotation));
            const QString trsCol = QStringLiteral("T(%1,%2,%3) R(%4,%5,%6) S(%7,%8,%9)")
                .arg(static_cast<double>(node.rest.translation.x), 0, 'f', 2)
                .arg(static_cast<double>(node.rest.translation.y), 0, 'f', 2)
                .arg(static_cast<double>(node.rest.translation.z), 0, 'f', 2)
                .arg(static_cast<double>(eulerDeg.x), 0, 'f', 1)
                .arg(static_cast<double>(eulerDeg.y), 0, 'f', 1)
                .arg(static_cast<double>(eulerDeg.z), 0, 'f', 1)
                .arg(static_cast<double>(node.rest.scale.x), 0, 'f', 2)
                .arg(static_cast<double>(node.rest.scale.y), 0, 'f', 2)
                .arg(static_cast<double>(node.rest.scale.z), 0, 'f', 2);

            auto* item = new QTreeWidgetItem(QStringList{nodeName, jointCol, trsCol});
            item->setData(0, Qt::UserRole, static_cast<qulonglong>(i));
            items[i] = item;

            if (node.parent >= 0 && static_cast<std::size_t>(node.parent) < i && items[static_cast<std::size_t>(node.parent)] != nullptr)
                items[static_cast<std::size_t>(node.parent)]->addChild(item);
            else
                tree_->addTopLevelItem(item);
        }
        tree_->expandAll();
        if (!items.empty() && items.front() != nullptr)
            tree_->setCurrentItem(items.front());
    }

    void populateTargetEntities()
    {
        const QSignalBlocker blocker(entityCombo_);
        const QString prevUuid = entityCombo_->currentData().toString();
        entityCombo_->clear();

        const auto* skel = currentSkeleton();
        if (skel == nullptr || !loadedModel_)
            return;

        std::vector<Core::Uuid> matchingSkinnedIds;
        for (const auto& sm : loadedModel_->skinnedMeshes)
        {
            if (sm.skeleton == skel->id)
                matchingSkinnedIds.push_back(sm.id);
        }

        int preferredIdx = -1;
        int prevIdx = -1;
        const auto& scene = services_.editScene();

        // 1) Prefer character root entities owning SkeletonComponent for this (model, skeleton)
        for (const Scene::Entity entity : scene.borrowEntities())
        {
            if (!scene.isAlive(entity) || !scene.hasComponent<Scene::SkeletonComponent>(entity))
                continue;
            const auto& sc = scene.getComponent<Scene::SkeletonComponent>(entity);
            if (sc.modelAsset != loadedModel_->id)
                continue;
            if (std::ranges::find(sc.skeletonAssets, skel->id) == sc.skeletonAssets.end())
                continue;
            const QString idStr = QString::fromStdString(entity.id.toString());
            const std::string entityName(scene.entityName(entity));
            const QString label = QStringLiteral("[%1] %2 (%3)")
                .arg(I18n::translate("Character"))
                .arg(QString::fromStdString(entityName))
                .arg(idStr.left(8));
            const int idx = entityCombo_->count();
            entityCombo_->addItem(label, idStr);
            if (preferredEntity_.has_value())
            {
                if (*preferredEntity_ == entity)
                    preferredIdx = idx;
                else if (scene.isAlive(*preferredEntity_)
                    && scene.hasComponent<Scene::MeshRendererComponent>(*preferredEntity_)
                    && scene.getComponent<Scene::MeshRendererComponent>(*preferredEntity_).skeletonOwner == entity.id)
                    preferredIdx = idx;
            }
            if (!prevUuid.isEmpty() && idStr == prevUuid)
                prevIdx = idx;
        }

        // 2) Fallback: standalone skinned-mesh entities without SkeletonComponent (legacy scenes)
        for (const Scene::Entity entity : scene.borrowEntities())
        {
            if (!scene.isAlive(entity) || !scene.hasComponent<Scene::MeshRendererComponent>(entity))
                continue;
            const auto& mr = scene.getComponent<Scene::MeshRendererComponent>(entity);
            if (mr.skeletonOwner.isValid() && scene.isAlive({mr.skeletonOwner})
                && scene.hasComponent<Scene::SkeletonComponent>({mr.skeletonOwner}))
                continue;
            const bool matches = std::find(matchingSkinnedIds.begin(), matchingSkinnedIds.end(), mr.meshAsset) != matchingSkinnedIds.end();
            if (!matches)
                continue;
            const QString idStr = QString::fromStdString(entity.id.toString());
            const std::string entityName(scene.entityName(entity));
            const QString label = QStringLiteral("%1 (%2)")
                .arg(QString::fromStdString(entityName))
                .arg(idStr.left(8));
            const int idx = entityCombo_->count();
            entityCombo_->addItem(label, idStr);
            if (preferredEntity_.has_value() && *preferredEntity_ == entity)
                preferredIdx = idx;
            if (!prevUuid.isEmpty() && idStr == prevUuid)
                prevIdx = idx;
        }

        if (entityCombo_->count() == 0)
            entityCombo_->addItem(I18n::translate("(No scene entity references this skeleton)"), QString{});
        else if (preferredIdx >= 0)
            entityCombo_->setCurrentIndex(preferredIdx);
        else if (prevIdx >= 0)
            entityCombo_->setCurrentIndex(prevIdx);
    }

    [[nodiscard]] std::optional<Core::Uuid> currentEntityUuid() const
    {
        if (entityCombo_ == nullptr)
            return std::nullopt;
        const QString raw = entityCombo_->currentData().toString();
        if (raw.isEmpty())
            return std::nullopt;
        return Core::Uuid::parse(raw.toStdString());
    }

    [[nodiscard]] std::optional<std::size_t> currentNodeIndex() const
    {
        if (tree_ == nullptr)
            return std::nullopt;
        QTreeWidgetItem* item = tree_->currentItem();
        if (item == nullptr)
            return std::nullopt;
        return static_cast<std::size_t>(item->data(0, Qt::UserRole).toULongLong());
    }

    void syncNodeEditorsFromSelection()
    {
        updatingControls_ = true;
        const auto* skel = currentSkeleton();
        const auto entityId = currentEntityUuid();
        const auto nodeIdx = currentNodeIndex();
        const bool hasInstance = entityId.has_value() && services_.editScene().isAlive(Scene::Entity{*entityId});
        if (spaceCombo_ != nullptr)
        {
            if (auto* model = qobject_cast<QStandardItemModel*>(spaceCombo_->model()))
            {
                if (auto* worldItem = model->item(2))
                    worldItem->setEnabled(hasInstance);
            }
            if (!hasInstance && currentSpace_ == Animation::JointTransformSpace::World)
            {
                const QSignalBlocker b(spaceCombo_);
                currentSpace_ = Animation::JointTransformSpace::Local;
                spaceCombo_->setCurrentIndex(0);
            }
        }
        const bool canEdit = (skel != nullptr && entityId.has_value() && nodeIdx.has_value()
            && *nodeIdx < skel->nodes.size() && services_.isEditing());

        resetPoseBtn_->setEnabled(skel != nullptr && entityId.has_value() && services_.isEditing());
        for (int i = 0; i < 3; ++i)
        {
            posSpins_[i]->setEnabled(canEdit);
            rotSpins_[i]->setEnabled(canEdit);
            scaleSpins_[i]->setEnabled(canEdit);
        }

        if (!canEdit)
        {
            selectedNodeLabel_->setText(I18n::translate("(Select a node in Skeleton Tree)"));
            updatingControls_ = false;
            return;
        }

        const auto& node = skel->nodes[*nodeIdx];
        selectedNodeLabel_->setText(QStringLiteral("#%1 %2")
            .arg(static_cast<qulonglong>(*nodeIdx))
            .arg(node.name.empty() ? QStringLiteral("Node") : QString::fromStdString(node.name)));

        Animation::SkeletonPose pose = Animation::referencePose(*skel);
        if (const auto it = characterPoses_.find({*entityId, skel->id});
            it != characterPoses_.end() && it->second.skeleton == skel->id
            && it->second.revision == Animation::skeletonRevision(*skel)
            && *nodeIdx < it->second.local.size())
        {
            pose = it->second;
        }
        else if (const auto it2 = entityPoses_.find(*entityId);
            it2 != entityPoses_.end() && it2->second.skeleton == skel->id
            && it2->second.revision == Animation::skeletonRevision(*skel)
            && *nodeIdx < it2->second.local.size())
        {
            pose = it2->second;
        }

        const std::optional<glm::mat4> instanceWorld = hasInstance
            ? std::optional<glm::mat4>(services_.editScene().worldTransform(Scene::Entity{*entityId}))
            : std::nullopt;
        const auto read = Animation::inspectJointTransform(*skel, pose, static_cast<std::uint32_t>(*nodeIdx), currentSpace_, instanceWorld);
        const bool posEditable = canEdit && read.positionEditError == Scene::TransformSpaceError::None;
        const bool basisEditable = canEdit && read.basisEditError == Scene::TransformSpaceError::None;
        const glm::vec3 posVal = read.fields.position.value_or(glm::vec3(0.0F));
        const glm::vec3 eulerDeg = read.fields.rotation.has_value()
            ? glm::degrees(glm::eulerAngles(glm::normalize(*read.fields.rotation)))
            : glm::vec3(0.0F);
        const glm::vec3 scaleVal = read.fields.scale.value_or(glm::vec3(1.0F));
        for (int i = 0; i < 3; ++i)
        {
            posSpins_[i]->setValue(static_cast<double>(posVal[i]));
            posSpins_[i]->setEnabled(posEditable);
            rotSpins_[i]->setValue(static_cast<double>(eulerDeg[i]));
            rotSpins_[i]->setEnabled(basisEditable);
            scaleSpins_[i]->setValue(static_cast<double>(scaleVal[i]));
            scaleSpins_[i]->setEnabled(basisEditable);
        }
        updatingControls_ = false;
    }

    void applyEditedNodeTransform(const PoseEditChannel channel)
    {
        const auto* skel = currentSkeleton();
        const auto entityId = currentEntityUuid();
        const auto nodeIdx = currentNodeIndex();
        if (skel == nullptr || !entityId.has_value() || !nodeIdx.has_value() || *nodeIdx >= skel->nodes.size())
            return;

        Animation::SkeletonPose pose = Animation::referencePose(*skel);
        if (const auto it = characterPoses_.find({*entityId, skel->id});
            it != characterPoses_.end() && it->second.skeleton == skel->id
            && it->second.revision == pose.revision
            && it->second.local.size() == skel->nodes.size())
        {
            pose = it->second;
        }
        else if (const auto it2 = entityPoses_.find(*entityId);
            it2 != entityPoses_.end() && it2->second.skeleton == skel->id
            && it2->second.revision == pose.revision
            && it2->second.local.size() == skel->nodes.size())
        {
            pose = it2->second;
        }

        Scene::TransformFieldsEdit fields;
        switch (channel)
        {
        case PoseEditChannel::Translation:
            fields.position = {
                static_cast<float>(posSpins_[0]->value()),
                static_cast<float>(posSpins_[1]->value()),
                static_cast<float>(posSpins_[2]->value())};
            break;
        case PoseEditChannel::Rotation:
        {
            const glm::vec3 a{
                glm::radians(static_cast<float>(rotSpins_[0]->value())),
                glm::radians(static_cast<float>(rotSpins_[1]->value())),
                glm::radians(static_cast<float>(rotSpins_[2]->value()))};
            fields.rotation = glm::normalize(
                glm::angleAxis(a.z, glm::vec3(0.0F, 0.0F, 1.0F))
                * glm::angleAxis(a.y, glm::vec3(0.0F, 1.0F, 0.0F))
                * glm::angleAxis(a.x, glm::vec3(1.0F, 0.0F, 0.0F)));
            break;
        }
        case PoseEditChannel::Scale:
            fields.scale = {
                static_cast<float>(scaleSpins_[0]->value()),
                static_cast<float>(scaleSpins_[1]->value()),
                static_cast<float>(scaleSpins_[2]->value())};
            break;
        }
        const std::optional<glm::mat4> instanceWorld = services_.editScene().isAlive(Scene::Entity{*entityId})
            ? std::optional<glm::mat4>(services_.editScene().worldTransform(Scene::Entity{*entityId}))
            : std::nullopt;
        Animation::JointPoseHistory tempHistory(pose);
        Scene::TransformSpaceError spaceErr = Scene::TransformSpaceError::None;
        if (!tempHistory.edit(*skel, static_cast<std::uint32_t>(*nodeIdx), currentSpace_, instanceWorld, fields, spaceErr))
        {
            if (spaceErr != Scene::TransformSpaceError::NoChange)
                syncNodeEditorsFromSelection();
            return;
        }
        pose = tempHistory.pose();

        const bool prevUpdating = updatingControls_;
        updatingControls_ = true;
        static_cast<void>(applyPoseForEntity(*entityId, pose));
        updatingControls_ = prevUpdating;
    }

    void resetCurrentEntityToReferencePose()
    {
        const auto entityId = currentEntityUuid();
        if (!entityId.has_value())
            return;
        const auto* skel = currentSkeleton();
        entityPoses_.erase(*entityId);
        if (skel != nullptr)
        {
            characterPoses_.erase({*entityId, skel->id});
            if (renderContext_)
            {
                const bool wasVisible = renderContext_->isCharacterSkeletonVisible(*entityId, skel->id);
                renderContext_->clearCharacterPosePreview(*entityId, skel->id);
                if (wasVisible)
                    setCharacterSkeletonVisible(*entityId, true);
            }
        }
        if (renderContext_)
            renderContext_->clearSkinPoseOverride(*entityId);
        syncNodeEditorsFromSelection();
        refreshJointInfluenceSummary();
        updateBoundsWireframe();
        setStatus(I18n::translate("Reset to reference pose."), false);
    }

    void syncShowSkeletonCheckFromContext()
    {
        if (showSkeletonCheck_ == nullptr)
            return;
        const auto* skel = currentSkeleton();
        const auto entityId = currentEntityUuid();
        const bool isChar = entityId.has_value()
            && services_.editScene().isAlive({*entityId})
            && services_.editScene().hasComponent<Scene::SkeletonComponent>({*entityId});
        const QSignalBlocker blocker(showSkeletonCheck_);
        showSkeletonCheck_->setEnabled(isChar && skel != nullptr && services_.isEditing());
        showSkeletonCheck_->setChecked(isChar && skel != nullptr && renderContext_
            && renderContext_->isCharacterSkeletonVisible(*entityId, skel->id));
    }

    void setCurrentCharacterSkeletonVisible(const bool visible)
    {
        const auto entityId = currentEntityUuid();
        if (!entityId.has_value())
            return;
        setCharacterSkeletonVisible(*entityId, visible);
    }

    void syncSelectedJointToViewport()
    {
        if (!renderContext_)
            return;
        const auto* skel = currentSkeleton();
        const auto entityId = currentEntityUuid();
        const auto nodeIdx = currentNodeIndex();
        if (skel != nullptr && entityId.has_value() && nodeIdx.has_value()
            && renderContext_->isCharacterSkeletonVisible(*entityId, skel->id))
        {
            renderContext_->setSelectedPreviewJoint(*entityId, skel->id, static_cast<std::uint32_t>(*nodeIdx));
        }
    }

    void refreshCharacterBatchFromScene(const Core::Uuid ownerId, const Core::Uuid skeletonId)
    {
        if (!loadedModel_ || !renderContext_)
            return;
        const Scene::Entity ownerEnt{ownerId};
        if (!services_.editScene().isAlive(ownerEnt) || !services_.editScene().hasComponent<Scene::SkeletonComponent>(ownerEnt))
        {
            renderContext_->clearCharacterPosePreview(ownerId, skeletonId);
            return;
        }
        const auto skelIt = std::ranges::find(loadedModel_->skeletons, skeletonId, &Animation::Skeleton::id);
        if (skelIt == loadedModel_->skeletons.end())
            return;
        Animation::SkeletonPose pose = Animation::referencePose(*skelIt);
        if (const auto it = characterPoses_.find({ownerId, skeletonId});
            it != characterPoses_.end() && it->second.revision == pose.revision)
        {
            pose = it->second;
        }
        const bool wasVisible = renderContext_->isCharacterSkeletonVisible(ownerId, skeletonId);
        std::string err;
        if (auto prepared = Animation::prepareCharacterPosePreview(
                services_.editScene(), ownerEnt, *loadedModel_,
                std::make_shared<const Animation::SkeletonPose>(pose), err))
        {
            QPointer<QDialog> guard(this);
            renderContext_->setCharacterPosePreview(
                ownerId,
                skeletonId,
                std::move(prepared->skinPoses),
                std::move(prepared->joints),
                wasVisible,
                [this, guard, ownerId, skeletonId]() {
                    if (!guard || closed_)
                        return;
                    refreshCharacterBatchFromScene(ownerId, skeletonId);
                });
        }
    }

    void refreshJointInfluenceSummary()
    {
        if (influenceEdit_ == nullptr)
            return;
        const auto* skel = currentSkeleton();
        const auto entityId = currentEntityUuid();
        const auto nodeIdx = currentNodeIndex();
        if (!loadedModel_ || skel == nullptr || !entityId.has_value() || !nodeIdx.has_value())
        {
            influenceEdit_->clear();
            return;
        }
        const Scene::Entity ent{*entityId};
        if (!services_.editScene().isAlive(ent) || !services_.editScene().hasComponent<Scene::SkeletonComponent>(ent))
        {
            influenceEdit_->clear();
            return;
        }
        const auto influences = Animation::characterSkinInfluences(services_.editScene(), ent, *loadedModel_, *skel);
        QStringList lines;
        for (const auto& meshInf : influences)
        {
            const auto kind = Animation::jointMeshInfluence(*skel, static_cast<std::uint32_t>(*nodeIdx), meshInf);
            if (kind == Animation::JointMeshInfluence::None)
                continue;
            const std::string_view mName = services_.editScene().entityName(meshInf.entity);
            const QString tag = (kind == Animation::JointMeshInfluence::Direct)
                ? I18n::translate("Direct")
                : I18n::translate("Indirect");
            lines << QStringLiteral("%1 [%2]")
                         .arg(QString::fromUtf8(mName.data(), static_cast<qsizetype>(mName.size())))
                         .arg(tag);
        }
        if (lines.isEmpty())
            influenceEdit_->setPlainText(I18n::translate("No bound skinned meshes affected by this node."));
        else
            influenceEdit_->setPlainText(lines.join('\n'));
    }

    void updateBoundsWireframe()
    {
        if (!onBoundsPreview_)
            return;
        if (boundsPreviewCheck_ == nullptr || !boundsPreviewCheck_->isChecked())
        {
            onBoundsPreview_({},{});
            return;
        }
        const auto* skel = currentSkeleton();
        const auto entityId = currentEntityUuid();
        if (skel == nullptr || !entityId.has_value())
        {
            onBoundsPreview_({},{});
            return;
        }
        const Scene::Entity entity{*entityId};
        if (!services_.editScene().isAlive(entity))
        {
            onBoundsPreview_({},{});
            return;
        }
        const Animation::SkinnedMesh* skinned = findSkinnedMeshForEntity(*entityId, skel->id);
        if (skinned == nullptr)
        {
            onBoundsPreview_({},{});
            return;
        }

        Animation::SkeletonPose pose = Animation::referencePose(*skel);
        if (const auto it = entityPoses_.find(*entityId);
            it != entityPoses_.end() && it->second.skeleton == skel->id
            && it->second.revision == pose.revision)
        {
            pose = it->second;
        }

        Animation::SkinningPalette palette;
        std::string err;
        if (!Animation::skinningPalette(*skel, *skinned, pose, palette, err))
        {
            onBoundsPreview_({},{});
            return;
        }

        const glm::mat4 world = services_.editScene().worldTransform(entity) * palette.meshDelta;
        const glm::vec3 mn = palette.bounds.minimum;
        const glm::vec3 mx = palette.bounds.maximum;
        const std::array<glm::vec3, 8> corners{
            glm::vec3(world * glm::vec4(mn.x, mn.y, mn.z, 1.0F)),
            glm::vec3(world * glm::vec4(mx.x, mn.y, mn.z, 1.0F)),
            glm::vec3(world * glm::vec4(mx.x, mx.y, mn.z, 1.0F)),
            glm::vec3(world * glm::vec4(mn.x, mx.y, mn.z, 1.0F)),
            glm::vec3(world * glm::vec4(mn.x, mn.y, mx.z, 1.0F)),
            glm::vec3(world * glm::vec4(mx.x, mn.y, mx.z, 1.0F)),
            glm::vec3(world * glm::vec4(mx.x, mx.y, mx.z, 1.0F)),
            glm::vec3(world * glm::vec4(mn.x, mx.y, mx.z, 1.0F)),
        };
        constexpr std::array<std::pair<int, int>, 12> edges{{
            {0, 1}, {1, 2}, {2, 3}, {3, 0},
            {4, 5}, {5, 6}, {6, 7}, {7, 4},
            {0, 4}, {1, 5}, {2, 6}, {3, 7},
        }};
        const glm::vec4 boxColor{0.30F, 0.85F, 1.00F, 1.0F};
        std::vector<Physics::DebugLine> lines;
        lines.reserve(12);
        for (const auto& [a, b] : edges)
            lines.push_back({corners[a], corners[b], boxColor, Scene::PhysicsBackend::Jolt});
        onBoundsPreview_(std::move(lines),*entityId);
    }

    EditorServices& services_;
    const Project::ProjectContext& project_;
    const Assets::AssetRegistry& assets_;
    std::shared_ptr<EditorRenderContext> renderContext_;
    Core::Uuid resourceId_;
    std::optional<Scene::Entity> preferredEntity_;
    std::function<bool()> isSessionValid_;
    BoundsPreviewCallback onBoundsPreview_;

    std::shared_ptr<const Assets::ModelAsset> loadedModel_;
    std::map<Core::Uuid, Animation::SkeletonPose> entityPoses_;
    std::map<std::pair<Core::Uuid, Core::Uuid>, Animation::SkeletonPose> characterPoses_;
    Core::Uuid capturedSession_;
    Core::Uuid capturedDocId_;
    std::size_t capturedDocGen_ = 0;
    Core::Uuid capturedModelId_;
    std::string capturedModelHash_;
    std::uint64_t loadGeneration_ = 0;
    std::uint64_t activeRequestId_ = 0;
    bool loading_ = false;
    bool closed_ = false;
    bool updatingControls_ = false;

    QLabel* statusLabel_ = nullptr;
    QComboBox* skeletonCombo_ = nullptr;
    QCheckBox* normalDebugCheck_ = nullptr;
    QPushButton* reloadBtn_ = nullptr;
    QPlainTextEdit* summaryEdit_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QWidget* posePanel_ = nullptr;
    QComboBox* entityCombo_ = nullptr;
    QComboBox* spaceCombo_ = nullptr;
    Animation::JointTransformSpace currentSpace_ = Animation::JointTransformSpace::Local;
    QLabel* selectedNodeLabel_ = nullptr;
    std::array<QDoubleSpinBox*, 3> posSpins_{};
    std::array<QDoubleSpinBox*, 3> rotSpins_{};
    std::array<QDoubleSpinBox*, 3> scaleSpins_{};
    QCheckBox* boundsPreviewCheck_ = nullptr;
    QCheckBox* showSkeletonCheck_ = nullptr;
    QPlainTextEdit* influenceEdit_ = nullptr;
    QPushButton* resetPoseBtn_ = nullptr;
    QPushButton* closeBtn_ = nullptr;
};
} // namespace Arc::Editor
