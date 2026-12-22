#include <Arc/Assets/Model.h>
#include <Arc/Assets/ModelImageBudget.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Core/Path.h>
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#include <nlohmann/json.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <fstream>
#include <algorithm>
#include <set>
#include <cstring>
#include <limits>
#include <numeric>
#include <bit>
#include <span>
#include <array>
#include <cwctype>
#include <iomanip>
#include <locale>
#include <sstream>

namespace Arc::Assets
{
ModelImageDimensions readModelImageDimensions(std::span<const std::uint8_t> encoded)
{
    if (encoded.size() > 24 && std::memcmp(encoded.data(), "\x89PNG\r\n\x1a\n", 8) == 0)
    {
        const auto bigEndian = [&](std::size_t at) {
            return (std::uint32_t(encoded[at]) << 24) | (std::uint32_t(encoded[at + 1]) << 16)
                | (std::uint32_t(encoded[at + 2]) << 8) | encoded[at + 3];
        };
        return {bigEndian(16), bigEndian(20)};
    }
    if (encoded.size() <= 3 || encoded[0] != 255 || encoded[1] != 216)
        throw std::runtime_error("Only PNG/JPEG model images are supported");
    for (std::size_t at = 2; at + 3 < encoded.size();)
    {
        if (encoded[at++] != 255) throw std::runtime_error("Invalid JPEG marker");
        while (at < encoded.size() && encoded[at] == 255) ++at;
        if (at == encoded.size()) throw std::runtime_error("Truncated JPEG");
        const auto marker = encoded[at++];
        if (marker == 217 || marker == 218) break;
        if (marker == 1 || (marker >= 208 && marker <= 215)) continue;
        if (encoded.size() - at < 2) throw std::runtime_error("Truncated JPEG segment");
        const auto field = [&](std::size_t offset) {
            return (std::uint32_t(encoded[offset]) << 8) | encoded[offset + 1];
        };
        const auto length = field(at);
        if (length < 2 || length > encoded.size() - at) throw std::runtime_error("Invalid JPEG segment");
        if ((marker >= 192 && marker <= 195) || (marker >= 197 && marker <= 199)
            || (marker >= 201 && marker <= 203) || (marker >= 205 && marker <= 207))
        {
            if (length < 8) throw std::runtime_error("Invalid JPEG frame");
            return {field(at + 5), field(at + 3)};
        }
        at += length;
    }
    throw std::runtime_error("JPEG model image has no frame dimensions");
}

std::uint64_t modelImageRgbaBytes(ModelImageDimensions image, std::uint64_t alreadyDecodedBytes)
{
    constexpr double bytesPerMiB = 1024.0 * 1024;
    constexpr double bytesPerMB = 1000000.0;
    constexpr std::uint64_t bytesPerPixel = 4;
    const auto pixels = std::uint64_t(image.width) * image.height;
    const bool valid = image.width && image.height &&
        image.width <= MaxModelImageDimension && image.height <= MaxModelImageDimension;
    if (valid && alreadyDecodedBytes <= ModelImageDecodeBudget
        && pixels <= (ModelImageDecodeBudget - alreadyDecodedBytes) / bytesPerPixel)
        return pixels * bytesPerPixel;

    // A corrupt 32-bit PNG dimension can overflow an integer RGBA8 byte count.
    // Compute the textual estimate separately after the integer budget check.
    const auto imageBytes = static_cast<double>(pixels) * bytesPerPixel;
    std::ostringstream message;
    message.imbue(std::locale::classic());
    message << std::fixed << std::setprecision(2)
        << (valid ? "Model image decode budget exceeded" : "Invalid model image dimensions")
        << ": " << image.width << 'x' << image.height << ", " << pixels << " pixels, "
        << imageBytes / bytesPerMiB << " MiB (" << imageBytes / bytesPerMB << " MB) RGBA8";
    if (valid)
    {
        const auto totalPixels = alreadyDecodedBytes / bytesPerPixel + pixels;
        const auto totalBytes = static_cast<double>(alreadyDecodedBytes) + imageBytes;
        message << "; model total " << totalPixels << " pixels, " << totalBytes / bytesPerMiB
            << " MiB (" << totalBytes / bytesPerMB << " MB); limit "
            << ModelImageDecodeBudget / (1024 * 1024) << " MiB; over "
            << totalPixels - ModelImageDecodeBudget / bytesPerPixel << " pixels (" << std::setprecision(6)
            << (totalBytes - ModelImageDecodeBudget) / bytesPerMiB << " MiB)";
    }
    else message << "; width and height must be 1.." << MaxModelImageDimension << " pixels";
    throw std::runtime_error(message.str());
}

namespace
{
using Json=nlohmann::json;
void require(bool condition,const char* message) { if(!condition) throw std::runtime_error(message); }
std::vector<std::uint8_t> readBytes(const std::filesystem::path& path,std::uint64_t limit)
{
    const auto size=std::filesystem::file_size(path);require(size<=limit,"Model input exceeds byte budget");
    std::ifstream in(path,std::ios::binary);require(bool(in),"Unable to open model input");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    in.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
    require(bool(in),"Unable to read complete model input");return bytes;
}
std::filesystem::path boundedFromCanonicalRoot(const std::filesystem::path& base,const std::filesystem::path& path)
{
    const auto canonical=std::filesystem::canonical(path);
    const auto relative=canonical.lexically_relative(base);
    require(!relative.empty()&&!relative.is_absolute()&&*relative.begin()!="..","Model resource escapes Assets root");
    return canonical;
}
std::filesystem::path boundedPath(const std::filesystem::path& root,const std::filesystem::path& path)
{return boundedFromCanonicalRoot(std::filesystem::canonical(root),path);}
std::string decodeUri(std::string_view uri)
{
    std::string out;
    for(std::size_t i=0;i<uri.size();++i) {
        char c=uri[i];if(c=='%') {
            require(i+2<uri.size(),"Invalid percent URI");
            auto hex=[](char v)->int{if(v>='0'&&v<='9')return v-'0';if(v>='a'&&v<='f')return v-'a'+10;if(v>='A'&&v<='F')return v-'A'+10;return -1;};
            const int a=hex(uri[i+1]),b=hex(uri[i+2]);require(a>=0&&b>=0,"Invalid percent URI");c=static_cast<char>(a*16+b);i+=2;
        }
        require(c!='\0'&&c!='\\'&&c!=':'&&c!='?'&&c!='#',"Unsupported model resource URI");out+=c;
    }
    require(!out.empty()&&out.front()!='/',"Absolute model URI rejected");return out;
}
std::vector<std::uint8_t> decodeBase64(std::string_view body,std::uint64_t limit)
{
    require(body.size()%4==0&&body.size()/4*3<=limit+2,"Invalid or oversized base64");
    std::vector<std::uint8_t> out;out.reserve(body.size()/4*3);
    // A cache can contain tens of millions of characters. Decode through a
    // byte lookup rather than searching the alphabet for every character.
    static constexpr auto alphabet=[] {
        std::array<int,256> table{};table.fill(-1);
        constexpr std::string_view letters="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for(std::size_t i=0;i<letters.size();++i)table[static_cast<unsigned char>(letters[i])]=static_cast<int>(i);
        return table;
    }();
    for(std::size_t i=0;i<body.size();i+=4) {
        std::uint32_t n=0;int pad=0;
        for(int j=0;j<4;++j){const char c=body[i+j];if(c=='='){require(i+4==body.size()&&j>=2,"Invalid base64 padding");++pad;n<<=6;}else{require(pad==0,"Invalid base64 padding");const auto v=alphabet[static_cast<unsigned char>(c)];require(v>=0,"Invalid base64 character");n=(n<<6)|static_cast<unsigned>(v);}}
        out.push_back(static_cast<std::uint8_t>(n>>16));if(pad<2)out.push_back(static_cast<std::uint8_t>(n>>8));if(pad<1)out.push_back(static_cast<std::uint8_t>(n));
    }
    require(out.size()<=limit,"Decoded data URI exceeds budget");return out;
}
std::vector<std::uint8_t> dataUri(std::string_view uri,std::uint64_t limit,bool image)
{
    const auto comma=uri.find(',');require(comma!=std::string_view::npos,"Invalid data URI");
    const auto header=uri.substr(0,comma);
    require(image?(header=="data:image/png;base64"||header=="data:image/jpeg;base64"):
        (header=="data:application/octet-stream;base64"||header=="data:application/gltf-buffer;base64"),"Unsupported data URI MIME");
    return decodeBase64(uri.substr(comma+1),limit);
}
std::string utf8Path(const std::filesystem::path& p){const auto text=p.generic_u8string();return std::string(text.begin(),text.end());}
bool finite(glm::vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
void decomposeModelNodeMatrix(const glm::mat4& m,Scene::TransformComponent& transform)
{
    // A small change of model units is not singular. glm::decompose<float>
    // rejects determinants below float epsilon, e.g. a perfectly orthogonal
    // 0.0037 scale. Test the normalized basis instead of its dimensional volume.
    require(Animation::affine(m),"Node matrix contains unsupported shear or perspective");
    glm::dmat3 basis;glm::dvec3 scale;
    for(int column=0;column<3;++column){
        auto axis=glm::dvec3(m[column]);scale[column]=glm::length(axis);
        require(std::isfinite(scale[column])&&scale[column]>0,"Node matrix cannot be represented as TRS");
        basis[column]=axis/scale[column];
    }
    for(int a=0;a<3;++a)for(int b=a+1;b<3;++b)
        require(std::abs(glm::dot(basis[a],basis[b]))<=1e-5,"Node matrix contains unsupported shear or perspective");
    const auto determinant=glm::determinant(basis);
    require(std::isfinite(determinant)&&std::abs(std::abs(determinant)-1)<=1e-5,"Node matrix cannot be represented as TRS");
    // Match the existing GLM convention for reflected TRS matrices.
    if(determinant<0){scale=-scale;basis=-basis;}
    transform.translation=glm::vec3(m[3]);transform.scale=glm::vec3(scale);
    transform.rotation=glm::quat(glm::normalize(glm::quat_cast(basis)));
}
Json vec(glm::vec3 v){return Json::array({v.x,v.y,v.z});}
Json vec(glm::vec4 v){return Json::array({v.x,v.y,v.z,v.w});}
glm::vec3 read3(const Json& j){require(j.is_array()&&j.size()==3,"Invalid cached vec3");glm::vec3 v{j[0].get<float>(),j[1].get<float>(),j[2].get<float>()};require(finite(v),"Nonfinite cached vector");return v;}
Core::Uuid uuid(const Json& j){auto id=Core::Uuid::parse(j.get<std::string>());require(id.has_value(),"Invalid model UUID");return *id;}
Core::Uuid optionalUuid(const Json& j){return j=="none"?Core::Uuid{}:uuid(j);}
std::string idText(Core::Uuid id){return id.isValid()?id.toString():"none";}
std::string encodeBytes(std::span<const std::uint8_t> bytes)
{
    constexpr std::string_view alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;out.reserve((bytes.size()+2)/3*4);
    for(std::size_t i=0;i<bytes.size();i+=3) {
        const unsigned n=(unsigned(bytes[i])<<16)|(i+1<bytes.size()?unsigned(bytes[i+1])<<8:0)|(i+2<bytes.size()?bytes[i+2]:0);
        out+=alphabet[n>>18];out+=alphabet[(n>>12)&63];
        out+=i+1<bytes.size()?alphabet[(n>>6)&63]:'=';out+=i+2<bytes.size()?alphabet[n&63]:'=';
    }
    return out;
}
std::vector<std::uint8_t> decodeBytes(const Json& value,std::uint64_t limit)
{
    return decodeBase64(value.get_ref<const std::string&>(),limit);
}
void appendWord(std::vector<std::uint8_t>& bytes,std::uint32_t word)
{
    for(unsigned shift=0;shift<32;shift+=8)bytes.push_back(static_cast<std::uint8_t>(word>>shift));
}
std::uint32_t readWord(std::span<const std::uint8_t> bytes,std::size_t offset)
{
    return unsigned(bytes[offset])|(unsigned(bytes[offset+1])<<8)|(unsigned(bytes[offset+2])<<16)|(unsigned(bytes[offset+3])<<24);
}

}

std::optional<std::vector<std::filesystem::path>> modelSourceFiles(
    const std::filesystem::path& source, std::string& error,
    const std::filesystem::path& packageRoot)
try {
    error.clear();
    const auto root=std::filesystem::canonical(packageRoot.empty()?source.parent_path():packageRoot);
    const auto path=boundedFromCanonicalRoot(root,source);
    const auto bytes=readBytes(path,ModelMaxSourceBytes);
    cgltf_options options{};cgltf_data* raw=nullptr;
    require(cgltf_parse(&options,bytes.data(),bytes.size(),&raw)==cgltf_result_success,
        "Invalid glTF/GLB container or JSON");
    std::unique_ptr<cgltf_data,decltype(&cgltf_free)> data(raw,cgltf_free);
    std::set<std::filesystem::path> files{path.lexically_relative(root)};
    std::uint64_t total=bytes.size();
    const auto add=[&](char* uri) {
        if(!uri)return;
        const auto length=cgltf_decode_string(uri);
        require(length==std::strlen(uri),"Embedded NUL in model URI");
        if(std::string_view(uri).starts_with("data:"))return;
        const auto relative=(path.parent_path()/Core::pathFromUtf8(decodeUri(uri))).lexically_normal().lexically_relative(root);
        require(!relative.empty()&&*relative.begin()!="..","Model dependency escapes source package");
        auto extension=relative.extension().wstring();
        std::transform(extension.begin(),extension.end(),extension.begin(),[](wchar_t c){return std::towlower(c);});
        require(extension!=L".meta","Model dependencies cannot supply asset identity sidecars");
        const auto dependency=boundedFromCanonicalRoot(root,root/relative);
        require(std::filesystem::is_regular_file(dependency),"Model dependency is not a regular file");
        if(files.insert(relative).second) {
            const auto size=std::filesystem::file_size(dependency);
            require(size<=ModelMaxResolvedBytes-total,"Model package exceeds byte budget");total+=size;
        }
    };
    for(std::size_t i=0;i<data->buffers_count;++i)add(data->buffers[i].uri);
    for(std::size_t i=0;i<data->images_count;++i)add(data->images[i].uri);
    return std::vector<std::filesystem::path>(files.begin(),files.end());
}catch(const std::exception& exception){error=exception.what();return {};}

#include "SkeletalModel.inl"

std::optional<ModelAsset> importModel(const std::filesystem::path& source,const std::filesystem::path& assetRoot,
    const AssetMetadata& metadata,std::string& error)
try
{
    error.clear();ModelAsset result;result.id=metadata.id;result.settings=metadata.importSettings;
    const auto canonicalRoot=std::filesystem::canonical(assetRoot);
    const auto path=boundedFromCanonicalRoot(canonicalRoot,source);const auto before=AssetCache::hashFile(path);require(bool(before),"Cannot hash model");auto sourceBytes=readBytes(path,ModelMaxSourceBytes);require(AssetCache::hashFile(path)==before,"Model changed while reading");
    std::uint64_t used=sourceBytes.size();
    auto file=[&](const std::filesystem::path& p) {
        const auto actual=boundedFromCanonicalRoot(canonicalRoot,p);const auto original=AssetCache::hashFile(actual);require(bool(original),"Cannot hash dependency");auto bytes=readBytes(actual,ModelMaxResolvedBytes-used);used+=bytes.size();require(AssetCache::hashFile(actual)==original,"Dependency changed while reading");
        result.inputs.emplace(utf8Path(actual.lexically_relative(canonicalRoot)),*original);return bytes;
    };
    result.inputs.emplace(utf8Path(path.lexically_relative(canonicalRoot)),*before);
    cgltf_options options{};cgltf_data* raw=nullptr;
    require(cgltf_parse(&options,sourceBytes.data(),sourceBytes.size(),&raw)==cgltf_result_success,"Invalid glTF/GLB container or JSON");
    std::unique_ptr<cgltf_data,decltype(&cgltf_free)> data(raw,cgltf_free);
    // cgltf 1.15 deliberately leaves JSON string escapes for the caller to decode.
    const auto decodeString=[](char* text){if(text){const auto length=cgltf_decode_string(text);require(length==std::strlen(text),"Embedded NUL in model string");}};
    for(std::size_t i=0;i<data->buffers_count;++i)decodeString(data->buffers[i].uri);
    for(std::size_t i=0;i<data->images_count;++i){decodeString(data->images[i].uri);decodeString(data->images[i].mime_type);decodeString(data->images[i].name);}
    for(std::size_t i=0;i<data->meshes_count;++i)decodeString(data->meshes[i].name);
    for(std::size_t i=0;i<data->materials_count;++i)decodeString(data->materials[i].name);
    for(std::size_t i=0;i<data->nodes_count;++i)decodeString(data->nodes[i].name);
    for(std::size_t i=0;i<data->extensions_required_count;++i)decodeString(data->extensions_required[i]);
    for(std::size_t i=0;i<data->extensions_used_count;++i)decodeString(data->extensions_used[i]);
    require(data->asset.version&&std::string_view(data->asset.version)=="2.0","Only glTF 2.0 is supported");
    require(data->nodes_count<=ModelMaxNodes&&data->scenes_count>0,"Invalid scene or node budget");
    require(data->skins_count<=64&&data->animations_count<=256,"Skeletal resource budget exceeded");
    for(std::size_t i=0;i<data->skins_count;++i)decodeString(data->skins[i].name);
    for(std::size_t i=0;i<data->animations_count;++i)decodeString(data->animations[i].name);
    for(std::size_t i=0;i<data->extensions_required_count;++i)
        require(std::string_view(data->extensions_required[i])=="KHR_materials_unlit","Unsupported required model extension");
    for(std::size_t i=0;i<data->extensions_used_count;++i)
        if(std::string_view(data->extensions_used[i])!="KHR_materials_unlit")result.warnings.push_back(std::string("Optional extension ignored: ")+data->extensions_used[i]);
    std::vector<std::vector<std::uint8_t>> buffers;buffers.reserve(data->buffers_count);
    for(std::size_t i=0;i<data->buffers_count;++i) {
        auto& buffer=data->buffers[i];require(buffer.size<=ModelMaxResolvedBytes-used,"Model buffer exceeds budget");
        std::vector<std::uint8_t> bytes;
        if(!buffer.uri) {require(i==0&&data->bin&&data->bin_size>=buffer.size,"Missing GLB buffer");bytes.assign(static_cast<const std::uint8_t*>(data->bin),static_cast<const std::uint8_t*>(data->bin)+buffer.size);used+=bytes.size();}
        else if(std::string_view(buffer.uri).starts_with("data:")){bytes=dataUri(buffer.uri,ModelMaxResolvedBytes-used,false);used+=bytes.size();}
        else bytes=file(path.parent_path()/Core::pathFromUtf8(decodeUri(buffer.uri)));
        require(bytes.size()>=buffer.size,"Truncated model buffer");buffers.push_back(std::move(bytes));buffer.data=buffers.back().data();buffer.data_free_method=cgltf_data_free_method_none;
    }
    for(std::size_t i=0;i<data->buffer_views_count;++i){const auto& v=data->buffer_views[i];require(v.buffer&&v.offset<=v.buffer->size&&v.size<=v.buffer->size-v.offset&&!v.has_meshopt_compression,"Invalid or compressed bufferView");}
    for(std::size_t i=0;i<data->accessors_count;++i){const auto& a=data->accessors[i];require(!a.is_sparse&&a.buffer_view,"Sparse or missing accessor bufferView");const auto size=cgltf_calc_size(a.type,a.component_type);require(size&&a.stride>=size&&a.offset<=a.buffer_view->size&&a.count<=(ModelMaxResolvedBytes/size),"Invalid accessor layout");require(!a.count||(size<=a.buffer_view->size-a.offset&&(a.count-1)<=(a.buffer_view->size-a.offset-size)/a.stride),"Accessor exceeds bufferView");}
    require(cgltf_validate(data.get())==cgltf_result_success,"glTF validation failed");
    std::set<std::string> active;
    std::set<Core::Uuid> resourceIds;
    for(auto& [key,value]:result.settings)if(key.starts_with("model.live/"))value=false;
    auto identity=[&](std::string type,const char* name,std::size_t ordinal){
        std::string key="model.id/"+type+"/"+(name&&*name?std::string(name):"#"+std::to_string(ordinal));
        require(active.emplace(key).second,"Ambiguous duplicate model subresource names");
        if(!name||!*name)result.warnings.push_back("Unnamed subresource matches by original index; reordering can change identity: "+key);
        result.settings["model.live/"+key.substr(9)]=true;
        auto found=result.settings.find(key);if(found!=result.settings.end()){
            const auto* text=std::get_if<std::string>(&found->second);require(text!=nullptr,"Invalid persistent subresource map");auto id=Core::Uuid::parse(*text);require(bool(id)&&*id!=metadata.id&&resourceIds.emplace(*id).second,"Invalid or duplicate persistent subresource UUID");return *id;
        }
        const auto id=Core::Uuid::generate();require(resourceIds.emplace(id).second,"Subresource UUID collision");result.settings.emplace(key,id.toString());return id;
    };
    bool collisionEnabled=false;
    if(const auto setting=metadata.importSettings.find("collision.static");setting!=metadata.importSettings.end()) {
        const auto* enabled=std::get_if<bool>(&setting->second);require(enabled!=nullptr,"collision.static must be boolean");collisionEnabled=*enabled;
    }
    std::uint64_t decodedImageBytes=0;
    for(std::size_t i=0;i<data->images_count;++i){const auto& image=data->images[i];ModelImage out;out.id=identity("image",image.name,i);
        if(image.uri){if(std::string_view(image.uri).starts_with("data:")){out.encoded=dataUri(image.uri,ModelMaxResolvedBytes-used,true);used+=out.encoded.size();}else out.encoded=file(path.parent_path()/Core::pathFromUtf8(decodeUri(image.uri)));}
        else {require(image.buffer_view&&image.mime_type&&(std::string_view(image.mime_type)=="image/png"||std::string_view(image.mime_type)=="image/jpeg"),"Unsupported embedded image");const auto& v=*image.buffer_view;require(v.size<=ModelMaxResolvedBytes-used,"Embedded image exceeds budget");const auto* start=static_cast<const std::uint8_t*>(v.buffer->data)+v.offset;out.encoded.assign(start,start+v.size);used+=v.size;}
        require(!out.encoded.empty(),"Empty model image");
        decodedImageBytes += modelImageRgbaBytes(readModelImageDimensions(out.encoded), decodedImageBytes);
        result.images.push_back(std::move(out));
    }
    for(std::size_t i=0;i<data->materials_count;++i){const auto& m=data->materials[i];ModelMaterial out;out.id=identity("material",m.name,i);
        const auto& p=m.pbr_metallic_roughness;out.baseColor=glm::make_vec4(p.base_color_factor);out.alphaMode=static_cast<int>(m.alpha_mode);out.alphaCutoff=m.alpha_cutoff;out.doubleSided=m.double_sided!=0;
        require(out.alphaMode>=0&&out.alphaMode<=2&&std::isfinite(out.alphaCutoff)&&out.alphaCutoff>=0&&out.alphaCutoff<=1,"Invalid material alpha");
        for(int k=0;k<4;++k)require(std::isfinite(out.baseColor[k])&&out.baseColor[k]>=0&&out.baseColor[k]<=1,"Invalid base color");
        if(const auto* texture=p.base_color_texture.texture){require(p.base_color_texture.texcoord==0,"Only TEXCOORD_0 supported");require(texture->image,"Missing base color image");out.image=result.images[texture->image-data->images].id;
            if(texture->sampler){out.wrapU=texture->sampler->wrap_s;out.wrapV=texture->sampler->wrap_t;out.filter=texture->sampler->mag_filter==9728?9728:9729;if(texture->sampler->min_filter>=9984)result.warnings.push_back("Mipmap sampler downgraded to linear");}}
        out.surface.mode=m.unlit?0:2;
        require(std::isfinite(p.metallic_factor)&&p.metallic_factor>=0&&p.metallic_factor<=1
            &&std::isfinite(p.roughness_factor)&&p.roughness_factor>=0&&p.roughness_factor<=1,"Invalid PBR factors");
        out.surface.metallic=p.metallic_factor;out.surface.roughness=std::max(.045F,p.roughness_factor);
        out.surface.emissive=glm::make_vec3(m.emissive_factor);
        const auto textureId=[&](const cgltf_texture_view& view) {
            if(!view.texture)return Core::Uuid{};
            require(view.texcoord==0&&!view.has_transform,"Lighting textures require untransformed TEXCOORD_0");
            require(view.texture->image,"Missing lighting texture image");
            if(const auto* sampler=view.texture->sampler) {
                require(sampler->wrap_s==10497&&sampler->wrap_t==10497
                    &&(sampler->mag_filter==0||sampler->mag_filter==9729)
                    &&(sampler->min_filter==0||sampler->min_filter==9729||sampler->min_filter==9985||sampler->min_filter==9987),
                    "Lighting texture channels currently require linear/repeat sampling");
                if(sampler->min_filter>=9984)result.warnings.push_back("Lighting mipmap sampler uses base-level linear sampling");
            }
            return result.images[view.texture->image-data->images].id;
        };
        out.surface.normalTexture=textureId(m.normal_texture);
        out.surface.metallicRoughnessTexture=textureId(p.metallic_roughness_texture);
        out.surface.occlusionTexture=textureId(m.occlusion_texture);
        out.surface.emissiveTexture=textureId(m.emissive_texture);
        if(m.normal_texture.texture)out.surface.normalScale=m.normal_texture.scale;
        if(m.occlusion_texture.texture)out.surface.occlusion=m.occlusion_texture.scale;
        require(Core::validSurfaceMaterial(modelSurface(out)),"Invalid lighting material parameters");
        result.materials.push_back(out);
    }
    ModelMaterial fallback;fallback.id=identity("material","$default",data->materials_count);result.materials.push_back(fallback);
    std::uint64_t geometryBytes=0;
    for(std::size_t i=0;i<data->meshes_count;++i){const auto& mesh=data->meshes[i];ModelMesh out;out.id=identity("mesh",mesh.name,i);if(collisionEnabled)result.collisionMeshes.emplace(identity("collision",mesh.name,i),out.id);require(mesh.primitives_count<=1024,"Too many model material slots");
        out.bounds.minimum=glm::vec3(std::numeric_limits<float>::max());out.bounds.maximum=-out.bounds.minimum;
        for(std::size_t j=0;j<mesh.primitives_count;++j){const auto& prim=mesh.primitives[j];require(prim.type==cgltf_primitive_type_triangles&&!prim.targets_count&&!prim.has_draco_mesh_compression,"Only static uncompressed triangles supported");
            const cgltf_accessor *positions=nullptr,*normals=nullptr,*uv=nullptr;
            for(std::size_t k=0;k<prim.attributes_count;++k){const auto& a=prim.attributes[k];if(a.type==cgltf_attribute_type_position)positions=a.data;else if(a.type==cgltf_attribute_type_normal)normals=a.data;else if(a.type==cgltf_attribute_type_texcoord&&a.index==0)uv=a.data;else if(a.type==cgltf_attribute_type_joints||a.type==cgltf_attribute_type_weights)require(a.index==0,"Only four skin influences (JOINTS_0 / WEIGHTS_0) supported");else result.warnings.push_back("Unsupported vertex attribute ignored");}
            require(positions&&positions->type==cgltf_type_vec3&&positions->component_type==cgltf_component_type_r_32f,"POSITION must be FLOAT VEC3");
            const auto count=positions->count;require(count>0&&count<=UINT32_MAX-out.vertices.size(),"Invalid vertex count");
            require(!normals||(normals->type==cgltf_type_vec3&&normals->component_type==cgltf_component_type_r_32f&&normals->count==count),"Invalid normals");
            require(!uv||(uv->type==cgltf_type_vec2&&uv->count==count&&(uv->component_type==cgltf_component_type_r_32f||((uv->component_type==cgltf_component_type_r_8u||uv->component_type==cgltf_component_type_r_16u)&&uv->normalized))),"Invalid UV accessor");
            const auto indexCount=prim.indices?prim.indices->count:count;
            require(indexCount&&indexCount%3==0&&indexCount<=UINT32_MAX-out.indices.size(),"Invalid triangle index count");
            if(prim.indices)require(prim.indices->type==cgltf_type_scalar&&(prim.indices->component_type==cgltf_component_type_r_8u||prim.indices->component_type==cgltf_component_type_r_16u||prim.indices->component_type==cgltf_component_type_r_32u),"Invalid index type");
            require(count<=(ModelMaxResolvedBytes-geometryBytes)/sizeof(ModelVertex),"Geometry exceeds budget");geometryBytes+=count*sizeof(ModelVertex);require(indexCount<=(ModelMaxResolvedBytes-geometryBytes)/4,"Geometry exceeds budget");geometryBytes+=indexCount*4;require(geometryBytes<=ModelMaxResolvedBytes-used,"Resolved model and geometry exceed combined budget");
            ModelSubmesh sub;sub.firstIndex=static_cast<unsigned>(out.indices.size());sub.indexCount=static_cast<unsigned>(indexCount);sub.materialSlot=prim.material?static_cast<unsigned>(prim.material-data->materials):static_cast<unsigned>(result.materials.size()-1);
            sub.bounds.minimum=glm::vec3(std::numeric_limits<float>::max());sub.bounds.maximum=-sub.bounds.minimum;
            const auto base=static_cast<unsigned>(out.vertices.size());
            for(std::size_t k=0;k<count;++k){ModelVertex vertex{};require(cgltf_accessor_read_float(positions,k,&vertex.position.x,3),"Cannot decode position");if(normals)require(cgltf_accessor_read_float(normals,k,&vertex.normal.x,3),"Cannot decode normal");if(uv)require(cgltf_accessor_read_float(uv,k,&vertex.uv0.x,2),"Cannot decode UV");require(finite(vertex.position)&&finite(vertex.normal)&&std::isfinite(vertex.uv0.x)&&std::isfinite(vertex.uv0.y),"Nonfinite vertex");sub.bounds.minimum=glm::min(sub.bounds.minimum,vertex.position);sub.bounds.maximum=glm::max(sub.bounds.maximum,vertex.position);out.vertices.push_back(vertex);}
            for(std::size_t k=0;k<indexCount;++k){const auto index=prim.indices?cgltf_accessor_read_index(prim.indices,k):k;require(index<count,"Triangle index out of bounds");out.indices.push_back(base+static_cast<unsigned>(index));}
            if(!normals)for(std::size_t k=sub.firstIndex;k<out.indices.size();k+=3){auto& a=out.vertices[out.indices[k]];auto& b=out.vertices[out.indices[k+1]];auto& c=out.vertices[out.indices[k+2]];const auto n=glm::cross(b.position-a.position,c.position-a.position);require(finite(n),"Normal calculation overflow");a.normal+=n;b.normal+=n;c.normal+=n;}
            for(std::size_t k=base;k<out.vertices.size();++k){auto& n=out.vertices[k].normal;const auto len=glm::length(n);require(std::isfinite(len),"Invalid normal magnitude");if(len>1e-12F)n/=len;else{n={0,0,1};result.warnings.push_back("Degenerate normal replaced by +Z");}}
            out.bounds.minimum=glm::min(out.bounds.minimum,sub.bounds.minimum);out.bounds.maximum=glm::max(out.bounds.maximum,sub.bounds.maximum);out.submeshes.push_back(sub);
        }
        require(!out.vertices.empty(),"Empty mesh");result.settings["model.slots/"+out.id.toString()]=static_cast<std::int64_t>(out.submeshes.size());
        for(std::size_t slot=0;slot<out.submeshes.size();++slot)result.settings["model.default/"+out.id.toString()+"/"+std::to_string(slot)]=result.materials[out.submeshes[slot].materialSlot].id.toString();
        result.meshes.push_back(std::move(out));
    }
    std::vector<unsigned> seen(data->nodes_count,0);std::vector<int> nodeMapping(data->nodes_count,-1);
    auto visit=[&](auto&& self,const cgltf_node* node,int parent,unsigned depth)->void{
        require(depth<=ModelMaxDepth,"Model hierarchy exceeds depth budget");const auto ordinal=static_cast<std::size_t>(node-data->nodes);require(ordinal<data->nodes_count&&seen[ordinal]++==0,"Cyclic or multiply parented model node");
        require(!node->weights_count&&!(node->has_matrix&&(node->has_translation||node->has_rotation||node->has_scale)),"Invalid or dynamic node transform");
        ModelNode n;n.name=node->name?node->name:"Node";n.parent=parent;n.mesh=node->mesh?static_cast<int>(node->mesh-data->meshes):-1;
        float matrix[16];cgltf_node_transform_local(node,matrix);glm::mat4 m=glm::make_mat4(matrix);
        if(node->has_matrix)decomposeModelNodeMatrix(m,n.transform);
        else {n.transform.translation=glm::make_vec3(node->translation);n.transform.rotation={node->rotation[3],node->rotation[0],node->rotation[1],node->rotation[2]};n.transform.scale=glm::make_vec3(node->scale);}
        require(Scene::validTransform(n.transform),"Invalid node TRS");n.transform.rotation=Scene::canonicalRotation(n.transform.rotation);
        auto rebuilt=glm::translate(glm::mat4(1),n.transform.translation)*glm::mat4_cast(n.transform.rotation)*glm::scale(glm::mat4(1),n.transform.scale);
        if(node->has_matrix)for(int a=0;a<4;++a)for(int b=0;b<4;++b)require(std::isfinite(m[a][b])&&std::abs(m[a][b]-rebuilt[a][b])<=1e-5F+1e-5F*std::max(std::abs(m[a][b]),std::abs(rebuilt[a][b])),"Node matrix contains unsupported shear or perspective");
        const int index=static_cast<int>(result.nodes.size());nodeMapping[ordinal]=index;result.nodes.push_back(n);for(std::size_t i=0;i<node->children_count;++i)self(self,node->children[i],index,depth+1);
    };
    const auto* scene=data->scene?data->scene:&data->scenes[0];for(std::size_t i=0;i<scene->nodes_count;++i)visit(visit,scene->nodes[i],-1,0);
    importModelSkeleton(result,*data,nodeMapping,identity);
    for(const auto& [key,value]:metadata.importSettings)if(key.starts_with("model.id/")&&!active.contains(key))result.warnings.push_back("Removed subresource retained as unresolved identity tombstone: "+key);
    require(modelInputsCurrent(result,assetRoot),"Model inputs changed during import");return result;
}
catch(const std::exception& e){error=e.what();return {};}

std::string serializeModel(const ModelAsset& model)
{
    Json j={{"version",ModelCacheVersion},{"parser","cgltf-1.15"},{"id",idText(model.id)},{"inputs",model.inputs}};
    if(!model.collisionMeshes.empty()){j["collisionResources"]={{"version",1},{"meshes",Json::object()}};for(const auto& [id,mesh]:model.collisionMeshes)j["collisionResources"]["meshes"][id.toString()]=mesh.toString();}
    j["meshes"]=Json::array();j["materials"]=Json::array();j["images"]=Json::array();j["nodes"]=Json::array();
    for(const auto& m:model.meshes) {
        Json subs=Json::array();
        for(const auto& sub:m.submeshes)subs.push_back({sub.firstIndex,sub.indexCount,sub.materialSlot,vec(sub.bounds.minimum),vec(sub.bounds.maximum)});
        // Explicit little-endian IEEE754 components; no raw GLM layout or per-scalar JSON objects.
        std::vector<std::uint8_t> vertices,indices;vertices.reserve(m.vertices.size()*32);indices.reserve(m.indices.size()*4);
        for(const auto& v:m.vertices)for(float x:{v.position.x,v.position.y,v.position.z,v.normal.x,v.normal.y,v.normal.z,v.uv0.x,v.uv0.y})appendWord(vertices,std::bit_cast<std::uint32_t>(x));
        for(auto index:m.indices)appendWord(indices,index);
        j["meshes"].push_back({{"id",idText(m.id)},{"geometryEncoding","base64-le32"},{"vertexBytes",encodeBytes(vertices)},
            {"indexBytes",encodeBytes(indices)},{"submeshes",std::move(subs)},{"min",vec(m.bounds.minimum)},{"max",vec(m.bounds.maximum)}});
    }
    for(const auto& m:model.materials) {
        Json material={{"id",idText(m.id)},{"image",idText(m.image)},{"color",vec(m.baseColor)},{"alpha",m.alphaMode},{"cutoff",m.alphaCutoff},{"sides",m.doubleSided},{"u",m.wrapU},{"v",m.wrapV},{"filter",m.filter}};
        if(m.surface!=Core::SurfaceMaterial{})material["surface"]=Json::parse(Core::serializeSurfaceMaterial(m.surface));
        j["materials"].push_back(std::move(material));
    }
    for(const auto& image:model.images)j["images"].push_back({{"id",idText(image.id)},{"encodedBase64",encodeBytes(image.encoded)}});
    for(const auto& n:model.nodes)j["nodes"].push_back({{"name",n.name},{"parent",n.parent},{"mesh",n.mesh},{"skin",n.skin},{"position",vec(n.transform.translation)},{"scale",vec(n.transform.scale)},{"rotation",vec(glm::vec4(n.transform.rotation.x,n.transform.rotation.y,n.transform.rotation.z,n.transform.rotation.w))}});
    serializeModelSkeleton(j,model);
    auto text=j.dump();require(text.size()<=ModelMaxResolvedBytes,"Converted model cache exceeds byte budget");return text;
}
std::optional<ModelAsset> loadModel(const std::filesystem::path& path,std::string& error)
try
{
    // Release the raw JSON bytes before allocating decoded geometry. The JSON
    // tree already owns its strings; retaining both doubles a dense cache here.
    error.clear();const auto j=[&] {
        const auto bytes=readBytes(path,ModelMaxResolvedBytes);
        // Contiguous pointer input avoids checked STL iterator overhead on
        // every byte of a large cache in Debug; JSON validation is unchanged.
        const auto* begin=reinterpret_cast<const char*>(bytes.data());
        return bytes.empty()?Json::parse(""):Json::parse(begin,begin+bytes.size());
    }();require((j.at("version").get<int>()>=1&&j.at("version").get<int>()<=int(ModelCacheVersion))&&j.at("parser")=="cgltf-1.15","Unsupported model cache version");ModelAsset out;out.id=uuid(j.at("id"));std::set<Core::Uuid> resourceIds;auto validId=[&](Core::Uuid id){require(id!=out.id&&resourceIds.emplace(id).second,"Duplicate cached subresource UUID");};std::uint64_t geometry=0;out.inputs=j.at("inputs").get<decltype(out.inputs)>();
    for(const auto& value:j.at("materials")){ModelMaterial m;m.id=uuid(value.at("id"));validId(m.id);m.image=optionalUuid(value.at("image"));const auto& c=value.at("color");require(c.size()==4,"Invalid material color");m.baseColor={c[0].get<float>(),c[1].get<float>(),c[2].get<float>(),c[3].get<float>()};m.alphaMode=value.at("alpha");m.alphaCutoff=value.at("cutoff");m.doubleSided=value.at("sides");m.wrapU=value.at("u");m.wrapV=value.at("v");m.filter=value.at("filter");require(m.alphaMode>=0&&m.alphaMode<=2&&std::isfinite(m.alphaCutoff)&&m.alphaCutoff>=0&&m.alphaCutoff<=1,"Invalid cached alpha");for(int k=0;k<4;++k)require(std::isfinite(m.baseColor[k])&&m.baseColor[k]>=0&&m.baseColor[k]<=1,"Invalid cached color");if(value.contains("surface")) {
        std::string issue;auto surface=Core::parseSurfaceMaterial(value.at("surface").dump(),issue);
        if(!surface)throw std::runtime_error("Invalid cached surface: "+issue);m.surface=*surface;
    }out.materials.push_back(m);}
    // Cache arrays already have their final sizes. Avoid repeated vector growth
    // (and moving decoded meshes/nodes) while retaining all element validation.
    out.meshes.reserve(j.at("meshes").size());
    out.images.reserve(j.at("images").size());
    out.nodes.reserve(j.at("nodes").size());
    for(const auto& value:j.at("meshes")) {
        ModelMesh m;m.id=uuid(value.at("id"));validId(m.id);
        m.bounds={read3(value.at("min")),read3(value.at("max"))};
        if(value.contains("geometryEncoding")) {
            require(value.at("geometryEncoding")=="base64-le32","Unsupported cached geometry encoding");
            auto vertices=decodeBytes(value.at("vertexBytes"),ModelMaxResolvedBytes-geometry);
            require(vertices.size()%32==0,"Invalid cached vertex byte count");geometry+=vertices.size();
            auto indices=decodeBytes(value.at("indexBytes"),ModelMaxResolvedBytes-geometry);
            require(indices.size()%4==0,"Invalid cached index byte count");geometry+=indices.size();
            m.vertices.reserve(vertices.size()/32);m.indices.reserve(indices.size()/4);
            for(std::size_t offset=0;offset<vertices.size();offset+=32) {
                float v[8];for(unsigned k=0;k<8;++k){v[k]=std::bit_cast<float>(readWord(vertices,offset+k*4));require(std::isfinite(v[k]),"Nonfinite cache vertex");}
                m.vertices.push_back({{v[0],v[1],v[2]},{v[3],v[4],v[5]},{v[6],v[7]}});
            }
            for(std::size_t offset=0;offset<indices.size();offset+=4)m.indices.push_back(readWord(indices,offset));
        } else {
            // Existing scalar JSON caches remain readable.
            require(value.at("vertices").size()<=(ModelMaxResolvedBytes-geometry)/sizeof(ModelVertex),"Cached geometry exceeds budget");
            geometry+=value.at("vertices").size()*sizeof(ModelVertex);
            require(value.at("indices").size()<=(ModelMaxResolvedBytes-geometry)/sizeof(ModelIndex),"Cached geometry exceeds budget");
            geometry+=value.at("indices").size()*sizeof(ModelIndex);m.vertices.reserve(value.at("vertices").size());
            for(const auto& v:value.at("vertices")) {
                require(v.size()==8,"Invalid cached vertex");
                ModelVertex vertex{{v[0].get<float>(),v[1].get<float>(),v[2].get<float>()},{v[3].get<float>(),v[4].get<float>(),v[5].get<float>()},{v[6].get<float>(),v[7].get<float>()}};
                require(finite(vertex.position)&&finite(vertex.normal)&&std::isfinite(vertex.uv0.x)&&std::isfinite(vertex.uv0.y),"Nonfinite cache vertex");m.vertices.push_back(vertex);
            }
            m.indices=value.at("indices").get<std::vector<ModelIndex>>();
        }
        for(auto index:m.indices)require(index<m.vertices.size(),"Invalid cache index");
        for(const auto& s:value.at("submeshes")){require(s.size()==5,"Invalid cached submesh");ModelSubmesh sub{s[0].get<unsigned>(),s[1].get<unsigned>(),s[2].get<unsigned>(),{read3(s[3]),read3(s[4])}};require(sub.firstIndex<=m.indices.size()&&sub.indexCount<=m.indices.size()-sub.firstIndex&&sub.indexCount%3==0&&sub.materialSlot<out.materials.size(),"Invalid cached submesh range");m.submeshes.push_back(sub);}require(!m.vertices.empty()&&!m.indices.empty(),"Empty cached mesh");out.meshes.push_back(std::move(m));}
    if(j.contains("collisionResources")) {
        const auto& c=j.at("collisionResources");require(c.at("version")==1&&c.at("meshes").is_object(),"Unsupported collision resource version");
        for(const auto& [key,value]:c.at("meshes").items()) {
            auto id=Core::Uuid::parse(key);require(bool(id),"Invalid collision resource UUID");validId(*id);
            auto mesh=uuid(value);require(std::ranges::any_of(out.meshes,[&](const auto& m){return m.id==mesh;}),"Collision geometry is missing");out.collisionMeshes.emplace(*id,mesh);
        }
    }
    for(const auto& value:j.at("images")){ModelImage image;image.id=uuid(value.at("id"));validId(image.id);image.encoded=value.contains("encodedBase64")?decodeBytes(value.at("encodedBase64"),ModelMaxResolvedBytes):value.at("bytes").get<std::vector<std::uint8_t>>();out.images.push_back(std::move(image));}
    for(const auto& material:out.materials)for(auto id:Core::surfaceTextures(modelSurface(material)))if(id.isValid()) {
        bool found=false;for(const auto& image:out.images)found|=image.id==id;require(found,"Cached material image is missing");
    }
    for(const auto& value:j.at("nodes")){ModelNode n;n.name=value.at("name");n.parent=value.at("parent");n.mesh=value.at("mesh");n.skin=value.value("skin",-1);n.transform.translation=read3(value.at("position"));n.transform.scale=read3(value.at("scale"));const auto& q=value.at("rotation");require(q.size()==4,"Invalid cached quaternion");n.transform.rotation={q[3].get<float>(),q[0].get<float>(),q[1].get<float>(),q[2].get<float>()};require(n.parent>=-1&&(n.parent<0||static_cast<std::size_t>(n.parent)<out.nodes.size())&&n.mesh>=-1&&(n.mesh<0||static_cast<std::size_t>(n.mesh)<out.meshes.size())&&Scene::validTransform(n.transform),"Invalid cached node");out.nodes.push_back(n);}require(out.nodes.size()<=ModelMaxNodes,"Cached node budget exceeded");loadModelSkeleton(j,out,validId);return out;
}
catch(const std::exception& e){error=e.what();return {};}
std::optional<ModelAsset> loadCurrentModel(const std::filesystem::path& assets,
    const std::filesystem::path& library,const AssetRecord& record,std::string& error)
{
    AssetCache cache(library);
    if(record.status==AssetImportStatus::NotImported||record.contentHash.empty()||!cache.contains(record.cachePath))return {};
    const auto version=record.importSettings.find("model.cacheVersion");
    if(version==record.importSettings.end()||!std::get_if<std::int64_t>(&version->second)||std::get<std::int64_t>(version->second)!=ModelCacheVersion)return {};
    auto model=loadModel(library/record.cachePath,error);
    if(!model||model->id!=record.id||!modelInputsCurrent(*model,assets))return {};
    const auto collisionSetting=record.importSettings.find("collision.static");
    const bool collisionEnabled=collisionSetting!=record.importSettings.end()&&std::get_if<bool>(&collisionSetting->second)&&std::get<bool>(collisionSetting->second);
    if(collisionEnabled ? model->collisionMeshes.size()!=model->meshes.size() : !model->collisionMeshes.empty())return {};
    const auto source=model->inputs.find(utf8Path(record.relativePath));
    if(source==model->inputs.end())return {};
    AssetMetadata metadata;metadata.id=record.id;metadata.type=record.type;metadata.importer=record.importer;
    metadata.importerVersion=record.importerVersion;metadata.importSettings=record.importSettings;
    std::string fingerprint=source->second;
    for(const auto& [name,hash]:model->inputs){
        const auto found=metadata.importSettings.find("model.input/"+name);
        if(found==metadata.importSettings.end()||!std::get_if<std::string>(&found->second)||std::get<std::string>(found->second)!=hash)return {};
        fingerprint+='\n'+name+'='+hash;
    }
    // Hash the temporary fingerprint without copying every setting again.
    // Preserve a pre-existing value (including its variant type) for the
    // ordinary cache key and the published model settings.
    auto originalInputs=metadata.importSettings.extract("model.inputs");
    metadata.importSettings.emplace("model.inputs",std::move(fingerprint));
    const auto contentHash=AssetCache::cacheKey(source->second,metadata);
    metadata.importSettings.erase("model.inputs");
    if(!originalInputs.empty())metadata.importSettings.insert(std::move(originalInputs));
    if(contentHash!=record.contentHash||AssetCache::relativePath(record.id,AssetCache::cacheKey(contentHash,metadata))!=record.cachePath)return {};
    model->settings=std::move(metadata.importSettings);
    return model;
}
bool modelInputsCurrent(const ModelAsset& model,const std::filesystem::path& root)
try {
    if(model.inputs.empty())return true;
    const auto base=std::filesystem::canonical(root);
    for(const auto& [name,hash]:model.inputs){
        const auto actual=std::filesystem::canonical(root/Core::pathFromUtf8(name));
        const auto relative=actual.lexically_relative(base);
        require(!relative.empty()&&!relative.is_absolute()&&*relative.begin()!="..","Model resource escapes Assets root");
        const auto current=AssetCache::hashFile(actual);if(!current||*current!=hash)return false;
    }
    return true;
}catch(...){return false;}
ModelBounds modelWorldBounds(const ModelBounds& local,const glm::mat4& world)
{
    ModelBounds out{glm::vec3(std::numeric_limits<float>::max()),glm::vec3(std::numeric_limits<float>::lowest())};
    for(unsigned i=0;i<8;++i){auto p=glm::vec3(world*glm::vec4(i&1?local.maximum.x:local.minimum.x,i&2?local.maximum.y:local.minimum.y,i&4?local.maximum.z:local.minimum.z,1));out.minimum=glm::min(out.minimum,p);out.maximum=glm::max(out.maximum,p);}return out;
}
std::optional<glm::vec3> modelWorldNormal(glm::vec3 local,const glm::mat4& world)
{
    const auto matrix=glm::mat3(world);const auto determinant=glm::determinant(matrix);if(!std::isfinite(determinant)||std::abs(determinant)<1e-12F)return {};
    auto normal=glm::inverseTranspose(matrix)*local;const auto length=glm::length(normal);if(!finite(normal)||!std::isfinite(length)||length<=1e-12F)return {};return normal/length;
}
const AssetRecord* modelResourceOwner(const AssetRegistry& registry,Core::Uuid id)
{
    if(const auto* direct=registry.find(id);direct&&direct->type==AssetType::Model)return direct;
    for(const auto* model:registry.findByType(AssetType::Model))for(const auto& [key,value]:model->importSettings)if(key.starts_with("model.id/")) {
        auto live=model->importSettings.find("model.live/"+key.substr(9));
        if(live==model->importSettings.end()||!std::get_if<bool>(&live->second)||!std::get<bool>(live->second))continue;
        if(const auto* text=std::get_if<std::string>(&value);text&&*text==id.toString())return model;
    }
    return nullptr;
}
std::optional<Scene::Prefab> modelPrefab(const ModelAsset& model,std::string& error)
try {
    require(!model.meshes.empty()&&std::any_of(model.nodes.begin(),model.nodes.end(),[](const auto& node){return node.mesh>=0;}),"Default model scene contains no static mesh");
    require(model.nodes.size()<1024,"Model instance exceeds prefab entity budget");
    // Build the placement directly rather than constructing a temporary Scene
    // and capturing/copying its whole subtree. The same Prefab validation still
    // runs before publication, including the complete typed component contract.
    Scene::Prefab prefab{Scene::Scene("Model"),{}};auto& scene=prefab.scene;
    auto batch=scene.batchEntityChanges(model.nodes.size()+1);
    auto root=scene.createEntity("Model");prefab.root=root;
    if (!model.skeletons.empty()) {
        Scene::SkeletonComponent skeleton{model.id, {}};
        for (const auto& resource : model.skeletons) skeleton.skeletonAssets.push_back(resource.id);
        require(Scene::validSkeletonComponent(skeleton), "Invalid model skeleton resources");
        scene.addComponent<Scene::SkeletonComponent>(root, std::move(skeleton));
    }
    std::vector<Scene::Entity> entities(model.nodes.size());
    std::vector<bool> keep(model.nodes.size(),model.skeletons.empty());
    for(std::size_t i=0;i<model.nodes.size();++i)require(model.nodes[i].parent>=-1&&(model.nodes[i].parent<0||std::size_t(model.nodes[i].parent)<i),"Invalid model hierarchy");
    for(std::size_t i=0;i<model.nodes.size();++i)if(model.nodes[i].mesh>=0)for(int k=static_cast<int>(i);k>=0;k=model.nodes[k].parent){require(std::size_t(k)<model.nodes.size(),"Invalid model hierarchy");keep[k]=true;}
    for(std::size_t i=0;i<model.nodes.size();++i){if(!keep[i])continue;const auto& node=model.nodes[i];auto e=scene.createEntity(node.name);auto transform=node.transform;
        require(node.parent>=-1&&(node.parent<0||static_cast<std::size_t>(node.parent)<entities.size()),"Invalid model hierarchy");
        transform.parent=node.parent<0?root.id:entities[node.parent].id;require(scene.setTransform(e,transform),"Invalid model transform");
        if (node.mesh >= 0) {
            require(static_cast<std::size_t>(node.mesh) < model.meshes.size(), "Invalid model mesh reference");
            auto& renderer = scene.addComponent<Scene::MeshRendererComponent>(e);
            if (node.skin < 0) renderer.meshAsset = model.meshes[node.mesh].id;
            else {
                const auto& binding = model.skinnedMeshes.at(node.skin);
                require(scene.hasComponent<Scene::SkeletonComponent>(root)
                    && std::ranges::find(model.skeletons, binding.skeleton, &Animation::Skeleton::id) != model.skeletons.end(),
                    "Model skin has no compatible skeleton");
                renderer.meshAsset = binding.id;
                renderer.skeletonOwner = root.id;
            }
        }
        entities[i]=e;
    }
    batch.finish();
    if(!prefab.validate(error))return {};
    return prefab;
}catch(const std::exception& e){error=e.what();return {};}
std::optional<float> intersectModelBounds(const ModelBounds& bounds,const glm::mat4& world,const Scene::WorldRay& ray)
{
    const auto det=glm::determinant(world);if(!std::isfinite(det)||std::abs(det)<1e-12F)return {};
    const auto inverse=glm::inverse(world);auto origin=glm::vec3(inverse*glm::vec4(ray.origin,1));auto direction=glm::vec3(inverse*glm::vec4(ray.direction,0));
    if(!finite(origin)||!finite(direction))return {};
    float near=0,far=std::numeric_limits<float>::max();
    for(int axis=0;axis<3;++axis){if(std::abs(direction[axis])<1e-8F){if(origin[axis]<bounds.minimum[axis]||origin[axis]>bounds.maximum[axis])return {};}
        else{auto a=(bounds.minimum[axis]-origin[axis])/direction[axis],b=(bounds.maximum[axis]-origin[axis])/direction[axis];if(a>b)std::swap(a,b);near=std::max(near,a);far=std::min(far,b);if(near>far)return {};}}
    return near;
}
std::optional<std::filesystem::path> packagedModelPath(const std::filesystem::path& root,Core::Uuid id,std::string& error)
try {
    const auto bytes=readBytes(root/"RuntimeModels/catalog.json",4*1024*1024);const auto catalog=Json::parse(bytes);
    require(catalog.at("version")==1,"Unsupported runtime model catalog");
    const auto relative=Core::pathFromUtf8(catalog.at("models").at(id.toString()).get<std::string>());
    require(!relative.is_absolute()&&!relative.has_root_name(),"Absolute model bundle path rejected");
    return boundedPath(root/"RuntimeModels",root/relative);
}catch(const std::exception& e){error=e.what();return {};}
std::optional<std::string> relocatedModelSource(const std::filesystem::path& source,const std::filesystem::path& destination,const std::filesystem::path& assets,std::string& error,const std::filesystem::path& movedFrom,const std::filesystem::path& movedTo)
try {
    auto raw=readBytes(source,ModelMaxSourceBytes);const bool glb=raw.size()>=20&&std::memcmp(raw.data(),"glTF",4)==0;
    std::size_t jsonOffset=0,jsonSize=raw.size();
    auto u32=[&](std::size_t at){require(at+4<=raw.size(),"Truncated GLB");return unsigned(raw[at])|(unsigned(raw[at+1])<<8)|(unsigned(raw[at+2])<<16)|(unsigned(raw[at+3])<<24);};
    if(glb){require(u32(4)==2&&u32(8)==raw.size()&&u32(16)==0x4e4f534a,"Invalid GLB");jsonOffset=20;jsonSize=u32(12);require(jsonSize<=raw.size()-20,"Invalid GLB JSON range");}
    auto doc=Json::parse(raw.begin()+jsonOffset,raw.begin()+jsonOffset+jsonSize);
    auto encode=[](const std::string& value){std::string out;constexpr char hex[]="0123456789ABCDEF";for(unsigned char c:value){if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='/'||c=='.'||c=='_'||c=='-'||c=='~')out+=char(c);else{out+='%';out+=hex[c>>4];out+=hex[c&15];}}return out;};
    for(const auto* category:{"buffers","images"})if(doc.contains(category))for(auto& item:doc[category])if(item.contains("uri")){
        const auto uri=item["uri"].get<std::string>();if(uri.starts_with("data:"))continue;
        auto file=boundedPath(assets,source.parent_path()/Core::pathFromUtf8(decodeUri(uri)));
        if(!movedFrom.empty()&&file==std::filesystem::canonical(movedFrom))file=std::filesystem::absolute(movedTo).lexically_normal();
        item["uri"]=encode(utf8Path(file.lexically_relative(std::filesystem::absolute(destination.parent_path()).lexically_normal())));
    }
    auto json=doc.dump();if(!glb)return json;
    while(json.size()%4)json+=' ';std::string result(reinterpret_cast<const char*>(raw.data()),12);
    auto append=[&](unsigned n){for(int i=0;i<4;++i)result+=char(n>>(i*8));};append(static_cast<unsigned>(json.size()));append(0x4e4f534a);result+=json;
    result.append(reinterpret_cast<const char*>(raw.data()+jsonOffset+jsonSize),raw.size()-jsonOffset-jsonSize);
    require(result.size()<=ModelMaxSourceBytes,"Relocated GLB exceeds budget");auto size=static_cast<unsigned>(result.size());for(int i=0;i<4;++i)result[8+i]=char(size>>(i*8));return result;
}catch(const std::exception& e){error=e.what();return {};}

}

