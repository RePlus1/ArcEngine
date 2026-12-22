#include <Arc/Assets/SpriteSheet.h>
#include <Arc/Renderer/SpriteUv.h>
#include <Arc/Scene/ComponentRegistry.h>

TEST_CASE("SpriteSheet UV codecs preserve loose frames and reject malformed rectangles", "[spritesheet][animation-a1][serialization]") {
    using namespace Arc;A1Fixture f;std::string error;
    auto json=nlohmann::json::parse(Assets::serializeFlipbook(f.data));CHECK_FALSE(json["clips"][0]["frames"][0].contains("uvRect"));
    const auto legacy=Assets::parseFlipbook(json.dump(),error);REQUIRE(legacy);CHECK(legacy->clips[0].frames[0].uvRect==Core::fullSpriteUv);
    const glm::vec4 uv(.25F,.5F,.75F,1);auto sheet=f.data;sheet.clips[0].frames[0].uvRect=uv;
    const auto parsed=Assets::parseFlipbook(Assets::serializeFlipbook(sheet),error);REQUIRE(parsed);CHECK(parsed->clips[0].frames[0].uvRect==uv);
    for(const auto& bad:std::vector<nlohmann::json>{nullptr,true,"uv",{0,0,1},{0,0,1,1,1},{false,0,1,1},{0,0,"1",1},{0,0,0,1},{0,1,1,1},{-.1,0,1,1},{0,0,1.1,1},{0,0,1.0000000001,1},{-1e-100,0,1,1}}) {
        auto invalid=json;invalid["clips"][0]["frames"][0]["uvRect"]=bad;CHECK_FALSE(Assets::parseFlipbook(invalid.dump(),error));
    }
    for(const auto& uvBad:std::array{glm::vec4(0,0,0,1),glm::vec4(1,0,0,1),glm::vec4(0,-.1F,1,1),glm::vec4(0,0,1,2),glm::vec4(std::numeric_limits<float>::quiet_NaN(),0,1,1),glm::vec4(0,0,std::numeric_limits<float>::infinity(),1)}) {
        Scene::SpriteComponent sprite;sprite.uvRect=uvBad;CHECK_FALSE(Scene::validSprite(sprite));sheet.clips[0].frames[0].uvRect=uvBad;CHECK_FALSE(Animation::valid(sheet,error));CHECK_THROWS(Assets::serializeFlipbook(sheet));
    }
    for(float u:{0.F,1.F})for(float v:{0.F,1.F}) {
        CHECK(Rendering::spriteCornerUv(Core::fullSpriteUv,u,v)==glm::vec2(u,v));CHECK(Rendering::spriteCornerUv(uv,u,v)==glm::vec2(u==0?.25F:.75F,v==0?.5F:1));
    }
}

