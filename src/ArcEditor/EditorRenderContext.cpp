#include "EditorRenderContext.h"
#include "EditorTheme.h"
#include <Arc/Renderer/EditorPicking.h>
#include <Arc/Assets/AssetRegistry.h>
#include "Collider3DEditHandles.h"
#include "TransformGizmo2D.h"
#include <Arc/Animation/AnimationGraphSystem.h>
#include <Arc/Assets/Model.h>
#include <Arc/Assets/BuiltinPrimitives.h>
#include <Arc/Physics/PhysicsWorld2D.h>
#include <Arc/Renderer/GizmoOverlay.h>
#include <Arc/Scene/TransformGizmo.h>
#include <spdlog/spdlog.h>

#include <Arc/Editor/EditorServices.h>

#include <QCoreApplication>
#include <QTimer>
#include <QWindow>

#include <algorithm>
#include <cstdint>
#include "LightingResourceSync.inl"

EditorRenderContext::EditorRenderContext(Arc::Editor::EditorServices& services)
    : services_(services)
    , rendererHost_(new QWindow())
    , frameTimer_(new QTimer())
{
    rendererHost_->setTitle("ArcEditor bgfx host");
    rendererHost_->resize(1, 1);
    rendererHost_->create();

    Arc::Rendering::RendererConfig config;
    config.nativeWindow = reinterpret_cast<void*>(rendererHost_->winId());
    config.width = 1;
    config.height = 1;
    config.shaderDirectory = QCoreApplication::applicationDirPath().toStdString() + "/shaders";
    config.singleThreaded = true;
    config.embeddedMode = true;
    if (!renderer_.initialize(config))
    {
        return;
    }

    sceneListener_ = services_.onEditSceneChanged([this](const Arc::Scene::Scene&) {
        invalidatePhysicsDebugCache();
    });

    frameTimer_->setTimerType(Qt::PreciseTimer);
    frameTimer_->setInterval(16);
    QObject::connect(frameTimer_, &QTimer::timeout, frameTimer_, [this]() {
        double frameDeltaSeconds = 1.0 / 60.0;
        if (frameClock_.isValid())
        {
            frameDeltaSeconds = std::clamp(
                static_cast<double>(frameClock_.restart()) / 1000.0,
                0.0,
                0.25);
        }
        else
        {
            frameClock_.start();
        }
        static_cast<void>(services_.tickRuntime(frameDeltaSeconds));
        if (attachedViewCount_ == 0) return;
        if (prepareLighting && !prepareLighting()) return;
        try {
        // Clear per-frame candidate list at the start of every render tick; never cache receipts across frames.
        std::vector<std::pair<Arc::Rendering::GameViewRenderReceipt, std::uint64_t>> frameRuntimeCandidates;
        for (const auto& [viewport, role] : viewportRoles_)
        {
            if (role == EditorViewportRole::Scene)
            {
                Arc::Rendering::EditorSceneView view;
                view.filter = sceneFilter();
                using Helper = Arc::Scene::ViewportHelper;
                const auto show = [&](Arc::Core::Uuid id, Helper type) {
                    return !view.filter || view.filter->show(id,type);
                };
                view.showEntityIcons = entityIconsVisible_;
                view.entityIconSize = entityIconSize;
                view.entityIconPixelRatio = scenePixelRatio_;
                if(!services_.isEditing()||selectionRectangleEpoch!=services_.editEpoch())selectionRectangle.reset();
                view.selectionRectangle=selectionRectangle;view.selectionBorderPixels=selectionBorderPixels;
                view.center = sceneCameraCenter_;
                view.orthographicHeight = sceneCameraHeight_;
                view.gizmoAxis = (gizmoActivePart_ >= 0) ? gizmoAxis_ : -1;
                view.gizmoLocal = gizmoLocal_;
                view.gizmoTool = gizmoTool_;
                view.gizmoHoveredPart = gizmoHoveredPart_;
                view.gizmoActivePart = gizmoActivePart_;
                view.gizmoDragStartDir = gizmoDragStartDir_;
                view.gizmoDragAngleRad = gizmoDragAngleRad_;
                if (!view.filter || view.filter->enabled(Helper::Guides)) view.overlayTriangles = overlayTriangles;
                if (!services_.isEditing() || services_.documentGeneration() != skinPoseDocGen_)
                {
                    if (!skinPoseOverrides_.empty())
                        skinPoseOverrides_.clear();
                    if (!characterPoseBatches_.empty())
                        clearAllCharacterPosePreviews();
                    if (skinningNormalDebug_)
                        setSkinningNormalDebug(false);
                    skinPoseDocGen_ = services_.documentGeneration();
                }
                else
                {
                    // Prune deleted/detached character owners and refresh world joints if owner/parent moved.
                    std::vector<std::pair<Arc::Core::Uuid, Arc::Core::Uuid>> staleBatches;
                    std::vector<std::function<void()>> pendingRefreshes;
                    for (auto& [key, batch] : characterPoseBatches_)
                    {
                        const Arc::Scene::Entity ownerEnt{key.first};
                        if (!services_.editScene().isAlive(ownerEnt)
                            || !services_.editScene().hasComponent<Arc::Scene::SkeletonComponent>(ownerEnt))
                        {
                            staleBatches.push_back(key);
                            continue;
                        }
                        const glm::mat4 curWorld = services_.editScene().worldTransform(ownerEnt);
                        if (curWorld != batch.lastOwnerWorld)
                        {
                            batch.lastOwnerWorld = curWorld;
                            if (batch.refreshCallback)
                                pendingRefreshes.push_back(batch.refreshCallback);
                        }
                    }
                    for (const auto& key : staleBatches)
                    {
                        characterPoseBatches_.erase(key);
                        if (selectedPreviewJoint_ && selectedPreviewJoint_->owner == key.first && selectedPreviewJoint_->skeleton == key.second)
                            selectedPreviewJoint_.reset();
                        if (hoveredPreviewJoint_ && hoveredPreviewJoint_->owner == key.first && hoveredPreviewJoint_->skeleton == key.second)
                            hoveredPreviewJoint_.reset();
                    }
                    for (const auto& refresh : pendingRefreshes)
                        refresh();

                    // Merge all character batch skinPoses verbatim (preserving PreparedSkinPalette) + legacy single-entity overrides.
                    std::size_t totalPoses = skinPoseOverrides_.size();
                    for (const auto& [key, batch] : characterPoseBatches_)
                        totalPoses += batch.skinPoses.size();
                    if (totalPoses > 0)
                    {
                        view.skinPoses.reserve(totalPoses);
                        for (const auto& [key, batch] : characterPoseBatches_)
                        {
                            for (const auto& ov : batch.skinPoses)
                                view.skinPoses.push_back(ov);
                        }
                        for (const auto& [entityId, pose] : skinPoseOverrides_)
                        {
                            if (entityId.isValid() && pose)
                                view.skinPoses.push_back({entityId, pose});
                        }
                    }

                    // Render viewport skeleton overlay (OverlayTriangle solid bones + joint markers) for visible characters.
                    if (spatialEditing_ && !characterPoseBatches_.empty())
                    {
                        const glm::mat4 camWorld = spatialCameraWorld();
                        const glm::vec3 eye = glm::vec3(camWorld[3]);
                        const glm::vec3 camRight = glm::vec3(camWorld[0]);
                        const glm::vec3 camUp = glm::vec3(camWorld[1]);
                        const std::optional<float> orthoHeight = spatialOrthographic_
                            ? std::optional<float>(spatialCamera().orthographicHeight)
                            : std::nullopt;
                        const glm::vec3 lightDir = glm::normalize(glm::vec3(0.35F, 0.80F, 0.50F));

                        auto addShadedTri = [&](const glm::vec3 a, const glm::vec3 b, const glm::vec3 c, const glm::vec4 col) {
                            const glm::vec3 n = glm::cross(b - a, c - a);
                            const float nLen = glm::length(n);
                            if (nLen <= 0.0F)
                                return;
                            const float shade = 0.72F + 0.28F * std::clamp(glm::dot(n / nLen, lightDir), 0.0F, 1.0F);
                            view.overlayTriangles.push_back({a, b, c, glm::vec4(glm::vec3(col) * shade, col.a)});
                        };
                        auto addScreenDiamond = [&](const glm::vec3 pos, const float half, const glm::vec4 col) {
                            const glm::vec3 top = pos + camUp * half;
                            const glm::vec3 bot = pos - camUp * half;
                            const glm::vec3 lft = pos - camRight * half;
                            const glm::vec3 rgt = pos + camRight * half;
                            view.overlayTriangles.push_back({top, rgt, bot, col});
                            view.overlayTriangles.push_back({top, bot, lft, col});
                        };

                        constexpr glm::vec4 kBoneRegular{0.25F, 0.72F, 0.96F, 0.90F};
                        constexpr glm::vec4 kJointRegular{0.88F, 0.95F, 1.00F, 1.00F};
                        constexpr glm::vec4 kHoverYellow{1.00F, 0.84F, 0.31F, 1.00F}; // #FFD54F
                        constexpr glm::vec4 kSelectedTeal{0.00F, 0.90F, 0.80F, 1.00F}; // #00E5CC
                        constexpr glm::vec4 kDarkBack{0.094F, 0.094F, 0.094F, 1.00F};

                        for (const auto& [key, batch] : characterPoseBatches_)
                        {
                            if (!batch.showInViewport || batch.joints.empty() ||
                                !show(key.first,Helper::Skeleton))
                                continue;
                            std::unordered_map<std::uint32_t, glm::vec3> jointPositions;
                            jointPositions.reserve(batch.joints.size());
                            for (const auto& j : batch.joints)
                                jointPositions.emplace(j.node, glm::vec3(j.world[3]));

                            // 1) Solid tapered bone pyramids from parentJointNode -> joint
                            for (const auto& j : batch.joints)
                            {
                                if (!j.parentJointNode.has_value())
                                    continue;
                                const auto parentIt = jointPositions.find(*j.parentJointNode);
                                if (parentIt == jointPositions.end())
                                    continue;
                                const glm::vec3 a = parentIt->second;
                                const glm::vec3 b = glm::vec3(j.world[3]);
                                const glm::vec3 diff = b - a;
                                const float len = glm::length(diff);
                                if (!std::isfinite(len) || len <= 1e-5F)
                                    continue;
                                const glm::vec3 dir = diff / len;
                                const glm::vec3 refAxis = std::abs(dir.y) < 0.9F ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
                                const glm::vec3 u = glm::normalize(glm::cross(dir, refAxis));
                                const glm::vec3 v = glm::cross(dir, u);
                                const float midT = 0.22F;
                                const float radius = std::clamp(len * 0.09F, 0.004F, 0.08F);
                                const glm::vec3 mid = a + dir * (len * midT);
                                const glm::vec3 ring[4] = {
                                    mid + u * radius,
                                    mid + v * radius,
                                    mid - u * radius,
                                    mid - v * radius,
                                };
                                const bool isSelected = selectedPreviewJoint_
                                    && selectedPreviewJoint_->owner == key.first
                                    && selectedPreviewJoint_->skeleton == key.second
                                    && (selectedPreviewJoint_->node == *j.parentJointNode || selectedPreviewJoint_->node == j.node);
                                const bool isHovered = !isSelected && hoveredPreviewJoint_
                                    && hoveredPreviewJoint_->owner == key.first
                                    && hoveredPreviewJoint_->skeleton == key.second
                                    && (hoveredPreviewJoint_->node == *j.parentJointNode || hoveredPreviewJoint_->node == j.node);
                                const glm::vec4 boneCol = isSelected ? kSelectedTeal : (isHovered ? kHoverYellow : kBoneRegular);
                                for (int s = 0; s < 4; ++s)
                                {
                                    const glm::vec3 r0 = ring[s];
                                    const glm::vec3 r1 = ring[(s + 1) % 4];
                                    addShadedTri(a, r0, r1, boneCol);
                                    addShadedTri(r0, b, r1, boneCol);
                                }
                            }

                            // 2) Screen-constant solid joint markers
                            for (const auto& j : batch.joints)
                            {
                                const glm::vec3 pos = glm::vec3(j.world[3]);
                                const float gLen = Arc::Scene::gizmoLength(pos, eye, orthoHeight);
                                if (!std::isfinite(gLen) || gLen <= 1e-5F)
                                    continue;
                                const bool isSelected = selectedPreviewJoint_
                                    && selectedPreviewJoint_->owner == key.first
                                    && selectedPreviewJoint_->skeleton == key.second
                                    && selectedPreviewJoint_->node == j.node;
                                const bool isHovered = !isSelected && hoveredPreviewJoint_
                                    && hoveredPreviewJoint_->owner == key.first
                                    && hoveredPreviewJoint_->skeleton == key.second
                                    && hoveredPreviewJoint_->node == j.node;
                                const float outer = gLen * (isSelected ? 0.056F : (isHovered ? 0.050F : 0.038F));
                                const glm::vec4 outerCol = isSelected ? kSelectedTeal : (isHovered ? kHoverYellow : kBoneRegular);
                                addScreenDiamond(pos, outer * 1.24F, kDarkBack);
                                addScreenDiamond(pos, outer, outerCol);
                                addScreenDiamond(pos, outer * 0.52F, kJointRegular);
                            }
                        }

                        // 3) If a preview joint is selected and visible, draw a 3D Gizmo at the joint and hide entity gizmo
                        if (selectedPreviewJoint_ && show(selectedPreviewJoint_->owner,Helper::Skeleton)
                            && show(selectedPreviewJoint_->owner,Helper::TransformGizmo))
                        {
                            if (const auto joint = findPreviewJoint(*selectedPreviewJoint_))
                            {
                                view.showTransformGizmo = false;
                                Arc::Scene::GizmoGeometryOptions opts;
                                opts.local = true;
                                const auto activePart = gizmoActivePart_ >= 0 && gizmoActivePart_ <= 6
                                    ? static_cast<Arc::Scene::GizmoPart>(gizmoActivePart_)
                                    : Arc::Scene::GizmoPart::None;
                                const auto hoveredPart = gizmoHoveredPart_ >= 0 && gizmoHoveredPart_ <= 6
                                    ? static_cast<Arc::Scene::GizmoPart>(gizmoHoveredPart_)
                                    : Arc::Scene::GizmoPart::None;
                                opts.activePart = activePart;
                                if (spatialOrthographic_)
                                {
                                    opts.orthographicHeight = spatialCamera().orthographicHeight;
                                    opts.towardCamera = glm::vec3(camWorld[2]);
                                }
                                opts.dragStartDir = gizmoDragStartDir_;
                                opts.dragAngleRad = gizmoDragAngleRad_;
                                const auto geom = Arc::Scene::buildTransformGizmoGeometry(joint->world, eye, gizmoTool_, opts);
                                const glm::mat4 viewMat = glm::inverse(camWorld);
                                const auto tris = Arc::Rendering::buildGizmoOverlayTriangles(geom, hoveredPart, activePart, viewMat);
                                view.overlayTriangles.insert(view.overlayTriangles.end(), tris.begin(), tris.end());
                            }
                        }
                    }
                }
                const bool singleSelectedEdit = services_.isEditing()
                    && services_.selectedEntities().size() == 1
                    && services_.selectedEntity().has_value()
                    && services_.editScene().isAlive(*services_.selectedEntity())
                    && show(services_.selectedEntity()->id,Helper::Collider);
                const bool activeCollider3DEdit = spatialEditing_
                    && colliderEditTarget_ == Arc::Editor::ColliderEditTarget::Collider3D
                    && singleSelectedEdit
                    && services_.editScene().hasComponent<Arc::Scene::Collider3DComponent>(*services_.selectedEntity());
                const bool activeBoxCollider2DEdit = !spatialEditing_
                    && colliderEditTarget_ == Arc::Editor::ColliderEditTarget::BoxCollider2D
                    && singleSelectedEdit
                    && services_.editScene().hasComponent<Arc::Scene::BoxCollider2DComponent>(*services_.selectedEntity());
                const bool activeCharacterEdit = colliderEditTarget_ == Arc::Editor::ColliderEditTarget::CharacterController
                    && singleSelectedEdit
                    && services_.editScene().hasComponent<Arc::Scene::CharacterControllerComponent>(*services_.selectedEntity());
                const bool activeColliderEdit = activeCollider3DEdit || activeBoxCollider2DEdit || activeCharacterEdit;
                if(spatialEditing_) {
                    view.spatialCamera=spatialCamera();view.cameraWorld=spatialCameraWorld();
                    view.showGrid=spatialGridVisible_;
                    if (activeColliderEdit)
                        view.showTransformGizmo = false;
                }
                else
                {
                    view.showTransformGizmo = (gizmoTool_ == 0) && !activeColliderEdit;
                }
                if (const auto selected = services_.selectedEntity(); selected.has_value())
                    view.selectedEntity = selected->id;
                auto ensureJoltDebugLines = [this]() -> const std::vector<Arc::Physics::DebugLine>& {
                    const Arc::Scene::Scene* currentScenePtr = &services_.editScene();
                    const std::size_t currentEditEpoch = services_.editEpoch();
                    const std::size_t currentDocGen = services_.documentGeneration();
                    const std::size_t currentEntityCount = currentScenePtr->entityCount();
                    const bool cacheHit = cachedJoltValid_
                        && cachedJoltScenePtr_ == currentScenePtr
                        && cachedJoltEditEpoch_ == currentEditEpoch
                        && cachedJoltDocGen_ == currentDocGen
                        && cachedJoltEntityCount_ == currentEntityCount
                        && cachedJoltCollisionRevision_ == collisionCacheRevision_;
                    if(!cacheHit) {
                        if(!collisionPreview_)collisionPreview_=std::make_unique<Arc::Physics::PhysicsWorld3D>(services_.editScene(),glm::vec3(0,-9.81F,0),
                            [this](Arc::Core::Uuid id,std::string& error)->std::shared_ptr<const Arc::Physics::TriangleMesh>{
                                if(auto found=collisionMeshes_.find(id);found!=collisionMeshes_.end()){error.clear();return found->second;}
                                if(auto found=standaloneCollisionMeshes_.find(id);found!=standaloneCollisionMeshes_.end()){error.clear();return found->second;}
                                if(auto failed=failedStandaloneCollisionMeshes_.find(id);failed!=failedStandaloneCollisionMeshes_.end()){error=failed->second;return {};}
                                if(collisionMeshProvider_) {
                                    std::string providerError;
                                    if(auto mesh=collisionMeshProvider_(id,providerError)) {
                                        standaloneCollisionMeshes_.emplace(id,mesh);
                                        error.clear();
                                        return mesh;
                                    }
                                    if(providerError.empty())providerError="Collision mesh is not loaded";
                                    failedStandaloneCollisionMeshes_.emplace(id,providerError);
                                    error=std::move(providerError);
                                    return {};
                                }
                                error="Collision mesh is not loaded";return {};
                            });
                        std::string error;
                        cachedJoltDebugLines_.clear();
                        if(collisionPreview_->prepare(error))
                            cachedJoltDebugLines_=collisionPreview_->debugLines();
                        cachedJoltValid_=true;
                        cachedJoltScenePtr_=currentScenePtr;
                        cachedJoltEditEpoch_=currentEditEpoch;
                        cachedJoltDocGen_=currentDocGen;
                        cachedJoltEntityCount_=currentEntityCount;
                        cachedJoltCollisionRevision_=collisionCacheRevision_;
                    }
                    return cachedJoltDebugLines_;
                };
                const auto skipCollider = [&](const Arc::Physics::DebugLine& line) {
                    if (!line.colliderOwner.isValid()) return view.filter && !view.filter->enabled(Helper::Collider);
                    return !services_.editScene().isAlive({line.colliderOwner}) ||
                           !show(line.colliderOwner,Helper::Collider);
                };
                if(physicsDebug_ && (!view.filter || view.filter->enabled(Helper::Collider))) {
                    if(debugJolt_) {
                        view.physicsLines=ensureJoltDebugLines();
                        std::erase_if(view.physicsLines,skipCollider);
                        lastSceneJoltDebugLines_=view.physicsLines;
                    }
                    else
                    {
                        lastSceneJoltDebugLines_.clear();
                    }
                    Arc::Physics::PhysicsWorld2D planar(services_.editScene());auto lines=planar.debugLines();
                    if(debugBox2D_)std::remove_copy_if(lines.begin(),lines.end(),std::back_inserter(view.physicsLines),skipCollider);
                    lastScenePhysicsDebugLineCount_.store(view.physicsLines.size(),std::memory_order_release);
                }
                else
                {
                    lastSceneJoltDebugLines_.clear();
                    lastScenePhysicsDebugLineCount_.store(0,std::memory_order_release);
                    if (activeCollider3DEdit || activeCharacterEdit)
                    {
                        const auto& joltLines = ensureJoltDebugLines();
                        std::remove_copy_if(joltLines.begin(),joltLines.end(),std::back_inserter(view.physicsLines),skipCollider);
                    }
                    if (activeBoxCollider2DEdit)
                    {
                        Arc::Physics::PhysicsWorld2D planar(services_.editScene());
                        const auto lines = planar.debugLines();
                        std::remove_copy_if(lines.begin(),lines.end(),std::back_inserter(view.physicsLines),skipCollider);
                    }
                }
                if (activeCollider3DEdit)
                {
                    const Arc::Scene::Entity selected = *services_.selectedEntity();
                    const auto world = services_.editScene().worldTransform(selected);
                    const auto& col = services_.editScene().getComponent<Arc::Scene::Collider3DComponent>(selected);
                    const glm::mat4 camWorld = spatialCameraWorld();
                    const glm::vec3 eye = glm::vec3(camWorld[3]);
                    const glm::mat3 camBasis = glm::mat3(camWorld);
                    const std::optional<float> orthoHeight = spatialOrthographic_
                        ? std::optional<float>(spatialCamera().orthographicHeight)
                        : std::nullopt;
                    Arc::Editor::Collider3DEditHandles::appendHandleOverlay(
                        view.physicsLines,
                        view.overlayTriangles,
                        world,
                        col,
                        eye,
                        camBasis,
                        orthoHeight,
                        colliderRotateMode_,
                        colliderHoveredHandleId_,
                        colliderActiveHandleId_,
                        colliderRotStartDir_,
                        colliderRotAngleRad_);
                }
                else if (activeBoxCollider2DEdit)
                {
                    const Arc::Scene::Entity selected = *services_.selectedEntity();
                    const auto world = services_.editScene().worldTransform(selected);
                    const auto& col = services_.editScene().getComponent<Arc::Scene::BoxCollider2DComponent>(selected);
                    std::string err;
                    const auto handles = Arc::Editor::PlatformColliderEditHandles::buildBoxCollider2DHandles(
                        world, col, sceneCameraHeight_, err);
                    if (!handles.empty())
                    {
                        Arc::Editor::PlatformColliderEditHandles::appendHandleOverlay(
                            view.overlayTriangles,
                            handles,
                            glm::vec3(sceneCameraCenter_, 10.0F),
                            glm::vec3(1.0F, 0.0F, 0.0F),
                            glm::vec3(0.0F, 1.0F, 0.0F),
                            sceneCameraHeight_,
                            true,
                            colliderHoveredHandleId_,
                            colliderActiveHandleId_);
                    }
                }
                else if (activeCharacterEdit)
                {
                    const Arc::Scene::Entity selected = *services_.selectedEntity();
                    const auto& cc = services_.editScene().getComponent<Arc::Scene::CharacterControllerComponent>(selected);
                    const glm::vec3 anchor = services_.editScene().getComponent<Arc::Scene::TransformComponent>(selected).translation;
                    if (!spatialEditing_)
                    {
                        const auto handles = Arc::Editor::PlatformColliderEditHandles::buildCharacterControllerHandles(
                            anchor, cc, glm::vec3(sceneCameraCenter_, 10.0F), sceneCameraHeight_, true);
                        Arc::Editor::PlatformColliderEditHandles::appendHandleOverlay(
                            view.overlayTriangles,
                            handles,
                            glm::vec3(sceneCameraCenter_, 10.0F),
                            glm::vec3(1.0F, 0.0F, 0.0F),
                            glm::vec3(0.0F, 1.0F, 0.0F),
                            sceneCameraHeight_,
                            true,
                            colliderHoveredHandleId_,
                            colliderActiveHandleId_);
                    }
                    else
                    {
                        const glm::mat4 camWorld = spatialCameraWorld();
                        const glm::vec3 eye = glm::vec3(camWorld[3]);
                        const glm::mat3 camBasis = glm::mat3(camWorld);
                        const std::optional<float> orthoHeight = spatialOrthographic_
                            ? std::optional<float>(spatialCamera().orthographicHeight)
                            : std::nullopt;
                        const auto handles = Arc::Editor::PlatformColliderEditHandles::buildCharacterControllerHandles(
                            anchor, cc, eye, orthoHeight, false);
                        Arc::Editor::PlatformColliderEditHandles::appendHandleOverlay(
                            view.overlayTriangles,
                            handles,
                            eye,
                            camBasis[0],
                            camBasis[1],
                            orthoHeight,
                            false,
                            colliderHoveredHandleId_,
                            colliderActiveHandleId_);
                    }
                }
                if (previewOwner.isValid()
                    ? services_.editScene().isAlive({previewOwner}) && show(previewOwner,previewCategory)
                    : !view.filter || view.filter->enabled(previewCategory))
                    view.physicsLines.insert(view.physicsLines.end(),levelPreview.begin(),levelPreview.end());
                if (!spatialEditing_ && !activeColliderEdit && (gizmoTool_ == 1 || gizmoTool_ == 2) && services_.isEditing())
                {
                    if (const auto selected = services_.selectedEntity();
                        selected.has_value() && services_.editScene().isAlive(*selected) &&
                        show(selected->id,Helper::TransformGizmo))
                    {
                        const auto world = services_.editScene().worldTransform(*selected);
                        const auto geom = Arc::Editor::TransformGizmo2D::makeGeometry(world, sceneCameraHeight_);
                        Arc::Editor::TransformGizmo2D::appendOverlay(
                            geom,
                            gizmoTool_,
                            static_cast<Arc::Editor::TransformGizmo2D::Handle>(gizmo2DHoveredHandle_),
                            static_cast<Arc::Editor::TransformGizmo2D::Handle>(gizmo2DActiveHandle_),
                            gizmo2DDragStartAngle_,
                            gizmo2DDragDeltaAngle_,
                            view.overlayTriangles,
                            view.physicsLines);
                    }
                }
                if(services_.selectedEntities().size()>1) {
                    const auto worlds=services_.editScene().synchronizeWorldTransforms();
                    for(auto e:services_.selectedEntities())if(services_.editScene().isAlive(e) && show(e.id,Helper::Guides)) {
                        const auto center=glm::vec3(worlds.matrix(e)[3]);
                        for(int axis=0;axis<3;++axis){glm::vec3 d(0);d[axis]=.15F;view.physicsLines.push_back({center-d,center+d,{.2F,.8F,1,1}});}
                    }
                }
                else if (spatialEditing_ && services_.isEditing() && !activeColliderEdit)
                {
                    if (const auto selected = services_.selectedEntity();
                        selected.has_value() && services_.editScene().isAlive(*selected)
                        && show(selected->id,Helper::MeshBounds)
                        && services_.editScene().hasComponent<Arc::Scene::MeshRendererComponent>(*selected))
                    {
                        const auto& mr = services_.editScene().getComponent<Arc::Scene::MeshRendererComponent>(*selected);
                        if (mr.enabled)
                        {
                            if (const auto snapshot = submittedMeshBounds(viewport, selected->id);
                                snapshot && meshSnapshotMatches(*snapshot, mr.meshAsset))
                            {
                                const glm::vec3 mn = snapshot->localBounds.minimum;
                                const glm::vec3 mx = snapshot->localBounds.maximum;
                                const glm::mat4 m = snapshot->meshToWorld;
                                const glm::vec3 corners[8] = {
                                    glm::vec3(m * glm::vec4(mn.x, mn.y, mn.z, 1.0F)),
                                    glm::vec3(m * glm::vec4(mx.x, mn.y, mn.z, 1.0F)),
                                    glm::vec3(m * glm::vec4(mx.x, mx.y, mn.z, 1.0F)),
                                    glm::vec3(m * glm::vec4(mn.x, mx.y, mn.z, 1.0F)),
                                    glm::vec3(m * glm::vec4(mn.x, mn.y, mx.z, 1.0F)),
                                    glm::vec3(m * glm::vec4(mx.x, mn.y, mx.z, 1.0F)),
                                    glm::vec3(m * glm::vec4(mx.x, mx.y, mx.z, 1.0F)),
                                    glm::vec3(m * glm::vec4(mn.x, mx.y, mx.z, 1.0F)),
                                };
                                constexpr int edges[12][2] = {
                                    {0, 1}, {1, 2}, {2, 3}, {3, 0},
                                    {4, 5}, {5, 6}, {6, 7}, {7, 4},
                                    {0, 4}, {1, 5}, {2, 6}, {3, 7},
                                };
                                const glm::vec4 boxColor{0.25F, 0.64F, 1.0F, 0.85F};
                                for (const auto& edge : edges)
                                    view.physicsLines.push_back({corners[edge[0]], corners[edge[1]], boxColor, Arc::Scene::PhysicsBackend::Box2D});
                            }
                        }
                    }
                }
                const auto accent = Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentPrimary);
                view.originColor = {accent.redF(), accent.greenF(), accent.blueF(), 1.f};
                for (const auto entity : services_.selectedEntities())
                    view.selectedEntities.push_back(entity.id);
                if (services_.isEditing() && pickPreview.isValid() && pickPreviewDocument == services_.documentId()
                    && pickPreviewGeneration == services_.documentGeneration()
                    && services_.editScene().isAlive(Arc::Scene::Entity{pickPreview})
                    && (!view.filter || view.filter->pickable(pickPreview)))
                {
                    view.previewEntity = pickPreview;
                    const auto bounds = Arc::Rendering::editorPreviewBounds(services_.editScene(),
                        Arc::Scene::Entity{pickPreview}, view.filter.get(),
                        [this, viewport](Arc::Core::Uuid id) { return pickMesh(viewport, id); });
                    if (bounds)
                    {
                        // A single world box for the entire eligible subtree.
                        for (int axis = 0; axis < 3; ++axis)
                            for (int corner = 0; corner < 4; ++corner)
                            {
                                auto a = bounds->minimum;
                                for (int bit = 0; bit < 2; ++bit)
                                {
                                    const int k = (axis + 1 + bit) % 3;
                                    if (corner & (1 << bit)) a[k] = bounds->maximum[k];
                                }
                                auto b = a;
                                b[axis] = bounds->maximum[axis];
                                view.physicsLines.push_back({a, b, view.originColor, Arc::Scene::PhysicsBackend::Box2D});
                            }
                    }
                }
                renderer_.renderEditorView(viewport, services_.editScene(), view);
                submittedViewportDocs_[viewport] = {services_.documentId(), services_.documentGeneration()};
            }
            else
            {
                const Arc::Scene::Scene* scene = services_.runtimeScene();
                auto physicsLines=physicsDebug_?services_.physicsDebugLines():std::vector<Arc::Physics::DebugLine>{};
                std::erase_if(physicsLines,[this](const auto& line){return line.backend==Arc::Scene::PhysicsBackend::Box2D?!debugBox2D_:!debugJolt_;});
                const auto* graphs = (scene != nullptr) ? services_.runtimeAnimationGraphs() : nullptr;
                const std::span<const Arc::Animation::SkinPoseOverride> runtimeSkinPoses =
                    graphs != nullptr ? graphs->skinPoses() : std::span<const Arc::Animation::SkinPoseOverride>{};
                const auto receipt = renderer_.renderGameViewWithReceipt(
                    viewport,
                    scene != nullptr ? *scene : services_.editScene(),
                    physicsLines,
                    runtimeSkinPoses);
                if (receipt.processed())
                    submittedViewportDocs_[viewport] = {services_.documentId(), services_.documentGeneration()};
                else
                    submittedViewportDocs_.erase(viewport);
                if (scene != nullptr && receipt.processed())
                {
                    frameRuntimeCandidates.emplace_back(
                        receipt,
                        static_cast<std::uint64_t>(services_.runtimeSceneGeneration()));
                }
                else
                {
                    gameViewportStats_[viewport].lastReceipt = receipt;
                }
                if (const auto* ui = services_.gameUi()) renderer_.renderGameUi(viewport, *ui);
            }
        }
        renderer_.present();
        presentedFrames_.fetch_add(1, std::memory_order_relaxed);
        for (const auto& [receipt, generation] : frameRuntimeCandidates)
        {
            auto& stats = gameViewportStats_[receipt.viewport];
            ++stats.processedFrames;
            stats.lastRuntimeGeneration = generation;
            stats.lastReceipt = receipt;
            lastRenderedRuntimeGeneration_.store(generation, std::memory_order_release);
            gameRuntimeRenderedFrames_.fetch_add(1, std::memory_order_release);
        }
        } catch (const std::logic_error& ex) {
            const std::string reason = ex.what();
            if (!reason.starts_with("LIGHTING_") && !reason.starts_with("MATERIAL_")) throw;
            if (lastLightingError_ != reason) spdlog::error("{}", reason);
            lastLightingError_ = reason;
        }
    });
}