Arc::Physics::MeshProvider Arc::Assets::collisionMeshProvider(const std::filesystem::path& assets,
    const std::filesystem::path& library,const std::filesystem::path& project,const AssetRegistry& registry)
{
    // One immutable snapshot per runtime/provider. No process-global project cache.
    auto snapshots=std::make_shared<std::map<Core::Uuid,std::shared_ptr<const Physics::TriangleMesh>>>();
    return [assets,library,project,&registry,snapshots](Core::Uuid id,std::string& error)->std::shared_ptr<const Physics::TriangleMesh>{
        if(auto found=snapshots->find(id);found!=snapshots->end()){error.clear();return found->second;}
        if(const auto* record=registry.find(id);record&&record->type==AssetType::CollisionMesh
            &&record->importer=="CollisionMeshImporter"&&record->status!=AssetImportStatus::Missing) {
            if(record->importerVersion!=1){error="Unsupported standalone CollisionMesh importer version";return {};}
            try {
                auto result=loadCollisionMesh(boundedPath(assets,assets/record->relativePath),error);
                if(!result)return {};
                if(result->id!=id){error="Collision resource UUID does not match its metadata";return {};}
                (*snapshots)[id]=result;return result;
            }catch(const std::exception& exception){error=exception.what();return {};}
        }
        const auto* owner=modelResourceOwner(registry,id);
        if(!owner){error="Collision resource has no live model owner in this project";return {};}
        std::optional<ModelAsset> model;
        if(std::filesystem::exists(project/"RuntimeModels/catalog.json")) {
            auto path=packagedModelPath(project,owner->id,error);if(!path)return {};model=loadModel(*path,error);
        } else {
            model=loadCurrentModel(assets,library,*owner,error);
            if(!model){auto meta=AssetMetadataSerializer::load(AssetMetadataSerializer::metaPathFor(assets/owner->relativePath));
                if(!meta){error="Collision model metadata is missing";return {};}
                model=importModel(assets/owner->relativePath,assets,*meta.metadata,error);}
        }
        if(!model)return {};
        const auto found=model->collisionMeshes.find(id);
        if(found==model->collisionMeshes.end()){error="Explicit collision resource is absent; enable collision.static and reimport";return {};}
        auto result=std::make_shared<Physics::TriangleMesh>();result->id=id;
        for(const auto& mesh:model->meshes)if(mesh.id==found->second){for(const auto& v:mesh.vertices)result->vertices.push_back(v.position);result->indices=mesh.indices;}
        if(result->indices.empty()){error="Collision resource has no triangles";return {};}
        (*snapshots)[id]=result;error.clear();return result;
    };
}

