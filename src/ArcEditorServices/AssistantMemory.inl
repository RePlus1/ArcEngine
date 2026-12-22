namespace Arc::Editor::Assistant {
namespace {
std::optional<std::filesystem::path> memoryFile(const Project::ProjectContext& project, bool create, const char* filename="EditorAIMemory.json")
{
    std::error_code ec;
    const auto root = std::filesystem::canonical(project.root(), ec);
    if (ec) return {};
    auto settings = std::filesystem::weakly_canonical(project.settingsPath(), ec);
    if (ec || !below(root, settings)) return {};
    if (create) std::filesystem::create_directories(settings, ec);
    if (ec) return {};
    const auto path = settings / filename;
    const auto resolved = std::filesystem::weakly_canonical(path, ec);
    if (ec || !below(settings, resolved) || std::filesystem::is_symlink(std::filesystem::symlink_status(path, ec))) return {};
    return resolved;
}
}
std::optional<std::string> loadProjectMemory(const Project::ProjectContext& project)
{
    try {
        const auto path = memoryFile(project, false);
        if (!path) return {};
        std::error_code ec;
        if (!std::filesystem::exists(*path, ec) && !ec) return std::string{};
        if (ec || std::filesystem::file_size(*path, ec) > 16384 || ec) return {};
        std::ifstream input(*path, std::ios::binary);
        const std::string data{std::istreambuf_iterator<char>(input), {}};
        if (!input || data.size() > 16384) return {};
        const auto json = Json::parse(data);
        keys(json, {"version", "project", "notes"});
        if (json.at("version") != 1 || json.at("project") != project.definition().projectId.toString() || !json.at("notes").is_string()) return {};
        auto notes = json.at("notes").get<std::string>();
        if (notes.size() > 8192 || containsCredential(notes)) return {};
        return notes;
    } catch (...) { return {}; }
}
bool saveProjectMemory(const Project::ProjectContext& project, std::string_view notes)
{
    try {
        if (notes.size() > 8192 || containsCredential(notes) || notes.find('\0') != std::string_view::npos) return false;
        const auto path = memoryFile(project, true);
        return path && Core::writeTextFileAtomic(*path, Json{{"version", 1}, {"project", project.definition().projectId.toString()}, {"notes", notes}}.dump(2));
    } catch (...) { return false; }
}
std::string failureData(const FailureDetail& failure)
{
    Json result{{"phase",failure.phase},{"code",failure.code},{"message",failure.message}};
    if(failure.command)result["command"]=*failure.command+1;
    if(failure.outputLimit)result["requestedOutputTokens"]=*failure.outputLimit;
    if(!failure.finishReason.empty())result["finishReason"]=failure.finishReason;
    if(failure.responseBytes)result["responseBytes"]=*failure.responseBytes;
    if(failure.sharedEntities)result["originalSharedEntities"]=*failure.sharedEntities;
    if(failure.sharedAssets)result["originalSharedAssets"]=*failure.sharedAssets;
    if(failure.reportedOutputTokens)result["reportedOutputTokens"]=*failure.reportedOutputTokens;
    result["providerDefaultOutput"]=failure.providerDefaultOutput;
    return result.dump();
}
std::optional<AssistantPreferences> loadAssistantPreferences(const Project::ProjectContext& project)
{
    try {
        const auto path=memoryFile(project,false,"EditorAssistant.json");if(!path)return {};
        std::error_code ec;if(!std::filesystem::exists(*path,ec)&&!ec)return AssistantPreferences{};
        if(ec || std::filesystem::file_size(*path,ec)>4096 || ec)return {};
        std::ifstream input(*path,std::ios::binary);const std::string data{std::istreambuf_iterator<char>(input),{}};
        if(!input||data.size()>4096)return {};
        const auto json=Json::parse(data);keys(json,{"version","project","outputTokens","timeoutSeconds","providerDefaultOutput"});
        if(json.at("version")!=1||json.at("project")!=project.definition().projectId.toString()
            || !json.at("outputTokens").is_number_unsigned()||!json.at("timeoutSeconds").is_number_unsigned()||!json.at("providerDefaultOutput").is_boolean())return {};
        const auto output=json.at("outputTokens").get<std::uint64_t>(),timeout=json.at("timeoutSeconds").get<std::uint64_t>();
        if(output<32||output>1048576||timeout<1||timeout>120)return {};
        return AssistantPreferences{static_cast<std::uint32_t>(output),static_cast<std::uint32_t>(timeout),json.at("providerDefaultOutput").get<bool>()};
    }catch(...){return {};}
}
bool saveAssistantPreferences(const Project::ProjectContext& project,const AssistantPreferences& value)
{
    try {
        if(value.outputTokens<32||value.outputTokens>1048576||value.timeoutSeconds<1||value.timeoutSeconds>120)return false;
        const auto path=memoryFile(project,true,"EditorAssistant.json");
        return path && Core::writeTextFileAtomic(*path,Json{{"version",1},{"project",project.definition().projectId.toString()},
            {"outputTokens",value.outputTokens},{"timeoutSeconds",value.timeoutSeconds},{"providerDefaultOutput",value.providerDefaultOutput}}.dump(2));
    }catch(...){return false;}
}
std::string conversationData(const ConversationBook& book, const Scene::Scene& currentScene)
{
    Json records = Json::array();
    const auto* conversation = book.active();
    if (!conversation || !book.compatible(*conversation)) return "[]";
    const auto begin = conversation->turns.size() > 8 ? conversation->turns.size() - 8 : 0;
    for (auto index = begin; index < conversation->turns.size(); ++index) {
        const auto& turn = *conversation->turns[index];
        Json record{{"intent", turn.intent}, {"status", turnStatus(turn)}};
        if(turn.failure)record["hostFailure"]=Json::parse(failureData(*turn.failure));
        if(turn.correctionSourceFailure)record["correctionSourceFailure"]=Json::parse(failureData(*turn.correctionSourceFailure));
        if(turn.correctionRequests)record["correctionRequests"]=turn.correctionRequests;
        if(turn.modelDecision)record["modelDecision"]=*turn.modelDecision==RequestIntent::Edit?"edit":*turn.modelDecision==RequestIntent::Chat?"chat":"clarify";
        if(!turn.reply.empty() && !containsCredentialValue(turn.reply))record["assistantReply"]=turn.reply;
        if (turn.result) {
            const auto& result = *turn.result;
            record["createdRoots"] = Json::array(); record["affected"] = Json::array(); record["missingNow"] = Json::array();
            for (const auto& pair : {std::pair{"createdRoots", &result.createdRoots}, std::pair{"affected", &result.affected}})
                for (std::size_t i = 0; i < std::min<std::size_t>(64, pair.second->size()); ++i) {
                    const auto id = (*pair.second)[i]; record[pair.first].push_back(id.toString());
                    if (!currentScene.isAlive({id})) record["missingNow"].push_back(id.toString());
                }
            record["createdRootCount"] = result.createdRoots.size();
            if (result.operations.size() <= 8192 && !containsCredential(result.operations))
                record["operations"] = Json::parse(result.operations);
        }
        records.push_back(std::move(record));
        // Preserve whole records, never a truncated or syntactically invalid JSON.
        while (records.dump(-1, ' ', false, Json::error_handler_t::replace).size() > 32768) records.erase(records.begin());
    }
    return records.dump(-1, ' ', false, Json::error_handler_t::replace);
}
}
