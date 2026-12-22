#pragma once

#include <Arc/AI/AIProvider.h>

#include <algorithm>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <utility>

namespace Arc::AI
{
struct MockCompletion
{
    FinishReason reason = FinishReason::Stop;
    AIUsage usage;
    std::vector<ToolCall> toolCalls;
};
using MockPayload = std::variant<TextDelta, MockCompletion, AIError>;
struct MockStep
{
    Milliseconds after{0}; // Offset from acceptance, not from the preceding step.
    MockPayload payload;
};
struct MockScript { std::vector<MockStep> steps; };

// Explicit scripts, no network, sleeps, file I/O or workers. The supplied clock
// must be monotonic and must outlive the provider. The default is steady_clock.
class MockProvider final : public IAIProvider
{
public:
    using TimePoint = std::chrono::steady_clock::time_point;
    using Clock = std::function<TimePoint()>;
    static constexpr std::size_t MaxRequests = 128;
    static constexpr std::size_t MaxScripts = 128;
    static constexpr std::size_t MaxSteps = 1024;
    static constexpr std::size_t MaxTextBytes = 1024 * 1024;

    explicit MockProvider(Clock clock = [] { return std::chrono::steady_clock::now(); })
        : clock_(clock ? std::move(clock) : Clock([] { return std::chrono::steady_clock::now(); })) {}
    MockProvider(const MockProvider&) = delete;
    MockProvider& operator=(const MockProvider&) = delete;

    [[nodiscard]] ProviderCapabilities capabilities() const override { return {true, false, true, false, true, true}; }

    // A script may have no terminal step to simulate a stalled connection. Steps
    // after a terminal are rejected, preventing ambiguous fixtures.
    bool enqueueScript(MockScript script)
    {
        if (closed_ || scripts_.size() >= MaxScripts || script.steps.size() > MaxSteps) return false;
        Milliseconds previous{0};
        std::size_t bytes = 0;
        bool terminal = false;
        for (const auto& step : script.steps)
        {
            if (terminal || step.after < previous) return false;
            previous = step.after;
            if (const auto* delta = std::get_if<TextDelta>(&step.payload)) bytes += delta->text.size();
            else
            {
                terminal = true;
                if (const auto* error = std::get_if<AIError>(&step.payload)) bytes += error->message.size();
                if (const auto* done = std::get_if<MockCompletion>(&step.payload)) {
                    if (done->reason != FinishReason::Stop && done->reason != FinishReason::OutputLimit && done->reason!=FinishReason::ToolCalls) return false;
                    for(const auto& call:done->toolCalls)bytes+=call.id.size()+call.name.size()+call.arguments.size();
                }
            }
            if (bytes > MaxTextBytes) return false;
        }
        scripts_.push_back(std::move(script));
        return true;
    }

    Submission submit(AIRequest request) override
    {
        if (closed_) return reject(ErrorCode::ProviderClosed, "Provider is shut down");
        if (request.version != ContractVersion || request.capability.empty() || request.capability.size() > 256 ||
            request.messages.empty() || request.messages.size() > MaxSteps || request.timeout.count() <= 0 ||
            request.timeout > std::chrono::hours(24)
            || (request.providerDefaultOutput ? request.maxOutputTokens != 0 : request.maxOutputTokens == 0) || request.maxOutputTokens > 1048576)
            return reject(ErrorCode::InvalidRequest, "Invalid request limits or contract version");
        if (request.format != OutputFormat::Text && request.format != OutputFormat::JsonSchema && request.format != OutputFormat::JsonObject)
            return reject(ErrorCode::InvalidRequest, "Unknown output format");
        if (request.format != OutputFormat::Text || request.capability != "text.general")
            return reject(ErrorCode::UnsupportedCapability, "Mock supports text.general text output only");
        if (!request.outputSchema.empty()) return reject(ErrorCode::InvalidRequest, "Text output cannot include a schema");
        std::size_t bytes = 0;
        for (const auto& message : request.messages)
        {
            if (message.role != MessageRole::System && message.role != MessageRole::User && message.role != MessageRole::Assistant)
                return reject(ErrorCode::InvalidRequest, "Unknown message role");
            if (message.text.size() > MaxTextBytes - bytes)
                return reject(ErrorCode::ResourceLimit, "Input text limit exceeded");
            bytes += message.text.size();
        }
        if (pending_.size() >= MaxRequests || next_ == std::numeric_limits<RequestId>::max())
            return reject(ErrorCode::ResourceLimit, "Request capacity exceeded; drain events first");
        if (scripts_.empty()) return reject(ErrorCode::Configuration, "Enqueue a Mock script before submitting");
        const auto start = clock_();
        const auto id = next_++;
        Pending pending;
        pending.start = start;
        pending.timeout = request.timeout;
        pending.maxOutputTokens = request.maxOutputTokens;
        pending.script = std::move(scripts_.front());
        scripts_.pop_front();
        pending_.emplace(id, std::move(pending));
        return {id, std::nullopt};
    }

