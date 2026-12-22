#include <Arc/Assets/SpriteSheet.h>
#include <Arc/Assets/AssetCache.h>

TEST_CASE("IMP18 slice pixel JSON roundtrips names and recomputes UV for current texture size", "[imp18][spritesheet][metadata]") {
    using namespace Arc::Assets;
    const SpriteSlice slices[]{{0,0,32,32,{9,9,9,9},"idle"},{32,16,64,16,{},"run & jump"}};
    const auto text=serializeSpriteSlices(slices);CHECK(text.find('\n')==std::string::npos);CHECK(text.find("uvRect")==std::string::npos);
    const auto loaded=deserializeSpriteSlices(text,{128,64,{}});INFO(loaded.error);REQUIRE(loaded);REQUIRE(loaded.slices.size()==2);
    CHECK(loaded.slices[0].name=="idle");CHECK(loaded.slices[1].name=="run & jump");CHECK(loaded.slices[1].x==32);CHECK(loaded.slices[1].y==16);CHECK(loaded.slices[1].width==64);CHECK(loaded.slices[1].height==16);CHECK(loaded.slices[1].uvRect==glm::vec4(.25F,.25F,.75F,.5F));
    const auto resized=deserializeSpriteSlices(text,{256,128,{}});REQUIRE(resized);CHECK(resized.slices[1].uvRect==glm::vec4(.125F,.125F,.375F,.25F));CHECK(resized.slices[1].width==64);
    REQUIRE(deserializeSpriteSlices(serializeSpriteSlices({}),{128,64,{}}));CHECK(deserializeSpriteSlices(serializeSpriteSlices({}),{128,64,{}}).slices.empty());
    AssetImportSettings settings;CHECK(loadTextureSpriteSlices(settings,{}));settings[std::string(kSpriteSlicesImportSettingKey)]=std::string{};CHECK(loadTextureSpriteSlices(settings,{}));settings[std::string(kSpriteSlicesImportSettingKey)]=true;CHECK_FALSE(loadTextureSpriteSlices(settings,{128,64,{}}));
    settings[std::string(kSpriteSlicesImportSettingKey)]=text;REQUIRE(loadTextureSpriteSlices(settings,{128,64,{}}));
}

TEST_CASE("IMP18 slice JSON rejects corruption bounds types overflow and limits without partial results", "[imp18][spritesheet][metadata]") {
    using namespace Arc::Assets;const SpriteSheetImage image{64,64,{}};const SpriteSlice valid{0,0,32,32,{},"ok"};const auto original=nlohmann::json::parse(serializeSpriteSlices(std::span(&valid,1)));
    for(const auto& bad:std::vector<nlohmann::json>{0,2,true,"1",nullptr}){auto data=original;data["version"]=bad;CHECK_FALSE(deserializeSpriteSlices(data.dump(),image));}
    for(const auto& bad:std::vector<nlohmann::json>{-1,true,.5,"0",18446744073709551615ULL}){auto data=original;data["slices"][0]["x"]=bad;CHECK_FALSE(deserializeSpriteSlices(data.dump(),image));}
    for(const auto& bad:std::vector<nlohmann::json>{0,-1,65}){auto data=original;data["slices"][0]["w"]=bad;CHECK_FALSE(deserializeSpriteSlices(data.dump(),image));}
    auto mixed=original;mixed["slices"].push_back({{"x",63},{"y",0},{"w",2},{"h",1}});const auto failed=deserializeSpriteSlices(mixed.dump(),image);CHECK_FALSE(failed);CHECK(failed.slices.empty());CHECK_FALSE(failed.error.empty());
    CHECK_FALSE(deserializeSpriteSlices("broken",image));CHECK_FALSE(deserializeSpriteSlices("{}",image));CHECK_FALSE(deserializeSpriteSlices(original.dump(),{}));CHECK_FALSE(deserializeSpriteSlices(original.dump(),image,0));
    auto many=original;many["slices"].push_back(many["slices"][0]);CHECK_FALSE(deserializeSpriteSlices(many.dump(),image,1));
    auto bad=valid;bad.width=0;CHECK_THROWS(serializeSpriteSlices(std::span(&bad,1)));bad=valid;bad.x=UINT32_MAX;CHECK_THROWS(serializeSpriteSlices(std::span(&bad,1)));
}

