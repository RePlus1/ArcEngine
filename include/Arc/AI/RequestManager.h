#pragma once
#include <Arc/AI/AIConfiguration.h>
#include <memory>

namespace Arc::AI
{
using SessionId = std::uint64_t;
enum class RequestStatus { Queued, Running, RetryWait, Completed, Failed, Cancelled, TimedOut };
struct RequestDiagnostics
{
    RequestId request = 0;
    std::string capability, provider, model;
    RequestStatus status = RequestStatus::Queued;
    std::uint32_t attempts = 0;
    bool cacheHit = false, usageUnknown = false, costKnown = false, costEstimated = false;
    AIUsage usage;
    Milliseconds elapsed{0};
    std::optional<Milliseconds> firstToken;
    std::uint64_t costMicros = 0;
    std::string currency, priceVersion;
    std::optional<ErrorCode> error;
};
struct ProjectUsage
{
    std::uint64_t transportAttempts = 0, cacheHits = 0, unknownUsageAttempts = 0;
    std::uint64_t inputTokens = 0, outputTokens = 0, chargedTokens = 0, reservedTokens = 0;
    std::map<std::string, std::uint64_t> costMicros, reservedCostMicros;
};
class RequestManager final
{
public:
    using TimePoint = std::chrono::steady_clock::time_point;
    using Clock = std::function<TimePoint()>;
    using Factory = std::function<std::shared_ptr<IAIProvider>(const ProviderDefinition&)>;
    explicit RequestManager(Factory factory = {}, Clock clock = [] { return std::chrono::steady_clock::now(); });
    ~RequestManager();
    RequestManager(const RequestManager&) = delete;
    RequestManager& operator=(const RequestManager&) = delete;
    bool configure(const AIConfiguration& configuration, AIError& error);
    // Session handles are manager-local generations, even for identical names.
    SessionId openSession(std::string project, std::string name);
    void closeSession(SessionId session); // Discards results and cancels transport.
    Submission submit(SessionId session, AIRequest request);
    bool cancel(SessionId session, RequestId request);
    void update(); // Pump all sessions; serialized on the owner/engine thread.
    std::vector<AIEvent> poll(SessionId session);
    std::vector<RequestDiagnostics> diagnostics(SessionId session) const; // Bounded, no prompts/bodies/keys.
    ProjectUsage usage(SessionId session) const;
    void shutdown(); // Reject new work; existing sessions can drain cancellations.
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
