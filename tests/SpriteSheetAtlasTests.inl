#include <Arc/Assets/SpriteSheet.h>

TEST_CASE("IMP17 atlas XML and JSON preserve ordered named mixed-size rectangles", "[imp17][spritesheet]") {
    using namespace Arc::Assets;const SpriteSheetImage image{128,64,{}};
    const auto xml=R"xml(<?xml version="1.0"?><!-- atlas --><TextureAtlas imagePath='atlas.png'>
      <SubTexture height='32' name='square &amp; one' width="32" y='0' x="0"/>
      <SubTexture name="wide" x="32" y="0" width="64" height="32"></SubTexture>
      <SubTexture x='0' y='32' width='32' height='16' name='half'/></TextureAtlas>)xml";
    const auto result=parseSpriteSheetAtlas(xml,image);INFO(result.error);REQUIRE(result);REQUIRE(result.slices.size()==3);
    CHECK(result.slices[0].name=="square & one");CHECK(result.slices[1].width==64);CHECK(result.slices[2].height==16);CHECK(result.slices[2].uvRect==glm::vec4(0,.5F,.25F,.75F));
    nlohmann::json hash;hash["frames"]=nlohmann::json::object();nlohmann::json array;array["frames"]=nlohmann::json::array();
    for(const auto& slice:result.slices){nlohmann::json item={{"frame",{{"x",slice.x},{"y",slice.y},{"w",slice.width},{"h",slice.height}}},{"rotated",false}};hash["frames"][slice.name]=item;item["filename"]=slice.name;array["frames"].push_back(item);}
    for(const auto& text:{hash.dump(),array.dump()}){const auto parsed=parseSpriteSheetAtlas(text,image);INFO(parsed.error);REQUIRE(parsed);REQUIRE(parsed.slices.size()==3);for(int i=0;i<3;++i){const auto found=std::find_if(result.slices.begin(),result.slices.end(),[&](const auto& v){return v.name==parsed.slices[i].name;});REQUIRE(found!=result.slices.end());CHECK(parsed.slices[i].uvRect==found->uvRect);}}
}

TEST_CASE("IMP17 atlas malformed and out of bounds input fails without partial slices", "[imp17][spritesheet]") {
    using namespace Arc::Assets;const SpriteSheetImage image{64,64,{}};
    for(const auto text:{"", "garbage", "{}", "{\"frames\":[]}", "<TextureAtlas/>", "<TextureAtlas><SubTexture x='0' y='0' width='1' height='1'/>", "<!DOCTYPE TextureAtlas><TextureAtlas/>", "<TextureAtlas><SubTexture x='0' x='1' y='0' width='1' height='1'/></TextureAtlas>", "<TextureAtlas><SubTexture x='0' y='0' width='65' height='1'/></TextureAtlas>", "<TextureAtlas><SubTexture x='0' y='0' width='0' height='1'/></TextureAtlas>", "<TextureAtlas><SubTexture x='-1' y='0' width='1' height='1'/></TextureAtlas>"}){const auto r=parseSpriteSheetAtlas(text,image);CHECK_FALSE(r);CHECK_FALSE(r.error.empty());CHECK(r.slices.empty());}
    nlohmann::json valid={{"frames",nlohmann::json::array({{{"filename","one"},{"frame",{{"x",0},{"y",0},{"w",64},{"h",64}}}}})}};
    REQUIRE(parseSpriteSheetAtlas(valid.dump(),image));
    for(const auto& bad:std::vector<nlohmann::json>{-1,true,"0",.5,18446744073709551615ULL}){auto value=valid;value["frames"][0]["frame"]["x"]=bad;const auto r=parseSpriteSheetAtlas(value.dump(),image);CHECK_FALSE(r);CHECK(r.slices.empty());}
    auto rotated=valid;rotated["frames"][0]["rotated"]=true;CHECK_FALSE(parseSpriteSheetAtlas(rotated.dump(),image));
    auto many=valid;many["frames"].push_back(many["frames"][0]);CHECK_FALSE(parseSpriteSheetAtlas(many.dump(),image,1));CHECK_FALSE(parseSpriteSheetAtlas(valid.dump(),image,0));CHECK_FALSE(parseSpriteSheetAtlas(valid.dump(),{0,64,{}}));
}

