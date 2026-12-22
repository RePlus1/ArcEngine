#include "../../src/ArcAssets/IblPrefilter.h"

TEST_CASE("IBL spherical reduction preserves constant radiance and accounts for polar area", "[lighting][imp24]")
{
    namespace Filter=Arc::Assets::Ibl;
    std::vector<float> source(128*64*4,1.F);
    for(unsigned y=0;y<64;++y) for(unsigned x=0;x<128;++x) {
        source[(y*128+x)*4]=4.F;
        source[(y*128+x)*4+1]=y==0 ? 100.F : 0.F;
        source[(y*128+x)*4+2]=y==32 ? 100.F : 0.F;
    }
    const auto image=Filter::detail::resample(source,128,64,64);
    const auto diffuse=Filter::detail::band(image,64,64,1.);
    const auto glossy=Filter::detail::band(image,64,64,.05);
    for(const auto* layer:{&diffuse,&glossy}) {
        CHECK(std::ranges::all_of(*layer,[](auto v){
            return v.w>0 && std::abs(v.r/v.w-4.F)<1e-4F;
        }));
    }
    CHECK(diffuse.front().g>0);
    CHECK(diffuse.front().g/diffuse.front().w<.3F);
    // Integrate cos(latitude)^2 over one equatorial band of width pi/64
    // and the positive half of cos(longitude) over longitude.
    const double delta=std::numbers::pi/64;
    const double band=100*(delta+.5*std::sin(2*delta))/std::numbers::pi;
    CHECK(std::abs(diffuse[16*64].b/diffuse[16*64].w-band)<.02);
    CHECK(glossy[16*64].b/glossy[16*64].w>diffuse[16*64].b/diffuse[16*64].w);
    CHECK_THROWS(Filter::build(128,64,source,500));
    CHECK_THROWS(Filter::build(128,65,source));
    source[0]=std::numeric_limits<float>::infinity();
    CHECK_THROWS(Filter::build(128,64,source));
}

TEST_CASE("IBL prefilter keeps HDR point energy across wrapped GGX layers", "[lighting][imp24]")
{
    namespace Filter=Arc::Assets::Ibl;
    constexpr unsigned w=512;
    std::vector<float> source(w*w*2,1.F);
    source[4*(w/4*w)]=50000.F;
    const auto atlas=Filter::build(w,w/2,source,w);
    REQUIRE(atlas.size()==Filter::atlasWidth(w)*Filter::atlasHeight(w)*4);
    auto at=[&](unsigned x,unsigned y,unsigned c=0) {
        return glm::unpackHalf1x16(atlas.at((y*Filter::atlasWidth(w)+x)*4+c));
    };
    float first=0;
    for(unsigned i=0;i<20;++i) {
        CAPTURE(i);
        const auto tile=Filter::tile(w,i);
        const auto x=tile.x,y=tile.y+tile.width/4;
        CHECK(at(x-1,y)==at(x+tile.width-1,y));
        CHECK(at(x+tile.width,y)==at(x,y));
        CHECK(at(x,y,1)==1.F);
        CHECK(at(x,y)>1.F);
        if(i==0) first=at(x,y);
        if(i==19) {
            // One equatorial texel has solid angle approximately (2 pi / w)^2.
            const float expected=1.F+49999.F*4*std::numbers::pi_v<float>/(w*w);
            CHECK(std::abs(at(x,y)-expected)<.04F);
            CHECK(at(x+tile.width/2,y)==1.F);
            CHECK(first>1000.F);
        }
    }
}