void EditorRenderContext::detachServicesListener()
{
    if (sceneListener_ != 0)
    {
        services_.removeListener(sceneListener_);
        sceneListener_ = 0;
    }
}

EditorRenderContext::~EditorRenderContext()
{
    detachServicesListener();
    frameTimer_->stop();
    renderer_.shutdown();
    delete frameTimer_;
    delete rendererHost_;
}

Arc::Scene::CameraComponent EditorRenderContext::spatialCamera() const
{
    Arc::Scene::CameraComponent c;
    if (spatialOrthographic_)
    {
        c.projectionMode = 0;
        c.orthographicHeight = std::clamp(
            spatialDistance_ * 2.0F * std::tan(c.verticalFovRadians * 0.5F),
            0.1F,
            4000.0F);
        c.nearPlane = -1000.0F;
        c.farPlane = 2000.0F;
    }
    else
    {
        c.projectionMode = 1;
        c.nearPlane = 0.05F;
        c.farPlane = 2000.0F;
    }
    return c;
}
glm::mat4 EditorRenderContext::spatialCameraWorld() const
{
    auto q=glm::angleAxis(spatialAngles_.x,glm::vec3(0,1,0))*glm::angleAxis(spatialAngles_.y,glm::vec3(1,0,0));
    auto world=glm::mat4_cast(q);world[3]=glm::vec4(spatialPosition_,1);return world;
}
void EditorRenderContext::syncSpatialPositionFromOrbit()
{
    const auto q = glm::angleAxis(spatialAngles_.x, glm::vec3(0.0F, 1.0F, 0.0F))
        * glm::angleAxis(spatialAngles_.y, glm::vec3(1.0F, 0.0F, 0.0F));
    const glm::mat3 basis = glm::mat3_cast(q);
    spatialPosition_ = spatialPivot_ + basis * glm::vec3(0.0F, 0.0F, spatialDistance_);
}
void EditorRenderContext::lookSpatial(glm::vec2 delta)
{
    spatialAngles_.x -= delta.x * 0.005F;
    spatialAngles_.y = std::clamp(spatialAngles_.y - delta.y * 0.005F, -1.55F, 1.55F);
}
void EditorRenderContext::moveSpatial(glm::vec3 delta)
{
    const glm::vec3 worldDelta = glm::mat3(spatialCameraWorld()) * delta;
    spatialPivot_ += worldDelta;
    spatialPosition_ += worldDelta;
}
void EditorRenderContext::orbitSpatial(const glm::vec2 pixelDelta)
{
    spatialAngles_.x -= pixelDelta.x * 0.005F;
    spatialAngles_.y = std::clamp(spatialAngles_.y - pixelDelta.y * 0.005F, -1.55F, 1.55F);
    syncSpatialPositionFromOrbit();
    if (spatialOrthographic_ && spatialViewPreset_ != SpatialViewPreset::OrthoFree)
    {
        spatialViewPreset_ = SpatialViewPreset::OrthoFree;
        if (spatialViewPresetChanged_)
            spatialViewPresetChanged_(spatialViewPreset_);
    }
}
void EditorRenderContext::panSpatial(const glm::vec2 pixelDelta, const int viewportHeight)
{
    const auto cam = spatialCamera();
    const float worldPerPixel = spatialOrthographic_
        ? (cam.orthographicHeight / static_cast<float>(std::max(1, viewportHeight)))
        : ((2.0F * spatialDistance_ * std::tan(cam.verticalFovRadians * 0.5F))
            / static_cast<float>(std::max(1, viewportHeight)));
    const glm::mat3 basis(spatialCameraWorld());
    const glm::vec3 shift = (-basis[0] * pixelDelta.x + basis[1] * pixelDelta.y) * worldPerPixel;
    spatialPivot_ += shift;
    spatialPosition_ += shift;
}
void EditorRenderContext::zoomSpatial(const float wheelSteps)
{
    spatialDistance_ = std::clamp(spatialDistance_ * std::pow(0.85F, wheelSteps), 0.15F, 2000.0F);
    syncSpatialPositionFromOrbit();
}
void EditorRenderContext::setSpatialViewPreset(const SpatialViewPreset preset)
{
    spatialViewPreset_ = preset;
    switch (preset)
    {
    case SpatialViewPreset::Perspective:
        spatialOrthographic_ = false;
        break;
    case SpatialViewPreset::Front:
        spatialOrthographic_ = true;
        spatialAngles_ = {0.0F, 0.0F};
        break;
    case SpatialViewPreset::Right:
        spatialOrthographic_ = true;
        spatialAngles_ = {glm::half_pi<float>(), 0.0F};
        break;
    case SpatialViewPreset::Top:
        spatialOrthographic_ = true;
        spatialAngles_ = {0.0F, -1.55F};
        break;
    case SpatialViewPreset::OrthoFree:
        spatialOrthographic_ = true;
        break;
    }
    syncSpatialPositionFromOrbit();
    if (spatialViewPresetChanged_)
        spatialViewPresetChanged_(spatialViewPreset_);
}
void EditorRenderContext::toggleSpatialOrthographic()
{
    if (spatialOrthographic_)
        setSpatialViewPreset(SpatialViewPreset::Perspective);
    else
        setSpatialViewPreset(SpatialViewPreset::OrthoFree);
}
EditorRenderContext::ViewportCameraSnapshot EditorRenderContext::viewportCameraSnapshot() const noexcept
{
    ViewportCameraSnapshot snap;
    snap.spatialEditing = spatialEditing_;
    snap.sceneCameraCenter = sceneCameraCenter_;
    snap.sceneCameraHeight = sceneCameraHeight_;
    snap.spatialPivot = spatialPivot_;
    snap.spatialDistance = spatialDistance_;
    snap.spatialAngles = spatialAngles_;
    snap.spatialOrthographic = spatialOrthographic_;
    snap.spatialViewPreset = spatialViewPreset_;
    return snap;
}
void EditorRenderContext::restoreViewportCameraSnapshot(const ViewportCameraSnapshot& snapshot)
{
    if (std::isfinite(snapshot.sceneCameraCenter.x) && std::isfinite(snapshot.sceneCameraCenter.y))
        sceneCameraCenter_ = snapshot.sceneCameraCenter;
    if (std::isfinite(snapshot.sceneCameraHeight))
        sceneCameraHeight_ = std::clamp(snapshot.sceneCameraHeight, 0.25F, 1000.0F);
    if (std::isfinite(snapshot.spatialPivot.x) && std::isfinite(snapshot.spatialPivot.y) && std::isfinite(snapshot.spatialPivot.z))
        spatialPivot_ = snapshot.spatialPivot;
    if (std::isfinite(snapshot.spatialDistance))
        spatialDistance_ = std::clamp(snapshot.spatialDistance, 0.15F, 2000.0F);
    if (std::isfinite(snapshot.spatialAngles.x) && std::isfinite(snapshot.spatialAngles.y))
    {
        spatialAngles_.x = snapshot.spatialAngles.x;
        spatialAngles_.y = std::clamp(snapshot.spatialAngles.y, -1.55F, 1.55F);
    }

    SpatialViewPreset validPreset = SpatialViewPreset::Perspective;
    switch (snapshot.spatialViewPreset)
    {
    case SpatialViewPreset::Perspective:
    case SpatialViewPreset::Front:
    case SpatialViewPreset::Right:
    case SpatialViewPreset::Top:
    case SpatialViewPreset::OrthoFree:
        validPreset = snapshot.spatialViewPreset;
        break;
    default:
        validPreset = snapshot.spatialOrthographic ? SpatialViewPreset::OrthoFree : SpatialViewPreset::Perspective;
        break;
    }
    if (snapshot.spatialOrthographic && validPreset == SpatialViewPreset::Perspective)
        validPreset = SpatialViewPreset::OrthoFree;

    spatialViewPreset_ = validPreset;
    spatialOrthographic_ = (validPreset != SpatialViewPreset::Perspective);
    spatialEditing_ = snapshot.spatialEditing;
    syncSpatialPositionFromOrbit();
    if (spatialViewPresetChanged_)
        spatialViewPresetChanged_(spatialViewPreset_);
}
void EditorRenderContext::setColliderEditTarget(const Arc::Editor::ColliderEditTarget target)
{
    if (colliderEditTarget_ == target)
        return;
    colliderEditTarget_ = target;
    colliderHoveredHandleId_ = -1;
    colliderActiveHandleId_ = -1;
    colliderRotateMode_ = false;
    colliderRotStartDir_.reset();
    colliderRotAngleRad_.reset();
}

