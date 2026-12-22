void registerLightingComponents(std::map<std::string,RuntimeComponentDescriptor,std::less<>>& result)
{
    using J=nlohmann::json;
    auto light=runtimeComponent<LightComponent>("Light",{
        runtimeField("type",FieldType::Integer,&LightComponent::type),runtimeField("color",FieldType::Vector3,&LightComponent::color),
        runtimeField("intensity",FieldType::Float,&LightComponent::intensity),runtimeField("range",FieldType::Float,&LightComponent::range),
        runtimeField("innerAngle",FieldType::Float,&LightComponent::innerAngle),runtimeField("outerAngle",FieldType::Float,&LightComponent::outerAngle),
        runtimeField("enabled",FieldType::Boolean,&LightComponent::enabled)});
    light.serialize=[](const void* p){const auto& c=*static_cast<const LightComponent*>(p);
        if(!validLight(c))throw std::logic_error("Invalid Light");
        return J{{"version",1},{"type",c.type},{"color",{c.color.x,c.color.y,c.color.z}},{"intensity",c.intensity},
            {"range",c.range},{"innerAngle",c.innerAngle},{"outerAngle",c.outerAngle},{"enabled",c.enabled}}.dump();};
    light.deserialize=[](void* p,std::string_view text){try {
        if(!p||text.size()>4096)return false;const auto j=J::parse(text);
        if(j.at("version")!=1||j.size()!=8||!j.at("type").is_number_integer())return false;
        const auto& rgb=j.at("color");if(!rgb.is_array()||rgb.size()!=3)return false;
        LightComponent c{j.at("type").get<int>(),{rgb[0].get<float>(),rgb[1].get<float>(),rgb[2].get<float>()},
            j.at("intensity").get<float>(),j.at("range").get<float>(),j.at("innerAngle").get<float>(),
            j.at("outerAngle").get<float>(),j.at("enabled").get<bool>()};
        if(!validLight(c))return false;*static_cast<LightComponent*>(p)=c;return true;
    }catch(...){return false;}};
    result.emplace("Light",std::move(light));
}
