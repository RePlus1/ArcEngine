#pragma once
#include <Arc/Core/SpriteUv.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Assets/AssetRegistry.h>
#include <algorithm>
#include <cstdint>
#include <deque>
#include <span>
#include <string>
#include <vector>
#include <optional>
#include <string_view>
#include <charconv>
#include <map>
#include <numeric>
#include <nlohmann/json.hpp>

namespace Arc::Assets {
struct SpriteSlice {std::uint32_t x=0,y=0,width=0,height=0;glm::vec4 uvRect{0,0,1,1};std::string name;};
struct SpriteSheetImage {
    std::uint32_t width=0,height=0;
    std::span<const std::uint8_t> rgba8; // Tight rows, top-left origin. Optional unless pixels are inspected.
};
enum class SpriteGridMode {CellSize,RowsColumns};
struct SpriteGridOptions {
    SpriteGridMode mode=SpriteGridMode::CellSize;
    std::uint32_t cellWidth=1,cellHeight=1,columns=1,rows=1;
    std::uint32_t margin=0,spacing=0; // Symmetric margin and inter-cell spacing, in pixels.
    bool skipEmpty=false;
    std::uint8_t alphaThreshold=0; // Occupied iff alpha > threshold.
    std::size_t maxSlices=4096;
};
struct SpriteAutomaticOptions {std::uint8_t alphaThreshold=0;std::size_t maxSlices=4096;std::uint32_t minWidth=1,minHeight=1,mergePadding=0;};
struct SpriteGridRecommendation {std::uint32_t cellWidth=0,cellHeight=0,columns=0,rows=0;};
struct SpriteSliceResult {
    std::vector<SpriteSlice> slices;std::string error;
    explicit operator bool() const noexcept{return error.empty();}
};
inline constexpr std::uint64_t spriteSheetMaxPixels=64ULL*1024*1024;
inline constexpr std::size_t spriteSheetMaxSlices=16384;
inline constexpr std::string_view kSpriteSlicesImportSettingKey="sprite.slices";
namespace SpriteSheetDetail {
inline SpriteSliceResult fail(const char* text){return {{},text};}
inline bool validImage(const SpriteSheetImage& image,bool requirePixels) {
    const auto pixels=std::uint64_t(image.width)*image.height;
    return image.width>0&&image.height>0&&image.width<=16384&&image.height<=16384&&pixels<=spriteSheetMaxPixels
        && ((!requirePixels&&image.rgba8.empty())||image.rgba8.size()==pixels*4);
}
inline SpriteSlice slice(std::uint32_t x,std::uint32_t y,std::uint32_t width,std::uint32_t height,const SpriteSheetImage& image) {
    return {x,y,width,height,{float(double(x)/image.width),float(double(y)/image.height),float(double(x+width)/image.width),float(double(y+height)/image.height)}};
}
}
// Pixel rectangles are authoritative; UVs are deliberately never persisted.
[[nodiscard]] inline std::string serializeSpriteSlices(std::span<const SpriteSlice> slices) {
    if(slices.size()>spriteSheetMaxSlices)throw std::invalid_argument("Sprite slice count exceeds 16384");
    nlohmann::json data={{"version",1},{"slices",nlohmann::json::array()}};
    for(const auto& s:slices) {
        if(!s.width||!s.height||std::uint64_t(s.x)+s.width>UINT32_MAX||std::uint64_t(s.y)+s.height>UINT32_MAX)
            throw std::invalid_argument("Invalid sprite slice pixel rectangle");
        nlohmann::json item={{"x",s.x},{"y",s.y},{"w",s.width},{"h",s.height}};
        if(!s.name.empty())item["name"]=s.name;
        data["slices"].push_back(std::move(item));
    }
    auto text=data.dump();if(text.size()>16*1024*1024)throw std::invalid_argument("Sprite slice JSON exceeds 16 MiB");return text;
}
[[nodiscard]] inline SpriteSliceResult deserializeSpriteSlices(std::string_view jsonText,const SpriteSheetImage& image,std::size_t maxSlices=4096) {
    using namespace SpriteSheetDetail;
    if(!validImage(image,false))return fail("Invalid sprite slice image");
    if(!maxSlices||maxSlices>spriteSheetMaxSlices)return fail("Slice limit must be in [1,16384]");
    if(jsonText.size()>16*1024*1024)return fail("Sprite slice JSON exceeds 16 MiB");
    try {
        const auto data=nlohmann::json::parse(jsonText,[](int depth,nlohmann::json::parse_event_t,nlohmann::json&){if(depth>32)throw std::runtime_error("Sprite slice nesting limit exceeded");return true;});
        const auto& version=data.at("version");if(!version.is_number_integer()||version!=1)return fail("Unsupported sprite slice version");
        const auto& entries=data.at("slices");if(!entries.is_array()||entries.size()>maxSlices)return fail("Invalid sprite slice array or count limit");
        SpriteSliceResult result;
        for(const auto& item:entries) {
            const auto number=[&](const char* key)->std::uint64_t {
                const auto& value=item.at(key);
                if(!value.is_number_integer()||(!value.is_number_unsigned()&&value.get<std::int64_t>()<0))throw std::runtime_error("Sprite slice coordinates must be non-negative integer pixels");
                return value.get<std::uint64_t>();
            };
            const auto x=number("x"),y=number("y"),w=number("w"),h=number("h");
            if(!w||!h||x>image.width||y>image.height||w>image.width-x||h>image.height-y)return fail("Sprite slice rectangle is empty or outside image bounds");
            auto restored=slice(std::uint32_t(x),std::uint32_t(y),std::uint32_t(w),std::uint32_t(h),image);
            if(item.contains("name"))restored.name=item.at("name").get<std::string>();
            result.slices.push_back(std::move(restored));
        }
        return result;
    }catch(const std::exception& e){return {{},std::string("Invalid sprite slice JSON: ")+e.what()};}
}
[[nodiscard]] inline SpriteSliceResult loadTextureSpriteSlices(const AssetImportSettings& settings,const SpriteSheetImage& image) {
    const auto found=settings.find(kSpriteSlicesImportSettingKey);
    if(found==settings.end())return {};
    const auto* text=std::get_if<std::string>(&found->second);
    if(!text)return SpriteSheetDetail::fail("sprite.slices must be a JSON string");
    if(text->empty())return {};
    return deserializeSpriteSlices(*text,image);
}
// Owner-thread operation. Stage the registry update before disk I/O, then publish
// after atomic save, so validation/write failures leave memory and identity intact.
[[nodiscard]] inline bool saveTextureSpriteSlices(const std::filesystem::path& assetsRoot,AssetRegistry& registry,Core::Uuid textureId,
    const SpriteSheetImage& image,std::span<const SpriteSlice> slices,std::string& error) {
    const auto fail=[&](std::string message){error=std::move(message);return false;};
    try {
        const auto* record=registry.find(textureId);
        if(!record||record->type!=AssetType::Texture)return fail("Sprite slices require a registered texture UUID");
        if(!SpriteSheetDetail::validImage(image,false)||slices.size()>4096)return fail("Invalid texture image or sprite slice count (maximum 4096)");
        const auto text=serializeSpriteSlices(slices);const auto checked=deserializeSpriteSlices(text,image);if(!checked)return fail(checked.error);
        const auto root=std::filesystem::canonical(assetsRoot);
        const auto source=std::filesystem::canonical(root/record->relativePath);
        const auto within=[&](const auto& path){const auto relative=path.lexically_relative(root);if(relative.empty()||relative.is_absolute())return false;for(const auto& part:relative)if(part=="..")return false;return true;};
        if(!within(source)||!std::filesystem::is_regular_file(source))return fail("Texture source escapes Assets or is not a regular file");
        const auto meta=AssetMetadataSerializer::metaPathFor(source);
        if(!within(std::filesystem::weakly_canonical(meta)))return fail("Texture metadata escapes Assets");
        const auto loaded=AssetMetadataSerializer::load(meta);if(!loaded)return fail(loaded.message);
        auto metadata=*loaded.metadata;
        if(metadata.id!=textureId||metadata.type!=AssetType::Texture)return fail("Texture metadata UUID or type changed");
        if(slices.empty())metadata.importSettings.erase(std::string(kSpriteSlicesImportSettingKey));
        else metadata.importSettings[std::string(kSpriteSlicesImportSettingKey)]=text;
        auto candidate=registry;if(!candidate.updateMetadata(metadata))return fail("Unable to stage texture metadata update");
        if(!AssetMetadataSerializer::saveAtomic(metadata,meta,&error))return false;
        registry=std::move(candidate);error.clear();return true;
    }catch(const std::exception& e){return fail(std::string("Cannot save texture sprite slices: ")+e.what());}
}

// Row-major, complete cells only. RowsColumns requires integral equal cells.
// Errors return no partial slices; empty transparent images succeed with an empty list.
[[nodiscard]] inline SpriteSliceResult sliceSpriteSheetGrid(const SpriteSheetImage& image,const SpriteGridOptions& options={}) {
    using namespace SpriteSheetDetail;
    if(!validImage(image,options.skipEmpty))return fail("Invalid image dimensions or RGBA8 byte count (maximum 16384 per axis / 64 Mi pixels)");
    if(options.maxSlices==0||options.maxSlices>spriteSheetMaxSlices)return fail("Slice limit must be in [1,16384]");
    const std::uint64_t margin=2ULL*options.margin;
    if(margin>=image.width||margin>=image.height)return fail("Margins leave no image pixels");
    const std::uint64_t width=image.width-margin,height=image.height-margin,spacing=options.spacing;
    std::uint64_t cellWidth=options.cellWidth,cellHeight=options.cellHeight,columns=0,rows=0;
    if(options.mode==SpriteGridMode::CellSize) {
        if(!cellWidth||!cellHeight)return fail("Grid cells require nonzero width and height");
        columns=(width+spacing)/(cellWidth+spacing);rows=(height+spacing)/(cellHeight+spacing);
    }else if(options.mode==SpriteGridMode::RowsColumns) {
        columns=options.columns;rows=options.rows;
        if(!columns||!rows||spacing*(columns-1)>=width||spacing*(rows-1)>=height)return fail("Invalid grid counts or spacing");
        const auto usableWidth=width-spacing*(columns-1),usableHeight=height-spacing*(rows-1);
        if(usableWidth%columns||usableHeight%rows)return fail("Grid counts must divide the usable pixel area into equal cells");
        cellWidth=usableWidth/columns;cellHeight=usableHeight/rows;
    }else return fail("Unknown grid mode");
    if(!options.skipEmpty&&columns*rows>options.maxSlices)return fail("Grid exceeds maximum slice count");
    SpriteSliceResult result;
    for(std::uint64_t row=0;row<rows;++row)for(std::uint64_t column=0;column<columns;++column) {
        const auto x=std::uint32_t(options.margin+column*(cellWidth+spacing)),y=std::uint32_t(options.margin+row*(cellHeight+spacing));
        bool occupied=!options.skipEmpty;
        for(std::uint32_t dy=0;!occupied&&dy<cellHeight;++dy)for(std::uint32_t dx=0;dx<cellWidth;++dx)
            if(image.rgba8[(std::size_t(y+dy)*image.width+x+dx)*4+3]>options.alphaThreshold){occupied=true;break;}
        if(!occupied)continue;
        if(result.slices.size()==options.maxSlices)return fail("Grid exceeds maximum slice count");
        result.slices.push_back(slice(x,y,std::uint32_t(cellWidth),std::uint32_t(cellHeight),image));
    }
    return result;
}
[[nodiscard]] inline std::optional<SpriteSlice> mergeSpriteSlices(const SpriteSheetImage& image,std::span<const SpriteSlice> slices) {
    if(!SpriteSheetDetail::validImage(image,false)||slices.empty())return {};
    std::uint32_t x=image.width,y=image.height;std::uint64_t right=0,bottom=0;
    for(const auto& s:slices) {
        const auto r=std::uint64_t(s.x)+s.width,b=std::uint64_t(s.y)+s.height;
        if(!s.width||!s.height||r>image.width||b>image.height)return {};
        x=std::min(x,s.x);y=std::min(y,s.y);right=std::max(right,r);bottom=std::max(bottom,b);
    }
    return SpriteSheetDetail::slice(x,y,std::uint32_t(right-x),std::uint32_t(bottom-y),image);
}

// Prefer common square tile sizes near 64px, then exact common divisors. No partial cells.
[[nodiscard]] inline std::vector<SpriteGridRecommendation> recommendSpriteGridSizes(std::uint32_t width,std::uint32_t height) {
    if(!SpriteSheetDetail::validImage({width,height,{}},false))return {};
    std::vector<SpriteGridRecommendation> result;
    const auto add=[&](std::uint32_t size) {
        if(!size||width%size||height%size||std::uint64_t(width/size)*(height/size)>4096)return;
        if(std::none_of(result.begin(),result.end(),[&](const auto& r){return r.cellWidth==size;}))result.push_back({size,size,width/size,height/size});
    };
    for(auto size:{64U,32U,128U,48U,24U,16U,70U,96U,256U})add(size);
    const auto common=std::gcd(width,height);
    std::vector<std::uint32_t> divisors;
    for(std::uint32_t d=1;std::uint64_t(d)*d<=common;++d)if(common%d==0){divisors.push_back(d);if(d!=common/d)divisors.push_back(common/d);}
    std::sort(divisors.begin(),divisors.end(),[](auto a,auto b){const auto score=[](auto v){return std::abs(double(v)-64);};return score(a)!=score(b)?score(a)<score(b):a<b;});
    for(auto size:divisors)add(size);
    if(result.size()>8)result.resize(8);
    return result;
}

// Atlas rectangles are stored pixels, not normalized numbers. Rotation cannot be represented by uvRect.
[[nodiscard]] inline SpriteSliceResult parseSpriteSheetAtlas(std::string_view text,const SpriteSheetImage& image,std::size_t maxSlices=4096) {
    using namespace SpriteSheetDetail;
    if(!validImage(image,false))return fail("Invalid atlas image");
    if(!maxSlices||maxSlices>spriteSheetMaxSlices)return fail("Slice limit must be in [1,16384]");
    if(text.size()>16*1024*1024)return fail("Atlas description exceeds 16 MiB");
    try {
        SpriteSliceResult result;
        const auto append=[&](std::uint64_t x,std::uint64_t y,std::uint64_t w,std::uint64_t h,std::string name) {
            if(!w||!h||x>image.width||y>image.height||w>image.width-x||h>image.height-y)throw std::runtime_error("Atlas rectangle is empty or outside image bounds");
            if(result.slices.size()==maxSlices)throw std::runtime_error("Atlas exceeds maximum slice count");
            auto s=slice(std::uint32_t(x),std::uint32_t(y),std::uint32_t(w),std::uint32_t(h),image);s.name=std::move(name);result.slices.push_back(std::move(s));
        };
        if(text.starts_with("\xEF\xBB\xBF"))text.remove_prefix(3);
        while(!text.empty()&&(text.front()==' '||text.front()=='\t'||text.front()=='\r'||text.front()=='\n'))text.remove_prefix(1);
        if(text.empty())return fail("Atlas description is empty");
        if(text.front()=='{') {
            const auto data=nlohmann::json::parse(text,[](int depth,nlohmann::json::parse_event_t,nlohmann::json&){if(depth>32)throw std::runtime_error("Atlas nesting limit exceeded");return true;});
            const auto& frames=data.at("frames");if(!frames.is_object()&&!frames.is_array())throw std::runtime_error("Atlas frames must be a hash or array");
            for(auto it=frames.begin();it!=frames.end();++it) {
                const auto& entry=it.value();if(!entry.is_object())throw std::runtime_error("Invalid atlas frame entry");
                if(entry.contains("rotated")&&(!entry["rotated"].is_boolean()||entry["rotated"].template get<bool>()))throw std::runtime_error("Rotated atlas frames are unsupported by uvRect");
                const auto& frame=entry.at("frame");
                const auto number=[&](const char* key)->std::uint64_t {
                    const auto& v=frame.at(key);if(!v.is_number_integer()||(v.is_number_integer()&&!v.is_number_unsigned()&&v.template get<std::int64_t>()<0))throw std::runtime_error("Atlas coordinates require non-negative integer pixels");
                    return v.template get<std::uint64_t>();
                };
                std::string name=frames.is_object()?it.key():entry.value("filename",std::string{});
                append(number("x"),number("y"),number("w"),number("h"),std::move(name));
            }
        }else if(text.front()=='<') {
            // A small bounded XML scanner: quoted attributes, comments and declarations;
            // no DTDs/external entities. Preserve SubTexture document order.
            std::size_t pos=0;std::vector<std::string> stack;bool root=false,closed=false;
            const auto space=[&](){while(pos<text.size()&&(text[pos]==' '||text[pos]=='\t'||text[pos]=='\r'||text[pos]=='\n'))++pos;};
            const auto word=[&](){const auto start=pos;while(pos<text.size()&&((text[pos]>='a'&&text[pos]<='z')||(text[pos]>='A'&&text[pos]<='Z')||(text[pos]>='0'&&text[pos]<='9')||text[pos]=='_'||text[pos]=='-'||text[pos]==':'))++pos;if(pos==start)throw std::runtime_error("Invalid XML name");return std::string(text.substr(start,pos-start));};
            const auto decode=[](std::string_view value){std::string out;for(std::size_t i=0;i<value.size();++i){if(value[i]!='&'){if(value[i]=='<')throw std::runtime_error("Invalid XML attribute");out+=value[i];continue;}const auto end=value.find(';',i);if(end==value.npos)throw std::runtime_error("Invalid XML entity");const auto entity=value.substr(i,end-i+1);if(entity=="&amp;")out+='&';else if(entity=="&quot;")out+='"';else if(entity=="&apos;")out+='\'';else if(entity=="&lt;")out+='<';else if(entity=="&gt;")out+='>';else throw std::runtime_error("Unsupported XML entity");i=end;}return out;};
            while(pos<text.size()) {
                space();if(pos==text.size())break;
                if(text.substr(pos,4)=="<!--"){const auto end=text.find("-->",pos+4);if(end==text.npos)throw std::runtime_error("Unclosed XML comment");pos=end+3;continue;}
                if(text.substr(pos,2)=="<?"){const auto end=text.find("?>",pos+2);if(end==text.npos||root)throw std::runtime_error("Invalid XML declaration");pos=end+2;continue;}
                if(text[pos++]!='<')throw std::runtime_error("Unexpected XML text");
                const bool closing=pos<text.size()&&text[pos]=='/';if(closing)++pos;const auto tag=word();
                if(closing){space();if(pos==text.size()||text[pos++]!='>'||stack.empty()||stack.back()!=tag)throw std::runtime_error("Mismatched XML closing tag");stack.pop_back();if(stack.empty())closed=true;continue;}
                if(closed)throw std::runtime_error("Multiple XML roots");
                if(!root){if(tag!="TextureAtlas")throw std::runtime_error("Expected TextureAtlas XML root");root=true;}
                std::map<std::string,std::string,std::less<>> attributes;bool self=false;
                while(true){const auto before=pos;space();if(pos==text.size())throw std::runtime_error("Unclosed XML tag");if(text[pos]=='>'){++pos;break;}if(text[pos]=='/'&&pos+1<text.size()&&text[pos+1]=='>'){pos+=2;self=true;break;}if(pos==before)throw std::runtime_error("XML attributes require whitespace");const auto key=word();space();if(pos==text.size()||text[pos++]!='=')throw std::runtime_error("Invalid XML attribute assignment");space();if(pos==text.size()||(text[pos]!='\''&&text[pos]!='"'))throw std::runtime_error("XML attribute requires quotes");const auto quote=text[pos++];const auto end=text.find(quote,pos);if(end==text.npos)throw std::runtime_error("Unclosed XML attribute");if(!attributes.emplace(key,decode(text.substr(pos,end-pos))).second)throw std::runtime_error("Duplicate XML attribute");pos=end+1;}
                if(tag=="SubTexture") {
                    if(stack.empty()||stack.back()!="TextureAtlas")throw std::runtime_error("SubTexture must belong to TextureAtlas");
                    if(auto it=attributes.find("rotated");it!=attributes.end()&&it->second!="false"&&it->second!="0")throw std::runtime_error("Rotated atlas frames are unsupported by uvRect");
                    const auto number=[&](const char* key){const auto& value=attributes.at(key);std::uint64_t n=0;const auto parsed=std::from_chars(value.data(),value.data()+value.size(),n);if(parsed.ec!=std::errc{}||parsed.ptr!=value.data()+value.size())throw std::runtime_error("Atlas coordinates require integer pixels");return n;};
                    append(number("x"),number("y"),number("width"),number("height"),attributes.contains("name")?attributes.at("name"):std::string{});
                }else if(tag!="TextureAtlas"||!stack.empty())throw std::runtime_error("Unsupported atlas XML tag");
                if(!self){if(stack.size()>=32)throw std::runtime_error("XML nesting limit exceeded");stack.push_back(tag);}else if(stack.empty())closed=true;
            }
            if(!root||!closed||!stack.empty())throw std::runtime_error("Incomplete atlas XML");
        }else return fail("Unsupported atlas description format");
        if(result.slices.empty())return fail("Atlas contains no slices");
        return result;
    }catch(const std::exception& e){return {{},std::string("Invalid atlas: ")+e.what()};}
}

// Four-neighbour alpha components. Merge before noise filtering; padding is the
// maximum empty pixel gap on each axis (not twice the configured padding).
[[nodiscard]] inline SpriteSliceResult sliceSpriteSheetAutomatic(const SpriteSheetImage& image,const SpriteAutomaticOptions& options={}) {
    using namespace SpriteSheetDetail;
    if(!validImage(image,true))return fail("Invalid image dimensions or RGBA8 byte count (maximum 16384 per axis / 64 Mi pixels)");
    if(options.maxSlices==0||options.maxSlices>spriteSheetMaxSlices)return fail("Slice limit must be in [1,16384]");
    if(!options.minWidth||!options.minHeight)return fail("Minimum slice dimensions must be positive");
    const auto pixels=std::uint32_t(std::uint64_t(image.width)*image.height);
    std::vector<std::uint8_t> visited((std::size_t(pixels)+7)/8,0);std::deque<std::uint32_t> queue;SpriteSliceResult result;
    const auto enqueue=[&](std::uint32_t index) {
        const auto mask=std::uint8_t(1U<<(index%8));auto& byte=visited[index/8];
        if(byte&mask)return;byte|=mask;
        if(image.rgba8[std::size_t(index)*4+3]>options.alphaThreshold)queue.push_back(index);
    };
    for(std::uint32_t index=0;index<pixels;++index) {
        enqueue(index);if(queue.empty())continue;
        if(result.slices.size()==spriteSheetMaxSlices)return fail("Automatic component work limit exceeded");
        std::uint32_t minX=image.width,minY=image.height,maxX=0,maxY=0;
        while(!queue.empty()) {
            const auto current=queue.front();queue.pop_front();const auto x=current%image.width,y=current/image.width;
            minX=std::min(minX,x);minY=std::min(minY,y);maxX=std::max(maxX,x);maxY=std::max(maxY,y);
            if(x>0)enqueue(current-1);if(x+1<image.width)enqueue(current+1);
            if(y>0)enqueue(current-image.width);if(y+1<image.height)enqueue(current+image.width);
        }
        result.slices.push_back(slice(minX,minY,maxX-minX+1,maxY-minY+1,image));
    }
    if(options.mergePadding>0) {
        bool changed=true;
        while(changed) {
            changed=false;
            for(std::size_t i=0;i<result.slices.size();++i)for(std::size_t j=i+1;j<result.slices.size();) {
                const auto& a=result.slices[i];const auto& b=result.slices[j];const std::uint64_t padding=options.mergePadding;
                if(std::uint64_t(a.x)<=std::uint64_t(b.x)+b.width+padding&&std::uint64_t(b.x)<=std::uint64_t(a.x)+a.width+padding
                    &&std::uint64_t(a.y)<=std::uint64_t(b.y)+b.height+padding&&std::uint64_t(b.y)<=std::uint64_t(a.y)+a.height+padding) {
                    const SpriteSlice pair[]{a,b};result.slices[i]=*mergeSpriteSlices(image,pair);result.slices.erase(result.slices.begin()+j);changed=true;
                }else ++j;
            }
        }
    }
    std::erase_if(result.slices,[&](const auto& s){return s.width<options.minWidth||s.height<options.minHeight;});
    if(result.slices.size()>options.maxSlices)return fail("Automatic slicing exceeds maximum slice count");
    std::stable_sort(result.slices.begin(),result.slices.end(),[](const auto& a,const auto& b){return a.y!=b.y?a.y<b.y:a.x<b.x;});
    return result;
}
}
