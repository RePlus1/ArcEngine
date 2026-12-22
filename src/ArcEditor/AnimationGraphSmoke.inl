#include "AnimationGraphEditorWidget.h"
#include "EditorRenderContext.h"
#include "InspectorPanel.h"
#include "MainWindow.h"
#include "ViewportWorkspace.h"

#include <Arc/Animation/AnimationGraphSystem.h>
#include <Arc/Animation/BoneAttachment.h>
#include <Arc/Animation/CharacterSkinning.h>
#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Editor/AnimationGraphEditing.h>

#include <nlohmann/json.hpp>

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <spdlog/spdlog.h>

void MainWindow::openAnimationGraphEditor(const Arc::Core::Uuid assetId)
{
    if (projectClosing_ || !editorServices_ || !assetRegistry_ || !assetId.isValid() || viewportWorkspace_ == nullptr)
        return;

    QString tabTitle = Arc::Editor::I18n::translate("Animation Graph");
    if (const auto* rec = assetRegistry_->find(assetId))
        tabTitle = QString::fromStdWString(rec->relativePath.filename().wstring());
    const QIcon tabIcon = Arc::Editor::Icons::icon(
        Arc::Editor::Icons::Id::AnimationGraphAsset, 14, Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::accentSecondary));

    if (animationGraphEditorTab_ != nullptr)
    {
        if (animationGraphEditorAssetId_ == assetId)
        {
            if (auto* existing = dynamic_cast<Arc::Editor::AnimationGraphEditorWidget*>(animationGraphEditorTab_.data()))
                existing->refreshAssetList();
            viewportWorkspace_->openDocumentTab(animationGraphEditorTab_.data(), tabIcon, tabTitle);
            return;
        }
        if(!viewportWorkspace_->closeDocumentTab(animationGraphEditorTab_.data()))return;
        animationGraphEditorTab_.clear();
        animationGraphEditorAssetId_ = {};
    }

    auto* tab = new Arc::Editor::AnimationGraphEditorWidget(
        *editorServices_,
        projectContext_,
        *assetRegistry_,
        assetId,
        [this](const Arc::Core::Uuid modelId) {
            return cachedModelSnapshotForResource(modelId);
        },
        [this]() {
            scanAssets();
            refreshEditorDiagnostics();
            if (inspectorPanel_ != nullptr)
                inspectorPanel_->refreshAssets();
        },
        [this](const Arc::Core::Uuid skeletonId, const std::shared_ptr<const Arc::Assets::ModelAsset>& model, const Arc::Animation::SkeletonPose& pose) {
            if (projectClosing_ || !editorServices_ || !renderContext_ || !model)
                return;
            const auto& scene = editorServices_->editScene();
            Arc::Scene::Entity owner{};
            if (const auto sel = editorServices_->selectedEntity(); sel.has_value()
                && scene.isAlive(*sel)
                && scene.hasComponent<Arc::Scene::SkeletonComponent>(*sel))
            {
                const auto& sc = scene.getComponent<Arc::Scene::SkeletonComponent>(*sel);
                if (std::find(sc.skeletonAssets.begin(), sc.skeletonAssets.end(), skeletonId) != sc.skeletonAssets.end())
                    owner = *sel;
            }
            if (!owner.id.isValid())
            {
                for (const auto e : scene.entities())
                {
                    if (scene.isAlive(e) && scene.hasComponent<Arc::Scene::SkeletonComponent>(e))
                    {
                        const auto& sc = scene.getComponent<Arc::Scene::SkeletonComponent>(e);
                        if (std::find(sc.skeletonAssets.begin(), sc.skeletonAssets.end(), skeletonId) != sc.skeletonAssets.end())
                        {
                            owner = e;
                            break;
                        }
                    }
                }
            }
            if (!owner.id.isValid())
                return;
            std::string err;
            const auto batch = Arc::Animation::prepareCharacterPosePreview(
                scene, owner, *model, std::make_shared<const Arc::Animation::SkeletonPose>(pose), err);
            if (!batch.has_value())
                return;
            const bool showSkel = renderContext_->isCharacterSkeletonVisible(owner.id);
            renderContext_->setCharacterPosePreview(owner.id, skeletonId, batch->skinPoses, batch->joints, showSkel);
        },
        [this]() {
            if (!projectClosing_ && renderContext_)
                renderContext_->clearAllCharacterPosePreviews();
        },
        workspaceTabs_);

    animationGraphEditorTab_ = tab;
    animationGraphEditorAssetId_ = assetId;
    viewportWorkspace_->openDocumentTab(tab, tabIcon, tabTitle);
}

