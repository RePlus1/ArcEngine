#include <Arc/Assets/Flipbook.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <map>
namespace Arc::Assets {
std::string serializeFlipbook(const Animation::Flipbook& asset) {
    std::string error;if(!Animation::valid(asset,error))throw std::invalid_argument(error);
    nlohmann::json j={{"format","ARC_FLIPBOOK"},{"version",1},{"clips",nlohmann::json::array()}};
    for(const auto& c:asset.clips) {
        nlohmann::json clip={{"name",c.name},{"loop",c.loop},{"frames",nlohmann::json::array()},{"markers",nlohmann::json::array()}};
        for(const auto& f:c.frames) {
            nlohmann::json frame={{"texture",f.texture.toString()},{"duration",f.duration}};
            if(f.uvRect!=Core::fullSpriteUv)frame["uvRect"]={f.uvRect.x,f.uvRect.y,f.uvRect.z,f.uvRect.w};
            clip["frames"].push_back(std::move(frame));
        }
        for(const auto& m:c.markers)clip["markers"].push_back({{"time",m.time},{"name",m.name},{"payload",m.payload}});
        j["clips"].push_back(std::move(clip));
    }
    return j.dump(2);
}
std::optional<Animation::Flipbook> parseFlipbook(std::string_view text,std::string& error) {
    try {
        if(text.size()>4*1024*1024)throw std::runtime_error("Flipbook exceeds 4 MiB");
        const auto j=nlohmann::json::parse(text,[](int depth,nlohmann::json::parse_event_t,nlohmann::json&){if(depth>32)throw std::runtime_error("Flipbook nesting limit exceeded");return true;});if(j.at("format")!="ARC_FLIPBOOK"||j.at("version")!=1)throw std::runtime_error("Unsupported flipbook format/version");
        const auto& clips=j.at("clips");if(!clips.is_array()||clips.empty()||clips.size()>64)throw std::runtime_error("Invalid clip count");
        Animation::Flipbook asset;
        for(const auto& c:clips) {
            Animation::Clip clip;clip.name=c.at("name").get<std::string>();clip.loop=c.at("loop").get<bool>();
            const auto& frames=c.at("frames");const auto& markers=c.at("markers");
            if(!frames.is_array()||frames.size()>4096||!markers.is_array()||markers.size()>256)throw std::runtime_error("Invalid frame/marker count");
            for(const auto& f:frames) {
                auto id=Core::Uuid::parse(f.at("texture").get<std::string>());if(!id)throw std::runtime_error("Invalid frame texture UUID");
                Animation::Frame frame{*id,f.at("duration").get<double>()};
                if(f.contains("uvRect")) {
                    const auto& uv=f.at("uvRect");if(!uv.is_array()||uv.size()!=4)throw std::runtime_error("Frame uvRect requires four numbers");
                    for(int k=0;k<4;++k) {
                        if(!uv[k].is_number())throw std::runtime_error("Frame uvRect requires four numbers");
                        const double value=uv[k].get<double>();
                        if(!std::isfinite(value)||value<0||value>1)throw std::runtime_error("Frame uvRect values must be in [0,1]");
                        frame.uvRect[k]=static_cast<float>(value);
                    }
                }
                clip.frames.push_back(frame);
            }
            for(const auto& m:markers)clip.markers.push_back({m.at("time").get<double>(),m.at("name").get<std::string>(),m.at("payload").get<std::string>()});
            asset.clips.push_back(std::move(clip));
        }
        if(!Animation::valid(asset,error))return {};error.clear();return asset;
    }catch(const std::exception& e){error=e.what();return {};}
}
std::optional<Animation::Flipbook> loadFlipbook(const std::filesystem::path& path,std::string& error) {
    std::error_code ec;const auto size=std::filesystem::file_size(path,ec);
    if(ec||size>4*1024*1024){error="Flipbook unavailable or exceeds 4 MiB";return {};}
    std::ifstream in(path,std::ios::binary);std::string text(std::istreambuf_iterator<char>{in},{});
    if(!in||text.size()>4*1024*1024){error="Cannot read flipbook";return {};}return parseFlipbook(text,error);
}
Animation::FlipbookProvider flipbookProvider(const std::filesystem::path& root,const AssetRegistry& registry) {
    struct Cached {std::string signature,error;std::shared_ptr<const Animation::Flipbook> asset;};
    auto cache=std::make_shared<std::map<Core::Uuid,Cached>>();
    return [root,&registry,cache](Core::Uuid id,std::string& error)->std::shared_ptr<const Animation::Flipbook> {
        const auto* record=registry.find(id);
        if(!record||record->type!=AssetType::Flipbook||(record->status!=AssetImportStatus::Ready&&record->status!=AssetImportStatus::NotImported)){error="Flipbook is unavailable in this project";return {};}
        if(!cache->contains(id)&&cache->size()>=1024){error="Flipbook cache limit exceeded";return {};}
        auto& entry=(*cache)[id];const auto signature=record->contentHash+"/"+record->relativePath.generic_string();
        if(entry.signature!=signature||(!entry.asset&&entry.error.empty())) {
            entry.signature=signature;entry.error.clear();std::error_code ec;
            const auto canonicalRoot=std::filesystem::weakly_canonical(root,ec);const auto path=std::filesystem::weakly_canonical(root/record->relativePath,ec);
            auto relative=path.lexically_relative(canonicalRoot);bool within=!ec&&!relative.empty()&&!relative.is_absolute();for(const auto& p:relative)if(p=="..")within=false;
            auto meta=within?AssetMetadataSerializer::load(AssetMetadataSerializer::metaPathFor(path)):AssetMetadataLoadResult{};
            if(!within||!meta||meta.metadata->id!=id||meta.metadata->type!=AssetType::Flipbook)entry.error="Flipbook path or identity mismatch";
            else if(auto decoded=loadFlipbook(path,entry.error)) {
                bool references=true;
                for(const auto& c:decoded->clips)for(const auto& f:c.frames)if(!registry.isValidReference(f.texture,AssetType::Texture))references=false;
                if(references)entry.asset=std::make_shared<const Animation::Flipbook>(std::move(*decoded));else entry.error="Missing or invalid frame texture reference";
            }
        }
        error=entry.error;return entry.asset; // Preserve last good version on failed reimport.
    };
}
}