TEST_CASE("IMP17 grid recommendations are useful exact bounded and unique", "[imp17][spritesheet]") {
    using namespace Arc::Assets;const auto result=recommendSpriteGridSizes(640,640);REQUIRE(result.size()>=3);CHECK(result.size()<=8);
    for(auto size:{64U,32U,128U})CHECK(std::any_of(result.begin(),result.end(),[&](const auto& r){return r.cellWidth==size&&r.cellHeight==size;}));
    for(auto dimensions:std::array{std::pair{640U,640U},std::pair{630U,420U},std::pair{127U,127U},std::pair{1U,1U}}){std::set<std::uint32_t> seen;for(const auto& r:recommendSpriteGridSizes(dimensions.first,dimensions.second)){CHECK(seen.insert(r.cellWidth).second);CHECK(r.columns*r.rows<=4096);CHECK(r.columns*r.cellWidth==dimensions.first);CHECK(r.rows*r.cellHeight==dimensions.second);}}
    CHECK(recommendSpriteGridSizes(0,640).empty());CHECK(recommendSpriteGridSizes(UINT32_MAX,640).empty());
}

TEST_CASE("IMP17 manual merging recomputes pixel bounds UVs and rejects invalid selection", "[imp17][spritesheet]") {
    using namespace Arc::Assets;const SpriteSheetImage image{100,80,{}};const SpriteSlice slices[]{{10,20,10,10,{}},{20,25,30,15,{}}};
    const auto merged=mergeSpriteSlices(image,slices);REQUIRE(merged);CHECK(merged->x==10);CHECK(merged->y==20);CHECK(merged->width==40);CHECK(merged->height==20);CHECK(merged->uvRect==glm::vec4(.1F,.25F,.5F,.5F));CHECK(merged->name.empty());
    CHECK_FALSE(mergeSpriteSlices(image,{}));auto bad=slices[0];bad.width=UINT32_MAX;CHECK_FALSE(mergeSpriteSlices(image,std::span(&bad,1)));bad.width=0;CHECK_FALSE(mergeSpriteSlices(image,std::span(&bad,1)));
}

TEST_CASE("IMP17 automatic slicing merges transitively before filtering and preserves defaults", "[imp17][spritesheet]") {
    using namespace Arc::Assets;std::vector<std::uint8_t> rgba(12*6*4,0);for(int x:{0,2,4})rgba[x*4+3]=255;rgba[(4*12+10)*4+3]=255;
    const SpriteSheetImage image{12,6,rgba};const auto original=sliceSpriteSheetAutomatic(image);REQUIRE(original);CHECK(original.slices.size()==4);
    SpriteAutomaticOptions options;options.minWidth=3;CHECK(sliceSpriteSheetAutomatic(image,options).slices.empty());options.mergePadding=1;
    const auto merged=sliceSpriteSheetAutomatic(image,options);REQUIRE(merged);REQUIRE(merged.slices.size()==1);CHECK(merged.slices[0].x==0);CHECK(merged.slices[0].width==5);CHECK(merged.slices[0].height==1);options.minHeight=2;CHECK(sliceSpriteSheetAutomatic(image,options).slices.empty());
    options.minHeight=1;options.maxSlices=1;REQUIRE(sliceSpriteSheetAutomatic(image,options));options.minWidth=0;CHECK_FALSE(sliceSpriteSheetAutomatic(image,options));
    options={};options.mergePadding=UINT32_MAX;const auto all=sliceSpriteSheetAutomatic(image,options);REQUIRE(all);CHECK(all.slices.size()==1);CHECK(all.slices[0].width==11);CHECK(all.slices[0].height==5);
    SpriteSlice legacy{0,0,1,1,{0,0,1,1}};CHECK(legacy.name.empty());SpriteAutomaticOptions aggregate{127,100};CHECK(aggregate.minWidth==1);CHECK(aggregate.mergePadding==0);
}
