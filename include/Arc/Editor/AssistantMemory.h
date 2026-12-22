#pragma once
#include <Arc/Editor/AssistantPlan.h>
#include <algorithm>
#include <cctype>

namespace Arc::Editor::Assistant {
// Credentials are never read from model settings. Obvious pasted credentials are
// also excluded from history; this is a guard, not a general secret classifier.
inline bool containsCredential(std::string_view value)
{
    std::string lower(value);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (auto marker : {"sk-", "api_key", "api key", "apikey", "authorization", "bearer ", "password", "密钥", "密码"})
        if (lower.find(marker) != std::string::npos) return true;
    return false;
}
struct FailureDetail final {
    std::string phase;
    int code = 0;
    std::optional<std::size_t> command;
    std::string message;
    std::optional<std::uint32_t> outputLimit;
    std::string finishReason;
    std::optional<std::size_t> responseBytes, sharedEntities, sharedAssets;
    std::optional<std::uint64_t> reportedOutputTokens;
    bool providerDefaultOutput = false;
};
struct AssistantPreferences final {
    std::uint32_t outputTokens=1024, timeoutSeconds=30;
    bool providerDefaultOutput=false;
    bool operator==(const AssistantPreferences&) const = default;
};
// Replies may discuss API keys without containing a key. Keep those useful
// explanations, but omit recognizable credential values/assignments.
inline bool containsCredentialValue(std::string_view value)
{
    std::string lower(value);
    std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    if(lower.find("sk-")!=std::string::npos || lower.find("bearer ")!=std::string::npos)return true;
    for(auto marker:{"api_key","api key","apikey","authorization","password","密钥","密码"}) {
        auto offset=lower.find(marker);
        while(offset!=std::string::npos) {
            auto next=lower.find_first_not_of(" \t\"'",offset+std::char_traits<char>::length(marker));
            if(next!=std::string::npos && (lower[next]=='=' || lower[next]==':' || lower.compare(next,3,"：")==0))return true;
            offset=lower.find(marker,offset+1);
        }
    }
    return false;
}
struct MemoryTurn final {
    std::string intent;
    std::string status = "waiting";
    std::shared_ptr<const ExecutionReceipt> result;
    std::string reply;
    std::optional<FailureDetail> failure;
    std::optional<FailureDetail> correctionSourceFailure;
    std::uint32_t correctionRequests=0;
    std::optional<RequestIntent> modelDecision;
};
inline std::string turnStatus(const MemoryTurn& turn)
{
    if (turn.result && turn.result->state == ExecutionState::Undone) return "undone";
    if (turn.result && turn.result->state == ExecutionState::Applied) return "applied";
    return turn.status;
}
struct Conversation final {
    Core::Uuid id = Core::Uuid::generate();
    ContextIdentity document;
    std::string name = "Conversation";
    std::vector<std::shared_ptr<MemoryTurn>> turns;
};
class ConversationBook final {
public:
    void bind(const ContextIdentity& identity)
    {
        identity_ = identity;
        if (auto* conversation = active(); conversation && compatible(*conversation)) return;
        for (auto& conversation : conversations_)
            if (compatible(conversation)) { active_ = conversation.id; return; }
        // Old documents are never rebound by name/UUID guesses. Make room for
        // the current document rather than silently attaching incompatible history.
        if (conversations_.size() >= 16) conversations_.erase(conversations_.begin());
        static_cast<void>(create("Conversation"));
    }
    [[nodiscard]] bool compatible(const Conversation& conversation) const
    {
        const auto& doc = conversation.document;
        return doc.project == identity_.project && doc.projectSession == identity_.projectSession
            && doc.document == identity_.document && doc.documentGeneration == identity_.documentGeneration;
    }
    [[nodiscard]] const std::vector<Conversation>& conversations() const { return conversations_; }
    [[nodiscard]] Core::Uuid activeId() const { return active_; }
    [[nodiscard]] Conversation* active()
    {
        for (auto& conversation : conversations_) if (conversation.id == active_) return &conversation;
        return nullptr;
    }
    [[nodiscard]] const Conversation* active() const { return const_cast<ConversationBook*>(this)->active(); }
    bool create(std::string name)
    {
        if (name.empty() || name.size() > 128 || containsCredential(name) || conversations_.size() >= 16) return false;
        Conversation conversation; conversation.document = identity_; conversation.name = std::move(name);
        active_ = conversation.id; conversations_.push_back(std::move(conversation)); return true;
    }
    bool select(Core::Uuid id)
    {
        for (const auto& conversation : conversations_)
            if (conversation.id == id && compatible(conversation)) { active_ = id; return true; }
        return false;
    }
    bool rename(std::string name)
    {
        if (!active() || name.empty() || name.size() > 128 || containsCredential(name)) return false;
        active()->name = std::move(name); return true;
    }
    void clear() { if (active()) active()->turns.clear(); }
    std::shared_ptr<MemoryTurn> append(std::string_view intent)
    {
        if (!active() || !compatible(*active())) return {};
        auto turn = std::make_shared<MemoryTurn>();
        turn->intent = containsCredential(intent) ? "[Credential-like input omitted]" : std::string(intent.substr(0, 2048));
        auto& turns = active()->turns;
        if (turns.size() >= 32) turns.erase(turns.begin());
        turns.push_back(turn); return turn;
    }
    [[nodiscard]] std::vector<Core::Uuid> recentEntities() const
    {
        std::vector<Core::Uuid> result;
        const auto* conversation = active();
        if (!conversation || !compatible(*conversation)) return result;
        std::size_t count = 0;
        for (auto it = conversation->turns.rbegin(); it != conversation->turns.rend() && count++ < 8; ++it) {
            const auto& turn = **it;
            if (!turn.result || turnStatus(turn) != "applied") continue;
            const auto& ids = turn.result->createdRoots.empty() ? turn.result->affected : turn.result->createdRoots;
            for (auto id : ids) if (std::find(result.begin(), result.end(), id) == result.end()) result.push_back(id);
        }
        return result;
    }
private:
    ContextIdentity identity_;
    Core::Uuid active_;
    std::vector<Conversation> conversations_;
};
// Notes contain only explicitly saved project preferences. No API configuration,
// scene snapshots, Lua sources or conversation transcripts are persisted here.
[[nodiscard]] std::optional<std::string> loadProjectMemory(const Project::ProjectContext& project);
[[nodiscard]] bool saveProjectMemory(const Project::ProjectContext& project, std::string_view notes);
[[nodiscard]] std::string conversationData(const ConversationBook& book, const Scene::Scene& currentScene);
[[nodiscard]] std::string failureData(const FailureDetail& failure);
[[nodiscard]] std::optional<AssistantPreferences> loadAssistantPreferences(const Project::ProjectContext&);
[[nodiscard]] bool saveAssistantPreferences(const Project::ProjectContext&,const AssistantPreferences&);
}
