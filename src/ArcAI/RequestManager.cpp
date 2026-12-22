#include <Arc/AI/RequestManager.h>
#include <Arc/AI/CompatibleProvider.h>
#include "AIInternal.h"
#include <algorithm>
#include <deque>
#include <limits>
#include <set>
#include <utility>

namespace Arc::AI
{
struct RequestManager::Impl
{
    struct Session { std::string project, name; std::deque<RequestDiagnostics> history; };
    struct RateEntry { TimePoint time; std::uint64_t tokens; };
    struct Ledger { ProjectUsage usage; std::deque<RateEntry> rate; };
    struct CacheEntry { std::string key; AIResponse response; TimePoint expires; std::size_t bytes; };
    struct Record
    {
        SessionId session = 0;
        std::string project, cacheKey;
        std::uint64_t epoch = 0;
        AIRequest request;
        ProviderDefinition definition;
        RequestPolicy policy;
        RequestDiagnostics diagnostic;
        TimePoint accepted, started, ready;
        std::shared_ptr<IAIProvider> provider;
        RequestId child = 0;
        bool terminal = false, discarded = false, streamed = false, reservation = false;
        std::uint64_t reservedTokens = 0, reservedCost = 0;
        std::optional<AIError> forced;
        Milliseconds forcedAt{0};
        std::size_t bufferedBytes = 0;
        std::vector<AIEvent> events;
    };
    Factory factory;
    Clock clock;
    AIConfiguration config;
    bool configured = false, closed = false;
    std::uint64_t epoch = 0;
    SessionId nextSession = 1;
    RequestId nextRequest = 1;
    std::map<SessionId, Session> sessions;
    std::map<RequestId, Record> records;
    std::map<std::string, Ledger> ledgers;
    std::map<std::string, std::shared_ptr<IAIProvider>> current;
    std::vector<std::shared_ptr<IAIProvider>> providers;
    std::deque<CacheEntry> cache;
    std::size_t cacheBytes = 0;

