#pragma once
#include <Arc/Assets/Model.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <cstring>

namespace Arc::Tests {
struct SkeletalFixture {
    using Json=nlohmann::json;
    std::filesystem::path root;Json document;std::vector<std::uint8_t> bytes;
    Assets::AssetMetadata metadata;
    explicit SkeletalFixture(std::filesystem::path directory):root(std::move(directory)) {
        std::filesystem::create_directories(root);
        metadata.id=Core::Uuid::generate();metadata.type=Assets::AssetType::Model;metadata.importer="ModelImporter";metadata.importerVersion=Assets::ModelContractVersion;
        document={{"asset",{{"version","2.0"}}},{"scene",0},{"scenes",Json::array({{{"nodes",{0}}}})}};
        document["bufferViews"]=Json::array();document["accessors"]=Json::array();
        auto floats=[&](std::vector<float> v,const char* type,unsigned count){return accessor(v.data(),v.size()*4,type,5126,count);};
        const auto p=floats({-.5F,-.75F,0,.5F,-.75F,0,-.5F,.75F,0,.5F,.75F,0},"VEC3",4);
        const float n=1/std::sqrt(3.0F);const auto normal=floats({n,n,n,n,n,n,n,n,n,n,n,n},"VEC3",4);
        const std::uint8_t joints[]={0,0,0,0,0,0,0,0,1,0,0,0,1,0,0,0};
        const auto j=accessor(joints,sizeof(joints),"VEC4",5121,4);
        const auto w=floats({1,0,0,0,1,0,0,0,.75F,.25F,0,0,1,0,0,0},"VEC4",4);
        const std::uint16_t indices[]={0,1,2,2,1,3};const auto ind=accessor(indices,sizeof(indices),"SCALAR",5123,6);
        const auto ibm=floats({1,0,0,0,0,1,0,0,0,0,1,0,.25F,0,0,1, 1,0,0,0,0,1,0,0,0,0,1,0,.25F,-1,0,1},"MAT4",2);
        const auto times=floats({0,1},"SCALAR",2),moves=floats({0,1,0,0,2,0},"VEC3",2);
        const auto rotations=floats({0,0,0,1,0,0,.70710678F,.70710678F},"VEC4",2);
        const auto scales=floats({0,0,0,1,1,1,0,0,0,0,0,0,2,1,1,0,0,0},"VEC3",6);
        document["nodes"]=Json::array({{{"name","Root"},{"children",{1,2}}},{{"name","MeshNode"},{"mesh",0},{"skin",0},{"translation",{.25F,0,0}}},{{"name","Hip"},{"children",{3}}},{{"name","Tip"},{"translation",{0,1,0}}}});
        document["meshes"]=Json::array({{{"name","Panel"},{"primitives",Json::array({{{"attributes",{{"POSITION",p},{"NORMAL",normal},{"JOINTS_0",j},{"WEIGHTS_0",w}}},{"indices",ind},{"material",0}}})}}});
        document["materials"]=Json::array({{{"name","PanelMaterial"},{"doubleSided",true},{"pbrMetallicRoughness",{{"baseColorFactor",{1,1,1,1}}}}}});
        document["skins"]=Json::array({{{"name","Rig"},{"skeleton",2},{"joints",{2,3}},{"inverseBindMatrices",ibm}}});
        document["animations"]=Json::array({{{"name","Motion"},{"samplers",Json::array({{{"input",times},{"output",moves},{"interpolation","LINEAR"}},{{"input",times},{"output",rotations},{"interpolation","STEP"}},{{"input",times},{"output",scales},{"interpolation","CUBICSPLINE"}}})},{"channels",Json::array({{{"sampler",0},{"target",{{"node",3},{"path","translation"}}}},{{"sampler",1},{"target",{{"node",3},{"path","rotation"}}}},{{"sampler",2},{"target",{{"node",3},{"path","scale"}}}}})}}});
        write();
    }
    unsigned accessor(const void* data,std::size_t size,const char* type,int component,unsigned count) {
        while(bytes.size()%4)bytes.push_back(0);auto offset=bytes.size();const auto* ptr=static_cast<const std::uint8_t*>(data);bytes.insert(bytes.end(),ptr,ptr+size);
        auto view=document["bufferViews"].size();document["bufferViews"].push_back({{"buffer",0},{"byteOffset",offset},{"byteLength",size}});
        auto id=document["accessors"].size();document["accessors"].push_back({{"bufferView",view},{"componentType",component},{"type",type},{"count",count}});return static_cast<unsigned>(id);
    }
    static glm::vec3 jointSampleCenter(unsigned joint)
    {
        return {(static_cast<float>(joint % 24) - 11.5F) * .35F,
                (static_cast<float>(joint / 24) - 10.5F) * .35F, 0};
    }