Arc::Rendering::ViewportId EditorRenderContext::attach(
    void* nativeWindow,
    const QSize pixelSize,
    const EditorViewportRole role)
{
    const Arc::Rendering::ViewportId viewport = renderer_.createViewWindow(
        nativeWindow,
        static_cast<std::uint32_t>(pixelSize.width()),
        static_cast<std::uint32_t>(pixelSize.height()));
    if (viewport != Arc::Rendering::invalidViewportId)
    {
        viewportRoles_.emplace(viewport, role);
        ++attachedViewCount_;
        frameTimer_->start();
    }
    return viewport;
}

void EditorRenderContext::detach(const Arc::Rendering::ViewportId viewport)
{
    if (viewport == Arc::Rendering::invalidViewportId)
    {
        return;
    }
    renderer_.destroyViewWindow(viewport);
    viewportRoles_.erase(viewport);
    gameViewportStats_.erase(viewport);
    submittedViewportDocs_.erase(viewport);
    attachedViewCount_ = qMax(0, attachedViewCount_ - 1);
    if (attachedViewCount_ == 0 && !settingsPlayback_)
    {
        frameTimer_->stop();
        frameClock_.invalidate();
    }
}

// Opening a document detaches both native views. Keep the same simulation clock
// for live scene settings, without submitting an empty render frame.
void EditorRenderContext::setSettingsPlayback(bool active)
{
    settingsPlayback_ = active;
    if (attachedViewCount_ != 0) return;
    if (active)
    {
        if (!frameTimer_->isActive()) frameTimer_->start();
    }
    else
    {
        frameTimer_->stop();
        frameClock_.invalidate();
    }
}