TEST_CASE("SpriteSheet scene optional UV defaults legacy data and preserves prefab reflection and undo", "[spritesheet][serialization][editor]") {
    using namespace Arc;Editor::EditorServices editor;const auto e=editor.editScene().createEntity("Sheet sprite");auto& sprite=editor.editScene().addComponent<Scene::SpriteComponent>(e);
    const auto legacy=Scene::SceneSerializer::serialize(editor.editScene());CHECK(legacy.find("spriteUV")==std::string::npos);
    auto v16=legacy;v16.replace(0,v16.find('\n'),"ARC_SCENE 16");const auto old=Scene::SceneSerializer::deserialize(v16);REQUIRE(old);CHECK(old.scene->getComponent<Scene::SpriteComponent>(e).uvRect==Core::fullSpriteUv);
    const glm::vec4 uv(0,.5F,.5F,1);REQUIRE(editor.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(e,"Sprite","uvRect",uv)));CHECK(sprite.uvRect==uv);
    const auto encoded=Scene::SceneSerializer::serialize(editor.editScene());CHECK(encoded.find("spriteUV ")!=std::string::npos);const auto decoded=Scene::SceneSerializer::deserialize(encoded);INFO(decoded.message);REQUIRE(decoded);CHECK(decoded.scene->getComponent<Scene::SpriteComponent>(e).uvRect==uv);
    REQUIRE(editor.undo());CHECK(sprite.uvRect==Core::fullSpriteUv);REQUIRE(editor.redo());CHECK(sprite.uvRect==uv);
    const auto* contract=Scene::ComponentRegistry::builtin("Sprite");REQUIRE(contract);const auto* field=contract->findField("uvRect");REQUIRE(field);CHECK_FALSE(field->write(&sprite,glm::vec4(1,0,0,1)));CHECK(sprite.uvRect==uv);
    std::string error;const auto prefab=Scene::Prefab::capture(editor.editScene(),e,error);REQUIRE(prefab);Scene::Scene target;const auto instance=prefab->instantiate(target,{0,0},error);REQUIRE(instance);CHECK(target.getComponent<Scene::SpriteComponent>(*instance).uvRect==uv);
    auto invalid=encoded;const auto start=invalid.find("spriteUV "),end=invalid.find('\n',start);invalid.replace(start,end-start,"spriteUV 0 0 0 1");CHECK_FALSE(Scene::SceneSerializer::deserialize(invalid));
}

TEST_CASE("SpriteSheet animation samples writes and restores both texture and UV independently", "[spritesheet][animation-a1]") {
    using namespace Arc;A1Fixture f;auto data=std::make_shared<Animation::Flipbook>(f.data);
    const std::array<glm::vec4,4> rectangles{{{0,0,.5F,.5F},{.5F,0,1,.5F},{0,.5F,.5F,1},{.5F,.5F,1,1}}};
    for(auto& clip:data->clips)for(std::size_t i=0;i<clip.frames.size();++i){clip.frames[i].texture=f.textures[0];clip.frames[i].uvRect=rectangles[i];}
    Animation::FlipbookPlayer player;REQUIRE(player.bind(data));CHECK(player.sample().uvRect==rectangles[0]);REQUIRE(player.advance(.125));CHECK(player.sample().uvRect==rectangles[1]);
    const auto preview=Editor::previewFlipbook(data,0,.25);REQUIRE(preview);CHECK(preview->uvRect==rectangles[2]);
    Scene::Scene scene;const auto a=scene.createEntity(),b=scene.createEntity();for(auto e:{a,b}){auto& s=scene.addComponent<Scene::SpriteComponent>(e);s.textureAsset=f.textures[3];s.uvRect={.1F,.2F,.8F,.9F};scene.addComponent<Scene::AnimatorComponent>(e).animationAsset=f.animation;}
    scene.getComponent<Scene::AnimatorComponent>(b).paused=true;
    Animation::AnimatorSystem system(scene,[&](Core::Uuid,std::string&){return data;});static_cast<void>(system.advance(.125));
    CHECK(scene.getComponent<Scene::SpriteComponent>(a).textureAsset==f.textures[0]);CHECK(scene.getComponent<Scene::SpriteComponent>(a).uvRect==rectangles[1]);CHECK(scene.getComponent<Scene::SpriteComponent>(b).uvRect==rectangles[0]);
    REQUIRE(system.seek(a,.375));CHECK(scene.getComponent<Scene::SpriteComponent>(a).uvRect==rectangles[3]);REQUIRE(scene.removeComponent<Scene::AnimatorComponent>(a));static_cast<void>(system.advance(0));
    CHECK(scene.getComponent<Scene::SpriteComponent>(a).textureAsset==f.textures[3]);CHECK(scene.getComponent<Scene::SpriteComponent>(a).uvRect==glm::vec4(.1F,.2F,.8F,.9F));system.clear();CHECK(scene.getComponent<Scene::SpriteComponent>(b).uvRect==glm::vec4(.1F,.2F,.8F,.9F));
}

