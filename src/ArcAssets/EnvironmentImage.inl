#include <Arc/Assets/EnvironmentImage.h>
#include <glm/gtc/packing.hpp>
#include <bit>
#include <cmath>
#include <fstream>
#include <sstream>
#include <span>
#include <stdexcept>

namespace Arc::Assets
{
namespace panorama
{
using Bytes=std::span<const std::uint8_t>;
void check(bool ok)
{
    if (!ok) throw std::runtime_error("ENV_IMAGE_INVALID: invalid or unsupported panorama");
}

struct Reader {
    Bytes bytes;
    Bytes take(std::size_t n) {
        check(n<=bytes.size());
        auto result=bytes.first(n);
        bytes=bytes.subspan(n);
        return result;
    }
    unsigned byte() { return take(1)[0]; }
    std::uint32_t word() {
        const auto v=take(4);
        return v[0]|(v[1]<<8)|(v[2]<<16)|(std::uint32_t(v[3])<<24);
    }
    std::string token(char end=0) {
        std::string s;
        while (auto c=byte()) {
            if (c==end) return s;
            check(s.size()<1024);
            if (c!='\r') s.push_back(char(c));
        }
        check(end==0);
        return s;
    }
};

EnvironmentImage allocate(unsigned w,unsigned h)
{
    check(w && h && w<=4096 && h<=2048);
    return {w,h,std::vector<float>(std::size_t(w)*h*4,1.F)};
}

EnvironmentImage radiance(Reader r)
{
    auto magic=r.token('\n');
    check(magic=="#?RADIANCE" || magic=="#?RGBE");
    bool format=false;
    for (unsigned i=0;;++i) {
        check(i<256);
        auto s=r.token('\n');
        if (s.empty()) break;
        if (s=="FORMAT=32-bit_rle_rgbe") format=true;
    }
    std::istringstream size(r.token('\n'));
    std::string yAxis,xAxis;
    unsigned w=0,h=0;
    check(format && (size>>yAxis>>h>>xAxis>>w) && yAxis=="-Y" && xAxis=="+X");
    auto image=allocate(w,h);
    std::vector<unsigned char> row(w*4);
    for (unsigned y=0;y<h;++y) {
        check(r.bytes.size()>=4);
        if (w>=8 && r.bytes[0]==2 && r.bytes[1]==2 && r.bytes[2]<128) {
            auto head=r.take(4);
            check(unsigned(head[2]*256+head[3])==w);
            for (unsigned c=0;c<4;++c) {
                for (unsigned x=0;x<w;) {
                    const auto code=r.byte(),count=code>128?code-128:code;
                    check(count && count<=w-x);
                    const auto v=code>128?r.byte():0;
                    for (unsigned i=0;i<count;++i) row[4*(x++)+c]=static_cast<unsigned char>(code>128?v:r.byte());
                }
            }
        } else {
            auto raw=r.take(w*4);
            std::copy(raw.begin(),raw.end(),row.begin());
        }
        for (unsigned x=0;x<w;++x) {
            const auto e=row[x*4+3];
            const float scale=e?std::ldexp(1.F,int(e)-136):0.F;
            for (unsigned c=0;c<3;++c) image.rgba[(y*w+x)*4+c]=row[x*4+c]*scale;
        }
    }
    check(r.bytes.empty());
    return image;
}

// Single-part uncompressed RGB(A) scanlines. Offsets need not be ordered.
EnvironmentImage exr(Reader r)
{
    const auto file=r.bytes;
    check(r.word()==20000630 && r.word()==2);
    unsigned w=0,h=0,mask=0,stride=0;
    bool raw=false;
    std::vector<std::pair<unsigned,unsigned>> channels;
    for (unsigned i=0;;++i) {
        check(i<256);
        auto name=r.token();
        if (name.empty()) break;
        auto type=r.token();
        Reader field{r.take(r.word())};
        if (name=="compression") {
            check(!raw && type=="compression" && field.bytes.size()==1);
            if (field.byte()!=0) throw std::runtime_error("ENV_EXR_COMPRESSION: require uncompressed scanlines");
            raw=true;
        } else if (name=="dataWindow") {
            check(!w && type=="box2i" && field.bytes.size()==16 && field.word()==0 && field.word()==0);
            w=field.word()+1;
            h=field.word()+1;
        } else if (name=="channels") {
            check(!mask && type=="chlist");
            while (true) {
                auto channel=field.token();
                if (channel.empty()) break;
                auto index=std::string_view("RGBA").find(channel);
                check(channel.size()==1 && index<4 && !(mask&(1u<<index)));
                mask|=1u<<index;
                const auto kind=field.word();
                field.take(4);
                check((kind==1 || kind==2) && field.word()==1 && field.word()==1);
                channels.emplace_back(unsigned(index),kind*2);
                stride+=kind*2;
            }
            check(field.bytes.empty());
        }
    }
    check(raw && (mask&7)==7 && h<=2048 && w<=4096);
    auto table=r.take(h*8);
    Reader offsets{table};
    auto image=allocate(w,h);
    std::vector<bool> seen(h);
    for (unsigned i=0;i<h;++i) {
        auto offset=offsets.word();
        check(offsets.word()==0 && offset>=file.size()-r.bytes.size() && offset<file.size());
        Reader scan{file.subspan(offset)};
        auto y=scan.word();
        check(y<h && !seen[y] && scan.word()==w*stride);
        seen[y]=true;
        for (auto [component,bytes]:channels)
            for (unsigned x=0;x<w;++x) {
                float value;
                if (bytes==4) value=std::bit_cast<float>(scan.word());
                else {
                    auto v=scan.take(2);
                    value=glm::unpackHalf1x16(static_cast<std::uint16_t>(v[0]+256*v[1]));
                }
                image.rgba[(y*w+x)*4+component]=value;
            }
    }
    return image;
}
}
bool isEnvironmentImage(const std::filesystem::path& path)
{
    auto ext=path.extension().string();
    for(auto& c:ext) if(c>='A' && c<='Z') c=char(c+32);
    return ext==".hdr" || ext==".exr";
}

bool loadEnvironmentImage(const std::filesystem::path& path,EnvironmentImage& result,std::string& error)
{
    try {
        auto size=std::filesystem::file_size(path);
        panorama::check(size>0 && size<=144*1024*1024 && isEnvironmentImage(path));
        std::vector<std::uint8_t> data(size);
        std::ifstream input(path,std::ios::binary);
        panorama::check(bool(input.read(reinterpret_cast<char*>(data.data()),size)));
        auto ext=path.extension().string();
        auto image=(ext[1]=='h'||ext[1]=='H')?panorama::radiance({data}):panorama::exr({data});
        for (auto& v:image.rgba) {
            panorama::check(std::isfinite(v) && v<=65504.F);
            v=std::max(0.F,v);
        }
        result=std::move(image);
        error.clear();
        return true;
    } catch(const std::exception& e) { error=e.what(); return false; }
}
}