void EditorRenderContext::resize(
    const Arc::Rendering::ViewportId viewport,
    const QSize pixelSize)
{
    renderer_.resizeViewWindow(
        viewport,
        static_cast<std::uint32_t>(pixelSize.width()),
        static_cast<std::uint32_t>(pixelSize.height()));
}

bool EditorRenderContext::isInitialized() const noexcept
{
    return renderer_.isInitialized();
}

EditorRenderContext::GameViewportRuntimeStats EditorRenderContext::gameViewportRuntimeStats(
    const Arc::Rendering::ViewportId viewport) const
{
    if (const auto it = gameViewportStats_.find(viewport); it != gameViewportStats_.end())
        return it->second;
    return {};
}

void EditorRenderContext::setSceneCamera(const glm::vec2 center, const float height)
{
    sceneCameraCenter_ = center;
    sceneCameraHeight_ = qBound(0.25F, height, 1000.0F);
}

void EditorRenderContext::setSkinPoseOverride(
    const Arc::Core::Uuid entity,
    std::shared_ptr<const Arc::Animation::SkeletonPose> pose)
{
    if (!entity.isValid() || !pose || !services_.isEditing())
        return;
    skinPoseDocGen_ = services_.documentGeneration();
    skinPoseOverrides_.insert_or_assign(entity, std::move(pose));
}

