#pragma once
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scene/Prefab.h>
#include <filesystem>
#include <fstream>
namespace Stage9 {
inline std::filesystem::path fixture(std::string_view label) {
    auto path=std::filesystem::temp_directory_path()/("arc-stage9-"+std::string(label)+"-"+Arc::Core::Uuid::generate().toString());std::filesystem::create_directories(path);return path;
}
inline std::string read(const std::filesystem::path& path){std::ifstream in(path,std::ios::binary);return {std::istreambuf_iterator<char>{in},{}};}
inline void write(const std::filesystem::path& path,const std::string& text){std::ofstream out(path,std::ios::binary);out<<text;}
inline std::string legacyScene(unsigned version,Arc::Core::Uuid root,Arc::Core::Uuid child) {
    Arc::Scene::Scene probe;static_cast<void>(probe.createEntity());const auto current=Arc::Scene::SceneSerializer::serialize(probe);
    const auto offset=current.find("extensions ");const auto extension=current.substr(offset,current.find('\n',offset)-offset)+"\n";
    auto text="ARC_SCENE "+std::to_string(version)+"\nname \"Legacy\"\n";
    if(version>=9)text+="physics "+std::string(version<11?"1 1 ":"")+"0 -9.81 0 0 -9.81 0\n";
    text+="entity_count 2\n";
    for(bool isChild:{false,true}) {
        text+="entity "+(isChild?child:root).toString()+" \""+(isChild?"Child":"Root")+"\"\n";
        text+=version>=4?"transform 2 3 4 0 0 0 1 1 2 3 ":"transform 2 3 0 1 2 ";text+=isChild?root.toString():"none";text+="\ncamera 0\nsprite 0\n";
        if(version>=2)text+="script 0\n";
        if(version>=3)text+="rigidbody2d 0\nboxcollider2d 0\n";
        if(version>=8)text+="mesh 0\n";
        if(version>=9)text+="RigidBody3D 0\nCollider3D 0\n";
        if(version>=12)text+="CharacterController 0\n";
        if(version>=15)text+="Animator 0\n";
        if(version>=16)text+="Skeleton 0\n";
        if(version==19)text+="AnimationGraph 0\nBoneAttachment 0\n";
        if(version>=13)text+=extension;
        text+="end\n";
    }
    return text;
}
}
