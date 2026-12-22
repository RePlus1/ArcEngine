namespace Arc::Editor::Assistant {
namespace {
Json correctionJson(std::string_view text)
{
    requirePlan(text.size() <= 65536, PlanError::ResourceLimit);
    std::vector<std::set<std::string>> objectKeys;
    return Json::parse(text, [&](int depth, Json::parse_event_t event, Json& value) {
        requirePlan(depth <= 16, PlanError::ResourceLimit);
        if(event==Json::parse_event_t::object_start)objectKeys.emplace_back();
        if(event==Json::parse_event_t::key)
            requirePlan(objectKeys.back().insert(value.get<std::string>()).second,PlanError::Schema);
        if(event==Json::parse_event_t::object_end)objectKeys.pop_back();
        return true;
    });
}
}
std::optional<std::string> preparePlanCorrection(const AI::AIResponse& response,
    const PlanDiagnostic& failure, const ContextSnapshot& snapshot,
    const Project::ProjectContext& project, const EditorServices& services,
    const Assets::AssetRegistry& assets)
{
    try {
        if(response.version!=AI::ContractVersion || response.finishReason!=AI::FinishReason::Stop
            || containsCredentialValue(response.text)
            || (failure.code!=PlanError::Schema && failure.code!=PlanError::Forbidden))return {};
        auto json=correctionJson(response.text);const auto original=json;
        if(!json.is_object() || !json.contains("commands") || !json["commands"].is_array()
            || json["commands"].empty() || json["commands"].size()>32)return {};
        if(!json.contains("version"))json["version"]=contractVersion;
        planContractKeys(json);
        if(!json["version"].is_number_unsigned() || json["version"]!=contractVersion)return {};
        std::set<std::string> locals;
        for(const auto& command:json["commands"])
            if(command.is_object() && command.contains("localId") && command["localId"].is_string())
                locals.insert(command["localId"].get<std::string>());
        // New local IDs must not accidentally resolve an originally invalid
        // reference. Exclude ALL strings from the rejected document, not only
        // declared IDs; preflight must still reject unresolved references.
        std::vector<const Json*> pending{&json};
        while(!pending.empty()) {
            const auto* value=pending.back();pending.pop_back();
            if(value->is_string())locals.insert(value->get<std::string>());
            else if(value->is_structured())for(const auto& child:*value)pending.push_back(&child);
        }
        std::size_t index=0;
        for(auto& command:json["commands"]) {
            if(!command.is_object() || !command.contains("id") || !command["id"].is_string())return {};
            const auto id=command["id"].get<std::string>();
            const auto& definitions=commandContracts();
            const auto known=std::find_if(definitions.begin(),definitions.end(),[&](const auto& value){return value.id==id;});
            std::vector<Json> candidates;
            for(const auto& definition:definitions) {
                if(known!=definitions.end() && definition.id!=id)continue;
                for(const auto& variant:definition.variants) {
                    const auto& fields=variant["properties"];auto candidate=command;
                    bool compatible=true;
                    for(const auto& [field,value]:command.items()) { (void)value;if(!fields.contains(field))compatible=false; }
                    for(const auto& [field,value]:fields.items()) {
                        (void)value;
                        if(!candidate.contains(field)) {
                            if(field!="localId"){compatible=false;break;}
                            std::string local="format_repair_"+std::to_string(index);
                            while(locals.contains(local))local+="_";
                            candidate[field]=local;
                        }
                    }
                    if(!compatible)continue;
                    candidate["id"]=definition.id;
                    commandContractKeys(candidate);
                    if(std::find(candidates.begin(),candidates.end(),candidate)==candidates.end())candidates.push_back(std::move(candidate));
                }
            }
            if(candidates.size()!=1)return {};
            command=std::move(candidates.front());
            if(command.contains("localId"))locals.insert(command["localId"].get<std::string>());
            ++index;
        }
        if(json==original)return {};
        AI::AIResponse normalized=response;normalized.text=json.dump();
        // Validate the ENTIRE batch, including errors masked by the first
        // missing field. PreparedPlan only changes a private candidate scene.
        if(!preparePlan(normalized,snapshot,project,services,assets))return {};
        return normalized.text;
    } catch(...) { return {}; }
}
bool matchesPlanCorrection(std::string_view expected, const AI::AIResponse& response)
{
    try {
        if(response.version!=AI::ContractVersion || response.finishReason!=AI::FinishReason::Stop)return false;
        const auto original=correctionJson(expected),corrected=correctionJson(response.text);
        planContractKeys(corrected);
        return corrected.at("version")==original.at("version")
            && corrected.at("commands")==original.at("commands");
    } catch(...) { return false; }
}
}