    // A separate visible triangle for every joint, including indices beyond
    // the unsigned-byte range. Two primitives exercise independent material slots.
    void writeJointGrid(unsigned count)
    {
        document.erase("animations");
        document["skins"][0].erase("inverseBindMatrices");
        document["skins"][0]["skeleton"] = 0;
        document["skins"][0]["joints"] = Json::array();
        auto& nodes = document["nodes"];
        nodes = Json::array({{{"name","Root"},{"children",{1}}},{{"name","MeshNode"},{"mesh",0},{"skin",0}}});
        for (unsigned joint = 0; joint < count; ++joint) {
            const auto node = joint + 2;
            nodes.push_back({{"name","Joint " + std::to_string(joint)}});
            nodes[0]["children"].push_back(node);
            document["skins"][0]["joints"].push_back(node);
        }
        auto& primitives = document["meshes"][0]["primitives"];
        primitives = Json::array();
        document["materials"].push_back(document["materials"][0]);
        document["materials"][1]["name"] = "Grid red";
        document["materials"][1]["pbrMetallicRoughness"]["baseColorFactor"] = {1, .25F, .25F, 1};
        constexpr float n = .577350269F;
        for (unsigned slot = 0; slot < 2; ++slot) {
            const unsigned midpoint = count / 2;
            const unsigned first = slot == 0 ? 0 : midpoint, last = slot == 0 ? midpoint : count;
            std::vector<float> positions, normals, weights;
            std::vector<std::uint16_t> joints, indices;
            for (auto joint = first; joint < last; ++joint) {
                const auto center = jointSampleCenter(joint);
                for (const auto offset : {glm::vec2(-.06F, -.04F), glm::vec2(.06F, -.04F), glm::vec2(0, .08F)}) {
                    positions.insert(positions.end(), {center.x + offset.x, center.y + offset.y, 0});
                    normals.insert(normals.end(), {n,n,n});
                    joints.insert(joints.end(), {static_cast<std::uint16_t>(joint), 0, 0, 0});
                    weights.insert(weights.end(), {1,0,0,0});
                    indices.push_back(static_cast<std::uint16_t>(indices.size()));
                }
            }
            const auto vertices = static_cast<unsigned>(indices.size());
            const auto p = accessor(positions.data(), positions.size()*sizeof(float), "VEC3", 5126, vertices);
            const auto nrm = accessor(normals.data(), normals.size()*sizeof(float), "VEC3", 5126, vertices);
            const auto j = accessor(joints.data(), joints.size()*sizeof(std::uint16_t), "VEC4", 5123, vertices);
            const auto w = accessor(weights.data(), weights.size()*sizeof(float), "VEC4", 5126, vertices);
            const auto i = accessor(indices.data(), indices.size()*sizeof(std::uint16_t), "SCALAR", 5123, vertices);
            primitives.push_back({{"attributes",{{"POSITION",p},{"NORMAL",nrm},{"JOINTS_0",j},{"WEIGHTS_0",w}}},
                {"indices",i},{"material",slot}});
        }
        write();
    }
    void write(){document["buffers"]=Json::array({{{"uri","rig.bin"},{"byteLength",bytes.size()}}});std::ofstream(root/"rig.bin",std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),bytes.size());std::ofstream(root/"rig.gltf")<<document.dump();}
    void glb(){auto doc=document;doc["buffers"][0].erase("uri");auto json=doc.dump();while(json.size()%4)json+=' ';auto bin=bytes;while(bin.size()%4)bin.push_back(0);std::ofstream out(root/"rig.glb",std::ios::binary);auto word=[&](std::uint32_t v){out.write(reinterpret_cast<const char*>(&v),4);};word(0x46546c67);word(2);word(static_cast<std::uint32_t>(28+json.size()+bin.size()));word(static_cast<std::uint32_t>(json.size()));word(0x4e4f534a);out.write(json.data(),json.size());word(static_cast<std::uint32_t>(bin.size()));word(0x004e4942);out.write(reinterpret_cast<const char*>(bin.data()),bin.size());}
    std::optional<Assets::ModelAsset> load(std::string& error){return Assets::importModel(root/"rig.gltf",root,metadata,error);}
};
}