void EditorRenderContext::clearSkinPoseOverride(const Arc::Core::Uuid entity)
{
    skinPoseOverrides_.erase(entity);
}

void EditorRenderContext::clearAllSkinPoseOverrides()
{
    skinPoseOverrides_.clear();
}

void EditorRenderContext::setCharacterPosePreview(
    const Arc::Core::Uuid owner,
    const Arc::Core::Uuid skeleton,
    std::vector<Arc::Animation::SkinPoseOverride> skinPoses,
    std::vector<Arc::Animation::CharacterPreviewJoint> joints,
    const bool showInViewport,
    std::function<void()> refreshCallback)
{
    if (!owner.isValid() || !skeleton.isValid() || !services_.isEditing())
        return;
    skinPoseDocGen_ = services_.documentGeneration();
    CharacterPoseBatch batch;
    batch.skinPoses = std::move(skinPoses);
    batch.joints = std::move(joints);
    batch.showInViewport = showInViewport;
    batch.refreshCallback = std::move(refreshCallback);
    const Arc::Scene::Entity ownerEnt{owner};
    if (services_.editScene().isAlive(ownerEnt))
        batch.lastOwnerWorld = services_.editScene().worldTransform(ownerEnt);
    characterPoseBatches_.insert_or_assign({owner, skeleton}, std::move(batch));
}