TEST_CASE("SpriteSheet UV asset editing preserves byte exact old source through one undo redo", "[spritesheet][animation-a1][editor]") {
    using namespace Arc;A1Fixture f;Editor::EditorServices editor;REQUIRE(editor.configureProjectScripting(f.project,f.assets));
    const auto path=f.project.assetsPath()/"Animations/Hero.arcflipbook";const auto hash=Assets::AssetCache::hashFile(path);REQUIRE(hash);auto changed=f.data;changed.clips[0].frames[0].uvRect={.5F,.5F,1,1};
    auto status=std::make_shared<std::string>();REQUIRE(editor.executeCommand(std::make_unique<Editor::EditFlipbookCommand>(f.project,f.assets,f.animation,editor.documentId(),editor.documentGeneration(),*hash,changed,status)));CHECK(editor.commandHistory().undoCount()==1);
    std::string error;const auto parsed=Assets::loadFlipbook(path,error);REQUIRE(parsed);CHECK(parsed->clips[0].frames[0].uvRect==changed.clips[0].frames[0].uvRect);
    REQUIRE(editor.undo());CHECK(Assets::AssetCache::hashFile(path)==hash);REQUIRE(editor.redo());const auto redone=Assets::loadFlipbook(path,error);REQUIRE(redone);CHECK(redone->clips[0].frames[0].uvRect==changed.clips[0].frames[0].uvRect);
    Assets::AssetImportQueue queue(f.project.assetsPath(),f.project.cachePath());queue.enqueue(*f.assets.find(f.animation));queue.waitIdle();auto completed=queue.drainCompleted();REQUIRE(completed.size()==1);INFO(completed.front().diagnostics.size());REQUIRE(completed.front().succeeded);REQUIRE(queue.commit(completed.front(),f.assets));
    auto provider=Assets::flipbookProvider(f.project.assetsPath(),f.assets);const auto loaded=provider(f.animation,error);REQUIRE(loaded);CHECK(loaded->clips[0].frames[0].uvRect==changed.clips[0].frames[0].uvRect);
}

TEST_CASE("SpriteSheet grid cell counts margins spacing emptiness and overflow are deterministic", "[spritesheet][slicing]") {
    using namespace Arc::Assets;SpriteGridOptions options;options.cellWidth=3;options.cellHeight=2;options.margin=1;options.spacing=1;
    const SpriteSheetImage image{13,7,{}};auto result=sliceSpriteSheetGrid(image,options);REQUIRE(result);REQUIRE(result.slices.size()==6);
    for(std::size_t i=0;i<6;++i){const auto& s=result.slices[i];CHECK(s.x==1+(i%3)*4);CHECK(s.y==1+(i/3)*3);CHECK(s.width==3);CHECK(s.height==2);CHECK(Arc::Core::validSpriteUv(s.uvRect));}
    options.mode=SpriteGridMode::RowsColumns;options.columns=3;options.rows=2;const auto counts=sliceSpriteSheetGrid(image,options);REQUIRE(counts);REQUIRE(counts.slices.size()==6);for(std::size_t i=0;i<6;++i)CHECK(counts.slices[i].uvRect==result.slices[i].uvRect);
    options.columns=5;CHECK_FALSE(sliceSpriteSheetGrid(image,options));options.columns=3;options.maxSlices=5;CHECK_FALSE(sliceSpriteSheetGrid(image,options));
    std::vector<std::uint8_t> rgba(4*4*4,0);rgba[(2*4+2)*4+3]=128;SpriteGridOptions skip;skip.cellWidth=skip.cellHeight=2;skip.skipEmpty=true;skip.alphaThreshold=127;
    const auto nonempty=sliceSpriteSheetGrid({4,4,rgba},skip);REQUIRE(nonempty);REQUIRE(nonempty.slices.size()==1);CHECK(nonempty.slices[0].uvRect==glm::vec4(.5F,.5F,1,1));skip.alphaThreshold=128;CHECK(sliceSpriteSheetGrid({4,4,rgba},skip).slices.empty());
    CHECK_FALSE(sliceSpriteSheetGrid({4,4,{}},skip));CHECK_FALSE(sliceSpriteSheetGrid({4,4,std::span(rgba).first(63)},skip));
    skip.skipEmpty=false;skip.margin=std::numeric_limits<std::uint32_t>::max();CHECK_FALSE(sliceSpriteSheetGrid({4,4,{}},skip));skip.margin=0;skip.cellWidth=0;CHECK_FALSE(sliceSpriteSheetGrid({4,4,{}},skip));
    CHECK_FALSE(sliceSpriteSheetGrid({0,1,{}}));CHECK_FALSE(sliceSpriteSheetGrid({std::numeric_limits<std::uint32_t>::max(),2,{}}));
    SpriteGridOptions many;many.maxSlices=3;const auto limited=sliceSpriteSheetGrid({2,2,{}},many);CHECK_FALSE(limited);CHECK(limited.slices.empty());many.maxSlices=0;CHECK_FALSE(sliceSpriteSheetGrid({1,1,{}},many));
    SpriteGridOptions partial;partial.cellWidth=partial.cellHeight=3;const auto edge=sliceSpriteSheetGrid({5,5,{}},partial);REQUIRE(edge);CHECK(edge.slices.size()==1);
}