TEST_CASE("IMP18 texture sidecar persists clears and preserves UUID settings references and failure atomicity", "[imp18][spritesheet][metadata]") {
    using namespace Arc;using namespace Assets;
    const auto root=std::filesystem::temp_directory_path()/("imp18-"+Core::Uuid::generate().toString());std::filesystem::create_directories(root);
    const auto source=root/"atlas.png";std::ofstream(source,std::ios::binary)<<"Source bytes stay unchanged; image dimensions are caller supplied";
    AssetMetadata metadata;metadata.id=Core::Uuid::generate();metadata.type=AssetType::Texture;metadata.importer="TextureImporter";metadata.importerVersion=1;metadata.importSettings["srgb"]=true;
    const auto path=AssetMetadataSerializer::metaPathFor(source);std::string error;REQUIRE(AssetMetadataSerializer::saveAtomic(metadata,path,&error));AssetRegistry registry;REQUIRE(registry.registerAsset(metadata,"atlas.png",AssetImportStatus::Ready));
    const auto dependent=registry.registerAsset(AssetType::Scene,"Main.arcscene");REQUIRE(dependent);REQUIRE(registry.setDependencies(*dependent,{metadata.id}));const auto sourceHash=AssetCache::hashFile(source);
    const SpriteSheetImage image{128,64,{}};const SpriteSlice slices[]{{0,0,32,32,{},"idle"},{32,16,64,16,{},"jump"}};
    REQUIRE(saveTextureSpriteSlices(root,registry,metadata.id,image,slices,error));CHECK(error.empty());CHECK(registry.find(metadata.id)->id==metadata.id);CHECK(registry.find(metadata.id)->status==AssetImportStatus::NotImported);CHECK(registry.find(*dependent)->dependencies==std::vector{metadata.id});
    const auto disk=AssetMetadataSerializer::load(path);REQUIRE(disk);CHECK(disk.metadata->id==metadata.id);CHECK(disk.metadata->importer==metadata.importer);CHECK(std::get<bool>(disk.metadata->importSettings.at("srgb")));
    const auto decoded=loadTextureSpriteSlices(disk.metadata->importSettings,image);REQUIRE(decoded);REQUIRE(decoded.slices.size()==2);CHECK(decoded.slices[1].name=="jump");CHECK(decoded.slices[1].uvRect==glm::vec4(.25F,.25F,.75F,.5F));CHECK(registry.find(metadata.id)->importSettings==disk.metadata->importSettings);
    const auto savedHash=AssetCache::hashFile(path);const auto savedSettings=registry.find(metadata.id)->importSettings;auto invalid=slices[0];invalid.x=128;
    CHECK_FALSE(saveTextureSpriteSlices(root,registry,metadata.id,image,std::span(&invalid,1),error));CHECK_FALSE(error.empty());CHECK(AssetCache::hashFile(path)==savedHash);CHECK(registry.find(metadata.id)->importSettings==savedSettings);
    CHECK_FALSE(saveTextureSpriteSlices(root,registry,*dependent,image,slices,error));CHECK_FALSE(saveTextureSpriteSlices(root,registry,Core::Uuid::generate(),image,slices,error));
    REQUIRE(saveTextureSpriteSlices(root,registry,metadata.id,image,{},error));const auto cleared=AssetMetadataSerializer::load(path);REQUIRE(cleared);CHECK_FALSE(cleared.metadata->importSettings.contains(kSpriteSlicesImportSettingKey));CHECK_FALSE(registry.find(metadata.id)->importSettings.contains(kSpriteSlicesImportSettingKey));CHECK(cleared.metadata->id==metadata.id);CHECK(AssetCache::hashFile(source)==sourceHash);
    auto foreign=*cleared.metadata;foreign.id=Core::Uuid::generate();REQUIRE(AssetMetadataSerializer::saveAtomic(foreign,path,&error));const auto foreignHash=AssetCache::hashFile(path);const auto before=registry.find(metadata.id)->importSettings;CHECK_FALSE(saveTextureSpriteSlices(root,registry,metadata.id,image,slices,error));CHECK(AssetCache::hashFile(path)==foreignHash);CHECK(registry.find(metadata.id)->importSettings==before);
    std::filesystem::rename(path,root/"sidecar.retained");CHECK_FALSE(saveTextureSpriteSlices(root,registry,metadata.id,image,slices,error));CHECK_FALSE(std::filesystem::exists(path));CHECK(registry.find(metadata.id)->importSettings==before);
    // Retain fixture directories, including sidecars, under D-drive TEMP.
}