void EditorRenderContext::setCharacterSkeletonVisible(
    const Arc::Core::Uuid owner,
    const Arc::Core::Uuid skeleton,
    const bool showInViewport)
{
    if (const auto it = characterPoseBatches_.find({owner, skeleton}); it != characterPoseBatches_.end())
    {
        it->second.showInViewport = showInViewport;
        if (!showInViewport)
        {
            if (selectedPreviewJoint_ && selectedPreviewJoint_->owner == owner && selectedPreviewJoint_->skeleton == skeleton)
                selectedPreviewJoint_.reset();
            if (hoveredPreviewJoint_ && hoveredPreviewJoint_->owner == owner && hoveredPreviewJoint_->skeleton == skeleton)
                hoveredPreviewJoint_.reset();
        }
    }
}

bool EditorRenderContext::isCharacterSkeletonVisible(
    const Arc::Core::Uuid owner,
    const std::optional<Arc::Core::Uuid> skeleton) const noexcept
{
    if (skeleton.has_value())
    {
        const auto it = characterPoseBatches_.find({owner, *skeleton});
        return it != characterPoseBatches_.end() && it->second.showInViewport;
    }
    for (const auto& [key, batch] : characterPoseBatches_)
    {
        if (key.first == owner && batch.showInViewport)
            return true;
    }
    return false;
}

