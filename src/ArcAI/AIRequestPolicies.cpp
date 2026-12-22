#include "AIInternal.h"
#include <Arc/AI/MockProvider.h>
#include <algorithm>
#include <utility>

namespace Arc::AI::Detail
{
std::uint64_t addSaturated(std::uint64_t a, std::uint64_t b)
{ return b > UINT64_MAX - a ? UINT64_MAX : a + b; }
std::uint64_t tokenCost(std::uint64_t tokens, std::uint64_t rate)
{
    const auto whole = tokens / 1000000, remainder = tokens % 1000000;
    if (rate && whole > UINT64_MAX / rate) return UINT64_MAX;
    return addSaturated(whole * rate, (remainder * rate + 999999) / 1000000);
}
std::uint64_t price(const TokenPricing& pricing, std::uint64_t input, std::uint64_t output)
{ return addSaturated(tokenCost(input, pricing.inputMicrosPerMillion), tokenCost(output, pricing.outputMicrosPerMillion)); }
std::uint64_t inputEstimate(const AIRequest& request)
{
    std::uint64_t bytes = 256 + request.messages.size() * 64 + request.outputSchema.size();
    for (const auto& message : request.messages) bytes += message.text.size();
    for(const auto& tool:request.tools)bytes+=tool.name.size()+tool.description.size()+tool.parameters.size()+128;
    return bytes; // Admission proxy, not a model tokenizer.
}
std::string cacheKey(const std::string& project, const ProviderDefinition& definition, const AIRequest& request, std::uint64_t epoch)
{
    Json messages = Json::array();
    for (const auto& message : request.messages) messages.push_back({static_cast<int>(message.role), message.text});
    Json tools=Json::array();for(const auto& tool:request.tools)tools.push_back({tool.name,tool.description,tool.parameters,tool.strict});
    return Json{{"project", project}, {"epoch", epoch}, {"provider", definition.id}, {"model", definition.model},
        {"kind", static_cast<int>(definition.kind)}, {"endpoint", definition.endpoint}, {"credentialRef", definition.credentialRef},
        {"stream", definition.stream}, {"disableThinking", definition.disableThinking}, {"responseFormat",static_cast<int>(definition.responseFormat)}, {"version", request.version},
        {"capability", request.capability}, {"format", static_cast<int>(request.format)}, {"schema", request.outputSchema},
        {"maxOutputTokens", request.maxOutputTokens}, {"providerDefaultOutput",request.providerDefaultOutput}, {"messages", messages},
        {"tools",tools},{"requireToolCall",request.requireToolCall}}.dump();
}
class OfflineProvider final : public IAIProvider
{
public:
    explicit OfflineProvider(ProviderDefinition definition) : definition_(std::move(definition)) {}
    ProviderCapabilities capabilities() const override { return mock_.capabilities(); }
    Submission submit(AIRequest request) override
    {
        MockScript script;
        const bool slow = definition_.model == "mock-slow", stalled = definition_.model == "mock-timeout";
        if (!stalled)
        {
            script.steps.push_back({Milliseconds{0}, TextDelta{request.maxOutputTokens < 3 ? "M" : "Mock "}});
            if (request.maxOutputTokens >= 3) script.steps.push_back({Milliseconds{slow ? 1500 : 40}, TextDelta{"OK"}});
            script.steps.push_back({Milliseconds{slow ? 1600 : 80}, MockCompletion{FinishReason::Stop, {8, std::min(3u, request.maxOutputTokens)}}});
        }
        if (!mock_.enqueueScript(std::move(script))) return {0, AIError{ErrorCode::ResourceLimit, "Mock sample capacity exceeded"}};
        return mock_.submit(std::move(request));
    }
    std::vector<AIEvent> poll() override
    {
        auto events = mock_.poll();
        for (auto& event : events) if (auto* response = std::get_if<AIResponse>(&event.payload))
        { response->provider = definition_.id; response->model = definition_.model; }
        return events;
    }
    bool cancel(RequestId id) override { return mock_.cancel(id); }
    void shutdown() override { mock_.shutdown(); }
private:
    ProviderDefinition definition_;
    MockProvider mock_;
};

std::shared_ptr<IAIProvider> makeOfflineProvider(ProviderDefinition definition)
{ return std::make_shared<OfflineProvider>(std::move(definition)); }
}