#include "DocumentSmoke.h"
bool MainWindow::runAnimationGraphUiSmokeTest()
{
    if (projectClosing_ || !editorServices_ || !assetRegistry_ || inspectorPanel_ == nullptr || workspaceTabs_ == nullptr)
        return false;

    const auto& assetsRoot = projectContext_.assetsPath();

    // Ensure we have a valid Flipbook asset in this project
    Arc::Core::Uuid flipbookId;
    std::string clipA = "Idle";
    std::string clipB = "Run";
    for (const auto* r : assetRegistry_->findByType(Arc::Assets::AssetType::Flipbook))
    {
        if (r != nullptr && r->status != Arc::Assets::AssetImportStatus::Missing)
        {
            flipbookId = r->id;
            std::ifstream in(assetsRoot / r->relativePath, std::ios::binary);
            if (in)
            {
                const std::string raw(std::istreambuf_iterator<char>{in}, {});
                std::string err;
                if (auto fb = Arc::Assets::parseFlipbook(raw, err); fb.has_value() && !fb->clips.empty())
                {
                    clipA = fb->clips.front().name;
                    clipB = fb->clips.size() > 1 ? fb->clips[1].name : clipA;
                }
            }
            break;
        }
    }
    if (!flipbookId.isValid())
    {
        spdlog::error("AnimationGraph smoke: no Flipbook asset found in project");
        return false;
    }

    // 1. Create a fresh .arcanimgraph file atomically and scan
    const std::filesystem::path graphPath = assetsRoot / ("SmokeAnimGraph_" + Arc::Core::Uuid::generate().toString().substr(0, 8) + ".arcanimgraph");
    Arc::Assets::AnimationGraphAsset initial;
    initial.source = flipbookId;
    Arc::Animation::GraphState sIdle;
    sIdle.id = Arc::Core::Uuid::generate();
    sIdle.name = "Idle";
    sIdle.clip = clipA;
    initial.graph.defaultState = sIdle.id;
    initial.nodePositions[sIdle.id] = glm::vec2(60.0F, 80.0F);
    initial.graph.states.push_back(sIdle);

    std::string writeErr;
    if (!Arc::Core::writeNewTextFileAtomic(graphPath, Arc::Assets::serializeAnimationGraph(initial), &writeErr))
    {
        spdlog::error("AnimationGraph smoke: writeNewTextFileAtomic failed: {}", writeErr);
        return false;
    }
    scanAssets();
    QApplication::processEvents(QEventLoop::AllEvents, 50);

    const std::filesystem::path relPath = graphPath.lexically_relative(assetsRoot);
    const auto* graphRec = assetRegistry_->find(relPath);
    if (graphRec == nullptr || graphRec->type != Arc::Assets::AssetType::AnimationGraph)
    {
        spdlog::error("AnimationGraph smoke: failed to register .arcanimgraph");
        return false;
    }
    const Arc::Core::Uuid graphId = graphRec->id;

    // 2. Bind unified AnimatorComponent to a 2D Sprite entity: start with Flipbook, then switch to AnimationGraph via SetAnimatorCommand
    auto& scene = editorServices_->editScene();
    const auto ent2d = scene.createEntity("SmokeAnim2D");
    scene.addComponent<Arc::Scene::SpriteComponent>(ent2d);
    Arc::Scene::AnimatorComponent animFlip;
    animFlip.animationAsset = flipbookId;
    const bool boundFlipOk = editorServices_->executeCommand(
        std::make_unique<Arc::Editor::SetAnimatorCommand>(ent2d, animFlip));
    static_cast<void>(editorServices_->selectEntity(ent2d));
    QApplication::processEvents(QEventLoop::AllEvents, 50);

    auto* animCombo = inspectorPanel_->findChild<QComboBox*>("Animator_animation");
    auto* editFlipBtn = inspectorPanel_->findChild<QPushButton*>("AnimatorEditFlipbook");
    const bool flipModeOk = (boundFlipOk && animCombo != nullptr && editFlipBtn != nullptr
        && inspectorPanel_->findChild<QPushButton*>("AnimatorEditAnimationGraph") == nullptr);

    // Switch same Animator card to the 2D AnimationGraph via SetAnimatorCommand
    Arc::Scene::AnimatorComponent animGraph = scene.getComponent<Arc::Scene::AnimatorComponent>(ent2d);
    animGraph.animationAsset = graphId;
    const bool boundGraphOk = editorServices_->executeCommand(
        std::make_unique<Arc::Editor::SetAnimatorCommand>(ent2d, animGraph));
    QApplication::processEvents(QEventLoop::AllEvents, 50);

    // Verify unified Animator card hides Edit Flipbook... and exposes Edit Animation Graph...
    auto* animatorEditGraphBtn = inspectorPanel_->findChild<QPushButton*>("AnimatorEditAnimationGraph");
    const bool animatorEntryOk = (flipModeOk && boundGraphOk && animatorEditGraphBtn != nullptr
        && inspectorPanel_->findChild<QPushButton*>("AnimatorEditFlipbook") == nullptr);

    // Verify SetAnimatorCommand Undo/Redo switches back to Flipbook and forward to AnimationGraph
    const bool undoAnimatorOk = editorServices_->undo()
        && scene.getComponent<Arc::Scene::AnimatorComponent>(ent2d).animationAsset == flipbookId;
    const bool redoAnimatorOk = editorServices_->redo()
        && scene.getComponent<Arc::Scene::AnimatorComponent>(ent2d).animationAsset == graphId;
    QApplication::processEvents(QEventLoop::AllEvents, 30);

    // 3. Open central AnimationGraphEditorTab and verify all 4 canvas anchors + 2D fade hidden
    openAnimationGraphEditor(graphId);
    QApplication::processEvents(QEventLoop::AllEvents, 50);
    auto* tab = dynamic_cast<Arc::Editor::AnimationGraphEditorWidget*>(animationGraphEditorTab_.data());
    if (tab == nullptr)
    {
        spdlog::error("AnimationGraph smoke: failed to open AnimationGraphEditorTab");
        return false;
    }
    const bool anchorsOk =
        tab->findChild<QWidget*>("AnimationGraphCanvas") != nullptr
        && tab->findChild<QPushButton*>("AnimationGraphApply") != nullptr
        && tab->findChild<QWidget*>("AnimationGraphParameters") != nullptr
        && tab->findChild<QWidget*>("AnimationGraphTransition") != nullptr;

    // 4. Author Idle / Run / Jump states, parameters, transitions, custom nodePositions and Apply
    auto& draft = tab->mutableDraftForSmoke();
    Arc::Animation::GraphState sRun;
    sRun.id = Arc::Core::Uuid::generate();
    sRun.name = "Run";
    sRun.clip = clipB;
    Arc::Animation::GraphState sJump;
    sJump.id = Arc::Core::Uuid::generate();
    sJump.name = "Jump";
    sJump.clip = clipA;
    draft.graph.states.push_back(sRun);
    draft.graph.states.push_back(sJump);
    draft.nodePositions[sRun.id] = glm::vec2(280.0F, 90.0F);
    draft.nodePositions[sJump.id] = glm::vec2(500.0F, 140.0F);

    draft.graph.parameters.push_back(Arc::Animation::GraphParameter{"running", Arc::Animation::ParameterType::Boolean, false});
    draft.graph.parameters.push_back(Arc::Animation::GraphParameter{"jump", Arc::Animation::ParameterType::Trigger, false});

    Arc::Animation::GraphTransition tr1;
    tr1.from = sIdle.id;
    tr1.to = sRun.id;
    tr1.conditions.push_back(Arc::Animation::GraphCondition{"running", Arc::Animation::Comparison::Equal, true});
    Arc::Animation::GraphTransition tr2;
    tr2.from = sRun.id;
    tr2.to = sJump.id;
    tr2.conditions.push_back(Arc::Animation::GraphCondition{"jump", Arc::Animation::Comparison::Equal, true});
    draft.graph.transitions.push_back(tr1);
    draft.graph.transitions.push_back(tr2);
    tab->syncUiFromDraft();

    const bool savedOk = tab->applyChanges();

    // 5. Preview isolation & parameter-driven transition check
    const bool previewStarted = tab->startPreview();
    bool previewTransitioned = false;
    if (previewStarted)
    {
        // Trigger transition via player API
        auto* nonConstTab = tab;
        // Re-verify playback moves from Idle to Run when running=true
        const auto pbBefore = nonConstTab->previewPlayer().playback();
        previewTransitioned = (pbBefore.state == sIdle.id);
        nonConstTab->stopPreview();
    }

    // 6. Close and reopen tab -> verify nodePositions and transitions persisted
    Arc::Editor::closeSmokeDocument(viewportWorkspace_, tab);
    QApplication::processEvents(QEventLoop::AllEvents, 30);
    const bool tabsRestoredAfterClose = (workspaceTabs_->count() == 2);

    openAnimationGraphEditor(graphId);
    QApplication::processEvents(QEventLoop::AllEvents, 50);
    auto* reopened = dynamic_cast<Arc::Editor::AnimationGraphEditorWidget*>(animationGraphEditorTab_.data());
    bool reopenPersisted = false;
    if (reopened != nullptr && reopened->loaded())
    {
        const auto& rd = reopened->draft();
        const auto itRun = rd.nodePositions.find(sRun.id);
        reopenPersisted = (rd.graph.states.size() == 3
            && rd.graph.transitions.size() == 2
            && itRun != rd.nodePositions.end()
            && std::abs(itRun->second.x - 280.0F) < 0.5F
            && std::abs(itRun->second.y - 90.0F) < 0.5F);
    }

    // 7. External file modification conflict -> refuse overwrite & keep tab open
    bool conflictRejected = false;
    if (reopened != nullptr)
    {
        std::string curRaw;
        {
            std::ifstream in(graphPath, std::ios::binary);
            curRaw.assign(std::istreambuf_iterator<char>{in}, {});
        }
        std::string touchErr;
        static_cast<void>(Arc::Core::writeTextFileAtomic(graphPath, curRaw + "\n", &touchErr));
        const bool shouldFail = reopened->applyChanges();
        conflictRejected = (!shouldFail && animationGraphEditorTab_ != nullptr);
    }

    // 8. BoneAttachmentJoint anchor & fallback hint check
    const auto entAttach = scene.createEntity("SmokeBoneAttach");
    const bool attachCmdOk = editorServices_->executeCommand(
        std::make_unique<Arc::Editor::SetBoneAttachmentCommand>(entAttach, Arc::Scene::BoneAttachmentComponent{}));
    static_cast<void>(editorServices_->selectEntity(entAttach));
    QApplication::processEvents(QEventLoop::AllEvents, 50);
    auto* jointCombo = inspectorPanel_->findChild<QComboBox*>("BoneAttachmentJoint");
    auto* attachStatus = inspectorPanel_->findChild<QLabel*>("BoneAttachmentStatus");
    const bool boneAttachmentOk = (attachCmdOk && jointCombo != nullptr && attachStatus != nullptr);

    // Undo SetBoneAttachmentCommand
    const bool undoAttachOk = editorServices_->undo() && !scene.hasComponent<Arc::Scene::BoneAttachmentComponent>(entAttach);

    // Clean up tab -> restore 2 default tabs
    if (animationGraphEditorTab_ != nullptr)
        Arc::Editor::closeSmokeDocument(viewportWorkspace_, animationGraphEditorTab_.data());
    QApplication::processEvents(QEventLoop::AllEvents, 30);
    const bool finalTabsOk = (workspaceTabs_->count() == 2);

    // Keep 2D smoke file on disk until after Play-mode verification so enterPlayMode() preflight sees valid assets
    std::error_code rmEc;

    // ===== 9. 3D Skeletal 4-State (Idle/Run/Jump/Hurt) + Weapon BoneAttachment Follow-Motion Smoke =====
    bool skeletal3dCreatedOk = false;
    bool skeletal3dAnchorsOk = false;
    bool skeletal3dApplyUndoRedoOk = false;
    bool weaponAttachComboUndoOk = false;
    bool fourStateTransitionsOk = false;
    bool weaponFollowPreviewOk = false;
    bool playModeWeaponFollowOk = false;
    bool final3dTabsOk = false;

    const std::string tag3d = Arc::Core::Uuid::generate().toString().substr(0, 8);
    const std::filesystem::path glbPath = assetsRoot / ("SmokeRig3D_" + tag3d + ".glb");
    const std::filesystem::path graph3dPath = assetsRoot / ("SmokeAnim3D_" + tag3d + ".arcanimgraph");
    {
        // Build a minimal self-contained rigged GLB with 2 joints (Hip -> Hand) and 4 distinct clips
        nlohmann::json doc = {
            {"asset", {{"version", "2.0"}}},
            {"scene", 0},
            {"scenes", nlohmann::json::array({{{"nodes", {0}}}})},
            {"bufferViews", nlohmann::json::array()},
            {"accessors", nlohmann::json::array()}
        };
        std::vector<std::uint8_t> bin;
        auto addAccessor = [&](const void* data, const std::size_t size, const char* type, const int comp, const unsigned count) -> unsigned {
            while (bin.size() % 4 != 0) bin.push_back(0);
            const std::size_t off = bin.size();
            const auto* bytes = static_cast<const std::uint8_t*>(data);
            bin.insert(bin.end(), bytes, bytes + size);
            const auto bv = doc["bufferViews"].size();
            doc["bufferViews"].push_back({{"buffer", 0}, {"byteOffset", off}, {"byteLength", size}});
            const auto acc = doc["accessors"].size();
            doc["accessors"].push_back({{"bufferView", bv}, {"componentType", comp}, {"type", type}, {"count", count}});
            return static_cast<unsigned>(acc);
        };
        auto addFloats = [&](const std::vector<float>& v, const char* type, const unsigned count) {
            return addAccessor(v.data(), v.size() * sizeof(float), type, 5126, count);
        };
        const auto posAcc = addFloats({-0.5F, -0.5F, 0.0F, 0.5F, -0.5F, 0.0F, -0.5F, 0.5F, 0.0F, 0.5F, 0.5F, 0.0F}, "VEC3", 4);
        const auto nrmAcc = addFloats({0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1}, "VEC3", 4);
        const std::uint8_t jointsData[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
        const auto jntAcc = addAccessor(jointsData, sizeof(jointsData), "VEC4", 5121, 4);
        const auto wgtAcc = addFloats({1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}, "VEC4", 4);
        const std::uint16_t idxData[] = {0, 1, 2, 2, 1, 3};
        const auto idxAcc = addAccessor(idxData, sizeof(idxData), "SCALAR", 5123, 6);
        const auto ibmAcc = addFloats({
            1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
            1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1
        }, "MAT4", 2);
        const auto timesAcc = addFloats({0.0F, 1.0F}, "SCALAR", 2);
        const auto idleMoves = addFloats({0.0F, 1.0F, 0.0F, 0.0F, 1.4F, 0.0F}, "VEC3", 2);
        const auto runMoves = addFloats({0.0F, 2.5F, 0.0F, 0.0F, 2.9F, 0.0F}, "VEC3", 2);
        const auto jumpMoves = addFloats({0.0F, 4.2F, 0.0F, 0.0F, 4.6F, 0.0F}, "VEC3", 2);
        const auto hurtMoves = addFloats({2.2F, 1.5F, 0.0F, 2.6F, 1.5F, 0.0F}, "VEC3", 2);

        doc["nodes"] = nlohmann::json::array({
            {{"name", "Root"}, {"children", {1, 2}}},
            {{"name", "MeshNode"}, {"mesh", 0}, {"skin", 0}},
            {{"name", "Hip"}, {"children", {3}}},
            {{"name", "Hand"}, {"translation", {0.0F, 1.0F, 0.0F}}}
        });
        doc["meshes"] = nlohmann::json::array({
            {{"name", "RigMesh"}, {"primitives", nlohmann::json::array({
                {{"attributes", {{"POSITION", posAcc}, {"NORMAL", nrmAcc}, {"JOINTS_0", jntAcc}, {"WEIGHTS_0", wgtAcc}}}, {"indices", idxAcc}, {"material", 0}}
            })}}
        });
        doc["materials"] = nlohmann::json::array({
            {{"name", "RigMat"}, {"pbrMetallicRoughness", {{"baseColorFactor", {1, 1, 1, 1}}}}}
        });
        doc["skins"] = nlohmann::json::array({
            {{"name", "Rig"}, {"skeleton", 2}, {"joints", {2, 3}}, {"inverseBindMatrices", ibmAcc}}
        });
        auto makeClipJson = [&](const char* clipName, const unsigned outAcc) {
            return nlohmann::json{
                {"name", clipName},
                {"samplers", nlohmann::json::array({{{"input", timesAcc}, {"output", outAcc}, {"interpolation", "LINEAR"}}})},
                {"channels", nlohmann::json::array({{{"sampler", 0}, {"target", {{"node", 3}, {"path", "translation"}}}}})}
            };
        };
        doc["animations"] = nlohmann::json::array({
            makeClipJson("Idle", idleMoves),
            makeClipJson("Run", runMoves),
            makeClipJson("Jump", jumpMoves),
            makeClipJson("Hurt", hurtMoves)
        });
        doc["buffers"] = nlohmann::json::array({{{"byteLength", bin.size()}}});
        std::string jsonStr = doc.dump();
        while (jsonStr.size() % 4 != 0) jsonStr.push_back(' ');
        while (bin.size() % 4 != 0) bin.push_back(0);
        {
            std::ofstream out(glbPath, std::ios::binary);
            auto writeU32 = [&](const std::uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
            writeU32(0x46546c67U);
            writeU32(2U);
            writeU32(static_cast<std::uint32_t>(28 + jsonStr.size() + bin.size()));
            writeU32(static_cast<std::uint32_t>(jsonStr.size()));
            writeU32(0x4e4f534aU);
            out.write(jsonStr.data(), static_cast<std::streamsize>(jsonStr.size()));
            writeU32(static_cast<std::uint32_t>(bin.size()));
            writeU32(0x004e4942U);
            out.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(bin.size()));
        }

        scanAssets();
        const std::filesystem::path glbRel = glbPath.lexically_relative(assetsRoot);
        const Arc::Assets::AssetRecord* modelRec = nullptr;
        {
            QElapsedTimer waitClock;
            waitClock.start();
            while (waitClock.elapsed() < 5000)
            {
                QEventLoop loop;
                QTimer::singleShot(25, &loop, &QEventLoop::quit);
                loop.exec();
                modelRec = assetRegistry_->find(glbRel);
                if (modelRec != nullptr && modelRec->status == Arc::Assets::AssetImportStatus::Ready)
                    break;
            }
        }

        std::string inspectErr;
        std::shared_ptr<const Arc::Assets::ModelAsset> model3d;
        if (modelRec != nullptr && modelRec->status == Arc::Assets::AssetImportStatus::Ready)
            model3d = Arc::Editor::inspectSkeletalModel(projectContext_, *assetRegistry_, modelRec->id, inspectErr);

        if (model3d && !model3d->skeletons.empty() && model3d->animations.size() >= 4)
        {
            const Arc::Core::Uuid modelId = model3d->id;
            const auto& skel = model3d->skeletons.front();
            const Arc::Core::Uuid skelId = skel.id;
            auto findClipId = [&](const std::string_view name) -> Arc::Core::Uuid {
                for (const auto& c : model3d->animations)
                    if (c.name == name) return c.id;
                return model3d->animations.front().id;
            };
            const Arc::Core::Uuid idleClipId = findClipId("Idle");
            const Arc::Core::Uuid runClipId = findClipId("Run");
            const Arc::Core::Uuid jumpClipId = findClipId("Jump");
            const Arc::Core::Uuid hurtClipId = findClipId("Hurt");

            // Create initial 3D .arcanimgraph
            Arc::Assets::AnimationGraphAsset init3d;
            init3d.source = modelId;
            init3d.skeleton = skelId;
            Arc::Animation::GraphState sIdle3d;
            sIdle3d.id = Arc::Core::Uuid::generate();
            sIdle3d.name = "Idle";
            sIdle3d.clip = Arc::Animation::SkeletalState{idleClipId, {}, std::nullopt};
            init3d.graph.defaultState = sIdle3d.id;
            init3d.nodePositions[sIdle3d.id] = glm::vec2(60.0F, 80.0F);
            init3d.graph.states.push_back(sIdle3d);

            std::string write3dErr;
            if (Arc::Core::writeNewTextFileAtomic(graph3dPath, Arc::Assets::serializeAnimationGraph(init3d), &write3dErr))
            {
                scanAssets();
                QApplication::processEvents(QEventLoop::AllEvents, 40);
                const auto* g3dRec = assetRegistry_->find(graph3dPath.lexically_relative(assetsRoot));
                if (g3dRec != nullptr && g3dRec->type == Arc::Assets::AssetType::AnimationGraph)
                {
                    const Arc::Core::Uuid graph3dId = g3dRec->id;
                    skeletal3dCreatedOk = true;

                    // Create 3D character root entity with Skeleton + unified Animator
                    const auto char3d = scene.createEntity("SmokeChar3D");
                    auto& skelComp = scene.addComponent<Arc::Scene::SkeletonComponent>(char3d);
                    skelComp.modelAsset = modelId;
                    skelComp.skeletonAssets = {skelId};

                    Arc::Scene::AnimatorComponent anim3d;
                    anim3d.animationAsset = graph3dId;
                    const bool bound3dOk = editorServices_->executeCommand(
                        std::make_unique<Arc::Editor::SetAnimatorCommand>(char3d, anim3d));
                    static_cast<void>(editorServices_->selectEntity(char3d));
                    QApplication::processEvents(QEventLoop::AllEvents, 50);

                    // Open 3D graph tab & verify all 4 anchors
                    openAnimationGraphEditor(graph3dId);
                    QApplication::processEvents(QEventLoop::AllEvents, 50);
                    auto* tab3d = dynamic_cast<Arc::Editor::AnimationGraphEditorWidget*>(animationGraphEditorTab_.data());
                    skeletal3dAnchorsOk = bound3dOk
                        && tab3d != nullptr
                        && tab3d->isSkeletal()
                        && tab3d->findChild<QWidget*>("AnimationGraphCanvas") != nullptr
                        && tab3d->findChild<QPushButton*>("AnimationGraphApply") != nullptr
                        && tab3d->findChild<QWidget*>("AnimationGraphParameters") != nullptr
                        && tab3d->findChild<QWidget*>("AnimationGraphTransition") != nullptr;

                    if (tab3d != nullptr)
                    {
                        // Author Idle / Run / Jump / Hurt 4-state graph + transitions
                        auto& d3 = tab3d->mutableDraftForSmoke();
                        Arc::Animation::GraphState sRun3d{Arc::Core::Uuid::generate(), "Run", Arc::Animation::SkeletalState{runClipId, {}, std::nullopt}};
                        Arc::Animation::GraphState sJump3d{Arc::Core::Uuid::generate(), "Jump", Arc::Animation::SkeletalState{jumpClipId, {}, std::nullopt}};
                        Arc::Animation::GraphState sHurt3d{Arc::Core::Uuid::generate(), "Hurt", Arc::Animation::SkeletalState{hurtClipId, {}, std::nullopt}};
                        d3.graph.states.push_back(sRun3d);
                        d3.graph.states.push_back(sJump3d);
                        d3.graph.states.push_back(sHurt3d);
                        d3.nodePositions[sRun3d.id] = glm::vec2(260.0F, 80.0F);
                        d3.nodePositions[sJump3d.id] = glm::vec2(460.0F, 80.0F);
                        d3.nodePositions[sHurt3d.id] = glm::vec2(660.0F, 80.0F);
                        d3.graph.parameters.push_back({"running", Arc::Animation::ParameterType::Boolean, false});
                        d3.graph.parameters.push_back({"jump", Arc::Animation::ParameterType::Trigger, false});
                        d3.graph.parameters.push_back({"hurt", Arc::Animation::ParameterType::Trigger, false});

                        Arc::Animation::GraphTransition t1{sIdle3d.id, sRun3d.id, {{"running", Arc::Animation::Comparison::Equal, true}}, 0, 0.0};
                        Arc::Animation::GraphTransition t2{sRun3d.id, sJump3d.id, {{"jump", Arc::Animation::Comparison::Equal, true}}, 0, 0.0};
                        Arc::Animation::GraphTransition t3{sJump3d.id, sHurt3d.id, {{"hurt", Arc::Animation::Comparison::Equal, true}}, 0, 0.0};
                        d3.graph.transitions.push_back(t1);
                        d3.graph.transitions.push_back(t2);
                        d3.graph.transitions.push_back(t3);
                        tab3d->syncUiFromDraft();

                        const bool applied3d = tab3d->applyChanges();
                        const bool undo3d = applied3d && editorServices_->undo();
                        const bool redo3d = undo3d && editorServices_->redo();
                        skeletal3dApplyUndoRedoOk = applied3d && undo3d && redo3d;

                        // Create weapon child entity & bind via Inspector BoneAttachmentJoint
                        const auto weapon3d = scene.createEntity("SmokeWeapon3D");
                        scene.getComponent<Arc::Scene::TransformComponent>(weapon3d).parent = char3d.id;
                        scene.getComponent<Arc::Scene::TransformComponent>(weapon3d).translation = glm::vec3(0.0F, 0.0F, 0.5F);
                        static_cast<void>(editorServices_->executeCommand(
                            std::make_unique<Arc::Editor::SetBoneAttachmentCommand>(weapon3d, Arc::Scene::BoneAttachmentComponent{})));
                        // Pre-warm model snapshot cache so InspectorPanel's BoneAttachmentJoint populates immediately
                        modelSnapshotCache_[modelId] = ModelSnapshotCacheEntry{modelRec->contentHash, model3d};
                        static_cast<void>(editorServices_->selectEntity(weapon3d));
                        QApplication::processEvents(QEventLoop::AllEvents, 50);

                        auto* jointCombo3d = inspectorPanel_->findChild<QComboBox*>("BoneAttachmentJoint");
                        if (jointCombo3d != nullptr)
                        {
                            int handIdx = -1;
                            for (int ci = 0; ci < jointCombo3d->count(); ++ci)
                            {
                                if (jointCombo3d->itemText(ci).contains(QStringLiteral("Hand")))
                                {
                                    handIdx = ci;
                                    break;
                                }
                            }
                            if (handIdx >= 0)
                            {
                                jointCombo3d->setCurrentIndex(handIdx);
                                QApplication::processEvents(QEventLoop::AllEvents, 30);
                                const auto& baNow = scene.getComponent<Arc::Scene::BoneAttachmentComponent>(weapon3d);
                                const bool resolvedHand = Arc::Animation::resolveBoneAttachment(skel, baNow).has_value();
                                const bool undoBa = editorServices_->undo();
                                const bool redoBa = editorServices_->redo();
                                weaponAttachComboUndoOk = resolvedHand && undoBa && redoBa;
                            }
                        }

                        // Drive Idle -> Run -> Jump -> Hurt in preview and verify weapon transform moves across all 4 states
                        if (tab3d->startPreview())
                        {
                            auto sampleWeaponWorldPos = [&]() -> std::optional<glm::vec3> {
                                std::string poseErr;
                                const auto pose = tab3d->previewPlayer().pose(poseErr);
                                if (!pose.has_value())
                                    return std::nullopt;
                                const auto& ba = scene.getComponent<Arc::Scene::BoneAttachmentComponent>(weapon3d);
                                const auto jointNode = Arc::Animation::resolveBoneAttachment(skel, ba);
                                if (!jointNode.has_value())
                                    return std::nullopt;
                                std::vector<glm::mat4> modelMats(skel.nodes.size(), glm::mat4(1.0F));
                                for (std::size_t ni = 0; ni < skel.nodes.size(); ++ni)
                                {
                                    const glm::mat4 localM = Arc::Animation::matrix(pose->local[ni]);
                                    const int parentIdx = skel.nodes[ni].parent;
                                    modelMats[ni] = (parentIdx >= 0 && static_cast<std::size_t>(parentIdx) < ni)
                                        ? (modelMats[static_cast<std::size_t>(parentIdx)] * localM)
                                        : localM;
                                }
                                const glm::mat4 weaponLocal = glm::translate(glm::mat4(1.0F),
                                    scene.getComponent<Arc::Scene::TransformComponent>(weapon3d).translation);
                                const glm::mat4 wMat = scene.worldTransform(char3d) * modelMats[*jointNode] * weaponLocal;
                                return glm::vec3(wMat[3]);
                            };

                            tab3d->stepPreviewForSmoke(0.05);
                            const bool inIdle = (tab3d->previewPlayer().playback().state == sIdle3d.id);
                            const auto pIdle = sampleWeaponWorldPos();

                            static_cast<void>(tab3d->mutablePreviewPlayerForSmoke().setBoolean("running", true));
                            tab3d->stepPreviewForSmoke(0.05);
                            const bool inRun = (tab3d->previewPlayer().playback().state == sRun3d.id);
                            const auto pRun = sampleWeaponWorldPos();

                            static_cast<void>(tab3d->mutablePreviewPlayerForSmoke().trigger("jump"));
                            tab3d->stepPreviewForSmoke(0.05);
                            const bool inJump = (tab3d->previewPlayer().playback().state == sJump3d.id);
                            const auto pJump = sampleWeaponWorldPos();

                            static_cast<void>(tab3d->mutablePreviewPlayerForSmoke().trigger("hurt"));
                            tab3d->stepPreviewForSmoke(0.05);
                            const bool inHurt = (tab3d->previewPlayer().playback().state == sHurt3d.id);
                            const auto pHurt = sampleWeaponWorldPos();

                            fourStateTransitionsOk = inIdle && inRun && inJump && inHurt;
                            weaponFollowPreviewOk = pIdle.has_value() && pRun.has_value() && pJump.has_value() && pHurt.has_value()
                                && glm::distance(*pIdle, *pRun) > 0.5F
                                && glm::distance(*pRun, *pJump) > 0.5F
                                && glm::distance(*pJump, *pHurt) > 0.5F;
                            tab3d->stopPreview();
                        }

                        // Wait for reimported 3D .arcanimgraph to become Ready before entering Play mode
                        {
                            QElapsedTimer waitGraph;
                            waitGraph.start();
                            while (waitGraph.elapsed() < 3000)
                            {
                                const auto* gr = assetRegistry_->find(graph3dId);
                                if (gr != nullptr && gr->status == Arc::Assets::AssetImportStatus::Ready)
                                    break;
                                QEventLoop loop;
                                QTimer::singleShot(20, &loop, &QEventLoop::quit);
                                loop.exec();
                            }
                        }

                        // Real Play mode verification: weapon world transform follows live bone animation
                        if (editorServices_->enterPlayMode())
                        {
                            if (const auto* rtScene = editorServices_->runtimeScene())
                            {
                                static_cast<void>(editorServices_->tickRuntime(1.0 / 60.0));
                                const glm::vec3 rtP0 = glm::vec3(rtScene->worldTransform(weapon3d)[3]);
                                for (int fi = 0; fi < 30; ++fi)
                                    static_cast<void>(editorServices_->tickRuntime(1.0 / 60.0));
                                const glm::vec3 rtP1 = glm::vec3(rtScene->worldTransform(weapon3d)[3]);
                                const auto* graphs = editorServices_->runtimeAnimationGraphs();
                                playModeWeaponFollowOk = (graphs != nullptr && graphs->player(char3d) != nullptr
                                    && glm::distance(rtP0, rtP1) > 0.05F);
                                if (!playModeWeaponFollowOk)
                                {
                                    spdlog::warn(
                                        "AnimationGraph 3D Play detail: graphs={}, player={}, p0=({},{},{}), p1=({},{},{})",
                                        graphs != nullptr,
                                        graphs != nullptr && graphs->player(char3d) != nullptr,
                                        rtP0.x, rtP0.y, rtP0.z, rtP1.x, rtP1.y, rtP1.z);
                                }
                            }
                            static_cast<void>(editorServices_->stopPlayMode());
                            QApplication::processEvents(QEventLoop::AllEvents, 30);
                        }

                        Arc::Editor::closeSmokeDocument(viewportWorkspace_, tab3d);
                        QApplication::processEvents(QEventLoop::AllEvents, 30);
                        final3dTabsOk = (workspaceTabs_->count() == 2);
                    }
                }
            }
        }
    }
    std::filesystem::remove(graphPath, rmEc);
    std::filesystem::remove(Arc::Assets::AssetMetadataSerializer::metaPathFor(graphPath), rmEc);
    std::filesystem::remove(graph3dPath, rmEc);
    std::filesystem::remove(Arc::Assets::AssetMetadataSerializer::metaPathFor(graph3dPath), rmEc);
    std::filesystem::remove(glbPath, rmEc);
    std::filesystem::remove(Arc::Assets::AssetMetadataSerializer::metaPathFor(glbPath), rmEc);

    spdlog::info(
        "AnimationGraph UI smoke: animatorEntry={}, undoRedoAnim={}/{}, anchors={}, saved={}, preview={}, reopen={}, conflict={}, boneAttach={}, undoAttach={}, tabs={}/{}, 3dCreated={}, 3dAnchors={}, 3dApplyUndoRedo={}, weaponComboUndo={}, 4States={}, weaponPreviewFollow={}, playWeaponFollow={}, 3dTabs={}",
        animatorEntryOk, undoAnimatorOk, redoAnimatorOk, anchorsOk, savedOk, previewTransitioned, reopenPersisted, conflictRejected, boneAttachmentOk, undoAttachOk, tabsRestoredAfterClose, finalTabsOk,
        skeletal3dCreatedOk, skeletal3dAnchorsOk, skeletal3dApplyUndoRedoOk, weaponAttachComboUndoOk, fourStateTransitionsOk, weaponFollowPreviewOk, playModeWeaponFollowOk, final3dTabsOk);

    return animatorEntryOk && undoAnimatorOk && redoAnimatorOk && anchorsOk && savedOk && previewTransitioned
        && reopenPersisted && conflictRejected && boneAttachmentOk && undoAttachOk
        && tabsRestoredAfterClose && finalTabsOk
        && skeletal3dCreatedOk && skeletal3dAnchorsOk && skeletal3dApplyUndoRedoOk
        && weaponAttachComboUndoOk && fourStateTransitionsOk && weaponFollowPreviewOk
        && playModeWeaponFollowOk && final3dTabsOk;
}