std::shared_ptr<const Arc::Physics::TriangleMesh> Arc::Assets::collisionGeometry(const ModelAsset& model,Core::Uuid id,std::string& error)
{
    const auto found=model.collisionMeshes.find(id);
    if(found==model.collisionMeshes.end()){error="Explicit collision resource is absent";return {};}
    auto result=std::make_shared<Physics::TriangleMesh>();result->id=id;
    for(const auto& mesh:model.meshes)if(mesh.id==found->second){for(const auto& v:mesh.vertices)result->vertices.push_back(v.position);result->indices=mesh.indices;}
    if(result->indices.empty()){error="Collision resource has no triangles";return {};}
    error.clear();return result;
}

std::string Arc::Assets::serializeCollisionMesh(const Physics::TriangleMesh& mesh)
{
    Json vertices=Json::array();for(const auto& position:mesh.vertices)vertices.push_back(vec(position));
    return Json{{"formatVersion",mesh.version},{"id",mesh.id.toString()},
        {"vertices",std::move(vertices)},{"indices",mesh.indices}}.dump();
}

std::shared_ptr<const Arc::Physics::TriangleMesh> Arc::Assets::loadCollisionMesh(
    const std::filesystem::path& path,std::string& error)
try {
    error.clear();const auto bytes=readBytes(path,ModelMaxResolvedBytes);
    const auto data=Json::parse(bytes.begin(),bytes.end());
    require(data.at("formatVersion").is_number_integer()&&data.at("formatVersion")==1,"Unsupported collision mesh format");
    const auto& vertices=data.at("vertices");const auto& indices=data.at("indices");
    require(vertices.is_array()&&!vertices.empty()&&vertices.size()<=2000000
        &&indices.is_array()&&!indices.empty()&&indices.size()<=6000000&&indices.size()%3==0,"Collision mesh exceeds geometry bounds");
    auto mesh=std::make_shared<Physics::TriangleMesh>();mesh->id=uuid(data.at("id"));
    require(mesh->id.isValid(),"Invalid collision mesh UUID");
    for(const auto& value:vertices){const auto position=read3(value);require(glm::all(glm::lessThanEqual(glm::abs(position),glm::vec3(1e6F))),"Collision vertex is out of bounds");mesh->vertices.push_back(position);}
    for(const auto& value:indices){require(value.is_number_unsigned()||value.is_number_integer(),"Collision index must be an integer");const auto index=value.get<std::int64_t>();require(index>=0&&std::uint64_t(index)<mesh->vertices.size(),"Collision index is out of bounds");mesh->indices.push_back(static_cast<std::uint32_t>(index));}
    for(std::size_t i=0;i<mesh->indices.size();i+=3){const auto a=mesh->vertices[mesh->indices[i]],b=mesh->vertices[mesh->indices[i+1]],c=mesh->vertices[mesh->indices[i+2]];const auto cross=glm::cross(b-a,c-a);require(finite(cross)&&glm::dot(cross,cross)>1e-16F,"Collision mesh contains a degenerate triangle");}
    return mesh;
}catch(const std::exception& exception){error=exception.what();return {};}
