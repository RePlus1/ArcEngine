#pragma once
#include <Arc/Scene/Components.h>
#include <nlohmann/json.hpp>

namespace Arc::Scene::BindingJson
{
using Json = nlohmann::json;
inline Json encode(const MaterialBinding& binding)
{
    if (!binding.parameters.valid()) throw std::logic_error("Invalid material overrides");
    return Json{{"asset", binding.materialAsset.isValid() ? binding.materialAsset.toString() : "none"},
                {"mask", binding.parameters.mask},
                {"values", Json::parse(Core::serializeSurfaceMaterial(binding.parameters.apply({})))}};
}
inline MaterialBinding decode(const Json& data, bool legacy = false)
{
    MaterialBinding result;
    const auto asset = data.at(legacy ? "material" : "asset").get<std::string>();
    if (asset != "none") {
        auto id = Core::Uuid::parse(asset);
        if (!id || !id->isValid()) throw std::logic_error("Invalid material UUID");
        result.materialAsset = *id;
    }
    if (legacy) {
        if (data.size()!=4 || data.at("version")!=1) throw std::logic_error("Invalid legacy material");
        if (data.at("overrideParameters").get<bool>() || !result.materialAsset.isValid())
            result.parameters.mask = MaterialOverrides::All;
    } else {
        const auto& mask = data.at("mask");
        if (data.size()!=3 || !mask.is_number_unsigned() || mask > MaterialOverrides::All)
            throw std::logic_error("Invalid override mask");
        result.parameters.mask = mask.get<std::uint32_t>();
    }
    std::string error;
    const auto value = Core::parseSurfaceMaterial(data.at(legacy ? "surface" : "values").dump(),error);
    if (!value) throw std::logic_error(error);
    result.parameters.values = *value;
    result.parameters.values = result.parameters.apply({});
    return result;
}
}