void EditorRenderContext::clearCharacterPosePreview(
    const Arc::Core::Uuid owner,
    const std::optional<Arc::Core::Uuid> skeleton)
{
    if (skeleton.has_value())
    {
        characterPoseBatches_.erase({owner, *skeleton});
        if (selectedPreviewJoint_ && selectedPreviewJoint_->owner == owner && selectedPreviewJoint_->skeleton == *skeleton)
            selectedPreviewJoint_.reset();
        if (hoveredPreviewJoint_ && hoveredPreviewJoint_->owner == owner && hoveredPreviewJoint_->skeleton == *skeleton)
            hoveredPreviewJoint_.reset();
        return;
    }
    std::erase_if(characterPoseBatches_, [owner](const auto& item) {
        return item.first.first == owner;
    });
    if (selectedPreviewJoint_ && selectedPreviewJoint_->owner == owner)
        selectedPreviewJoint_.reset();
    if (hoveredPreviewJoint_ && hoveredPreviewJoint_->owner == owner)
        hoveredPreviewJoint_.reset();
}

void EditorRenderContext::clearAllCharacterPosePreviews()
{
    characterPoseBatches_.clear();
    selectedPreviewJoint_.reset();
    hoveredPreviewJoint_.reset();
}

std::size_t EditorRenderContext::characterSkinPoseCount() const noexcept
{
    std::size_t total = 0;
    for (const auto& [key, batch] : characterPoseBatches_)
        total += batch.skinPoses.size();
    return total;
}

void EditorRenderContext::setSelectedPreviewJoint(
    const Arc::Core::Uuid owner,
    const Arc::Core::Uuid skeleton,
    const std::optional<std::uint32_t> node)
{
    if (!owner.isValid() || !skeleton.isValid() || !node.has_value())
    {
        selectedPreviewJoint_.reset();
        return;
    }
    selectedPreviewJoint_ = PreviewJointRef{owner, skeleton, *node};
}

void EditorRenderContext::setHoveredPreviewJoint(
    const Arc::Core::Uuid owner,
    const Arc::Core::Uuid skeleton,
    const std::optional<std::uint32_t> node)
{
    if (!owner.isValid() || !skeleton.isValid() || !node.has_value())
    {
        hoveredPreviewJoint_.reset();
        return;
    }
    hoveredPreviewJoint_ = PreviewJointRef{owner, skeleton, *node};
}

std::optional<Arc::Animation::CharacterPreviewJoint> EditorRenderContext::findPreviewJoint(
    const PreviewJointRef& ref) const
{
    const auto it = characterPoseBatches_.find({ref.owner, ref.skeleton});
    if (it == characterPoseBatches_.end() || !it->second.showInViewport)
        return std::nullopt;
    for (const auto& j : it->second.joints)
    {
        if (j.node == ref.node)
            return j;
    }
    return std::nullopt;
}

std::vector<std::pair<EditorRenderContext::PreviewJointRef, glm::vec3>> EditorRenderContext::visiblePreviewJoints() const
{
    std::vector<std::pair<PreviewJointRef, glm::vec3>> result;
    for (const auto& [key, batch] : characterPoseBatches_)
    {
        if (!batch.showInViewport)
            continue;
        for (const auto& j : batch.joints)
            result.push_back({PreviewJointRef{key.first, key.second, j.node}, glm::vec3(j.world[3])});
    }
    return result;
}

void EditorRenderContext::setSkinningNormalDebug(const bool enabled)
{
    skinningNormalDebug_ = enabled;
    renderer_.setSkinningNormalDebug(enabled);
}

bool EditorRenderContext::hasScenePhysicsDebugLinesNear(const glm::vec3 worldCenter, const float radius) const
{
    if (!physicsDebug_ || !debugJolt_ || radius < 0.0F)
        return false;
    const float radiusSq = radius * radius;
    for (const auto& line : lastSceneJoltDebugLines_)
    {
        const glm::vec3 df = line.from - worldCenter;
        if (glm::dot(df, df) <= radiusSq)
            return true;
        const glm::vec3 dt = line.to - worldCenter;
        if (glm::dot(dt, dt) <= radiusSq)
            return true;
    }
    return false;
}

