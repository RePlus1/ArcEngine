#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI
#include <Arc/Renderer/Screenshot.h>
#include <windows.h>
#include <Arc/Renderer/Renderer.h>
#include <Arc/Animation/AnimatorSystem.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Assets/AssetImportQueue.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Assets/AssetDatabaseSerializer.h>
#include <Arc/Project/ProjectSerializer.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Scene/SceneSerializer.h>
#include "models/SkeletalFixture.h"
#include <iostream>
#include <thread>

using namespace Arc;
static void require(bool value,const std::string& error){if(!value)throw std::runtime_error(error);}
static constexpr std::array<glm::vec4,4> uvs{{{0,0,.5F,.5F},{.5F,0,1,.5F},{0,.5F,.5F,1},{.5F,.5F,1,1}}};
static std::vector<std::uint8_t> atlas() {
    const std::array<std::array<std::uint8_t,4>,4> colors{{{255,0,0,255},{0,255,0,255},{0,0,255,255},{255,255,0,255}}};
    std::vector<std::uint8_t> pixels;
    for(int y=0;y<32;++y)for(int x=0;x<32;++x){const auto& color=colors[(y/16)*2+x/16];pixels.insert(pixels.end(),color.begin(),color.end());}
    return pixels;
}
static void bmp(const std::filesystem::path& path,const std::vector<std::uint8_t>& pixels) {
    std::array<std::uint8_t,54> header{};header[0]='B';header[1]='M';header[10]=54;header[14]=40;header[18]=32;header[22]=32;header[26]=1;header[28]=24;
    const std::uint32_t size=54+32*32*3;std::memcpy(header.data()+2,&size,4);
    std::ofstream out(path,std::ios::binary);out.write(reinterpret_cast<const char*>(header.data()),header.size());
    for(int y=31;y>=0;--y)for(int x=0;x<32;++x){const auto offset=(y*32+x)*4;const char bgr[]{char(pixels[offset+2]),char(pixels[offset+1]),char(pixels[offset])};out.write(bgr,3);}
    require(bool(out),"Atlas BMP write failed");
}
static Scene::Scene scene(Core::Uuid texture,Core::Uuid animation,Scene::Entity& animated) {
    Scene::Scene result("SpriteSheet GPU and exported Player");const auto camera=result.createEntity("Camera");auto& c=result.addComponent<Scene::CameraComponent>(camera);c.primary=true;c.orthographicHeight=4;c.nearPlane=.1F;c.farPlane=100;c.clearColor={0,0,0,1};result.getComponent<Scene::TransformComponent>(camera).translation.z=5;
    animated=result.createEntity("Atlas animation");result.getComponent<Scene::TransformComponent>(animated).translation.x=-1.1F;
    auto& sprite=result.addComponent<Scene::SpriteComponent>(animated);sprite.textureAsset=texture;sprite.size={1.5F,1.5F};sprite.uvRect=uvs[2];result.addComponent<Scene::AnimatorComponent>(animated).animationAsset=animation;
    const auto reference=result.createEntity("Full-image compatibility reference");result.getComponent<Scene::TransformComponent>(reference).translation.x=1.1F;auto& full=result.addComponent<Scene::SpriteComponent>(reference);full.textureAsset=texture;full.size={1.5F,1.5F};return result;
}
static std::filesystem::path project(const std::filesystem::path& root,const std::vector<std::uint8_t>& pixels) {
    Project::ProjectDefinition definition;definition.projectId=Core::Uuid::generate();definition.name="SpriteSheet export proof";Project::ProjectContext project(definition,root/"Sheet.arcproj");
    std::filesystem::create_directories(project.scenesPath());std::filesystem::create_directories(project.assetsPath()/"Animations");std::filesystem::create_directories(project.assetsPath()/"Textures");
    bmp(project.assetsPath()/"Textures/Atlas.bmp",pixels);Assets::AssetRegistry assets;Assets::AssetScanner scanner(project.assetsPath(),assets);require(scanner.scan().succeeded(),"Atlas scan failed");const auto texture=assets.find(std::filesystem::path("Textures/Atlas.bmp"))->id;
    Animation::Flipbook book;book.clips.push_back({"Green atlas cell",true,{{texture,.1,uvs[1]}},{}});std::ofstream(project.assetsPath()/"Animations/Hero.arcflipbook")<<Assets::serializeFlipbook(book);
    require(scanner.scan().succeeded(),"Animation scan failed");const auto animation=assets.find(std::filesystem::path("Animations/Hero.arcflipbook"))->id;Scene::Entity animated;const auto content=scene(texture,animation,animated);std::string error;
    require(Scene::SceneSerializer::save(content,project.scenesPath()/"Main.arcscene",&error),error);require(scanner.scan().succeeded(),"Scene scan failed");definition.startupScene=assets.find(std::filesystem::path("Scenes/Main.arcscene"))->id;
    require(Project::ProjectSerializer::saveAtomic(definition,project.projectFile(),&error),error);Assets::AssetImportQueue queue(project.assetsPath(),project.cachePath(),project.sessionId());
    for(auto id:assets.assetIds())queue.enqueue(*assets.find(id));queue.waitIdle();for(auto& item:queue.drainCompleted()){require(item.succeeded,"Project import failed");require(queue.commit(item,assets),"Import publication failed");}
    require(Assets::AssetDatabaseSerializer::saveAtomic(assets,project.assetDatabasePath(),&error),error);return project.projectFile();
}
int main(int argc,char** argv) {
    try {
        if(argc!=3)return 2;const auto root=std::filesystem::path(argv[1]);std::filesystem::create_directories(root);const auto pixels=atlas();const auto exportedProject=project(root/"source",pixels);
        WNDCLASSW cls{};cls.lpfnWndProc=DefWindowProcW;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"ArcSpriteSheetGpuProbe";RegisterClassW(&cls);
        auto window=CreateWindowExW(0,cls.lpszClassName,L"SpriteSheet GPU validation",WS_OVERLAPPEDWINDOW,0,0,640,480,nullptr,nullptr,cls.hInstance,nullptr);require(window!=nullptr,"Native window unavailable");
        Rendering::Renderer renderer;Rendering::RendererConfig config;config.nativeWindow=window;config.width=640;config.height=480;config.shaderDirectory=argv[2];config.vsync=false;
        require(renderer.initialize(config),"Renderer initialization failed");const auto texture=Core::Uuid::generate(),animation=Core::Uuid::generate();require(renderer.setTexture(texture,32,32,pixels),"Atlas upload failed");
        Scene::Entity animated;auto content=scene(texture,animation,animated);auto book=std::make_shared<Animation::Flipbook>();book->clips.push_back({"Atlas",true,{{texture,.25,uvs[0]},{texture,.25,uvs[1]},{texture,.25,uvs[2]},{texture,.25,uvs[3]}},{}});
        Animation::AnimatorSystem system(content,[book](Core::Uuid,std::string&){return book;});Rendering::EditorSceneView view;view.orthographicHeight=4;view.clearColor={0,0,0,1};view.showGrid=false;view.showTransformGizmo=false;
        for(int frame=1;frame<=100;++frame) {
            if(frame==30) { // Trigger the mixed model/Sprite path without covering the test pixels.
                Tests::SkeletalFixture fixture(root/"offscreen-model");fixture.glb();std::string error;const auto model=fixture.load(error);require(bool(model),error);require(renderer.setModel(*model),"Resident model upload failed");const auto hidden=content.createEntity("Offscreen mesh");content.getComponent<Scene::TransformComponent>(hidden).translation.x=100;content.addComponent<Scene::MeshRendererComponent>(hidden).meshAsset=model->meshes.front().id;
            }
            require(system.seek(animated,frame<30?0:frame<60?.25:.5),"Animation seek failed");
            if(frame>=30&&frame<60)require(renderer.renderGameViewWithReceipt(0,content).processed(),"Game view submission failed");
            else {
                if(frame>=60)for(auto camera:content.entities())if(content.hasComponent<Scene::CameraComponent>(camera)){view.spatialCamera=content.getComponent<Scene::CameraComponent>(camera);view.cameraWorld=content.worldTransform(camera);break;}
                renderer.renderEditorView(0,content,view);
            }
            renderer.present();MSG message;while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        renderer.shutdown();
        if(Arc::Rendering::Screenshot::finish(0))return 4;
        DestroyWindow(window);std::ofstream(root/"gpu-receipt.json")<<nlohmann::json{{"passed",true},{"project",exportedProject.generic_string()},{"frames",{2,45,90}},{"coverage",{"Scene2D sprite batch","Game mixed batch","Scene3D mixed batch"}}}.dump(2);return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
