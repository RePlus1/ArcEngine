#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI
#include <Arc/Renderer/Screenshot.h>
#include <windows.h>
#include <Arc/Renderer/Renderer.h>
#include <Arc/Animation/CharacterSkinning.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Project/ProjectSerializer.h>
#include "models/SkeletalFixture.h"
#include <glm/gtc/type_ptr.hpp>
#include <iostream>
#include <thread>

// Native offscreen-window GPU acceptance entry. No ArcEditor UI changes.
int main(int argc,char** argv) {
    using namespace Arc;
    if(argc!=3)return 2;
    try {
        const auto root=std::filesystem::path(argv[1]);std::filesystem::create_directories(root);
        Tests::SkeletalFixture fixture(root/"source");fixture.glb();std::string error;auto model=fixture.load(error);if(!model)throw std::runtime_error(error);
        WNDCLASSW cls{};cls.lpfnWndProc=DefWindowProcW;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"ArcA2GpuProbe";RegisterClassW(&cls);
        auto window=CreateWindowExW(0,cls.lpszClassName,L"Arc A2 GPU validation",WS_OVERLAPPEDWINDOW,0,0,640,480,nullptr,nullptr,cls.hInstance,nullptr);if(!window)throw std::runtime_error("Native window unavailable");
        Rendering::Renderer renderer;Rendering::RendererConfig config;config.nativeWindow=window;config.width=640;config.height=480;config.shaderDirectory=argv[2];config.vsync=false;
        if(!renderer.initialize(config)||!renderer.setModel(*model))throw std::runtime_error("Renderer/model initialization failed");
        Scene::Scene scene("A2 GPU reference");auto left=scene.createEntity("Posed"),right=scene.createEntity("Reference");
        for(auto e:{left,right}){auto& t=scene.getComponent<Scene::TransformComponent>(e);t.translation.x=e==left?-1.1F:1.1F;scene.addComponent<Scene::MeshRendererComponent>(e).meshAsset=model->skinnedMeshes[0].id;}
        auto cameraEntity=scene.createEntity("Camera");auto& camera=scene.addComponent<Scene::CameraComponent>(cameraEntity);camera.primary=true;camera.orthographicHeight=4;camera.nearPlane=.1F;camera.farPlane=100;camera.clearColor={0,0,0,1};scene.getComponent<Scene::TransformComponent>(cameraEntity).translation.z=5;
        Rendering::EditorSceneView view;view.spatialCamera=camera;view.cameraWorld=scene.worldTransform(cameraEntity);view.showGrid=false;view.showTransformGizmo=false;view.clearColor={0,0,0,1};
        auto reference=std::make_shared<Animation::SkeletonPose>(Animation::referencePose(model->skeletons[0]));auto posed=std::make_shared<Animation::SkeletonPose>(*reference);
        // The right instance exercises the cached reference palette; the left
        // keeps a mutable explicit pose, including across model reuploads.
        view.skinPoses={{left.id,posed}};
        nlohmann::json receipt;receipt["samples"]=nlohmann::json::array();
        const auto boundsCheck=[](bool value,const char* message){if(!value)throw std::runtime_error(message);};
        auto initialBounds=renderer.referenceMeshBounds(model->skinnedMeshes[0].id);
        boundsCheck(initialBounds&&initialBounds->model==model->id,"Skinned reference UUID bounds missing");
        boundsCheck(renderer.referenceMeshBounds(model->meshes[0].id).has_value(),"Ordinary mesh bounds missing");
        boundsCheck(!renderer.referenceMeshBounds(Core::Uuid::generate()),"Unknown mesh bounds accepted");
        boundsCheck(!renderer.referenceMeshBounds(model->skinnedMeshes[0].id,glm::mat4(0)),"Singular mesh mapping accepted");
        boundsCheck(!renderer.submittedMeshBounds(0,left.id),"Bounds published before any render");
        for(int frame=1;frame<=95;++frame){
            if(frame==20)posed->local[3].translation.x+=.7F;
            if(frame==65){posed->local[3].scale={2,1,.5F};renderer.setSkinningNormalDebug(true);}
            // Exercise opaque/cutout/blend with the same deformation. Draw
            // snapshots at frames 2,45,90 are compared with CPU reference below.
            if(frame==25||frame==50){auto replacement=*model;replacement.materials[0].alphaMode=frame==25?1:2;replacement.materials[0].alphaCutoff=.2F;if(!renderer.setModel(replacement))throw std::runtime_error("Material pass reupload failed");}
            if(frame==45){if(!renderer.renderGameViewWithReceipt(0,scene,{},view.skinPoses).processed())throw std::runtime_error("Game-view skinning failed");}
            else renderer.renderEditorView(0,scene,view);
            renderer.present();
            const auto snapshot=renderer.submittedMeshBounds(0,left.id);
            boundsCheck(snapshot&&snapshot->mesh==model->skinnedMeshes[0].id,"Submitted posed bounds missing");
            Animation::SkinningPalette checkPalette;
            if(!Animation::skinningPalette(model->skeletons[0],model->skinnedMeshes[0],*posed,checkPalette,error))throw std::runtime_error(error);
            const auto expectedMapping=scene.worldTransform(left)*checkPalette.meshDelta;
            for(int c=0;c<4;++c)for(int r=0;r<4;++r)boundsCheck(std::abs(snapshot->meshToWorld[c][r]-expectedMapping[c][r])<1e-5F,"Submitted meshDelta differs from draw");
            for(std::size_t i=0;i<model->meshes[0].vertices.size();++i){
                const auto vertex=Animation::skinVertex(model->meshes[0].vertices[i],model->skinnedMeshes[0].influences[i],checkPalette,expectedMapping);
                boundsCheck(vertex.has_value(),"Bounds CPU skin reference failed");
                for(int axis=0;axis<3;++axis)boundsCheck(vertex->position[axis]>=snapshot->worldBounds.minimum[axis]-1e-5F&&vertex->position[axis]<=snapshot->worldBounds.maximum[axis]+1e-5F,"Submitted bounds exclude skinned vertex");
            }
            if(frame==2||frame==45||frame==90){
                Animation::SkinningPalette palette;if(!Animation::skinningPalette(model->skeletons[0],model->skinnedMeshes[0],*posed,palette,error))throw std::runtime_error(error);
                const auto world=scene.worldTransform(left)*palette.meshDelta;
                const auto matrices=Scene::cameraMatrices(camera,view.cameraWorld,{640,480,1},false);
                // Interior barycentric point near the top of triangle (2,1,3),
                // far from rasterization edges and MSAA coverage ambiguity.
                glm::vec3 position(0),normal(0);int ids[]={2,1,3};float weights[]={.45F,.1F,.45F};
                for(int i=0;i<3;++i){auto v=Animation::skinVertex(model->meshes[0].vertices[ids[i]],model->skinnedMeshes[0].influences[ids[i]],palette,world);if(!v)throw std::runtime_error("CPU reference failed");position+=v->position*weights[i];normal+=v->normal*weights[i];}
                auto screen=Scene::worldToScreen(matrices,{640,480,1},position);if(!screen)throw std::runtime_error("Reference sample outside camera");auto color=frame>=65?glm::normalize(normal)*.5F+.5F:glm::vec3(1);
                receipt["samples"].push_back({{"frame",frame},{"x",screen->x},{"y",screen->y},{"rgb",{color.x,color.y,color.z}}});
                const auto control=Scene::worldToScreen(matrices,{640,480,1},{1.1F,.5F,0});if(!control)throw std::runtime_error("Control sample outside camera");const auto controlColor=frame>=65?glm::normalize(glm::vec3(1))*.5F+.5F:glm::vec3(1);
                receipt["samples"].push_back({{"frame",frame},{"x",control->x},{"y",control->y},{"rgb",{controlColor.x,controlColor.y,controlColor.z}},{"referenceInstance",true}});
            }
            MSG message;while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        // A separate Game view with the same UUIDs uses a different override
        // span. Scene view pose must not contaminate the reference instance.
        std::vector<Animation::SkinPoseOverride> gamePoses{{left.id,reference},{right.id,reference}};
        auto game=renderer.renderGameViewWithReceipt(0,scene,{},gamePoses);if(!game.processed())throw std::runtime_error("Game skin draw failed");renderer.present();
        std::weak_ptr<const Animation::SkeletonPose> weak=posed;view.skinPoses.clear();posed.reset();if(!weak.expired())throw std::runtime_error("Renderer retained instance pose");
        const auto sample=root/"project";std::filesystem::create_directories(sample/"Assets/Models");std::filesystem::create_directories(sample/"Assets/Scenes");std::filesystem::create_directories(sample/"Assets/Scripts");
        for(const auto* file:{"rig.gltf","rig.bin"})std::filesystem::copy_file(fixture.root/file,sample/"Assets/Models"/file);
        auto modelMeta=fixture.metadata;modelMeta.importSettings=model->settings;
        if(!Assets::AssetMetadataSerializer::saveAtomic(modelMeta,sample/"Assets/Models/rig.gltf.meta",&error))throw std::runtime_error(error);
        Assets::AssetMetadata sceneMeta;sceneMeta.id=Core::Uuid::generate();sceneMeta.type=Assets::AssetType::Scene;sceneMeta.importer="SceneImporter";sceneMeta.importerVersion=1;
        if(!Assets::AssetMetadataSerializer::saveAtomic(sceneMeta,sample/"Assets/Scenes/Main.arcscene.meta",&error))throw std::runtime_error(error);
        std::ofstream(sample/"Assets/Scenes/Main.arcscene")<<Scene::SceneSerializer::serialize(scene);
        Project::ProjectDefinition definition;definition.projectId=Core::Uuid::generate();definition.name="Skinning A2";definition.startupScene=sceneMeta.id;
        if(!Project::ProjectSerializer::saveAtomic(definition,sample/"SkinningSample.arcproj",&error))throw std::runtime_error(error);
        renderer.removeModel(model->id);if(renderer.hasModel(model->id))throw std::runtime_error("GPU model removal failed");
        boundsCheck(!renderer.referenceMeshBounds(model->skinnedMeshes[0].id)&&!renderer.submittedMeshBounds(0,left.id),"Removed model left stale bounds");
        auto changed=*model;for(auto& vertex:changed.meshes[0].vertices)vertex.position.x+=.25F;
        changed.meshes[0].bounds.minimum.x+=.25F;changed.meshes[0].bounds.maximum.x+=.25F;
        for(auto& bound:changed.skinnedMeshes[0].jointBounds){bound.minimum.x+=.25F;bound.maximum.x+=.25F;}
        boundsCheck(renderer.setModel(changed),"Changed model recreation failed");
        const auto changedBounds=renderer.referenceMeshBounds(model->skinnedMeshes[0].id);
        boundsCheck(changedBounds&&std::abs(changedBounds->worldBounds.minimum.x-initialBounds->worldBounds.minimum.x-.25F)<1e-5F,"Model recreation reused stale reference bounds");
        boundsCheck(!renderer.submittedMeshBounds(0,left.id),"Model recreation reused previous draw bounds");
        if(!renderer.setModel(*model))throw std::runtime_error("GPU resource recreation failed");renderer.clearModels();if(renderer.hasModel(model->id))throw std::runtime_error("GPU clear failed");
        boundsCheck(!renderer.referenceMeshBounds(model->skinnedMeshes[0].id),"Clear left reference bounds");
        if(std::getenv("ARC_SKIN_REFERENCE_STRESS")){
            auto stress=*model;auto& skeleton=stress.skeletons[0];
            while(skeleton.nodes.size()<256)skeleton.nodes.push_back({"Aux",0,{}});
            while(skeleton.joints.size()<64){skeleton.joints.push_back(static_cast<unsigned>(skeleton.joints.size()+2));skeleton.inverseBind.push_back(glm::mat4(1));}
            stress.skinnedMeshes[0].jointBounds.resize(64);stress.skinnedMeshes[0].jointUsed.resize(64,false);
            if(!renderer.setModel(stress))throw std::runtime_error("Reference stress model upload failed");
            Scene::Scene stressScene("64 static skinned instances");for(int i=0;i<64;++i){auto entity=stressScene.createEntity("Static skin");stressScene.getComponent<Scene::TransformComponent>(entity).translation={float(i%8)*.4F-1.4F,float(i/8)*.4F-1.4F,0};stressScene.addComponent<Scene::MeshRendererComponent>(entity).meshAsset=stress.skinnedMeshes[0].id;}
            auto stressView=view;stressView.skinPoses.clear();renderer.setSkinningNormalDebug(false);std::vector<double> costs;
            for(int f=0;f<35;++f){const auto start=std::chrono::steady_clock::now();renderer.renderEditorView(0,stressScene,stressView);renderer.present();if(f>=5)costs.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());}
            std::sort(costs.begin(),costs.end());receipt["staticReferenceStress"]={{"instances",64},{"nodes",256},{"joints",64},{"medianMs",costs[costs.size()/2]},{"p95Ms",costs[28]},{"maxMs",costs.back()}};renderer.clearModels();
        }
        if(const char* externalPath=std::getenv("ARC_SKELETAL_MODEL_PROBE_PATH")){
            const auto source=std::filesystem::path(externalPath);const auto sidecar=Assets::AssetMetadataSerializer::load(Assets::AssetMetadataSerializer::metaPathFor(source));
            if(!sidecar)throw std::runtime_error("External model metadata unavailable");
            auto external=Assets::importModel(source,source.parent_path(),*sidecar.metadata,error);if(!external)throw std::runtime_error(error);
            auto placement=Assets::modelPrefab(*external,error);if(!placement)throw std::runtime_error(error);
            Assets::ModelBounds bounds{glm::vec3(std::numeric_limits<float>::max()),glm::vec3(-std::numeric_limits<float>::max())};
            for(auto entity:placement->scene.borrowEntities())if(placement->scene.hasComponent<Scene::MeshRendererComponent>(entity)){
                const auto id=placement->scene.getComponent<Scene::MeshRendererComponent>(entity).meshAsset;
                const auto binding=std::ranges::find(external->skinnedMeshes,id,&Animation::SkinnedMesh::id);if(binding==external->skinnedMeshes.end())continue;
                const auto skeleton=std::ranges::find(external->skeletons,binding->skeleton,&Animation::Skeleton::id);if(skeleton==external->skeletons.end())throw std::runtime_error("External skeleton missing");
                Animation::SkinningPalette palette;if(!Animation::skinningPalette(*skeleton,*binding,Animation::referencePose(*skeleton),palette,error))throw std::runtime_error(error);
                const auto worldBounds=Assets::modelWorldBounds(palette.bounds,placement->scene.worldTransform(entity)*palette.meshDelta);bounds.minimum=glm::min(bounds.minimum,worldBounds.minimum);bounds.maximum=glm::max(bounds.maximum,worldBounds.maximum);
            }
            if(!renderer.setModel(*external))throw std::runtime_error("External model GPU upload failed");renderer.setSkinningNormalDebug(false);
            const auto center=(bounds.minimum+bounds.maximum)*.5F,extent=bounds.maximum-bounds.minimum;
            Rendering::EditorSceneView externalView;Scene::CameraComponent externalCamera;externalCamera.orthographicHeight=std::max(extent.y,extent.x/(640.0F/480.0F))*1.2F;externalCamera.nearPlane=.01F;externalCamera.farPlane=std::max(100.0F,extent.z*5+10);
            externalView.spatialCamera=externalCamera;externalView.cameraWorld=glm::translate(glm::mat4(1),center+glm::vec3(0,0,std::max(5.0F,extent.z*2)));externalView.showGrid=false;externalView.showTransformGizmo=false;externalView.clearColor={0,0,0,1};
            // A non-embedded renderer owns only main view 0's viewport rect.
            // Projection transitions request fresh readback on that initialized
            // view, rather than mistaking an untouched backbuffer for a draw.
            for(int f=0;f<6;++f){externalView.spatialCamera->projectionMode=f==0?1:0;renderer.renderEditorView(0,placement->scene,externalView);renderer.present();std::this_thread::sleep_for(std::chrono::milliseconds(10));}
            receipt["externalModel"]={{"source",source.string()},{"nodes",external->nodes.size()},{"bindings",external->skinnedMeshes.size()},{"joints",external->skeletons[0].joints.size()},{"gpuUploaded",true},{"framePrefix","view-0-projection-transition-"}};
            renderer.clearModels();
        }
        renderer.shutdown();
        if(Arc::Rendering::Screenshot::finish(0))return 4;
        boundsCheck(!renderer.referenceMeshBounds(model->skinnedMeshes[0].id)&&!renderer.submittedMeshBounds(0,left.id),"Shutdown left bounds");
        // A visible triangle for every joint forces multiple draw batches in
        // both primitives. Check each triangle against CPU skinning.
        const auto largeRoot = root / "large-skin";
        Tests::SkeletalFixture largeFixture(largeRoot);
        largeFixture.writeJointGrid(516);
        const auto largeModel = largeFixture.load(error);
        if (!largeModel) throw std::runtime_error(error);
        _putenv_s("ARC_SCREENSHOT_FRAME","2,45");
        _putenv_s("ARC_SCREENSHOT_EVENTS","");
        _putenv_s("ARC_SCREENSHOT_DIR", largeRoot.string().c_str());
        boundsCheck(renderer.initialize(config) && renderer.setModel(*largeModel), "516-joint GPU upload failed");
        Scene::Scene gridScene("516 joints");
        const auto grid = gridScene.createEntity("Joint grid");
        gridScene.addComponent<Scene::MeshRendererComponent>(grid).meshAsset = largeModel->skinnedMeshes[0].id;
        const auto gridCamera = gridScene.createEntity("Camera");
        auto& gridCameraComponent = gridScene.addComponent<Scene::CameraComponent>(gridCamera, camera);
        gridCameraComponent.orthographicHeight = 9.2F;
        gridScene.getComponent<Scene::TransformComponent>(gridCamera).translation.z = 5;
        Rendering::EditorSceneView gridView = view;
        gridView.spatialCamera = gridCameraComponent;
        gridView.cameraWorld = gridScene.worldTransform(gridCamera);
        const auto& largeSkeleton = largeModel->skeletons[0];
        const auto& largeBinding = largeModel->skinnedMeshes[0];
        const auto& gridMesh = largeModel->meshes[0];
        auto gridPose = std::make_shared<Animation::SkeletonPose>(Animation::referencePose(largeSkeleton));
        gridView.skinPoses = {{grid.id, gridPose}};
        const auto cameraFrame = Scene::cameraMatrices(gridCameraComponent, gridView.cameraWorld, {640,480,1}, false);
        for (int frame = 1; frame <= 45; ++frame)
        {
            const bool gameFrame = frame == 45;
            if (frame == 1 || gameFrame)
                for (unsigned joint = 0; joint < largeSkeleton.joints.size(); ++joint)
                {
                    auto& value = gridPose->local[largeSkeleton.joints[joint]];
                    const auto center = Tests::SkeletalFixture::jointSampleCenter(joint);
                    value.scale = {.75F + .35F * (joint % 3), 1, .5F + .2F * (joint % 5)};
                    const auto shift = (gameFrame ? -1.0F : 1.0F) * (.115F + .014F * (joint % 5));
                    value.translation = center - value.scale * center + glm::vec3(0, shift, 0);
                }
            renderer.setSkinningNormalDebug(!gameFrame);
            if (gameFrame)
                boundsCheck(renderer.renderGameViewWithReceipt(0, gridScene, {}, gridView.skinPoses).processed(), "516-joint Game draw failed");
            else renderer.renderEditorView(0, gridScene, gridView);
            renderer.present();
            boundsCheck(renderer.submittedMeshBounds(0, grid.id).has_value(), "516-joint submitted bounds missing");
            if (frame == 2 || gameFrame)
            {
                Animation::SkinningPalette palette;
                if (!Animation::skinningPalette(largeSkeleton, largeBinding, *gridPose, palette, error))
                    throw std::runtime_error(error);
                for (unsigned joint = 0; joint < largeSkeleton.joints.size(); ++joint)
                {
                    glm::vec3 center(0), normal(0);
                    for (auto v = joint * 3; v < joint * 3 + 3; ++v) {
                        const auto result = Animation::skinVertex(gridMesh.vertices[v], largeBinding.influences[v], palette);
                        boundsCheck(result.has_value(), "516-joint CPU skin failed");
                        center += result->position / 3.0F;
                        normal += result->normal / 3.0F;
                    }
                    const auto screen = Scene::worldToScreen(cameraFrame, {640,480,1}, center);
                    boundsCheck(screen.has_value(), "516-joint sample outside camera");
                    const float tint = 1.055F * std::pow(.25F, 1.0F/2.4F) - .055F;
                    const auto color = gameFrame ? (joint < 258 ? glm::vec3(1) : glm::vec3(1,tint,tint))
                        : glm::normalize(normal) * .5F + .5F;
                    receipt["samples"].push_back({{"frame",frame},{"directory","large-skin"},{"joint",joint},
                        {"x",screen->x},{"y",screen->y},{"rgb",{color.x,color.y,color.z}}});
                }
            }
        }
        renderer.shutdown();
        if(Arc::Rendering::Screenshot::finish(0))return 4;
        receipt["largeSkeleton"] = {{"joints",516},{"primitives",2},{"sceneSamples",516},{"gameSamples",516}};
        // Two real embedded views use cloned UUIDs but independent poses.
        // Disable extra screenshots so this lifecycle check cannot overwrite
        // the pixel acceptance captures made by the first renderer.
        _putenv_s("ARC_SCREENSHOT_DIR", "");
        Rendering::Renderer multi;auto embedded=config;embedded.embeddedMode=true;
        boundsCheck(multi.initialize(embedded)&&multi.setModel(*model),"Bounds multiview renderer unavailable");
        HWND windows[2];Rendering::ViewportId views[2];
        for(int i=0;i<2;++i){windows[i]=CreateWindowExW(0,cls.lpszClassName,L"Bounds view",WS_OVERLAPPEDWINDOW,0,0,320,240,nullptr,nullptr,cls.hInstance,nullptr);views[i]=multi.createViewWindow(windows[i],320,240);boundsCheck(views[i]!=Rendering::invalidViewportId,"Bounds test view unavailable");}
        auto clone=scene;auto moved=std::make_shared<Animation::SkeletonPose>(*reference);moved->local[1].translation.x+=2;moved->local[3].translation.x+=1;
        auto posedView=view;posedView.skinPoses={{left.id,moved}};
        multi.renderEditorView(views[0],scene,posedView);
        boundsCheck(multi.renderGameViewWithReceipt(views[1],clone).processed(),"Bounds Game draw failed");multi.present();
        auto editBounds=multi.submittedMeshBounds(views[0],left.id),gameBounds=multi.submittedMeshBounds(views[1],left.id);
        boundsCheck(editBounds&&gameBounds&&std::abs(editBounds->worldBounds.maximum.x-gameBounds->worldBounds.maximum.x)>.5F,"View poses contaminated each other");
        auto character=scene.createEntity("Character");
        scene.addComponent<Scene::SkeletonComponent>(character,Scene::SkeletonComponent{model->id,{model->skeletons[0].id}});
        for(auto entity:{left,right})scene.getComponent<Scene::MeshRendererComponent>(entity).skeletonOwner=character.id;
        const auto both=Animation::prepareCharacterPosePreview(scene,character,*model,moved,error);
        boundsCheck(both&&both->skinPoses.size()==2,"Whole-character override preparation failed");
        auto characterView=view;characterView.skinPoses=both->skinPoses;
        multi.renderEditorView(views[0],scene,characterView);
        const auto movedLeft=multi.submittedMeshBounds(views[0],left.id),movedRight=multi.submittedMeshBounds(views[0],right.id);
        boundsCheck(movedLeft&&movedRight&&std::abs(movedLeft->worldBounds.maximum.x-editBounds->worldBounds.maximum.x)<1e-5F
            &&std::abs(movedRight->worldBounds.maximum.x-movedLeft->worldBounds.maximum.x-2.2F)<1e-5F,
            "Prepared character pose did not drive both meshes consistently");
        auto changedSkin=*model;changedSkin.skinnedMeshes[0].jointBounds.back().maximum.x+=.25F;
        boundsCheck(multi.setModel(changedSkin),"Changed skin upload failed");
        multi.renderEditorView(views[0],scene,characterView);
        boundsCheck(!multi.submittedMeshBounds(views[0],left.id)&&!multi.submittedMeshBounds(views[0],right.id),
            "Reimport accepted outdated prepared skin data");
        boundsCheck(multi.setModel(*model),"Character model restore failed");
        multi.renderEditorView(views[0],scene,posedView);
        auto bad=*model;bad.meshes[0].vertices.clear();boundsCheck(!multi.setModel(bad)&&multi.submittedMeshBounds(views[0],left.id).has_value(),"Failed upload destroyed resident bounds");
        boundsCheck(multi.setModel(*model)&&!multi.submittedMeshBounds(views[0],left.id)&&!multi.submittedMeshBounds(views[1],left.id),"Successful reupload left submitted bounds");
        multi.renderEditorView(views[0],scene,posedView);
        auto stale=std::make_shared<Animation::SkeletonPose>(*moved);stale->revision=0;posedView.skinPoses={{left.id,stale}};multi.renderEditorView(views[0],scene,posedView);
        boundsCheck(!multi.submittedMeshBounds(views[0],left.id),"Invalid pose fell back to reference bounds");
        posedView.skinPoses.clear();scene.getComponent<Scene::MeshRendererComponent>(left).enabled=false;multi.renderEditorView(views[0],scene,posedView);
        boundsCheck(!multi.submittedMeshBounds(views[0],left.id)&&multi.submittedMeshBounds(views[0],right.id).has_value(),"Disabled mesh bounds remained");
        clone.getComponent<Scene::CameraComponent>(cameraEntity).primary=false;
        boundsCheck(!multi.renderGameViewWithReceipt(views[1],clone).processed()&&!multi.submittedMeshBounds(views[1],left.id),"Missing camera retained old bounds");
        multi.destroyViewWindow(views[0]);boundsCheck(!multi.submittedMeshBounds(views[0],right.id),"Destroyed view retained bounds");multi.destroyViewWindow(views[1]);
        multi.clearModels();multi.shutdown();for(auto w:windows)DestroyWindow(w);DestroyWindow(window);
        receipt["meshBoundsQueries"]={{"referenceAndStatic",true},{"drawMatchesCpuSkin",true},{"reuploadAndLifetime",true},{"viewIsolation",true},{"invalidPoseAndDisabled",true},{"missingCameraAndDestroyedView",true}};
        receipt["characterPosePreview"]={{"allBoundMeshes",true},{"preparedMatchesRawPose",true},{"stalePreparedBindingRejected",true}};
        receipt["passed"]=true;receipt["opaqueMaskBlend"]=true;receipt["gameProcessed"]=true;receipt["poseReleased"]=weak.expired();receipt["gpuResourcesRemovedRecreatedCleared"]=true;receipt["sampleProject"]=(sample/"SkinningSample.arcproj").string();
        std::ofstream(root/"gpu-receipt.json")<<receipt.dump(2);std::cout<<receipt.dump()<<"\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