TEST_CASE("SpriteSheet automatic slicing uses four neighbours sorted bounds thresholds and bounded output", "[spritesheet][slicing]") {
    using namespace Arc::Assets;std::vector<std::uint8_t> rgba(8*6*4,0);
    const auto pixel=[&](int x,int y,std::uint8_t alpha=255){rgba[(y*8+x)*4+3]=alpha;};
    pixel(6,0);pixel(7,0);pixel(7,1);pixel(0,1);pixel(0,2);pixel(1,2);pixel(3,3);pixel(4,4);pixel(7,5,127);
    SpriteAutomaticOptions options;options.alphaThreshold=127;const auto result=sliceSpriteSheetAutomatic({8,6,rgba},options);REQUIRE(result);REQUIRE(result.slices.size()==4);
    const std::array<std::array<std::uint32_t,4>,4> expected{{{6,0,2,2},{0,1,2,2},{3,3,1,1},{4,4,1,1}}};
    for(std::size_t i=0;i<4;++i){const auto& s=result.slices[i];CHECK(std::array{s.x,s.y,s.width,s.height}==expected[i]);CHECK(Arc::Core::validSpriteUv(s.uvRect));}
    options.maxSlices=3;const auto limited=sliceSpriteSheetAutomatic({8,6,rgba},options);CHECK_FALSE(limited);CHECK(limited.slices.empty());options.maxSlices=0;CHECK_FALSE(sliceSpriteSheetAutomatic({8,6,rgba},options));
    options={};options.alphaThreshold=255;CHECK(sliceSpriteSheetAutomatic({8,6,rgba},options).slices.empty());CHECK_FALSE(sliceSpriteSheetAutomatic({8,6,{}},{}));
    std::fill(rgba.begin(),rgba.end(),255);const auto solid=sliceSpriteSheetAutomatic({8,6,rgba});REQUIRE(solid);REQUIRE(solid.slices.size()==1);CHECK(solid.slices[0].uvRect==Arc::Core::fullSpriteUv);
    const std::array<std::uint8_t,4> one{255,0,0,255};const auto single=sliceSpriteSheetAutomatic({1,1,one});REQUIRE(single);REQUIRE(single.slices.size()==1);CHECK(single.slices[0].width==1);
    std::vector<std::uint8_t> line(128*4,255);const auto thin=sliceSpriteSheetAutomatic({1,128,line});REQUIRE(thin);CHECK(thin.slices.size()==1);CHECK(thin.slices[0].height==128);
}