    static Milliseconds age(const Record& record, TimePoint now)
    { return std::max(Milliseconds{0}, std::chrono::duration_cast<Milliseconds>(now - record.accepted)); }
    static Submission reject(ErrorCode code, const char* message) { return {0, AIError{code, message}}; }
    std::optional<AIResponse> lookup(const std::string& key, TimePoint now)
    {
        for (auto it = cache.begin(); it != cache.end();)
            if (it->expires <= now) { cacheBytes -= it->bytes; it = cache.erase(it); } else ++it;
        const auto it = std::find_if(cache.begin(), cache.end(), [&](const auto& entry) { return entry.key == key; });
        if (it == cache.end()) return std::nullopt;
        auto entry = std::move(*it); cache.erase(it);
        auto response = entry.response; response.fromCache = true; cache.push_back(std::move(entry));
        return response;
    }
    void store(const Record& record, const AIResponse& response, TimePoint now)
    {
        if (record.cacheKey.empty() || record.epoch != epoch || !config.policy.cacheEntries || response.fromCache || response.finishReason != FinishReason::Stop) return;
        const auto bytes = record.cacheKey.size() + response.text.size() + response.provider.size() + response.model.size() + 512;
        if (bytes > config.policy.cacheMaxBytes) return;
        for (auto it = cache.begin(); it != cache.end();)
            if (it->key == record.cacheKey) { cacheBytes -= it->bytes; it = cache.erase(it); } else ++it;
        while (!cache.empty() && (cache.size() >= config.policy.cacheEntries || cacheBytes > config.policy.cacheMaxBytes - bytes))
        { cacheBytes -= cache.front().bytes; cache.pop_front(); }
        cache.push_back({record.cacheKey, response, now + config.policy.cacheTtl, bytes}); cacheBytes += bytes;
    }
    void finish(RequestId id, Record& record, AIEventPayload payload, Milliseconds elapsed, TimePoint now)
    {
        record.terminal = true; record.diagnostic.elapsed = elapsed;
        if (const auto* response = std::get_if<AIResponse>(&payload))
            if (response->text.size() > Detail::MaxBytes || response->text.size() > 2 * Detail::MaxBytes - record.bufferedBytes)
                payload = AIError{ErrorCode::ResourceLimit, "AI result buffer limit exceeded"};
        if(const auto* response=std::get_if<AIResponse>(&payload)) {
            std::size_t bytes=response->text.size();bool valid=response->toolCalls.size()<=1;
            for(const auto& call:response->toolCalls) {
                bytes+=call.id.size()+call.name.size()+call.arguments.size();
                valid=valid && !call.id.empty() && call.id.size()<=256 && call.arguments.size()<=Detail::MaxBytes
                    && std::any_of(record.request.tools.begin(),record.request.tools.end(),[&](const auto& tool){return tool.name==call.name;});
            }
            if(bytes>Detail::MaxBytes || bytes>2*Detail::MaxBytes-record.bufferedBytes)
                payload=AIError{ErrorCode::ResourceLimit,"AI tool response exceeds buffer limits"};
            else if(!valid || (response->finishReason==FinishReason::ToolCalls && response->toolCalls.empty())
                || (!response->toolCalls.empty() && response->finishReason==FinishReason::Stop)
                || (record.request.requireToolCall && response->toolCalls.empty() && response->finishReason!=FinishReason::OutputLimit))
                payload=AIError{ErrorCode::Protocol,"Unexpected or missing native tool call"};
        }
        if (const auto* response = std::get_if<AIResponse>(&payload))
        {
            record.diagnostic.status = RequestStatus::Completed; record.diagnostic.usage = response->usage;
            record.diagnostic.model = response->model; record.diagnostic.cacheHit = response->fromCache;
            store(record, *response, now);
        }
        else
        {
            const auto code = std::get<AIError>(payload).code; record.diagnostic.error = code;
            record.diagnostic.status = code == ErrorCode::Cancelled ? RequestStatus::Cancelled : code == ErrorCode::Timeout ? RequestStatus::TimedOut : RequestStatus::Failed;
        }
        if (!record.discarded) record.events.push_back({id, elapsed, std::move(payload)});
    }
    void force(RequestId id, Record& record, AIError error, Milliseconds elapsed)
    {
        if (record.terminal || record.forced) return;
        record.forced = std::move(error); record.forcedAt = elapsed;
        record.events.clear(); record.bufferedBytes = 0;
        if (record.child) record.provider->cancel(record.child);
        else finish(id, record, *record.forced, elapsed, clock());
    }
    std::size_t active() const
    { return static_cast<std::size_t>(std::count_if(records.begin(), records.end(), [](const auto& item) { return item.second.child != 0; })); }
    std::optional<TimePoint> rateWait(Record& record, TimePoint now)
    {
        auto& rate = ledgers.at(record.project).rate;
        while (!rate.empty() && now - rate.front().time >= std::chrono::minutes(1)) rate.pop_front();
        std::uint64_t tokens = 0; for (const auto& entry : rate) tokens = Detail::addSaturated(tokens, entry.tokens);
        const auto needed = static_cast<std::uint64_t>(record.policy.inputTokenAllowance) + record.request.maxOutputTokens;
        if (!rate.empty() && (rate.size() >= 4096 || (record.policy.requestsPerMinute && rate.size() >= record.policy.requestsPerMinute) ||
            (record.policy.tokensPerMinute && Detail::addSaturated(tokens, needed) > record.policy.tokensPerMinute)))
            return rate.front().time + std::chrono::minutes(1);
        return std::nullopt;
    }
    bool reserve(Record& record)
    {
        auto& usage = ledgers.at(record.project).usage;
        const auto tokens = static_cast<std::uint64_t>(record.policy.inputTokenAllowance) + record.request.maxOutputTokens;
        const auto& pricing = record.definition.pricing;
        const auto cost = pricing.known ? Detail::price(pricing, record.policy.inputTokenAllowance, record.request.maxOutputTokens) : 0;
        if ((record.policy.maxProjectTokens && Detail::addSaturated(Detail::addSaturated(usage.chargedTokens, usage.reservedTokens), tokens) > record.policy.maxProjectTokens) ||
            (record.policy.maxProjectCostMicros && Detail::addSaturated(Detail::addSaturated(usage.costMicros[pricing.currency], usage.reservedCostMicros[pricing.currency]), cost) > record.policy.maxProjectCostMicros)) return false;
        usage.reservedTokens += tokens;
        if (pricing.known) usage.reservedCostMicros[pricing.currency] += cost;
        record.reservation = true; record.reservedTokens = tokens; record.reservedCost = cost;
        return true;
    }
    void settle(Record& record, const AIResponse* response, bool accepted = true)
    {
        if (!record.reservation) return;
        record.reservation = false;
        auto& usage = ledgers.at(record.project).usage;
        const auto& pricing = record.definition.pricing;
        usage.reservedTokens -= record.reservedTokens;
        if (pricing.known) usage.reservedCostMicros[pricing.currency] -= record.reservedCost;
        if (!accepted) return;
        const bool known = response && response->usage.inputTokens && response->usage.outputTokens;
        const auto input = response ? response->usage.inputTokens.value_or(0) : 0;
        const auto output = response ? response->usage.outputTokens.value_or(0) : 0;
        usage.inputTokens = Detail::addSaturated(usage.inputTokens, input); usage.outputTokens = Detail::addSaturated(usage.outputTokens, output);
        usage.chargedTokens = Detail::addSaturated(usage.chargedTokens, known ? Detail::addSaturated(input, output) : record.reservedTokens);
        if (!known) { ++usage.unknownUsageAttempts; record.diagnostic.usageUnknown = true; }
        if (pricing.known)
        {
            const auto cost = known ? Detail::price(pricing, input, output) : record.reservedCost;
            usage.costMicros[pricing.currency] = Detail::addSaturated(usage.costMicros[pricing.currency], cost);
            record.diagnostic.costMicros = Detail::addSaturated(record.diagnostic.costMicros, cost);
            record.diagnostic.costEstimated = record.diagnostic.costEstimated || (!known && record.reservedCost != 0);
        }
    }
    bool retry(Record& record, const AIError& error, TimePoint now)
    {
        if (closed || record.discarded || record.forced || record.streamed || !error.retryable ||
            (error.code != ErrorCode::Network && error.code != ErrorCode::RateLimited && error.code != ErrorCode::Timeout) || record.diagnostic.attempts > record.policy.maxRetries) return false;
        const auto multiplier = 1u << std::min(record.diagnostic.attempts - 1, 3u);
        auto delay = std::min(record.policy.maxRetryDelay, record.policy.retryBaseDelay * multiplier);
        delay = std::min(record.policy.maxRetryDelay, delay + Milliseconds{static_cast<Milliseconds::rep>((record.diagnostic.request * 17 + record.diagnostic.attempts * 31) % (static_cast<std::uint64_t>(delay.count()) / 4 + 1))});
        if (error.retryAfter)
        {
            if (*error.retryAfter > record.policy.maxRetryDelay || error.retryAfter->count() < 0) return false;
            delay = std::max(delay, *error.retryAfter);
        }
        if (now + delay >= record.accepted + record.request.timeout) return false;
        record.ready = now + delay; record.diagnostic.status = RequestStatus::RetryWait;
        return true;
    }
    void dispatch(TimePoint now)
    {
        auto count = active();
        for (auto& [id, record] : records)
        {
            if (count >= config.maxConcurrent) break;
            if (record.child || record.terminal || record.discarded || now < record.ready) continue;
            const auto elapsed = age(record, now);
            if (elapsed >= record.request.timeout) { force(id, record, {ErrorCode::Timeout, "AI queue deadline exceeded"}, record.request.timeout); continue; }
            if (const auto wait = rateWait(record, now)) { record.ready = *wait; continue; }
            if (!reserve(record)) { finish(id, record, AIError{ErrorCode::ResourceLimit, "AI project budget exhausted"}, elapsed, now); continue; }
            AIRequest request = record.request; request.timeout -= elapsed; request.capability = "text.general";
            record.started = now; Submission result;
            try { result = record.provider->submit(std::move(request)); }
            catch (...) { result = reject(ErrorCode::Configuration, "AI provider could not start request"); }
            if (!result)
            {
                settle(record, nullptr, false);
                finish(id, record, result.error.value_or(AIError{ErrorCode::Protocol, "Invalid provider submission"}), elapsed, now);
            }
            else
            {
                record.child = result.request; ++count; ++record.diagnostic.attempts; record.diagnostic.status = RequestStatus::Running;
                auto& ledger = ledgers.at(record.project); ++ledger.usage.transportAttempts;
                if (record.policy.requestsPerMinute || record.policy.tokensPerMinute) ledger.rate.push_back({now, record.reservedTokens});
            }
        }
    }
};
RequestManager::RequestManager(Factory factory, Clock clock) : impl_(std::make_unique<Impl>())
{
    impl_->factory = factory ? std::move(factory) : Factory([](const ProviderDefinition& definition) -> std::shared_ptr<IAIProvider> {
        if (definition.kind == ProviderKind::Mock) return Detail::makeOfflineProvider(definition);
        return std::make_shared<CompatibleProvider>(definition);
    });
    impl_->clock = clock ? std::move(clock) : Clock([] { return std::chrono::steady_clock::now(); });
}
RequestManager::~RequestManager() { shutdown(); }
bool RequestManager::configure(const AIConfiguration& configuration, AIError& error)
{
    auto& p = *impl_;
    if (p.closed) { error = {ErrorCode::ProviderClosed, "AI manager is shut down"}; return false; }
    if (!validateConfiguration(configuration, error)) return false;
    std::map<std::string, std::shared_ptr<IAIProvider>> candidate;
    try
    {
        for (const auto& [id, definition] : configuration.providers)
        {
            auto provider = p.factory(definition);
            if (!provider || std::any_of(p.providers.begin(), p.providers.end(), [&](const auto& old) { return old == provider; }) ||
                std::any_of(candidate.begin(), candidate.end(), [&](const auto& old) { return old.second == provider; })) throw std::runtime_error("provider");
            candidate.emplace(id, std::move(provider));
        }
    }
    catch (...) { error = {ErrorCode::Configuration, "AI provider configuration failed"}; return false; }
    p.current = std::move(candidate); p.config = configuration; p.configured = true; ++p.epoch;
    p.cache.clear(); p.cacheBytes = 0; // In-memory entries only; no filesystem cache.
    std::erase_if(p.providers, [&](const auto& provider) { return std::none_of(p.records.begin(), p.records.end(), [&](const auto& record) { return record.second.provider == provider; }); });
    for (const auto& [id, provider] : p.current) { (void)id; p.providers.push_back(provider); }
    error = {}; return true;
}
SessionId RequestManager::openSession(std::string project, std::string name)
{
    auto& p = *impl_;
    if (p.closed || project.empty() || name.empty() || project.size() > 4096 || name.size() > 256 || p.sessions.size() >= 128 || p.nextSession == UINT64_MAX) return 0;
    const auto id = p.nextSession++; p.sessions.emplace(id, Impl::Session{std::move(project), std::move(name), {}}); return id;
}
void RequestManager::closeSession(SessionId session)
{
    auto& p = *impl_; if (!p.sessions.erase(session)) return;
    for (auto it = p.records.begin(); it != p.records.end();)
    {
        auto& record = it->second;
        if (record.session != session) { ++it; continue; }
        record.discarded = true; record.events.clear();
        if (!record.child) it = p.records.erase(it);
        else { p.force(it->first, record, {ErrorCode::Cancelled, "AI session closed"}, Impl::age(record, p.clock())); ++it; }
    }
}
Submission RequestManager::submit(SessionId session, AIRequest request)
{
    auto& p = *impl_;
    if (p.closed) return Impl::reject(ErrorCode::ProviderClosed, "AI manager is shut down");
    const auto scope = p.sessions.find(session);
    if (scope == p.sessions.end()) return Impl::reject(ErrorCode::InvalidRequest, "Unknown AI session");
    if (!p.configured) return Impl::reject(ErrorCode::Configuration, "Configure AI capabilities first");
    if (auto error = validateRequest(request)) return {0, std::move(error)};
    if(request.providerDefaultOutput && (p.config.policy.tokensPerMinute || p.config.policy.maxProjectTokens || p.config.policy.maxProjectCostMicros))
        return Impl::reject(ErrorCode::ResourceLimit,"Provider-default output requires unbounded token and cost policies; use an explicit output limit with configured budgets");
    const auto route = p.config.capabilities.find(request.capability);
    if (route == p.config.capabilities.end()) return Impl::reject(ErrorCode::UnsupportedCapability, "AI capability is not configured");
    const auto provider = p.current.at(route->second);
    if (request.format == OutputFormat::JsonSchema && !provider->capabilities().structuredOutput) return Impl::reject(ErrorCode::UnsupportedCapability, "AI provider does not support structured output");
    if (request.format == OutputFormat::JsonObject && !provider->capabilities().jsonOutput) return Impl::reject(ErrorCode::UnsupportedCapability,"AI provider does not support JSON object output");
    if(!request.tools.empty() && (!provider->capabilities().functionCalling || !provider->capabilities().strictFunctionCalling))
        return Impl::reject(ErrorCode::UnsupportedCapability,"AI provider does not support strict native tool calling; no text fallback was attempted");
    if (Detail::inputEstimate(request) > p.config.policy.inputTokenAllowance ||
        (p.config.policy.tokensPerMinute && static_cast<std::uint64_t>(p.config.policy.inputTokenAllowance) + request.maxOutputTokens > p.config.policy.tokensPerMinute))
        return Impl::reject(ErrorCode::ResourceLimit, "AI request exceeds configured token admission limits");
    if (!p.ledgers.contains(scope->second.project) && p.ledgers.size() >= 128) return Impl::reject(ErrorCode::ResourceLimit, "AI project ledger capacity exceeded");
    const auto now = p.clock(); const auto& definition = p.config.providers.at(route->second);
    std::string key;
    try { if (request.allowCache && p.config.policy.cacheEntries) key = Detail::cacheKey(scope->second.project, definition, request, p.epoch); }
    catch (...) { return Impl::reject(ErrorCode::InvalidRequest, "AI request encoding is invalid"); }
    auto cached = key.empty() ? std::nullopt : p.lookup(key, now);
    const auto queued = std::count_if(p.records.begin(), p.records.end(), [](const auto& item) { const auto& r = item.second; return !r.child && !r.terminal && !r.discarded; });
    if (p.records.size() >= p.config.maxOutstanding || p.nextRequest == UINT64_MAX ||
        (!cached && p.active() >= p.config.maxConcurrent && static_cast<std::size_t>(queued) >= p.config.maxQueued)) return Impl::reject(ErrorCode::ResourceLimit, "AI request queue is full; drain results first");
    const auto id = p.nextRequest++;
    Impl::Record record; record.session = session; record.project = scope->second.project;
    record.request = std::move(request); record.accepted = now; record.ready = now; record.provider = provider;
    record.definition = definition; record.policy = p.config.policy; record.epoch = p.epoch; record.cacheKey = std::move(key);
    record.diagnostic.request = id; record.diagnostic.capability = record.request.capability; record.diagnostic.provider = definition.id;
    record.diagnostic.model = definition.model; record.diagnostic.currency = definition.pricing.currency; record.diagnostic.priceVersion = definition.pricing.version;
    record.diagnostic.costKnown = definition.pricing.known;
    p.ledgers.try_emplace(record.project);
    auto& added = p.records.emplace(id, std::move(record)).first->second;
    if (cached)
    {
        ++p.ledgers.at(added.project).usage.cacheHits;
        p.finish(id, added, std::move(*cached), Milliseconds{0}, now);
    }
    else p.dispatch(now);
    return {id, std::nullopt};
}
bool RequestManager::cancel(SessionId session, RequestId request)
{
    auto& p = *impl_; const auto it = p.records.find(request);
    if (!p.sessions.contains(session) || it == p.records.end() || it->second.session != session || it->second.terminal || it->second.forced) return false;
    p.force(request, it->second, {ErrorCode::Cancelled, "AI request cancelled"}, Impl::age(it->second, p.clock())); return true;
}
void RequestManager::update()
{
    auto& p = *impl_; const auto now = p.clock();
    for (auto& [id, record] : p.records)
        if (!record.terminal && !record.forced && Impl::age(record, now) >= record.request.timeout) p.force(id, record, {ErrorCode::Timeout, "AI request deadline exceeded"}, record.request.timeout);
    for (const auto& provider : p.providers)
    {
        for (auto& event : provider->poll())
        {
            const auto it = std::find_if(p.records.begin(), p.records.end(), [&](const auto& item) { return item.second.provider == provider && item.second.child == event.request && event.request != 0; });
            if (it == p.records.end()) continue;
            auto& record = it->second;
            event.request = it->first; event.elapsed += std::chrono::duration_cast<Milliseconds>(record.started - record.accepted);
            if (event.terminal())
            {
                p.settle(record, std::get_if<AIResponse>(&event.payload)); record.child = 0;
                if (record.forced) p.finish(it->first, record, *record.forced, record.forcedAt, now);
                else if (const auto* error = std::get_if<AIError>(&event.payload); error && p.retry(record, *error, now)) continue;
                else p.finish(it->first, record, std::move(event.payload), event.elapsed, now);
                continue;
            }
            record.streamed = true;
            if (!record.diagnostic.firstToken) record.diagnostic.firstToken = event.elapsed;
            record.diagnostic.elapsed = Impl::age(record, now);
            if (!record.discarded && !record.forced)
            {
                const auto bytes = std::get<TextDelta>(event.payload).text.size();
                if (bytes > 2 * Detail::MaxBytes - record.bufferedBytes || record.events.size() >= 2047)
                    p.force(it->first, record, {ErrorCode::ResourceLimit, "AI result buffer limit exceeded"}, Impl::age(record, now));
                else { record.bufferedBytes += bytes; record.events.push_back(std::move(event)); }
            }
        }
    }
    for (auto it = p.records.begin(); it != p.records.end();) if (it->second.discarded && !it->second.child) it = p.records.erase(it); else ++it;
    if (!p.closed) p.dispatch(now);
    std::erase_if(p.providers, [&](const auto& provider) {
        return std::none_of(p.current.begin(), p.current.end(), [&](const auto& value) { return value.second == provider; }) &&
            std::none_of(p.records.begin(), p.records.end(), [&](const auto& value) { return value.second.provider == provider; });
    });
}
std::vector<AIEvent> RequestManager::poll(SessionId session)
{
    auto& p = *impl_; update(); std::vector<AIEvent> events;
    const auto scope = p.sessions.find(session); if (scope == p.sessions.end()) return events;
    for (auto it = p.records.begin(); it != p.records.end();)
    {
        auto& record = it->second; if (record.session != session) { ++it; continue; }
        for (auto& event : record.events) events.push_back(std::move(event)); record.events.clear(); record.bufferedBytes = 0;
        if (record.terminal && !record.child)
        {
            scope->second.history.push_back(record.diagnostic); if (scope->second.history.size() > 32) scope->second.history.pop_front();
            it = p.records.erase(it);
        }
        else ++it;
    }
    return events;
}
std::vector<RequestDiagnostics> RequestManager::diagnostics(SessionId session) const
{
    const auto& p = *impl_; const auto scope = p.sessions.find(session); if (scope == p.sessions.end()) return {};
    std::vector<RequestDiagnostics> result(scope->second.history.begin(), scope->second.history.end());
    for (const auto& [id, record] : p.records) if (record.session == session && !record.discarded)
    { (void)id; auto item = record.diagnostic; if (!record.terminal) item.elapsed = Impl::age(record, p.clock()); result.push_back(std::move(item)); }
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.request < b.request; }); return result;
}
ProjectUsage RequestManager::usage(SessionId session) const
{
    const auto& p = *impl_; const auto scope = p.sessions.find(session); if (scope == p.sessions.end()) return {};
    const auto ledger = p.ledgers.find(scope->second.project); return ledger == p.ledgers.end() ? ProjectUsage{} : ledger->second.usage;
}
void RequestManager::shutdown()
{
    auto& p = *impl_; if (p.closed) return; p.closed = true;
    for (auto& [id, record] : p.records) p.force(id, record, {ErrorCode::Cancelled, "AI manager shut down"}, Impl::age(record, p.clock()));
    for (const auto& provider : p.providers) provider->shutdown();
}
}
