#include <Arc/Core/SurfaceMaterial.h>
#include <nlohmann/json.hpp>
#include <set>

namespace Arc::Core
{
std::string serializeSurfaceMaterial(const SurfaceMaterial& s)
{
    if(!validSurfaceMaterial(s))throw std::invalid_argument("Invalid surface parameters");
    const auto id=[](Uuid value){return value.isValid()?value.toString():"none";};
    return nlohmann::json{{"version",1},{"mode",s.mode},{"baseColor",{s.baseColor.x,s.baseColor.y,s.baseColor.z,s.baseColor.w}},
        {"emissive",{s.emissive.x,s.emissive.y,s.emissive.z}},{"metallic",s.metallic},{"roughness",s.roughness},
        {"normalScale",s.normalScale},{"occlusion",s.occlusion},{"toonBands",s.toonBands},
        {"alphaMode",s.alphaMode},{"alphaCutoff",s.alphaCutoff},{"doubleSided",s.doubleSided},
        {"baseTexture",id(s.baseTexture)},{"normalTexture",id(s.normalTexture)},
        {"metallicRoughnessTexture",id(s.metallicRoughnessTexture)},{"occlusionTexture",id(s.occlusionTexture)},
        {"emissiveTexture",id(s.emissiveTexture)}}.dump();
}
std::optional<SurfaceMaterial> parseSurfaceMaterial(std::string_view text,std::string& error)
{
    try {
        if(text.size()>32768)throw std::runtime_error("Material exceeds 32 KiB");
        std::set<std::string> keys;
        const auto j=nlohmann::json::parse(text,[&](int depth,nlohmann::json::parse_event_t event,nlohmann::json& value){
            if(depth>8)throw std::runtime_error("Material nesting limit exceeded");
            if(event==nlohmann::json::parse_event_t::key&&!keys.insert(value.get<std::string>()).second)
                throw std::runtime_error("Duplicate material field");
            return true;
        });
        if(!j.at("version").is_number_integer()||j.at("version")!=1||j.size()!=17||!j.at("mode").is_number_integer()
            ||!j.at("toonBands").is_number_integer()||!j.at("alphaMode").is_number_integer())
            throw std::runtime_error("Unsupported material schema/version");
        SurfaceMaterial s;
        const auto& c=j.at("baseColor");const auto& e=j.at("emissive");
        if(!c.is_array()||c.size()!=4||!e.is_array()||e.size()!=3)throw std::runtime_error("Invalid material vector");
        s.baseColor={c[0].get<float>(),c[1].get<float>(),c[2].get<float>(),c[3].get<float>()};
        s.emissive={e[0].get<float>(),e[1].get<float>(),e[2].get<float>()};
        s.mode=j.at("mode").get<int>();s.metallic=j.at("metallic").get<float>();s.roughness=j.at("roughness").get<float>();
        s.normalScale=j.at("normalScale").get<float>();s.occlusion=j.at("occlusion").get<float>();
        s.toonBands=j.at("toonBands").get<int>();s.alphaMode=j.at("alphaMode").get<int>();
        s.alphaCutoff=j.at("alphaCutoff").get<float>();s.doubleSided=j.at("doubleSided").get<bool>();
        const auto uuid=[&](const char* name){const auto value=j.at(name).get<std::string>();
            if(value=="none")return Uuid{};const auto id=Uuid::parse(value);if(!id)throw std::runtime_error("Invalid material texture UUID");return *id;};
        s.baseTexture=uuid("baseTexture");s.normalTexture=uuid("normalTexture");
        s.metallicRoughnessTexture=uuid("metallicRoughnessTexture");s.occlusionTexture=uuid("occlusionTexture");s.emissiveTexture=uuid("emissiveTexture");
        if(!validSurfaceMaterial(s))throw std::runtime_error("Material parameter outside supported range");
        error.clear();return s;
    }catch(const std::exception& e){error=e.what();return {};}
}
}