    std::vector<AIEvent> poll() override
    {
        const auto now = clock_();
        std::vector<AIEvent> events;
        for (auto it = pending_.begin(); it != pending_.end();)
        {
            auto& p = it->second;
            const auto id = it->first;
            const auto age = elapsed(p, now);
            bool done = false;
            if (p.cancelledAt)
            {
                events.push_back({id, *p.cancelledAt, AIError{ErrorCode::Cancelled, "Request cancelled"}});
                done = true;
            }
            while (!done && p.cursor < p.script.steps.size())
            {
                const auto& step = p.script.steps[p.cursor];
                // Deadline wins a tie. Historical due events before the deadline
                // are preserved even if the owner polls late.
                if (step.after > age || step.after >= p.timeout) break;
                ++p.cursor;
                if (const auto* delta = std::get_if<TextDelta>(&step.payload))
                {
                    p.text += delta->text;
                    events.push_back({id, step.after, *delta});
                }
                else if (const auto* completion = std::get_if<MockCompletion>(&step.payload))
                {
                    if (p.maxOutputTokens && completion->usage.outputTokens && *completion->usage.outputTokens > p.maxOutputTokens)
                        events.push_back({id, step.after, AIError{ErrorCode::Protocol, "Script usage exceeds requested output limit"}});
                    else
                        events.push_back({id, step.after, AIResponse{ContractVersion, "mock", "scripted-v1",
                            std::move(p.text), completion->reason, completion->usage, false, completion->toolCalls}});
                    done = true;
                }
                else
                {
                    events.push_back({id, step.after, std::get<AIError>(step.payload)});
                    done = true;
                }
            }
            if (!done && age >= p.timeout)
            {
                events.push_back({id, p.timeout, AIError{ErrorCode::Timeout, "Request deadline exceeded"}});
                done = true;
            }
            if (done) it = pending_.erase(it);
            else ++it;
        }
        return events;
    }

    bool cancel(RequestId request) override
    {
        const auto it = pending_.find(request);
        if (it == pending_.end() || it->second.cancelledAt) return false;
        it->second.cancelledAt = elapsed(it->second, clock_());
        return true;
    }

    void shutdown() override
    {
        if (closed_) return;
        const auto now = clock_();
        closed_ = true;
        scripts_.clear();
        for (auto& [id, pending] : pending_)
        {
            (void)id;
            if (!pending.cancelledAt) pending.cancelledAt = elapsed(pending, now);
        }
    }

private:
    struct Pending
    {
        TimePoint start;
        Milliseconds timeout{0};
        std::uint32_t maxOutputTokens = 0;
        MockScript script;
        std::size_t cursor = 0;
        std::string text;
        std::optional<Milliseconds> cancelledAt;
    };
    static Milliseconds elapsed(const Pending& pending, TimePoint now)
    {
        return std::max(Milliseconds{0}, std::chrono::duration_cast<Milliseconds>(now - pending.start));
    }
    static Submission reject(ErrorCode code, std::string message)
    {
        return {0, AIError{code, std::move(message)}};
    }
    Clock clock_;
    RequestId next_ = 1;
    bool closed_ = false;
    std::deque<MockScript> scripts_;
    std::map<RequestId, Pending> pending_;
};
}