bool EditorRenderContext::setAssetTexture(
    const Arc::Core::Uuid id,
    const QImage& source)
{
    if (!renderer_.isInitialized() || source.isNull())
        return false;
    const QImage image = source.convertToFormat(QImage::Format_RGBA8888);
    if (image.bytesPerLine() != image.width() * 4)
        return false;
    return renderer_.setTexture(
        id,
        static_cast<std::uint32_t>(image.width()),
        static_cast<std::uint32_t>(image.height()),
        std::span<const std::uint8_t>(
            image.constBits(), static_cast<std::size_t>(image.sizeInBytes())));
}

void EditorRenderContext::removeAssetTexture(const Arc::Core::Uuid id)
{
    renderer_.removeTexture(id);
}

bool EditorRenderContext::setAssetModel(const std::filesystem::path& cache)
{
    std::string error;auto model=Arc::Assets::loadModel(cache,error);
    if(!model){spdlog::warn("Model cache unavailable: {}",error);return false;}
    return setAssetModel(*model);
}

bool EditorRenderContext::setAssetModel(const Arc::Assets::ModelAsset& model)
{
    std::string error;
    auto placement=Arc::Assets::modelPrefab(model,error);
    return setPreparedAssetModel(model,placement?std::make_shared<const Arc::Scene::Prefab>(std::move(*placement)):nullptr);
}
bool EditorRenderContext::setPreparedAssetModel(const Arc::Assets::ModelAsset& model,
    std::shared_ptr<const Arc::Scene::Prefab> placement,
    std::shared_ptr<const Arc::Assets::PreparedModelImages> images)
{
    if(!(images?renderer_.setPreparedModel(model,std::move(images)):renderer_.setModel(model)))return false;
    std::string error;
    for(auto id:collisionOwners_[model.id])collisionMeshes_.erase(id);
    auto& collisionIds=collisionOwners_[model.id];collisionIds.clear();
    for(const auto& [id,mesh]:model.collisionMeshes)if(auto geometry=Arc::Assets::collisionGeometry(model,id,error)){
        collisionMeshes_[id]=std::move(geometry);collisionIds.push_back(id);}
    if(placement)modelPlacements_.insert_or_assign(model.id,std::move(placement));
    else modelPlacements_.erase(model.id);
    for(auto mesh:modelMeshes_[model.id])bounds_.erase(mesh);
    auto& ids=modelMeshes_[model.id];ids.clear();
    for(const auto& mesh:model.meshes){bounds_[mesh.id]=mesh.bounds;ids.push_back(mesh.id);}
    for(auto sm:modelSkinnedMeshes_[model.id])skinnedBaseMeshes_.erase(sm);
    auto& smIds=modelSkinnedMeshes_[model.id];smIds.clear();
    for(const auto& sm:model.skinnedMeshes){skinnedBaseMeshes_[sm.id]=sm.mesh;smIds.push_back(sm.id);}
    submittedViewportDocs_.clear();
    clearAllCharacterPosePreviews();
    invalidatePhysicsDebugCache();
    return true;
}
std::optional<Arc::Scene::Prefab> EditorRenderContext::modelPlacement(Arc::Core::Uuid id) const
{
    const auto found=modelPlacements_.find(id);
    return found==modelPlacements_.end()?std::nullopt:std::optional<Arc::Scene::Prefab>(*found->second);
}
void EditorRenderContext::removeAssetModel(Arc::Core::Uuid id)
{
    for(auto collision:collisionOwners_[id])collisionMeshes_.erase(collision);collisionOwners_.erase(id);
    modelPlacements_.erase(id);renderer_.removeModel(id);for(auto mesh:modelMeshes_[id])bounds_.erase(mesh);modelMeshes_.erase(id);
    for(auto sm:modelSkinnedMeshes_[id])skinnedBaseMeshes_.erase(sm);modelSkinnedMeshes_.erase(id);
    submittedViewportDocs_.clear();
    clearAllCharacterPosePreviews();
    invalidatePhysicsDebugCache();
}
std::optional<Arc::Assets::ModelBounds> EditorRenderContext::meshBounds(Arc::Core::Uuid mesh) const
{
    if (const auto* builtin = Arc::Assets::builtinPrimitiveMesh(mesh)) return builtin->bounds;
    const auto found=bounds_.find(mesh);if(found==bounds_.end())return {};return found->second;
}
std::optional<Arc::Rendering::MeshBoundsSnapshot> EditorRenderContext::referenceMeshBounds(
    const Arc::Core::Uuid mesh,
    const glm::mat4& entityWorld) const
{
    // Builtins have CPU geometry even before their first lazy GPU upload.
    if (const auto* builtin = Arc::Assets::builtinPrimitiveMesh(mesh)) {
        if (const auto world = Arc::Rendering::transformedMeshBounds(builtin->bounds, entityWorld))
            return Arc::Rendering::MeshBoundsSnapshot{Arc::Assets::builtinPrimitiveModel().id, mesh,
                builtin->bounds, entityWorld, *world};
        return std::nullopt;
    }
    if (!mesh.isValid() || !renderer_.isInitialized())
        return std::nullopt;
    return renderer_.referenceMeshBounds(mesh, entityWorld);
}
std::optional<Arc::Rendering::MeshBoundsSnapshot> EditorRenderContext::submittedMeshBounds(
    const Arc::Rendering::ViewportId viewport,
    const Arc::Core::Uuid entity) const
{
    if (viewport == Arc::Rendering::invalidViewportId || !entity.isValid() || !renderer_.isInitialized())
        return std::nullopt;
    const auto it = submittedViewportDocs_.find(viewport);
    if (it == submittedViewportDocs_.end()
        || it->second.first != services_.documentId()
        || it->second.second != services_.documentGeneration())
    {
        return std::nullopt;
    }
    return renderer_.submittedMeshBounds(viewport, entity);
}
bool EditorRenderContext::meshSnapshotMatches(
    const Arc::Rendering::MeshBoundsSnapshot& snapshot,
    const Arc::Core::Uuid meshAsset) const
{
    if (snapshot.mesh == meshAsset)
        return true;
    if (const auto it = skinnedBaseMeshes_.find(meshAsset); it != skinnedBaseMeshes_.end())
        return snapshot.mesh == it->second;
    return false;
}
void EditorRenderContext::focusBounds(const Arc::Assets::ModelBounds& bounds)
{
    const auto center=(bounds.minimum+bounds.maximum)*0.5F;
    const float radius=std::max(0.25F,glm::length(bounds.maximum-bounds.minimum)*0.5F);
    if(!std::isfinite(radius)||!std::isfinite(center.x)||!std::isfinite(center.y)||!std::isfinite(center.z)){spdlog::warn("Model bounds are too large to focus");return;}
    spatialPivot_=center;
    spatialDistance_=std::clamp(radius*3.0F,0.25F,1000.0F);
    syncSpatialPositionFromOrbit();
    sceneCameraCenter_=glm::vec2(center);sceneCameraHeight_=std::clamp(radius*3.0F,0.25F,1000.0F);
}

std::optional<Arc::Rendering::MeshBoundsSnapshot> EditorRenderContext::pickMesh(
    Arc::Rendering::ViewportId viewport, Arc::Core::Uuid id) const
{
    const auto& scene = services_.editScene();
    const Arc::Scene::Entity entity{id};
    using Mesh = Arc::Scene::MeshRendererComponent;
    if (!scene.isAlive(entity) || !scene.hasComponent<Mesh>(entity)) return {};
    auto snapshot = submittedMeshBounds(viewport, id);
    const auto& mesh = scene.getComponent<Mesh>(entity);
    if (!mesh.enabled || !snapshot || !meshSnapshotMatches(*snapshot, mesh.meshAsset)) return {};
    return snapshot;
}
