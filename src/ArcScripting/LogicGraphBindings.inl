// Native graph fields use the same checked descriptors as the Inspector.
#include "LogicGraphBindings.h"
#include <Arc/Scene/ComponentRegistry.h>
#include <limits>
namespace Arc::Scripting {
std::string graphSnapshot(sol::object value)
{
    using Json=nlohmann::json;
    std::size_t entries=0;
    std::function<Json(sol::object,unsigned)> capture=[&](sol::object object,unsigned depth)->Json {
        if(++entries>64 || depth>4)return "<truncated>";
        switch(object.get_type()) {
        case sol::type::nil:return nullptr;
        case sol::type::boolean:return object.as<bool>();
        case sol::type::number:{const auto number=object.as<double>();return std::isfinite(number)?Json(number):Json("<non-finite>");}
        case sol::type::string:{auto text=object.as<std::string>();if(text.size()>256)text=text.substr(0,256)+"<truncated>";return text;}
        case sol::type::table:{
            Json result=Json::object();
            for(const auto& pair:object.as<sol::table>()) {
                if(entries>=64){result["<truncated>"]=true;break;}
                std::string key;
                if(pair.first.get_type()==sol::type::string)key=pair.first.as<std::string>().substr(0,64);
                else if(pair.first.get_type()==sol::type::number)key=std::to_string(pair.first.as<double>());
                else continue;
                result[key]=capture(pair.second,depth+1);
            }
            return result;
        }
        default:return "<unsupported>";
        }
    };
    auto text=capture(value,0).dump(-1,' ',false,Json::error_handler_t::replace);
    if(text.size()>4096)return R"({"truncated":true,"reason":"snapshot exceeds 4096 bytes"})";
    return text;
}
sol::object graphReadNativeField(sol::state_view lua, Scene::Scene& scene, Scene::Entity target,
    const std::string& component, const std::string& field)
{
    const auto* descriptor=Scene::ComponentRegistry::builtin(component);
    const auto* member=descriptor?descriptor->findField(field):nullptr;
    if(!member || !descriptor->contains(scene,target))throw std::runtime_error("Component or field unavailable");
    const auto value=member->read(descriptor->read(scene,target));
    return std::visit([lua](const auto& v) mutable ->sol::object {
        using T=std::decay_t<decltype(v)>;
        if constexpr(std::is_same_v<T,Core::Uuid>)return sol::make_object(lua,v.toString());
        else if constexpr(std::is_same_v<T,bool> || std::is_same_v<T,int> || std::is_same_v<T,float>)return sol::make_object(lua,v);
        else if constexpr(std::is_same_v<T,glm::vec2> || std::is_same_v<T,glm::vec3> || std::is_same_v<T,glm::vec4>) {
            auto out=lua.create_table();const char* keys[]={"x","y","z","w"};
            for(int i=0;i<v.length();++i)out[keys[i]]=v[i];return sol::make_object(lua,out);
        } else throw std::runtime_error("Array fields are outside logic graph v1");
    },value);
}
bool graphWriteNativeField(Scene::Scene& scene, Scene::Entity target,
    const std::string& component, const std::string& field, sol::object value)
{
    const auto* descriptor=Scene::ComponentRegistry::builtin(component);
    const auto* member=descriptor?descriptor->findField(field):nullptr;
    if(!member || !descriptor->contains(scene,target))throw std::runtime_error("Component or field unavailable");
    Scene::FieldValue candidate;
    const auto number=[&](const sol::object& input) {
        if(input.get_type()!=sol::type::number)throw std::runtime_error("Expected finite number");
        const double v=input.as<double>();if(!std::isfinite(v) || std::abs(v)>std::numeric_limits<float>::max())throw std::runtime_error("Expected finite number");return v;
    };
    switch(member->type) {
    case Scene::FieldType::Boolean:
        if(value.get_type()!=sol::type::boolean)throw std::runtime_error("Expected boolean");candidate=value.as<bool>();break;
    case Scene::FieldType::Integer: {
        const auto v=number(value);if(std::trunc(v)!=v || v<std::numeric_limits<int>::min() || v>std::numeric_limits<int>::max())throw std::runtime_error("Expected integer");candidate=static_cast<int>(v);break;
    }
    case Scene::FieldType::Float: candidate=static_cast<float>(number(value));break;
    case Scene::FieldType::Vector2: case Scene::FieldType::Vector3: case Scene::FieldType::Vector4: {
        if(!value.is<sol::table>())throw std::runtime_error("Expected vector");
        auto table=value.as<sol::table>();glm::vec4 vector(0);const char* keys[]={"x","y","z","w"};
        const int count=member->type==Scene::FieldType::Vector2?2:member->type==Scene::FieldType::Vector3?3:4;
        for(int i=0;i<count;++i)vector[i]=static_cast<float>(number(table[keys[i]].get<sol::object>()));
        if(count==2)candidate=glm::vec2(vector);else if(count==3)candidate=glm::vec3(vector);else candidate=vector;break;
    }
    case Scene::FieldType::AssetReference: {
        if(!value.is<std::string>())throw std::runtime_error("Expected asset UUID");
        const auto id=Core::Uuid::parse(value.as<std::string>());if(!id)throw std::runtime_error("Invalid asset UUID");candidate=*id;break;
    }
    default: throw std::runtime_error("Array fields are outside logic graph v1");
    }
    if(!member->write(descriptor->write(scene,target),candidate))throw std::runtime_error("Invalid component field value");
    return true;
}
}
