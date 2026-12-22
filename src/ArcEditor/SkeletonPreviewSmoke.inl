#include "SkeletonPreviewDialog.h"
#include "EditorRenderContext.h"
#include "InspectorPanel.h"
#include "InspectorInteractionSmoke.inl"

#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/SkeletonBindingCommand.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTreeWidget>

#include <spdlog/spdlog.h>

void MainWindow::openSkeletonPreview(
    const Arc::Core::Uuid resourceId,
    const std::optional<Arc::Core::Uuid> preferredEntityId)
{
    if (projectClosing_ || !resourceId.isValid() || !assetRegistry_ || !editorServices_)
        return;
    const std::optional<Arc::Scene::Entity> preferredEntity =
        (preferredEntityId.has_value() && preferredEntityId->isValid())
        ? std::optional<Arc::Scene::Entity>(Arc::Scene::Entity{*preferredEntityId})
        : std::nullopt;

    if (skeletonPreviewDialog_ != nullptr)
    {
        if (auto* existing = dynamic_cast<Arc::Editor::SkeletonPreviewDialog*>(skeletonPreviewDialog_.data()))
        {
            existing->setTargetResource(resourceId, preferredEntity);
            existing->show();
            existing->raise();
            existing->activateWindow();
            return;
        }
    }

    auto* dialog = new Arc::Editor::SkeletonPreviewDialog(
        *editorServices_,
        projectContext_,
        *assetRegistry_,
        renderContext_,
        resourceId,
        preferredEntity,
        [this, session = projectContext_.sessionId()]() {
            return !projectClosing_ && editorServices_ && editorServices_->isEditing()
                && projectContext_.sessionId() == session;
        },
        [this](std::vector<Arc::Physics::DebugLine> lines,Arc::Core::Uuid id) {
            if (renderContext_) {
                renderContext_->previewOwner=id;
                renderContext_->previewCategory=Arc::Scene::ViewportHelper::MeshBounds;
                renderContext_->levelPreview = std::move(lines);
            }
        },
        this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    skeletonPreviewDialog_ = dialog;
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

std::shared_ptr<const Arc::Assets::ModelAsset> MainWindow::cachedModelSnapshotForResource(
    const Arc::Core::Uuid resourceId)
{
    if (projectClosing_ || !resourceId.isValid() || !assetRegistry_)
        return {};
    const Arc::Assets::AssetRecord* owner = Arc::Assets::modelResourceOwner(*assetRegistry_, resourceId);
    if (owner == nullptr)
        return {};
    if (const auto it = modelSnapshotCache_.find(owner->id);
        it != modelSnapshotCache_.end() && it->second.contentHash == owner->contentHash && it->second.model)
    {
        return it->second.model;
    }
    if (pendingModelSnapshots_.contains(owner->id))
        return {};
    pendingModelSnapshots_.insert(owner->id);

    Arc::Editor::SkeletonPreviewExecutor::Request req;
    req.project = projectContext_;
    req.assetsSnapshot = *assetRegistry_;
    req.resourceId = owner->id;
    QPointer<MainWindow> guard(this);
    const Arc::Core::Uuid modelId = owner->id;
    const std::string capturedHash = owner->contentHash;
    const Arc::Core::Uuid capturedSession = projectContext_.sessionId();
    const Arc::Core::Uuid capturedDocId = editorServices_ ? editorServices_->documentId() : Arc::Core::Uuid{};
    const std::size_t capturedDocGen = editorServices_ ? editorServices_->documentGeneration() : 0;
    req.onMainThread = [this, guard, modelId, capturedHash, capturedSession, capturedDocId, capturedDocGen](
                           std::shared_ptr<const Arc::Assets::ModelAsset> model,
                           std::string) {
        if (!guard || projectClosing_)
            return;
        pendingModelSnapshots_.erase(modelId);
        if (!assetRegistry_ || !editorServices_
            || projectContext_.sessionId() != capturedSession
            || editorServices_->documentId() != capturedDocId
            || editorServices_->documentGeneration() != capturedDocGen)
        {
            return;
        }
        const Arc::Assets::AssetRecord* current = assetRegistry_->find(modelId);
        if (current == nullptr || current->contentHash != capturedHash || !model)
            return;
        modelSnapshotCache_[modelId] = {capturedHash, std::move(model)};
        if (inspectorPanel_ != nullptr)
            inspectorPanel_->refreshAssets();
    };
    static_cast<void>(Arc::Editor::SkeletonPreviewExecutor::instance().submit(std::move(req)));
    return {};
}

void MainWindow::clearInlineCharacterPoses()
{
    inlineCharacterPoses_.clear();
    if (editorServices_)
    {
        inlinePosesDocId_ = editorServices_->documentId();
        inlinePosesDocGen_ = editorServices_->documentGeneration();
    }
    if (renderContext_)
        renderContext_->clearAllCharacterPosePreviews();
}

void MainWindow::clearModelSnapshotCache()
{
    modelSnapshotCache_.clear();
    pendingModelSnapshots_.clear();
    clearInlineCharacterPoses();
}

void MainWindow::setupSkeletonInspectorBridge()
{
    if (!inspectorPanel_ || !editorServices_)
        return;

    const auto makeKey = [](const Arc::Core::Uuid owner, const Arc::Core::Uuid skel) {
        return owner.toString() + ":" + skel.toString();
    };
    const auto ensureFresh = [this]() {
        if (!editorServices_)
            return;
        if (editorServices_->documentId() != inlinePosesDocId_
            || editorServices_->documentGeneration() != inlinePosesDocGen_)
        {
            inlineCharacterPoses_.clear();
            inlinePosesDocId_ = editorServices_->documentId();
            inlinePosesDocGen_ = editorServices_->documentGeneration();
        }
    };

    Arc::Editor::SkeletonInspectorBridge bridge;
    const Arc::Core::Uuid capturedSession = projectContext_.sessionId();
    bridge.isSessionValid = [this, capturedSession]() {
        return !projectClosing_ && projectContext_.sessionId() == capturedSession;
    };
    bridge.cachedModelSnapshot = [this](const Arc::Core::Uuid resourceId) -> std::shared_ptr<const Arc::Assets::ModelAsset> {
        if (projectClosing_ || !resourceId.isValid() || !assetRegistry_)
            return {};
        const Arc::Assets::AssetRecord* owner = Arc::Assets::modelResourceOwner(*assetRegistry_, resourceId);
        if (owner == nullptr)
            return {};
        if (const auto it = modelSnapshotCache_.find(owner->id);
            it != modelSnapshotCache_.end() && it->second.contentHash == owner->contentHash && it->second.model)
        {
            return it->second.model;
        }
        return {};
    };
    bridge.requestModelSnapshot = [this, capturedSession](
        const Arc::Core::Uuid resourceId,
        const Arc::Core::Uuid capturedDocId,
        const std::size_t capturedDocGen,
        std::function<void(Arc::Editor::SkeletonInspectorModelResult)> callback) {
        if (projectClosing_ || !resourceId.isValid() || !assetRegistry_ || !editorServices_)
            return;
        const Arc::Assets::AssetRecord* owner = Arc::Assets::modelResourceOwner(*assetRegistry_, resourceId);
        if (owner == nullptr)
        {
            if (callback)
                callback(Arc::Editor::SkeletonInspectorModelResult{false, {}, {}, {}, "Model asset record not found"});
            return;
        }
        Arc::Editor::SkeletonPreviewExecutor::Request req;
        req.project = projectContext_;
        req.assetsSnapshot = *assetRegistry_;
        req.resourceId = owner->id;
        QPointer<MainWindow> guard(this);
        const Arc::Core::Uuid modelId = owner->id;
        const std::string capturedHash = owner->contentHash;
        req.onMainThread = [this, guard, modelId, capturedHash, capturedSession, capturedDocId, capturedDocGen, cb = std::move(callback)](
                               std::shared_ptr<const Arc::Assets::ModelAsset> model,
                               std::string err) {
            if (!guard || projectClosing_)
                return;
            if (!assetRegistry_ || !editorServices_
                || projectContext_.sessionId() != capturedSession
                || editorServices_->documentId() != capturedDocId
                || editorServices_->documentGeneration() != capturedDocGen)
            {
                return;
            }
            const Arc::Assets::AssetRecord* current = assetRegistry_->find(modelId);
            if (current == nullptr || current->contentHash != capturedHash)
                return;
            if (model)
                modelSnapshotCache_[modelId] = {capturedHash, model};
            if (cb)
            {
                cb(Arc::Editor::SkeletonInspectorModelResult{
                    static_cast<bool>(model),
                    modelId,
                    capturedHash,
                    std::move(model),
                    std::move(err)});
            }
        };
        static_cast<void>(Arc::Editor::SkeletonPreviewExecutor::instance().submit(std::move(req)));
    };
    bridge.loadPoseState = [this, makeKey, ensureFresh](
        const Arc::Core::Uuid owner,
        const Arc::Core::Uuid skeleton) -> std::optional<Arc::Editor::SkeletonInspectorPoseState> {
        ensureFresh();
        if (const auto it = inlineCharacterPoses_.find(makeKey(owner, skeleton)); it != inlineCharacterPoses_.end())
        {
            return Arc::Editor::SkeletonInspectorPoseState{
                it->second.pose,
                it->second.skeletonRevision,
                it->second.showInViewport,
                it->second.selectedNode};
        }
        return std::nullopt;
    };
    bridge.applyPoseState = [this, makeKey, ensureFresh](
        const Arc::Core::Uuid owner,
        const Arc::Core::Uuid skeleton,
        const std::shared_ptr<const Arc::Assets::ModelAsset>& model,
        std::shared_ptr<Arc::Animation::SkeletonPose> pose,
        const bool showInViewport,
        const std::optional<std::uint32_t> selectedNode,
        std::string& outError) -> bool {
        ensureFresh();
        if (projectClosing_ || !editorServices_ || !renderContext_ || !editorServices_->isEditing() || !model || !pose)
        {
            outError = "Preview unavailable";
            return false;
        }
        const auto& scene = editorServices_->editScene();
        const Arc::Scene::Entity ownerEnt{owner};
        if (!scene.isAlive(ownerEnt) || !scene.hasComponent<Arc::Scene::SkeletonComponent>(ownerEnt))
        {
            outError = "Character entity is no longer alive";
            return false;
        }
        const auto skelIt = std::ranges::find(model->skeletons, skeleton, &Arc::Animation::Skeleton::id);
        if (skelIt == model->skeletons.end())
        {
            outError = "Skeleton not found in model";
            return false;
        }
        const std::uint64_t expectedRev = Arc::Animation::skeletonRevision(*skelIt);
        if (pose->skeleton != skeleton || pose->revision != expectedRev || pose->local.size() != skelIt->nodes.size())
        {
            outError = "Skeleton revision mismatch; stale pose rejected";
            inlineCharacterPoses_.erase(makeKey(owner, skeleton));
            renderContext_->clearCharacterPosePreview(owner, skeleton);
            return false;
        }
        auto prepared = Arc::Animation::prepareCharacterPosePreview(scene, ownerEnt, *model, pose, outError);
        if (!prepared.has_value())
            return false;

        const std::string key = makeKey(owner, skeleton);
        auto history = std::make_shared<Arc::Animation::JointPoseHistory>(*pose);
        inlineCharacterPoses_[key] = InlineCharacterPoseEntry{
            history, pose, model, expectedRev, showInViewport, selectedNode};

        QPointer<MainWindow> guard(this);
        renderContext_->setCharacterPosePreview(
            owner,
            skeleton,
            std::move(prepared->skinPoses),
            std::move(prepared->joints),
            showInViewport,
            [this, guard, owner, skeleton, key]() {
                if (!guard || projectClosing_ || !editorServices_ || !renderContext_ || !editorServices_->isEditing())
                    return;
                const auto it = inlineCharacterPoses_.find(key);
                if (it == inlineCharacterPoses_.end() || !it->second.model || !it->second.pose)
                    return;
                const auto& sc = editorServices_->editScene();
                const Arc::Scene::Entity oe{owner};
                if (!sc.isAlive(oe) || !sc.hasComponent<Arc::Scene::SkeletonComponent>(oe))
                    return;
                std::string refreshErr;
                if (auto prep = Arc::Animation::prepareCharacterPosePreview(sc, oe, *it->second.model, it->second.pose, refreshErr))
                {
                    renderContext_->setCharacterPosePreview(
                        owner, skeleton, std::move(prep->skinPoses), std::move(prep->joints),
                        it->second.showInViewport);
                }
            });
        if (showInViewport && selectedNode.has_value())
            renderContext_->setSelectedPreviewJoint(owner, skeleton, selectedNode);
        else if (!showInViewport)
        {
            if (const auto sel = renderContext_->selectedPreviewJoint();
                sel.has_value() && sel->owner == owner && sel->skeleton == skeleton)
            {
                renderContext_->setSelectedPreviewJoint({}, {}, std::nullopt);
            }
        }
        return true;
    };
    const auto submitEntry = [this, makeKey](const Arc::Core::Uuid owner, const Arc::Core::Uuid skeleton, InlineCharacterPoseEntry& entry, std::string& outError) -> bool {
        if (projectClosing_ || !editorServices_ || !renderContext_ || !editorServices_->isEditing() || !entry.model || !entry.pose)
            return false;
        const auto& scene = editorServices_->editScene();
        const Arc::Scene::Entity ownerEnt{owner};
        if (!scene.isAlive(ownerEnt) || !scene.hasComponent<Arc::Scene::SkeletonComponent>(ownerEnt))
            return false;
        auto prepared = Arc::Animation::prepareCharacterPosePreview(scene, ownerEnt, *entry.model, entry.pose, outError);
        if (!prepared.has_value())
            return false;
        const std::string key = makeKey(owner, skeleton);
        QPointer<MainWindow> guard(this);
        renderContext_->setCharacterPosePreview(
            owner,
            skeleton,
            std::move(prepared->skinPoses),
            std::move(prepared->joints),
            entry.showInViewport,
            [this, guard, owner, skeleton, key]() {
                if (!guard || projectClosing_ || !editorServices_ || !renderContext_ || !editorServices_->isEditing())
                    return;
                const auto it = inlineCharacterPoses_.find(key);
                if (it == inlineCharacterPoses_.end() || !it->second.model || !it->second.pose)
                    return;
                const auto& sc = editorServices_->editScene();
                const Arc::Scene::Entity oe{owner};
                if (!sc.isAlive(oe) || !sc.hasComponent<Arc::Scene::SkeletonComponent>(oe))
                    return;
                std::string refreshErr;
                if (auto prep = Arc::Animation::prepareCharacterPosePreview(sc, oe, *it->second.model, it->second.pose, refreshErr))
                {
                    renderContext_->setCharacterPosePreview(
                        owner, skeleton, std::move(prep->skinPoses), std::move(prep->joints),
                        it->second.showInViewport);
                }
            });
        return true;
    };
    bridge.editJointPose = [this, makeKey, ensureFresh, submitEntry](
        const Arc::Core::Uuid owner,
        const Arc::Core::Uuid skeleton,
        const std::shared_ptr<const Arc::Assets::ModelAsset>& model,
        const std::uint32_t node,
        const Arc::Animation::JointTransformSpace space,
        const Arc::Scene::TransformFieldsEdit& fields,
        const bool showInViewport,
        const std::optional<std::uint32_t> selectedNode,
        std::string& outError) -> Arc::Scene::TransformSpaceError {
        ensureFresh();
        using Err = Arc::Scene::TransformSpaceError;
        if (projectClosing_ || !editorServices_ || !renderContext_ || !editorServices_->isEditing() || !model)
            return Err::InvalidTarget;
        const auto& scene = editorServices_->editScene();
        const Arc::Scene::Entity ownerEnt{owner};
        if (!scene.isAlive(ownerEnt) || !scene.hasComponent<Arc::Scene::SkeletonComponent>(ownerEnt))
            return Err::InvalidTarget;
        const auto skelIt = std::ranges::find(model->skeletons, skeleton, &Arc::Animation::Skeleton::id);
        if (skelIt == model->skeletons.end())
            return Err::InvalidTarget;
        const std::uint64_t expectedRev = Arc::Animation::skeletonRevision(*skelIt);
        const std::string key = makeKey(owner, skeleton);
        auto it = inlineCharacterPoses_.find(key);
        if (it == inlineCharacterPoses_.end() || !it->second.history || it->second.skeletonRevision != expectedRev)
        {
            auto refPose = std::make_shared<Arc::Animation::SkeletonPose>(Arc::Animation::referencePose(*skelIt));
            auto hist = std::make_shared<Arc::Animation::JointPoseHistory>(*refPose);
            it = inlineCharacterPoses_.insert_or_assign(key, InlineCharacterPoseEntry{
                std::move(hist), std::move(refPose), model, expectedRev, showInViewport, selectedNode}).first;
        }
        else
        {
            it->second.model = model;
            it->second.showInViewport = showInViewport;
            it->second.selectedNode = selectedNode;
        }
        const std::optional<glm::mat4> instanceWorld = scene.worldTransform(ownerEnt);
        Err spaceErr = Err::None;
        if (!it->second.history->edit(*skelIt, node, space, instanceWorld, fields, spaceErr))
        {
            if (spaceErr == Err::StalePose)
            {
                inlineCharacterPoses_.erase(key);
                renderContext_->clearCharacterPosePreview(owner, skeleton);
            }
            return spaceErr;
        }
        it->second.pose = std::make_shared<Arc::Animation::SkeletonPose>(it->second.history->pose());
        if (!submitEntry(owner, skeleton, it->second, outError))
            return Err::InvalidInput;
        return Err::None;
    };
    bridge.undoJointPose = [this, makeKey, ensureFresh, submitEntry](const Arc::Core::Uuid owner, const Arc::Core::Uuid skeleton) -> bool {
        ensureFresh();
        const auto it = inlineCharacterPoses_.find(makeKey(owner, skeleton));
        if (it == inlineCharacterPoses_.end() || !it->second.history || !it->second.model)
            return false;
        const auto skelIt = std::ranges::find(it->second.model->skeletons, skeleton, &Arc::Animation::Skeleton::id);
        if (skelIt == it->second.model->skeletons.end())
            return false;
        if (!it->second.history->undo(*skelIt))
            return false;
        it->second.pose = std::make_shared<Arc::Animation::SkeletonPose>(it->second.history->pose());
        std::string err;
        return submitEntry(owner, skeleton, it->second, err);
    };
    bridge.redoJointPose = [this, makeKey, ensureFresh, submitEntry](const Arc::Core::Uuid owner, const Arc::Core::Uuid skeleton) -> bool {
        ensureFresh();
        const auto it = inlineCharacterPoses_.find(makeKey(owner, skeleton));
        if (it == inlineCharacterPoses_.end() || !it->second.history || !it->second.model)
            return false;
        const auto skelIt = std::ranges::find(it->second.model->skeletons, skeleton, &Arc::Animation::Skeleton::id);
        if (skelIt == it->second.model->skeletons.end())
            return false;
        if (!it->second.history->redo(*skelIt))
            return false;
        it->second.pose = std::make_shared<Arc::Animation::SkeletonPose>(it->second.history->pose());
        std::string err;
        return submitEntry(owner, skeleton, it->second, err);
    };
    bridge.canUndoJointPose = [this, makeKey, ensureFresh](const Arc::Core::Uuid owner, const Arc::Core::Uuid skeleton) -> bool {
        ensureFresh();
        const auto it = inlineCharacterPoses_.find(makeKey(owner, skeleton));
        return it != inlineCharacterPoses_.end() && it->second.history && it->second.history->canUndo();
    };
    bridge.canRedoJointPose = [this, makeKey, ensureFresh](const Arc::Core::Uuid owner, const Arc::Core::Uuid skeleton) -> bool {
        ensureFresh();
        const auto it = inlineCharacterPoses_.find(makeKey(owner, skeleton));
        return it != inlineCharacterPoses_.end() && it->second.history && it->second.history->canRedo();
    };
    bridge.clearPoseState = [this, makeKey](const Arc::Core::Uuid owner, const Arc::Core::Uuid skeleton) {
        inlineCharacterPoses_.erase(makeKey(owner, skeleton));
        if (renderContext_)
            renderContext_->clearCharacterPosePreview(owner, skeleton);
    };
    bridge.setSelectedViewportJoint = [this, makeKey](
        const Arc::Core::Uuid owner,
        const Arc::Core::Uuid skeleton,
        const std::optional<std::uint32_t> node) {
        if (const auto it = inlineCharacterPoses_.find(makeKey(owner, skeleton)); it != inlineCharacterPoses_.end())
            it->second.selectedNode = node;
        if (renderContext_)
            renderContext_->setSelectedPreviewJoint(owner, skeleton, node);
    };
    bridge.skinningNormalDebug = [this]() {
        return renderContext_ && renderContext_->skinningNormalDebug();
    };
    bridge.setSkinningNormalDebug = [this](const bool enabled) {
        if (renderContext_)
            renderContext_->setSkinningNormalDebug(enabled);
    };
    bridge.selectEntity = [this](const Arc::Scene::Entity target) {
        if (editorServices_ && editorServices_->editScene().isAlive(target))
            static_cast<void>(editorServices_->selectEntity(target));
    };

    inspectorPanel_->setSkeletonInspectorBridge(std::move(bridge));
}

void MainWindow::toggleCharacterSkeletonInViewport(const Arc::Scene::Entity owner, const bool visible)
{
    if (projectClosing_ || !editorServices_ || !renderContext_ || !editorServices_->isEditing())
        return;
    auto& scene = editorServices_->editScene();
    if (!scene.isAlive(owner) || !scene.hasComponent<Arc::Scene::SkeletonComponent>(owner))
        return;
    const auto& skelComp = scene.getComponent<Arc::Scene::SkeletonComponent>(owner);
    if (skelComp.skeletonAssets.empty())
        return;

    if (auto* dlg = dynamic_cast<Arc::Editor::SkeletonPreviewDialog*>(skeletonPreviewDialog_.data()))
    {
        if (dlg->hasLoadedModel())
        {
            dlg->setCharacterSkeletonVisible(owner.id, visible);
            return;
        }
    }

    if (!visible)
    {
        renderContext_->clearCharacterPosePreview(owner.id);
        return;
    }

    auto applyVisibleWithModel = [this, owner](const std::shared_ptr<const Arc::Assets::ModelAsset>& model) {
        if (projectClosing_ || !editorServices_ || !renderContext_ || !editorServices_->isEditing() || !model)
            return;
        const auto& sc = editorServices_->editScene();
        if (!sc.isAlive(owner) || !sc.hasComponent<Arc::Scene::SkeletonComponent>(owner))
            return;
        const auto& comp = sc.getComponent<Arc::Scene::SkeletonComponent>(owner);
        for (const auto skelId : comp.skeletonAssets)
        {
            const auto skelIt = std::ranges::find(model->skeletons, skelId, &Arc::Animation::Skeleton::id);
            if (skelIt == model->skeletons.end())
                continue;
            const auto pose = std::make_shared<const Arc::Animation::SkeletonPose>(Arc::Animation::referencePose(*skelIt));
            std::string err;
            if (auto prepared = Arc::Animation::prepareCharacterPosePreview(sc, owner, *model, pose, err))
            {
                QPointer<MainWindow> guard(this);
                renderContext_->setCharacterPosePreview(
                    owner.id,
                    skelId,
                    std::move(prepared->skinPoses),
                    std::move(prepared->joints),
                    true,
                    [this, guard, owner, skelId, model]() {
                        if (!guard || projectClosing_ || !editorServices_ || !renderContext_ || !editorServices_->isEditing())
                            return;
                        const auto& s = editorServices_->editScene();
                        if (!s.isAlive(owner) || !s.hasComponent<Arc::Scene::SkeletonComponent>(owner))
                            return;
                        const auto skIt = std::ranges::find(model->skeletons, skelId, &Arc::Animation::Skeleton::id);
                        if (skIt == model->skeletons.end())
                            return;
                        auto refPose = std::make_shared<const Arc::Animation::SkeletonPose>(Arc::Animation::referencePose(*skIt));
                        std::string e;
                        if (auto prep = Arc::Animation::prepareCharacterPosePreview(s, owner, *model, refPose, e))
                        {
                            renderContext_->setCharacterPosePreview(
                                owner.id, skelId, std::move(prep->skinPoses), std::move(prep->joints),
                                renderContext_->isCharacterSkeletonVisible(owner.id, skelId));
                        }
                    });
            }
        }
    };

    if (const auto cached = cachedModelSnapshotForResource(skelComp.modelAsset))
    {
        applyVisibleWithModel(cached);
        return;
    }

    // Load asynchronously on miss and enable once ready
    if (assetRegistry_)
    {
        std::string err;
        if (const auto model = Arc::Editor::inspectSkeletalModel(projectContext_, *assetRegistry_, skelComp.modelAsset, err))
        {
            if (const auto* rec = assetRegistry_->find(skelComp.modelAsset))
                modelSnapshotCache_[rec->id] = {rec->contentHash, model};
            applyVisibleWithModel(model);
        }
    }
}

void MainWindow::onViewportPreviewJointSelected(
    const Arc::Core::Uuid owner,
    const Arc::Core::Uuid skeleton,
    const std::uint32_t node)
{
    const std::string key = owner.toString() + ":" + skeleton.toString();
    if (const auto it = inlineCharacterPoses_.find(key); it != inlineCharacterPoses_.end())
        it->second.selectedNode = node;
    if (inspectorPanel_ != nullptr)
        inspectorPanel_->syncInlineSkeletonJointSelection(owner, skeleton, node);
    if (auto* dlg = dynamic_cast<Arc::Editor::SkeletonPreviewDialog*>(skeletonPreviewDialog_.data()))
        dlg->selectJointFromViewport(owner, skeleton, node);
}

void MainWindow::onViewportPreviewJointDrag(
    const Arc::Core::Uuid owner,
    const Arc::Core::Uuid skeleton,
    const std::uint32_t node,
    const int tool,
    const int axis,
    const float amount,
    const bool beginDrag)
{
    const std::string key = owner.toString() + ":" + skeleton.toString();
    const auto it = inlineCharacterPoses_.find(key);
    auto* dlg = dynamic_cast<Arc::Editor::SkeletonPreviewDialog*>(skeletonPreviewDialog_.data());
    const bool hasInline = (it != inlineCharacterPoses_.end() && it->second.pose && it->second.model);
    const bool hasDialog = (dlg != nullptr && dlg->hasLoadedModel());
    if (!hasInline && !hasDialog)
        return;

    if (beginDrag)
    {
        viewportJointDragBaseValid_ = false;
        viewportJointDragMoved_ = false;
        viewportJointDragTool_ = tool;
        if (hasInline && node < it->second.pose->local.size())
        {
            viewportJointDragBefore_ = it->second.pose->local[node];
            viewportJointDragLast_ = viewportJointDragBefore_;
            viewportJointDragBaseValid_ = true;
        }
        else if (hasDialog)
        {
            if (const auto curPose = dlg->previewPoseForEntity(owner);
                curPose.has_value() && node < curPose->local.size())
            {
                viewportJointDragBefore_ = curPose->local[node];
                viewportJointDragLast_ = viewportJointDragBefore_;
                viewportJointDragBaseValid_ = true;
            }
        }
        return;
    }
    if (!viewportJointDragBaseValid_)
        return;

    Arc::Animation::JointTransform next = viewportJointDragBefore_;
    if (tool == 0)
    {
        next.translation[axis] = viewportJointDragBefore_.translation[axis] + amount;
    }
    else if (tool == 1)
    {
        glm::vec3 localAxis(0.0F);
        localAxis[axis] = 1.0F;
        next.rotation = glm::normalize(viewportJointDragBefore_.rotation * glm::angleAxis(amount, localAxis));
    }
    else if (tool == 2)
    {
        next.scale[axis] = std::max(0.00001F, viewportJointDragBefore_.scale[axis] * std::exp(std::clamp(amount, -8.0F, 8.0F)));
    }
    viewportJointDragLast_ = next;
    viewportJointDragTool_ = tool;
    viewportJointDragMoved_ = true;

    if (hasInline && editorServices_ && renderContext_ && editorServices_->isEditing())
    {
        auto nextPose = std::make_shared<Arc::Animation::SkeletonPose>(*it->second.pose);
        if (node < nextPose->local.size())
        {
            nextPose->local[node] = next;
            std::string err;
            const auto& sc = editorServices_->editScene();
            if (auto prepared = Arc::Animation::prepareCharacterPosePreview(sc, Arc::Scene::Entity{owner}, *it->second.model, nextPose, err))
            {
                it->second.pose = nextPose;
                renderContext_->setCharacterPosePreview(
                    owner, skeleton, std::move(prepared->skinPoses), std::move(prepared->joints),
                    it->second.showInViewport);
                if (inspectorPanel_ != nullptr)
                    inspectorPanel_->syncInlineSkeletonPose(owner, skeleton, *nextPose);
            }
        }
    }
    if (hasDialog)
        static_cast<void>(dlg->applyJointTransformForPreview(owner, skeleton, node, next));
}

void MainWindow::onViewportPreviewJointDragEnd(
    const Arc::Core::Uuid owner,
    const Arc::Core::Uuid skeleton,
    const std::uint32_t node,
    const bool commit)
{
    if (!viewportJointDragBaseValid_)
        return;
    const bool moved = viewportJointDragMoved_;
    const auto before = viewportJointDragBefore_;
    const auto last = viewportJointDragLast_;
    const int tool = viewportJointDragTool_;
    viewportJointDragBaseValid_ = false;
    viewportJointDragMoved_ = false;

    const std::string key = owner.toString() + ":" + skeleton.toString();
    const auto it = inlineCharacterPoses_.find(key);
    if (it == inlineCharacterPoses_.end() || !it->second.model || !it->second.history
        || !editorServices_ || !renderContext_ || !editorServices_->isEditing())
    {
        return;
    }
    const auto skelIt = std::ranges::find(it->second.model->skeletons, skeleton, &Arc::Animation::Skeleton::id);
    if (skelIt == it->second.model->skeletons.end())
        return;

    if (commit && moved)
    {
        Arc::Scene::TransformFieldsEdit fields;
        if (tool == 0) fields.position = last.translation;
        else if (tool == 1) fields.rotation = last.rotation;
        else if (tool == 2) fields.scale = last.scale;
        Arc::Scene::TransformSpaceError err = Arc::Scene::TransformSpaceError::None;
        const auto& sc = editorServices_->editScene();
        const Arc::Scene::Entity ownerEnt{owner};
        const std::optional<glm::mat4> instanceWorld = sc.isAlive(ownerEnt)
            ? std::optional<glm::mat4>(sc.worldTransform(ownerEnt))
            : std::nullopt;
        static_cast<void>(it->second.history->edit(*skelIt, node, Arc::Animation::JointTransformSpace::Local, instanceWorld, fields, err));
        it->second.pose = std::make_shared<Arc::Animation::SkeletonPose>(it->second.history->pose());
    }
    else if (!commit && moved)
    {
        auto restored = std::make_shared<Arc::Animation::SkeletonPose>(it->second.history->pose());
        if (node < restored->local.size())
            restored->local[node] = before;
        it->second.pose = restored;
    }

    std::string prepErr;
    const auto& sc = editorServices_->editScene();
    if (auto prepared = Arc::Animation::prepareCharacterPosePreview(sc, Arc::Scene::Entity{owner}, *it->second.model, it->second.pose, prepErr))
    {
        renderContext_->setCharacterPosePreview(
            owner, skeleton, std::move(prepared->skinPoses), std::move(prepared->joints),
            it->second.showInViewport);
    }
    if (inspectorPanel_ != nullptr)
        inspectorPanel_->syncInlineSkeletonPose(owner, skeleton, *it->second.pose);
}

bool MainWindow::runSkinningUiSmokeTest()
{
    if (!editorServices_ || !assetRegistry_ || !renderContext_)
        return false;

    auto waitUntil = [](auto&& pred, const int timeoutMs = 8000) -> bool {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < timeoutMs)
        {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            if (pred())
                return true;
        }
        return pred();
    };

    // Wait for initial asset scan/import to settle
    static_cast<void>(waitUntil([this]() {
        return !assetRegistry_->findByType(Arc::Assets::AssetType::Skeleton).empty();
    }, 10000));

    const auto skeletons = assetRegistry_->findByType(Arc::Assets::AssetType::Skeleton);
    if (skeletons.empty() || skeletons.front() == nullptr)
    {
        spdlog::error("Skinning A2 UI smoke: no Skeleton asset found in project");
        return false;
    }

    // Ensure SkinningSample's Main.arcscene is loaded when running with restoreSession=false (--viewport-smoke-test)
    const auto skinnedAssets = assetRegistry_->findByType(Arc::Assets::AssetType::SkinnedMesh);
    auto collectSkinnedEntities = [&]() {
        std::vector<Arc::Scene::Entity> result;
        for (const auto e : editorServices_->editScene().borrowEntities())
        {
            if (!editorServices_->editScene().hasComponent<Arc::Scene::MeshRendererComponent>(e))
                continue;
            const auto meshId = editorServices_->editScene().getComponent<Arc::Scene::MeshRendererComponent>(e).meshAsset;
            for (const auto* sm : skinnedAssets)
            {
                if (sm != nullptr && sm->id == meshId)
                {
                    result.push_back(e);
                    break;
                }
            }
        }
        return result;
    };
    std::vector<Arc::Scene::Entity> skinnedEntities = collectSkinnedEntities();
    if (skinnedEntities.empty())
    {
        const auto mainScene = projectContext_.assetsPath() / "Scenes" / "Main.arcscene";
        if (std::filesystem::is_regular_file(mainScene))
        {
            static_cast<void>(openSceneAt(mainScene));
            QApplication::processEvents(QEventLoop::AllEvents, 30);
            skinnedEntities = collectSkinnedEntities();
        }
    }

    const std::size_t editEpochBefore = editorServices_->editEpoch();
    openSkeletonPreview(skeletons.front()->id, skinnedEntities.empty() ? std::nullopt : std::optional(skinnedEntities.front().id));

    auto* dlg = dynamic_cast<Arc::Editor::SkeletonPreviewDialog*>(skeletonPreviewDialog_.data());
    if (dlg == nullptr)
    {
        spdlog::error("Skinning A2 UI smoke: dialog failed to open");
        return false;
    }

    const bool loaded = waitUntil([dlg]() { return !dlg->isBusy() && dlg->hasLoadedModel(); });
    auto* summaryEdit = dlg->findChild<QPlainTextEdit*>("SkeletonResourceSummary");
    auto* tree = dlg->findChild<QTreeWidget*>("SkeletonTree");
    auto* posePanel = dlg->findChild<QWidget*>("SkeletonPosePreview");
    auto* normalCheck = dlg->findChild<QCheckBox*>("SkeletonNormalDebug");
    auto* statusLabel = dlg->findChild<QLabel*>("SkeletonPreviewStatus");

    const bool anchorsOk = (summaryEdit != nullptr && tree != nullptr
        && posePanel != nullptr && normalCheck != nullptr && statusLabel != nullptr);

    // Verify summary content and absence of A3 playback controls
    const QString summaryText = summaryEdit ? summaryEdit->toPlainText() : QString{};
    bool noPlayButtons = true;
    for (QPushButton* btn : dlg->findChildren<QPushButton*>())
    {
        const QString t = btn->text().toLower();
        if (t.contains("play") || t.contains("pause") || t.contains("blend"))
            noPlayButtons = false;
    }
    const bool summaryOk = loaded && !summaryText.isEmpty() && noPlayButtons;
    const bool treeOk = (tree != nullptr && tree->topLevelItemCount() >= 1);

    // Test normal debug toggle
    bool normalDebugOk = false;
    if (normalCheck != nullptr)
    {
        normalCheck->setChecked(true);
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        const bool on = renderContext_->skinningNormalDebug();
        normalCheck->setChecked(false);
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        const bool off = !renderContext_->skinningNormalDebug();
        normalDebugOk = on && off;
    }

    // Test dual-character independent read-only poses + stale revision rejection
    bool dualPoseOk = false;
    bool staleRevRejected = false;
    if (skinnedEntities.size() >= 2 && loaded)
    {
        std::string err;
        auto model = Arc::Editor::inspectSkeletalModel(projectContext_, *assetRegistry_, skeletons.front()->id, err);
        if (model && !model->skeletons.empty())
        {
            const auto& skel = model->skeletons.front();
            auto poseA = Arc::Animation::referencePose(skel);
            auto poseB = Arc::Animation::referencePose(skel);
            const std::size_t jointNode = skel.joints.empty() ? 0 : skel.joints.front();
            poseA.local[jointNode].rotation = glm::normalize(glm::angleAxis(0.45F, glm::vec3(0.0F, 0.0F, 1.0F)));
            poseB.local[jointNode].rotation = glm::normalize(glm::angleAxis(-0.35F, glm::vec3(0.0F, 1.0F, 0.0F)));
            const bool appliedA = dlg->applyPoseForEntity(skinnedEntities[0].id, poseA);
            const bool appliedB = dlg->applyPoseForEntity(skinnedEntities[1].id, poseB);
            dualPoseOk = appliedA && appliedB && (renderContext_->skinPoseOverrideCount() == 2);

            // Simulate stale revision after reimport -> must reject and clear override
            auto stalePose = poseA;
            stalePose.revision ^= 0x12345678ULL;
            const bool rejected = !dlg->applyPoseForEntity(skinnedEntities[0].id, stalePose);
            const bool warnShown = statusLabel != nullptr && statusLabel->property("warningBanner").toBool();
            staleRevRejected = rejected && warnShown && (renderContext_->skinPoseOverrideCount() == 1);
        }
        else
        {
            dualPoseOk = false;
            staleRevRejected = false;
        }
    }

    // Tiny-scale (0.0005) + non-identity rotation per-channel editing regression
    bool tinyScaleChannelOk = false;
    if (!skinnedEntities.empty() && loaded && posePanel != nullptr && tree != nullptr)
    {
        std::string err;
        auto model = Arc::Editor::inspectSkeletalModel(projectContext_, *assetRegistry_, skeletons.front()->id, err);
        const auto spins = posePanel->findChildren<QDoubleSpinBox*>();
        if (model && !model->skeletons.empty() && spins.size() == 9 && tree->topLevelItemCount() >= 1)
        {
            const auto& skel = model->skeletons.front();
            const std::size_t nodeIdx = static_cast<std::size_t>(tree->currentItem()->data(0, Qt::UserRole).toULongLong());
            auto tinyPose = Arc::Animation::referencePose(skel);
            const glm::quat initRot = glm::normalize(glm::angleAxis(glm::radians(35.0F), glm::normalize(glm::vec3(0.4F, 0.8F, 0.2F))));
            const glm::vec3 initScale{0.0005F, 0.0005F, 0.0005F};
            const glm::vec3 initPos{0.25F, -0.15F, 0.50F};
            tinyPose.local[nodeIdx].translation = initPos;
            tinyPose.local[nodeIdx].rotation = initRot;
            tinyPose.local[nodeIdx].scale = initScale;

            const bool appliedTiny = dlg->applyPoseForEntity(skinnedEntities[0].id, tinyPose);
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            // spins[0..2]=pos, spins[3..5]=rot, spins[6..8]=scale
            const bool scaleNotClamped = std::abs(spins[6]->value() - 0.0005) < 1e-6
                && std::abs(spins[7]->value() - 0.0005) < 1e-6
                && std::abs(spins[8]->value() - 0.0005) < 1e-6;

            // 1) Edit Translation only -> rotation & tiny scale preserved bit-for-bit
            spins[0]->setValue(1.25);
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            const auto afterPos = dlg->previewPoseForEntity(skinnedEntities[0].id);
            const bool posOnlyOk = afterPos.has_value()
                && std::abs(afterPos->local[nodeIdx].translation.x - 1.25F) < 1e-4F
                && afterPos->local[nodeIdx].rotation == initRot
                && afterPos->local[nodeIdx].scale == initScale;

            // 2) Edit Rotation only -> translation & tiny scale preserved
            spins[4]->setValue(60.0);
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            const auto afterRot = dlg->previewPoseForEntity(skinnedEntities[0].id);
            const bool rotOnlyOk = afterRot.has_value()
                && afterRot->local[nodeIdx].rotation != initRot
                && std::abs(afterRot->local[nodeIdx].translation.x - 1.25F) < 1e-4F
                && afterRot->local[nodeIdx].scale == initScale;

            // 3) Edit Scale only (0.0002) -> translation & rotation preserved, skinningPalette valid
            const glm::quat rotBeforeScale = afterRot ? afterRot->local[nodeIdx].rotation : initRot;
            spins[6]->setValue(0.0002);
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            const auto afterScale = dlg->previewPoseForEntity(skinnedEntities[0].id);
            const bool scaleOnlyOk = afterScale.has_value()
                && std::abs(afterScale->local[nodeIdx].scale.x - 0.0002F) < 1e-6F
                && std::abs(afterScale->local[nodeIdx].scale.y - 0.0005F) < 1e-6F
                && std::abs(afterScale->local[nodeIdx].translation.x - 1.25F) < 1e-4F
                && afterScale->local[nodeIdx].rotation == rotBeforeScale;

            tinyScaleChannelOk = appliedTiny && scaleNotClamped && posOnlyOk && rotOnlyOk && scaleOnlyOk;
        }
    }

    // Read-only guarantee: editEpoch / scene untouched
    const bool readOnlyOk = (editorServices_->editEpoch() == editEpochBefore);

    // Close dialog -> must clear all overrides and normal debug
    normalCheck->setChecked(true);
    QApplication::processEvents(QEventLoop::AllEvents, 20);
    dlg->close();
    QApplication::processEvents(QEventLoop::AllEvents, 30);
    const bool cleanupOk = (renderContext_->skinPoseOverrideCount() == 0)
        && !renderContext_->skinningNormalDebug()
        && renderContext_->levelPreview.empty();

    // Stage 9D: Skinned mesh bounds picking, focus, dynamic pose shift, parent chain transforms,
    // disabled MeshRenderer, and stale snapshot invalidation (all click coords dynamically projected).
    bool boundsPickFocusOk = false;
    bool boundsPoseUpdateOk = false;
    bool boundsParentChainOk = false;
    bool boundsDisabledClearOk = false;
    if (!skinnedEntities.empty() && viewport_ != nullptr)
    {
        auto waitFrames = [&](const std::uint64_t count) {
            const std::uint64_t targetFrame = renderContext_->presentedFrameCount() + count;
            static_cast<void>(waitUntil([&]() { return renderContext_->presentedFrameCount() >= targetFrame; }, 3000));
        };
        auto projectSpatial = [&](const glm::vec3 worldPoint) -> std::optional<QPointF> {
            const QSize px = viewport_->pixelSize();
            const Arc::Scene::ViewportMetrics metrics{
                static_cast<float>(px.width()),
                static_cast<float>(px.height()),
                static_cast<float>(viewport_->scaleFactor())};
            const auto cam = Arc::Scene::cameraMatrices(
                renderContext_->spatialCamera(),
                renderContext_->spatialCameraWorld(),
                metrics,
                false);
            const auto sp = Arc::Scene::worldToScreen(cam, metrics, worldPoint);
            if (!sp || sp->z < 0.0F || sp->z > 1.0F)
                return std::nullopt;
            return QPointF(sp->x, sp->y);
        };
        auto clickAt = [&](const QPointF pt) {
            QMouseEvent press(QEvent::MouseButtonPress, pt, pt, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease, pt, pt, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(viewport_, &press);
            QApplication::sendEvent(viewport_, &release);
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        };

        workspaceTabs_->setCurrentWidget(viewport_);
        viewport_->setSpatialEditing(true);
        viewport_->setSpatialTool(0, -1);
        waitFrames(3);

        const Arc::Scene::Entity targetEnt = skinnedEntities.front();
        const bool hasNoCollider = !editorServices_->editScene().hasComponent<Arc::Scene::Collider3DComponent>(targetEnt);
        static_cast<void>(editorServices_->selectEntity(targetEnt));
        const bool focused = viewport_->focusSelection();
        waitFrames(3);

        const auto restSnap = renderContext_->submittedMeshBounds(viewport_->viewportId(), targetEnt.id);
        if (hasNoCollider && focused && restSnap.has_value())
        {
            const glm::vec3 restCenter = (restSnap->worldBounds.minimum + restSnap->worldBounds.maximum) * 0.5F;
            if (const auto restPt = projectSpatial(restCenter))
            {
                static_cast<void>(editorServices_->selectEntity(std::nullopt));
                clickAt(*restPt);
                boundsPickFocusOk = (editorServices_->selectedEntity() == targetEnt);
            }

            // Dynamic joint + mesh-node pose shift -> picking must follow new submitted bounds
            std::string inspectErr;
            if (auto model = Arc::Editor::inspectSkeletalModel(projectContext_, *assetRegistry_, skeletons.front()->id, inspectErr);
                model && !model->skeletons.empty())
            {
                const auto& skel = model->skeletons.front();
                auto shiftedPose = Arc::Animation::referencePose(skel);
                shiftedPose.local[0].translation += glm::vec3(8.0F, 0.0F, 0.0F);
                renderContext_->setSkinPoseOverride(
                    targetEnt.id,
                    std::make_shared<const Arc::Animation::SkeletonPose>(shiftedPose));
                waitFrames(3);

                const auto posedSnap = renderContext_->submittedMeshBounds(viewport_->viewportId(), targetEnt.id);
                if (posedSnap.has_value())
                {
                    const glm::vec3 posedCenter = (posedSnap->worldBounds.minimum + posedSnap->worldBounds.maximum) * 0.5F;
                    const bool shifted = (glm::length(posedCenter - restCenter) > 4.0F);
                    static_cast<void>(editorServices_->selectEntity(targetEnt));
                    static_cast<void>(viewport_->focusSelection());
                    waitFrames(3);
                    const auto posedPt = projectSpatial(posedCenter);
                    const auto oldRestPt = projectSpatial(restCenter);
                    bool hitNew = false;
                    bool missOld = true;
                    if (posedPt)
                    {
                        static_cast<void>(editorServices_->selectEntity(std::nullopt));
                        clickAt(*posedPt);
                        hitNew = (editorServices_->selectedEntity() == targetEnt);
                    }
                    if (oldRestPt)
                    {
                        static_cast<void>(editorServices_->selectEntity(std::nullopt));
                        clickAt(*oldRestPt);
                        missOld = (editorServices_->selectedEntity() != targetEnt);
                    }
                    boundsPoseUpdateOk = shifted && hitNew && missOld;
                }
                renderContext_->clearAllSkinPoseOverrides();
                waitFrames(2);
            }
        }

        // Parent chain rotation + negative scale + non-uniform scale
        {
            auto& scene = editorServices_->editScene();
            const auto parent = scene.createEntity("SkinnedBoundsParent");
            auto& pt = scene.getComponent<Arc::Scene::TransformComponent>(parent);
            pt.translation = glm::vec3(-15.0F, 2.0F, -10.0F);
            pt.rotation = glm::angleAxis(glm::radians(45.0F), glm::vec3(0.0F, 1.0F, 0.0F));
            pt.scale = glm::vec3(-1.5F, 2.0F, 0.75F);
            const auto child = scene.createEntity("SkinnedBoundsChild");
            scene.addComponent<Arc::Scene::MeshRendererComponent>(child).meshAsset =
                scene.getComponent<Arc::Scene::MeshRendererComponent>(targetEnt).meshAsset;
            static_cast<void>(scene.setParent(child, parent));
            waitFrames(3);
            static_cast<void>(editorServices_->selectEntity(child));
            static_cast<void>(viewport_->focusSelection());
            waitFrames(3);
            if (const auto childSnap = renderContext_->submittedMeshBounds(viewport_->viewportId(), child.id))
            {
                const glm::vec3 c = (childSnap->worldBounds.minimum + childSnap->worldBounds.maximum) * 0.5F;
                if (const auto sp = projectSpatial(c))
                {
                    static_cast<void>(editorServices_->selectEntity(std::nullopt));
                    clickAt(*sp);
                    boundsParentChainOk = (editorServices_->selectedEntity() == child);
                }
                // Disabled MeshRenderer must clear submitted snapshot and stop picking
                scene.getComponent<Arc::Scene::MeshRendererComponent>(child).enabled = false;
                waitFrames(3);
                const bool clearedSnap = !renderContext_->submittedMeshBounds(viewport_->viewportId(), child.id).has_value();
                bool missDisabled = true;
                if (const auto sp = projectSpatial(c))
                {
                    static_cast<void>(editorServices_->selectEntity(std::nullopt));
                    clickAt(*sp);
                    missDisabled = (editorServices_->selectedEntity() != child);
                }
                boundsDisabledClearOk = clearedSnap && missDisabled;
            }
            static_cast<void>(editorServices_->selectEntity(std::nullopt));
            static_cast<void>(scene.destroyEntity(parent));
            waitFrames(2);
        }
    }

    // Stage 9E: Character SkeletonComponent, batch multi-mesh preview, MeshRenderer binding bar,
    // Direct/Indirect joint influence, viewport joint picking, and cleanup verification.
    bool stage9eDualCharOk = false;
    bool stage9eBindingUiOk = false;
    bool stage9eInfluenceOk = false;
    bool stage9eJointPickOk = false;
    if (!skinnedEntities.empty() && viewport_ != nullptr && inspectorPanel_ != nullptr)
    {
        std::string modelErr;
        const auto model = Arc::Editor::inspectSkeletalModel(projectContext_, *assetRegistry_, skeletons.front()->id, modelErr);
        if (model && !model->skeletons.empty() && !model->skinnedMeshes.empty() && !model->meshes.empty())
        {
            const auto& skel = model->skeletons.front();
            const auto skinnedId = model->skinnedMeshes.front().id;
            const auto ordinaryMeshId = model->meshes.front().id;
            if (const auto* ownerRec = assetRegistry_->find(model->id))
                modelSnapshotCache_[ownerRec->id] = {ownerRec->contentHash, model};

            auto& scene = editorServices_->editScene();
            // 1) Ordinary mesh hides MeshSkeletonOwner / MeshSkeletonBind / MeshSkeletonLocate
            const auto ordinaryEnt = scene.createEntity("Stage9E_OrdinaryMesh");
            scene.addComponent<Arc::Scene::MeshRendererComponent>(ordinaryEnt).meshAsset = ordinaryMeshId;
            static_cast<void>(editorServices_->selectEntity(ordinaryEnt));
            QApplication::processEvents(QEventLoop::AllEvents, 30);
            const bool ordinaryHidden = (inspectorPanel_->findChild<QLabel*>("MeshSkeletonOwner") == nullptr)
                && (inspectorPanel_->findChild<QPushButton*>("MeshSkeletonBind") == nullptr)
                && (inspectorPanel_->findChild<QPushButton*>("MeshSkeletonLocate") == nullptr);

            // 2) Two identical characters A & B with SkeletonComponent + multi-mesh bound to A
            const auto charA = scene.createEntity("Stage9E_CharA");
            scene.getComponent<Arc::Scene::TransformComponent>(charA).translation = {-4.0F, 0.0F, 0.0F};
            scene.addComponent<Arc::Scene::SkeletonComponent>(charA, Arc::Scene::SkeletonComponent{model->id, {skel.id}});
            const auto charAMesh1 = scene.createEntity("Stage9E_CharA_Body");
            auto& mrA1 = scene.addComponent<Arc::Scene::MeshRendererComponent>(charAMesh1);
            mrA1.meshAsset = skinnedId;
            mrA1.skeletonOwner = charA.id;
            static_cast<void>(scene.setParent(charAMesh1, charA));
            const auto charAMesh2 = scene.createEntity("Stage9E_CharA_Coat");
            auto& mrA2 = scene.addComponent<Arc::Scene::MeshRendererComponent>(charAMesh2);
            mrA2.meshAsset = skinnedId;
            // Leave charAMesh2 initially UNBOUND to verify Unbound -> Bind -> Reject Incompatible -> Unbind -> Undo -> Redo!
            static_cast<void>(scene.setParent(charAMesh2, charA));

            const auto charB = scene.createEntity("Stage9E_CharB");
            scene.getComponent<Arc::Scene::TransformComponent>(charB).translation = {4.0F, 0.0F, 0.0F};
            scene.addComponent<Arc::Scene::SkeletonComponent>(charB, Arc::Scene::SkeletonComponent{model->id, {skel.id}});
            const auto charBMesh = scene.createEntity("Stage9E_CharB_Body");
            auto& mrB = scene.addComponent<Arc::Scene::MeshRendererComponent>(charBMesh);
            mrB.meshAsset = skinnedId;
            mrB.skeletonOwner = charB.id;
            static_cast<void>(scene.setParent(charBMesh, charB));

            // Incompatible character (wrong model UUID)
            const auto wrongChar = scene.createEntity("Stage9E_WrongChar");
            scene.addComponent<Arc::Scene::SkeletonComponent>(wrongChar, Arc::Scene::SkeletonComponent{Arc::Core::Uuid::generate(), {Arc::Core::Uuid::generate()}});

            // Verify inline SkeletonInspectorWidget anchors on charA Skeleton card (zero popup!)
            static_cast<void>(editorServices_->selectEntity(charA));
            QApplication::processEvents(QEventLoop::AllEvents, 30);
            auto* inlineSkel = inspectorPanel_->activeSkeletonInspector();
            const bool inlineAnchorsPresent = (inlineSkel != nullptr)
                && waitUntil([inlineSkel]() { return inlineSkel->hasLoadedModel(); }, 3000)
                && (inspectorPanel_->findChild<QCheckBox*>("SkeletonShowInViewport") != nullptr)
                && (inspectorPanel_->findChild<QCheckBox*>("SkeletonNormalDebug") != nullptr)
                && (inspectorPanel_->findChild<QTreeWidget*>("SkeletonTree") != nullptr)
                && (inspectorPanel_->findChild<QWidget*>("SkeletonPosePreview") != nullptr)
                && (inspectorPanel_->findChild<QLabel*>("SkeletonPreviewStatus") != nullptr);
            auto* inspectorScroll = inspectorPanel_->findChild<QScrollArea*>();
            const bool noHorizontalOverflow = (inspectorScroll == nullptr
                || inspectorScroll->horizontalScrollBar() == nullptr
                || inspectorScroll->horizontalScrollBar()->maximum() == 0);
            const bool showCheckPresent = inlineAnchorsPresent && noHorizontalOverflow;
            if(qEnvironmentVariableIsSet("ARC_INSPECTOR_INTERACTION_SMOKE"))
                return inlineAnchorsPresent && runInspectorInteractionSmoke(inspectorPanel_,*editorServices_,charA,
                    static_cast<int>(skel.joints.size()),static_cast<int>(skel.nodes.size()));

            // Verify Unbound state on charAMesh2
            static_cast<void>(editorServices_->selectEntity(charAMesh2));
            QApplication::processEvents(QEventLoop::AllEvents, 30);
            auto* ownerLbl = inspectorPanel_->findChild<QLabel*>("MeshSkeletonOwner");
            auto* bindBtn = inspectorPanel_->findChild<QPushButton*>("MeshSkeletonBind");
            auto* locateBtn = inspectorPanel_->findChild<QPushButton*>("MeshSkeletonLocate");
            const bool unboundUiOk = (ownerLbl != nullptr && ownerLbl->property("warningBanner").toBool())
                && (bindBtn != nullptr && bindBtn->isEnabled())
                && (locateBtn != nullptr && !locateBtn->isEnabled());

            // Reject incompatible owner
            const bool rejectWrong = !editorServices_->executeCommand(
                std::make_unique<Arc::Editor::SetSkeletonOwnerCommand>(charAMesh2, wrongChar, skinnedId, model.get()));
            // Bind to charA -> Undo -> Redo
            const bool bindOk = editorServices_->executeCommand(
                std::make_unique<Arc::Editor::SetSkeletonOwnerCommand>(charAMesh2, charA, skinnedId, model.get()));
            QApplication::processEvents(QEventLoop::AllEvents, 30);
            auto* locateAfterBind = inspectorPanel_->findChild<QPushButton*>("MeshSkeletonLocate");
            const bool boundLocateOk = (locateAfterBind != nullptr && locateAfterBind->isEnabled());
            // Unbind -> Undo (restores binding to charA)
            const bool unbindOk = editorServices_->executeCommand(
                std::make_unique<Arc::Editor::SetSkeletonOwnerCommand>(charAMesh2, Arc::Scene::Entity{}, skinnedId, nullptr));
            const bool undoUnbindOk = editorServices_->undo()
                && (scene.getComponent<Arc::Scene::MeshRendererComponent>(charAMesh2).skeletonOwner == charA.id);
            stage9eBindingUiOk = ordinaryHidden && showCheckPresent && unboundUiOk
                && rejectWrong && bindOk && boundLocateOk && unbindOk && undoUnbindOk;

            // 3) Direct / Indirect influence check
            const auto infs = Arc::Animation::characterSkinInfluences(scene, charA, *model, skel);
            bool sawDirect = false;
            bool sawIndirect = false;
            for (const auto& inf : infs)
            {
                for (std::uint32_t n = 0; n < skel.nodes.size(); ++n)
                {
                    const auto kind = Arc::Animation::jointMeshInfluence(skel, n, inf);
                    if (kind == Arc::Animation::JointMeshInfluence::Direct) sawDirect = true;
                    if (kind == Arc::Animation::JointMeshInfluence::Indirect) sawIndirect = true;
                }
            }
            stage9eInfluenceOk = (infs.size() == 2) && sawDirect && (sawIndirect || skel.nodes.size() <= 2);

            // 4) Inline zero-popup dual-character batch preview + viewport joint click & Gizmo drag (zero rebuild, zero Undo)
            static_cast<void>(editorServices_->selectEntity(charA));
            QApplication::processEvents(QEventLoop::AllEvents, 30);
            auto* inlineA = inspectorPanel_->activeSkeletonInspector();
            if (inlineA != nullptr && waitUntil([inlineA]() { return inlineA->hasLoadedModel(); }, 3000))
            {
                auto* showChk = inspectorPanel_->findChild<QCheckBox*>("SkeletonShowInViewport");
                if (showChk != nullptr)
                    showChk->setChecked(true);
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                // Toggling show-in-viewport must NOT rebuild InspectorPanel card
                const bool noRebuildOnToggle = (inspectorPanel_->activeSkeletonInspector() == inlineA);

                auto poseA = Arc::Animation::referencePose(skel);
                const std::uint32_t jNode = skel.joints.empty() ? 0U : skel.joints.front();
                poseA.local[jNode].rotation = glm::normalize(glm::angleAxis(0.5F, glm::vec3(0.0F, 0.0F, 1.0F)));
                const std::uint64_t epochBeforePose = editorServices_->editEpoch();
                const auto trBeforePose = scene.getComponent<Arc::Scene::TransformComponent>(charA);
                const bool appliedCharA = inlineA->applyPoseSnapshot(poseA);

                // charA batch has 2 bound skinned meshes, charB has 0 overrides
                bool batchOk = noRebuildOnToggle && appliedCharA
                    && (renderContext_->characterPoseBatchCount() == 1)
                    && (renderContext_->characterSkinPoseCount() == 2);

                // Switch selection charA -> charB -> charA: charA's independent pose must persist!
                static_cast<void>(editorServices_->selectEntity(charB));
                QApplication::processEvents(QEventLoop::AllEvents, 30);
                static_cast<void>(editorServices_->selectEntity(charA));
                QApplication::processEvents(QEventLoop::AllEvents, 30);
                auto* inlineA2 = inspectorPanel_->activeSkeletonInspector();
                const bool persistedAcrossSwitch = (inlineA2 != nullptr)
                    && waitUntil([inlineA2]() { return inlineA2->hasLoadedModel(); }, 3000)
                    && (renderContext_->characterPoseBatchCount() == 1)
                    && (renderContext_->characterSkinPoseCount() == 2);

                // Dynamically project a visible preview joint of charA and click it in Scene viewport
                workspaceTabs_->setCurrentWidget(viewport_);
                viewport_->setSpatialEditing(true);
                static_cast<void>(viewport_->focusSelection());
                const std::uint64_t fTarget = renderContext_->presentedFrameCount() + 2;
                static_cast<void>(waitUntil([&]() { return renderContext_->presentedFrameCount() >= fTarget; }, 2000));
                const auto visJoints = renderContext_->visiblePreviewJoints();
                if (!visJoints.empty())
                {
                    const QSize px = viewport_->pixelSize();
                    const Arc::Scene::ViewportMetrics metrics{
                        static_cast<float>(px.width()),
                        static_cast<float>(px.height()),
                        static_cast<float>(viewport_->scaleFactor())};
                    const auto cam = Arc::Scene::cameraMatrices(
                        renderContext_->spatialCamera(),
                        renderContext_->spatialCameraWorld(),
                        metrics,
                        false);
                    if (const auto sp = Arc::Scene::worldToScreen(cam, metrics, visJoints.front().second);
                        sp && sp->z >= 0.0F && sp->z <= 1.0F)
                    {
                        renderContext_->setSelectedPreviewJoint({}, {}, std::nullopt);
                        const QPointF pt(sp->x, sp->y);
                        QMouseEvent press(QEvent::MouseButtonPress, pt, pt, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                        QMouseEvent release(QEvent::MouseButtonRelease, pt, pt, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                        QApplication::sendEvent(viewport_, &press);
                        QApplication::sendEvent(viewport_, &release);
                        QApplication::processEvents(QEventLoop::AllEvents, 20);
                        const auto selJoint = renderContext_->selectedPreviewJoint();
                        const bool picked = selJoint.has_value() && selJoint->owner == charA.id
                            && (inspectorPanel_->activeSkeletonInspector() == inlineA2);
                        // Real mouse drag on selected preview joint's local 3D Gizmo axis (even while viewport is in World mode!)
                        bool gizmoDragOk = false;
                        if (picked)
                        {
                            viewport_->setGizmoLocal(false);
                            viewport_->setSpatialTool(0, -1);
                            const std::string poseKey = selJoint->owner.toString() + ":" + selJoint->skeleton.toString();
                            const auto poseItBefore = inlineCharacterPoses_.find(poseKey);
                            const glm::vec3 localTransBefore = (poseItBefore != inlineCharacterPoses_.end()
                                && poseItBefore->second.pose && selJoint->node < poseItBefore->second.pose->local.size())
                                ? poseItBefore->second.pose->local[selJoint->node].translation
                                : glm::vec3(0.0F);
                            if (const auto jointInfo = renderContext_->findPreviewJoint(*selJoint))
                            {
                                const glm::vec3 jOrigin = glm::vec3(jointInfo->world[3]);
                                const glm::vec3 eye = glm::vec3(renderContext_->spatialCameraWorld()[3]);
                                const float gLen = Arc::Scene::gizmoLength(jOrigin, eye);
                                for (int testAxis = 0; testAxis < 3 && !gizmoDragOk; ++testAxis)
                                {
                                    const glm::vec3 localDir = Arc::Scene::gizmoDirection(jointInfo->world, testAxis, 0, true);
                                    const auto spShaft = Arc::Scene::worldToScreen(cam, metrics, jOrigin + localDir * (gLen * 0.60F));
                                    const auto spTip = Arc::Scene::worldToScreen(cam, metrics, jOrigin + localDir * (gLen * 0.95F));
                                    if (!spShaft || !spTip || spShaft->z < 0.0F || spShaft->z > 1.0F)
                                        continue;
                                    const glm::vec2 screenAxis = glm::vec2(spTip->x - spShaft->x, spTip->y - spShaft->y);
                                    if (glm::length(screenAxis) < 6.0F)
                                        continue;
                                    const glm::vec2 dragOffset = glm::normalize(screenAxis) * 32.0F;
                                    const QPointF pStart(spShaft->x, spShaft->y);
                                    const QPointF pEnd(spShaft->x + dragOffset.x, spShaft->y + dragOffset.y);
                                    QMouseEvent gPress(QEvent::MouseButtonPress, pStart, pStart, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                                    QMouseEvent gMove(QEvent::MouseMove, pEnd, pEnd, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                                    QMouseEvent gRelease(QEvent::MouseButtonRelease, pEnd, pEnd, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                                    QApplication::sendEvent(viewport_, &gPress);
                                    QApplication::sendEvent(viewport_, &gMove);
                                    QApplication::sendEvent(viewport_, &gRelease);
                                    QApplication::processEvents(QEventLoop::AllEvents, 20);
                                    const auto poseItAfter = inlineCharacterPoses_.find(poseKey);
                                    const bool poseMoved = (poseItAfter != inlineCharacterPoses_.end()
                                        && poseItAfter->second.pose && selJoint->node < poseItAfter->second.pose->local.size()
                                        && glm::length(poseItAfter->second.pose->local[selJoint->node].translation - localTransBefore) > 1e-4F);
                                    const auto trAfterDrag = scene.getComponent<Arc::Scene::TransformComponent>(charA);
                                    gizmoDragOk = poseMoved
                                        && (editorServices_->editEpoch() == epochBeforePose)
                                        && (trAfterDrag.translation == trBeforePose.translation)
                                        && (trAfterDrag.rotation == trBeforePose.rotation)
                                        && (inspectorPanel_->activeSkeletonInspector() == inlineA2);
                                }
                            }
                        }
                        stage9eJointPickOk = picked && gizmoDragOk;
                    }
                }

                // Stage 9G: SkeletonTransformSpace (Local / Model / World) + independent JointPoseHistory Undo/Redo
                bool skelSpaceOk = false;
                {
                    auto* skelSpaceCombo = inspectorPanel_->findChild<QComboBox*>("SkeletonTransformSpace");
                    auto* skelUndoBtn = inspectorPanel_->findChild<QPushButton*>("SkeletonPoseUndo");
                    auto* skelRedoBtn = inspectorPanel_->findChild<QPushButton*>("SkeletonPoseRedo");
                    auto* posePreview = inspectorPanel_->findChild<QWidget*>("SkeletonPosePreview");
                    const std::uint64_t epochBeforeSkelSpace = editorServices_->editEpoch();
                    if (skelSpaceCombo != nullptr && skelUndoBtn != nullptr && skelRedoBtn != nullptr && posePreview != nullptr)
                    {
                        auto* worldPosXSpin = posePreview->findChild<QDoubleSpinBox*>("SkeletonPosePosX");
                        skelSpaceCombo->setCurrentIndex(1); // Model
                        QApplication::processEvents(QEventLoop::AllEvents, 20);
                        skelSpaceCombo->setCurrentIndex(2); // World
                        QApplication::processEvents(QEventLoop::AllEvents, 20);
                        const bool switchZeroWrite = (editorServices_->editEpoch() == epochBeforeSkelSpace);
                        if (worldPosXSpin != nullptr)
                        {
                            const double worldXBefore = worldPosXSpin->value();
                            worldPosXSpin->setValue(worldXBefore + 1.5);
                            QApplication::processEvents(QEventLoop::AllEvents, 20);
                            const bool canUndoNow = skelUndoBtn->isEnabled();
                            const bool charBUntouched = (inlineCharacterPoses_.find(charB.id.toString() + ":" + skel.id.toString()) == inlineCharacterPoses_.end());
                            skelUndoBtn->click();
                            QApplication::processEvents(QEventLoop::AllEvents, 20);
                            const bool undoneBack = std::abs(worldPosXSpin->value() - worldXBefore) < 1e-3 && skelRedoBtn->isEnabled();
                            skelRedoBtn->click();
                            QApplication::processEvents(QEventLoop::AllEvents, 20);
                            const bool redoneFwd = std::abs(worldPosXSpin->value() - (worldXBefore + 1.5)) < 1e-3;
                            skelSpaceOk = switchZeroWrite && canUndoNow && charBUntouched && undoneBack && redoneFwd
                                && (editorServices_->editEpoch() == epochBeforeSkelSpace);
                        }
                        skelSpaceCombo->setCurrentIndex(0);
                    }
                }

                // Stage 9J / A3: Lightweight 3D clip read-only preview bar (6 anchors, zero scene/undo writes)
                bool clipPreviewOk = true;
                {
                    auto* clipCombo = inspectorPanel_->findChild<QComboBox*>("SkeletonClipCombo");
                    auto* clipPlay = inspectorPanel_->findChild<QPushButton*>("SkeletonClipPlay");
                    auto* clipPause = inspectorPanel_->findChild<QPushButton*>("SkeletonClipPause");
                    auto* clipStop = inspectorPanel_->findChild<QPushButton*>("SkeletonClipStop");
                    auto* clipTime = inspectorPanel_->findChild<QDoubleSpinBox*>("SkeletonClipTime");
                    auto* clipLoop = inspectorPanel_->findChild<QCheckBox*>("SkeletonClipLoop");
                    const bool anchorsExist = clipCombo != nullptr && clipPlay != nullptr && clipPause != nullptr
                        && clipStop != nullptr && clipTime != nullptr && clipLoop != nullptr;
                    const std::uint64_t epochBeforeClip = editorServices_->editEpoch();
                    if (!anchorsExist)
                    {
                        clipPreviewOk = false;
                    }
                    else if (clipCombo->count() > 0)
                    {
                        clipPlay->click();
                        QApplication::processEvents(QEventLoop::AllEvents, 30);
                        clipTime->setValue(std::min(0.25, clipTime->maximum()));
                        QApplication::processEvents(QEventLoop::AllEvents, 20);
                        clipPause->click();
                        QApplication::processEvents(QEventLoop::AllEvents, 20);
                        const bool charBUntouched = (inlineCharacterPoses_.find(charB.id.toString() + ":" + skel.id.toString()) == inlineCharacterPoses_.end());
                        clipStop->click();
                        QApplication::processEvents(QEventLoop::AllEvents, 20);
                        clipPreviewOk = charBUntouched
                            && std::abs(clipTime->value()) < 1e-4
                            && (editorServices_->editEpoch() == epochBeforeClip);
                    }
                }

                // Cleanup verification
                clearInlineCharacterPoses();
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                stage9eDualCharOk = batchOk && persistedAcrossSwitch && skelSpaceOk && clipPreviewOk
                    && (renderContext_->characterPoseBatchCount() == 0);
            }

            static_cast<void>(editorServices_->selectEntity(std::nullopt));
            static_cast<void>(scene.destroyEntity(ordinaryEnt));
            static_cast<void>(scene.destroyEntity(charA));
            static_cast<void>(scene.destroyEntity(charB));
            static_cast<void>(scene.destroyEntity(wrongChar));
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }

    // Stage 9G: Scene InspectorTransformSpace (Local / World, 10x scale roundtrip, zero-write switch, multi-select, Shear)
    bool stage9gTransformSpaceOk = false;
    if (inspectorPanel_ != nullptr)
    {
        auto& scene = editorServices_->editScene();
        const auto p10 = scene.createEntity("Stage9G_Parent10x");
        const auto c10 = scene.createEntity("Stage9G_Child10x");
        scene.getComponent<Arc::Scene::TransformComponent>(p10).scale = {10.0F, 10.0F, 10.0F};
        scene.getComponent<Arc::Scene::TransformComponent>(c10).translation = {1.0F, 0.0F, 0.0F};
        const auto origRot = scene.getComponent<Arc::Scene::TransformComponent>(c10).rotation;
        const auto origScale = scene.getComponent<Arc::Scene::TransformComponent>(c10).scale;
        static_cast<void>(scene.setParent(c10, p10));

        static_cast<void>(editorServices_->selectEntity(c10));
        QApplication::processEvents(QEventLoop::AllEvents, 30);
        auto* spaceCombo = inspectorPanel_->findChild<QComboBox*>("InspectorTransformSpace");
        auto* posRow = inspectorPanel_->findChild<QWidget*>("Transform_translation3D");
        auto* rotRow = inspectorPanel_->findChild<QWidget*>("Transform_eulerDegrees");
        auto* scaleRow = inspectorPanel_->findChild<QWidget*>("Transform_scale3D");
        if (spaceCombo != nullptr && posRow != nullptr && rotRow != nullptr && scaleRow != nullptr)
        {
            const auto posSpins = posRow->findChildren<QDoubleSpinBox*>();
            const auto rotSpins = rotRow->findChildren<QDoubleSpinBox*>();
            const auto scaleSpins = scaleRow->findChildren<QDoubleSpinBox*>();
            if (posSpins.size() == 3 && rotSpins.size() == 3 && scaleSpins.size() == 3)
            {
                const std::size_t undoBefore = editorServices_->commandHistory().undoCount();
                // Local X=1 -> switch to World -> displays 10, zero write/undo
                spaceCombo->setCurrentIndex(1); // World
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                const bool worldShows10 = std::abs(posSpins[0]->value() - 10.0) < 1e-3
                    && (editorServices_->commandHistory().undoCount() == undoBefore);
                // Switch back and forth -> zero write/undo
                spaceCombo->setCurrentIndex(0);
                spaceCombo->setCurrentIndex(1);
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                const bool switchClean = (editorServices_->commandHistory().undoCount() == undoBefore);
                // Input World X=1 -> Local X=0.1, rot/scale unchanged, 1 Undo
                posSpins[0]->setValue(1.0);
                QMetaObject::invokeMethod(posSpins[0], "editingFinished", Qt::DirectConnection);
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                const auto& cTr = scene.getComponent<Arc::Scene::TransformComponent>(c10);
                const bool worldEditOk = std::abs(cTr.translation.x - 0.1F) < 1e-4F
                    && (cTr.rotation == origRot) && (cTr.scale == origScale)
                    && (editorServices_->commandHistory().undoCount() == undoBefore + 1);
                const bool undoRedoOk = editorServices_->undo()
                    && std::abs(scene.getComponent<Arc::Scene::TransformComponent>(c10).translation.x - 1.0F) < 1e-4F
                    && editorServices_->redo()
                    && std::abs(scene.getComponent<Arc::Scene::TransformComponent>(c10).translation.x - 0.1F) < 1e-4F;

                // Shear: parent non-uniform scale (2,1,1) + child rotated 45 deg Z -> World pos editable, rot/scale read-only
                scene.getComponent<Arc::Scene::TransformComponent>(p10).scale = {2.0F, 1.0F, 1.0F};
                scene.getComponent<Arc::Scene::TransformComponent>(c10).rotation = glm::normalize(glm::angleAxis(0.785398F, glm::vec3(0.0F, 0.0F, 1.0F)));
                inspectorPanel_->syncLiveValues();
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                auto* statusLbl = inspectorPanel_->findChild<QLabel*>("TransformSpaceStatus");
                const bool shearOk = posSpins[0]->isEnabled() && !rotSpins[0]->isEnabled() && !scaleSpins[0]->isEnabled()
                    && (statusLbl != nullptr && !statusLbl->isHidden() && !statusLbl->text().isEmpty());

                spaceCombo->setCurrentIndex(0);
                stage9gTransformSpaceOk = worldShows10 && switchClean && worldEditOk && undoRedoOk && shearOk;
            }
        }
        static_cast<void>(editorServices_->selectEntity(std::nullopt));
        static_cast<void>(scene.destroyEntity(p10));
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }

    const bool passed = anchorsOk && summaryOk && treeOk && normalDebugOk
        && dualPoseOk && staleRevRejected && tinyScaleChannelOk && readOnlyOk && cleanupOk
        && boundsPickFocusOk && boundsPoseUpdateOk && boundsParentChainOk && boundsDisabledClearOk
        && stage9eDualCharOk && stage9eBindingUiOk && stage9eInfluenceOk && stage9eJointPickOk
        && stage9gTransformSpaceOk;
    spdlog::info(
        "Skinning A2 UI 5-anchor + 9D bounds + 9E character + 9G space smoke: passed={} (anchors={}, summary={}, tree={}, normalDebug={}, dualPose={}, staleRev={}, tinyScaleChannel={}, readOnly={}, cleanup={}, boundsPickFocus={}, boundsPoseUpdate={}, boundsParentChain={}, boundsDisabledClear={}, 9eDualChar={}, 9eBindingUi={}, 9eInfluence={}, 9eJointPick={}, 9gTransformSpace={})",
        passed, anchorsOk, summaryOk, treeOk, normalDebugOk, dualPoseOk, staleRevRejected, tinyScaleChannelOk, readOnlyOk, cleanupOk,
        boundsPickFocusOk, boundsPoseUpdateOk, boundsParentChainOk, boundsDisabledClearOk,
        stage9eDualCharOk, stage9eBindingUiOk, stage9eInfluenceOk, stage9eJointPickOk, stage9gTransformSpaceOk);
    return passed;
}
