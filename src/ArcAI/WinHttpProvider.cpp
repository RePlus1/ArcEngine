#include <Arc/AI/CompatibleProvider.h>
#include <Arc/AI/ChatCompletionDecoder.h>
#include <Arc/AI/ModelProfiles.h>
#include "AIInternal.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifdef NOGDI
#undef NOGDI
#endif
#define Arc ArcEngineUnusedGdiArc
#include <Windows.h>
#undef Arc
#include <winhttp.h>
#endif

namespace Arc::AI
{
namespace Detail
{
inline std::atomic<std::size_t> networkWorkers{0};
struct TransportFailure { AIError error; };
}
struct CompatibleProvider::Impl
{
    using TimePoint = std::chrono::steady_clock::time_point;
    struct State
    {
        std::mutex mutex;
        std::condition_variable changed;
        std::atomic<bool> cancelled{false};
        bool done = false;
        TimePoint start, deadline;
        std::deque<AIEvent> events;
        std::size_t buffered = 0;
        RequestId id = 0;
    };
    struct Task
    {
        std::shared_ptr<State> state;
        std::thread worker;
        ~Task() { if (worker.joinable()) worker.join(); }
    };
    ProviderDefinition definition;
    CredentialResolver credentials;
    std::map<RequestId, std::unique_ptr<Task>> tasks;
    RequestId next = 1;
    bool closed = false;

    static Milliseconds age(const State& state)
    { return std::chrono::duration_cast<Milliseconds>(std::chrono::steady_clock::now() - state.start); }
    static void check(State& state)
    {
        if (state.cancelled) throw Detail::TransportFailure{{ErrorCode::Cancelled, "AI request cancelled"}};
        if (std::chrono::steady_clock::now() >= state.deadline)
            throw Detail::TransportFailure{{ErrorCode::Timeout, "AI request deadline exceeded"}};
    }
    static void emit(State& state, AIEventPayload payload)
    {
        std::lock_guard lock(state.mutex);
        const auto bytes = std::get<TextDelta>(payload).text.size();
        if (state.events.size() >= 2047 || bytes > Detail::MaxBytes - state.buffered)
            throw Detail::TransportFailure{{ErrorCode::ResourceLimit, "AI response buffer limit exceeded"}};
        state.buffered += bytes;
        state.events.push_back({state.id, age(state), std::move(payload)});
    }
#ifdef _WIN32
    struct Handle
    {
        HINTERNET value = nullptr;
        ~Handle() { if (value) WinHttpCloseHandle(value); }
    };
    struct Context
    {
        State& state;
        unsigned completed = 0;
        DWORD error = 0, read = 0, available = 0;
        bool closing = false;
    };
    static void CALLBACK callback(HINTERNET, DWORD_PTR raw, DWORD status, LPVOID information, DWORD length)
    {
        if (!raw) return;
        auto& context = *reinterpret_cast<Context*>(raw);
        {
            std::lock_guard lock(context.state.mutex);
            switch (status)
            {
            case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE: context.completed |= 1; break;
            case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE: context.completed |= 2; break;
            case WINHTTP_CALLBACK_STATUS_READ_COMPLETE: context.read = length; context.completed |= 4; break;
            case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE:
                if (information && length >= sizeof(DWORD)) context.available = *static_cast<DWORD*>(information);
                else context.available = 0;
                context.completed |= 8; break;
            case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
                if (information && length >= sizeof(WINHTTP_ASYNC_RESULT))
                    context.error = static_cast<WINHTTP_ASYNC_RESULT*>(information)->dwError;
                else context.error = ERROR_WINHTTP_INTERNAL_ERROR;
                break;
            case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING: context.closing = true; break;
            default: break;
            }
        }
        context.state.changed.notify_all();
    }
    struct AsyncHandle
    {
        HINTERNET value = nullptr;
        Context& context;
        bool registered = false;
        ~AsyncHandle()
        {
            if (!value) return;
            WinHttpCloseHandle(value); // Only the worker closes its async handle.
            if (registered)
            {
                std::unique_lock lock(context.state.mutex);
                context.state.changed.wait(lock, [&] { return context.closing; });
            }
        }
    };
    static AIError nativeError(DWORD code)
    {
        return {code == ERROR_WINHTTP_TIMEOUT ? ErrorCode::Timeout : ErrorCode::Network,
            "Windows HTTP operation failed (" + std::to_string(code) + ")",
            code == ERROR_WINHTTP_CANNOT_CONNECT || code == ERROR_WINHTTP_NAME_NOT_RESOLVED};
    }
    static void require(BOOL success)
    {
        if (!success)
        {
            const auto error = GetLastError();
            if (error != ERROR_IO_PENDING) throw Detail::TransportFailure{nativeError(error)};
        }
    }
    static void wait(Context& context, unsigned completion, Milliseconds limit)
    {
        auto& state = context.state;
        const auto until = std::min(state.deadline, std::chrono::steady_clock::now() + limit);
        std::unique_lock lock(state.mutex);
        const bool ready = state.changed.wait_until(lock, until, [&] {
            return (context.completed & completion) != 0 || context.error || state.cancelled;
        });
        check(state);
        if (!ready) throw Detail::TransportFailure{{ErrorCode::Timeout, "AI network operation timed out"}};
        if (context.error) throw Detail::TransportFailure{nativeError(context.error)};
        context.completed &= ~completion;
    }
    static AIEventPayload perform(State& state, const ProviderDefinition& definition, AIRequest& request, std::string& key)
    {
        check(state);
        Detail::Endpoint endpoint;
        if (!Detail::endpoint(definition, endpoint)) throw Detail::TransportFailure{{ErrorCode::Configuration, "Invalid AI endpoint"}};
        Handle session{WinHttpOpen(L"ArcEngine/0.5 AI", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC)};
        if (!session.value) throw Detail::TransportFailure{nativeError(GetLastError())};
        require(WinHttpSetTimeouts(session.value, static_cast<int>(definition.connectTimeout.count()),
            static_cast<int>(definition.connectTimeout.count()), static_cast<int>(definition.readTimeout.count()),
            static_cast<int>(definition.readTimeout.count())));
        DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        require(WinHttpSetOption(session.value, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols)));
        const std::wstring host(endpoint.host.begin(), endpoint.host.end()), path(endpoint.path.begin(), endpoint.path.end());
        Handle connection{WinHttpConnect(session.value, host.c_str(), endpoint.port, 0)};
        if (!connection.value) throw Detail::TransportFailure{nativeError(GetLastError())};
        Context context{state};
        // Async I/O buffers must outlive HANDLE_CLOSING even on timeout/error.
        std::string body;
        std::wstring headers;
        std::array<char, 8192> buffer{};
        struct WipeHeaders { std::wstring& value; ~WipeHeaders() { if (!value.empty()) SecureZeroMemory(value.data(), value.size() * sizeof(wchar_t)); } } wipe{headers};
        AsyncHandle handle{WinHttpOpenRequest(connection.value, L"POST", path.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, endpoint.secure ? WINHTTP_FLAG_SECURE : 0), context};
        if (!handle.value) throw Detail::TransportFailure{nativeError(GetLastError())};
        DWORD_PTR raw = reinterpret_cast<DWORD_PTR>(&context);
        require(WinHttpSetOption(handle.value, WINHTTP_OPTION_CONTEXT_VALUE, &raw, sizeof(raw)));
        if (WinHttpSetStatusCallback(handle.value, callback, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) == WINHTTP_INVALID_STATUS_CALLBACK)
            throw Detail::TransportFailure{nativeError(GetLastError())};
        handle.registered = true;
        DWORD disabled = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION | WINHTTP_DISABLE_REDIRECTS;
        require(WinHttpSetOption(handle.value, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)));
        DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        require(WinHttpSetOption(handle.value, WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects)));
        DWORD autologon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
        require(WinHttpSetOption(handle.value, WINHTTP_OPTION_AUTOLOGON_POLICY, &autologon, sizeof(autologon)));
        DWORD retries = 0;
        require(WinHttpSetOption(handle.value, WINHTTP_OPTION_CONNECT_RETRIES, &retries, sizeof(retries)));
        Detail::Json messages = Detail::Json::array();
        for (const auto& message : request.messages)
            messages.push_back({{"role", message.role == MessageRole::System ? "system" : message.role == MessageRole::User ? "user" : "assistant"}, {"content", message.text}});
        Detail::Json json{{"model", definition.model}, {"messages", std::move(messages)}, {"stream", definition.stream}};
        if(!request.providerDefaultOutput)json["max_tokens"]=request.maxOutputTokens;
        if(request.format==OutputFormat::JsonObject)json["response_format"]={{"type","json_object"}};
        else if(request.format==OutputFormat::JsonSchema)json["response_format"]={{"type","json_schema"},
            {"json_schema",{{"name","arc_output"},{"strict",true},{"schema",Detail::Json::parse(request.outputSchema)}}}};
        if(!request.tools.empty()) {
            json["tools"]=Detail::Json::array();
            for(const auto& tool:request.tools)json["tools"].push_back({{"type","function"},{"function",{
                {"name",tool.name},{"description",tool.description},{"parameters",Detail::Json::parse(tool.parameters)},{"strict",true}}}});
            json["tool_choice"]=request.requireToolCall?"required":"auto";
            json["parallel_tool_calls"]=false;
        }
        if (definition.stream && definition.includeUsage) json["stream_options"] = {{"include_usage", true}};
        if (definition.disableThinking) json["thinking"] = {{"type", "disabled"}};
        body = json.dump();
        headers = L"Content-Type: application/json\r\nAccept: ";
        headers += definition.stream ? L"text/event-stream\r\n" : L"application/json\r\n";
        if (!key.empty()) { headers += L"Authorization: Bearer "; headers.append(key.begin(), key.end()); headers += L"\r\n"; }
        check(state);
        require(WinHttpSendRequest(handle.value, headers.c_str(), static_cast<DWORD>(headers.size()),
            body.data(), static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), raw));
        wait(context, 1, definition.connectTimeout + definition.readTimeout);
        require(WinHttpReceiveResponse(handle.value, nullptr));
        wait(context, 2, definition.readTimeout);
        DWORD status = 0, length = sizeof(status);
        require(WinHttpQueryHeaders(handle.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &length, WINHTTP_NO_HEADER_INDEX));
        if (status != 200)
        {
            ErrorCode code = ErrorCode::Protocol;
            if (status == 401 || status == 403) code = ErrorCode::Authentication;
            else if (status == 402 || status == 413) code = ErrorCode::ResourceLimit;
            else if (status == 429) code = ErrorCode::RateLimited;
            else if (status == 408 || status == 504) code = ErrorCode::Timeout;
            else if (status >= 500) code = ErrorCode::Network;
            if (definition.kind == ProviderKind::Local && status == 404) code = ErrorCode::UnsupportedCapability;
            if (definition.kind == ProviderKind::Local && status == 507) code = ErrorCode::ResourceLimit;
            AIError failure{code, "AI HTTP status " + std::to_string(status), status == 408 || status == 429 || status == 500 || status == 502 || status == 503 || status == 504};
            failure.httpStatus = status;
            std::array<wchar_t, 64> retryText{}; DWORD retrySize = static_cast<DWORD>(retryText.size() * sizeof(wchar_t));
            if (WinHttpQueryHeaders(handle.value, WINHTTP_QUERY_RETRY_AFTER, WINHTTP_HEADER_NAME_BY_INDEX, retryText.data(), &retrySize, WINHTTP_NO_HEADER_INDEX))
            {
                const std::wstring text(retryText.data());
                if (!text.empty() && text.size() <= 5 && std::all_of(text.begin(), text.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
                    failure.retryAfter = Milliseconds{std::min<unsigned long>(std::stoul(text), 86400) * 1000};
                else failure.retryable = false; // Unsupported HTTP-date: never retry earlier than the server asked.
            }
            throw Detail::TransportFailure{failure};
        }
        std::array<wchar_t, 256> contentType{}; length = static_cast<DWORD>(contentType.size() * sizeof(wchar_t));
        if (!WinHttpQueryHeaders(handle.value, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX,
            contentType.data(), &length, WINHTTP_NO_HEADER_INDEX))
            throw Detail::TransportFailure{{ErrorCode::Protocol, "Missing AI content type"}};
        std::wstring type(contentType.data());
        std::transform(type.begin(), type.end(), type.begin(), [](wchar_t c) { return c >= L'A' && c <= L'Z' ? c + (L'a' - L'A') : c; });
        const std::wstring expected = definition.stream ? L"text/event-stream" : L"application/json";
        if (type != expected && !type.starts_with(expected + L";"))
            throw Detail::TransportFailure{{ErrorCode::Protocol, "Unexpected AI content type"}};
        ChatCompletionDecoder decoder(definition.stream, definition.id, definition.model, request.maxOutputTokens,!request.tools.empty());
        for (;;)
        {
            check(state);
            // Read only bytes already available. Asking for a full 8 KiB can
            // postpone a short SSE delta until the buffer fills or EOF arrives.
            require(WinHttpQueryDataAvailable(handle.value, nullptr));
            wait(context, 8, definition.readTimeout);
            DWORD count;
            { std::lock_guard lock(state.mutex); count = context.available; }
            if (count)
            {
                require(WinHttpReadData(handle.value, buffer.data(), std::min(count, static_cast<DWORD>(buffer.size())), nullptr));
                wait(context, 4, definition.readTimeout);
                { std::lock_guard lock(state.mutex); count = context.read; }
            }
            auto events = count ? decoder.feed(std::string_view(buffer.data(), count)) : decoder.finish();
            for (auto& event : events)
            {
                if (!std::holds_alternative<TextDelta>(event)) return std::move(event);
                emit(state, std::move(event));
            }
            if (!count) throw Detail::TransportFailure{{ErrorCode::Protocol, "AI response has no terminal event"}};
        }
    }
#else
    static AIEventPayload perform(State&, const ProviderDefinition&, AIRequest&, std::string&)
    { return AIError{ErrorCode::Configuration, "Windows HTTP transport is unavailable"}; }
#endif
    static void run(std::shared_ptr<State> state, ProviderDefinition definition, AIRequest request, std::string key)
    {
        ++Detail::networkWorkers;
        AIEventPayload terminal = AIError{ErrorCode::Network, "AI transport failed"};
        try { terminal = perform(*state, definition, request, key); }
        catch (const Detail::TransportFailure& failure) { terminal = failure.error; }
        catch (...) { terminal = AIError{ErrorCode::Protocol, "AI request or response could not be processed"}; }
#ifdef _WIN32
        if (!key.empty()) SecureZeroMemory(key.data(), key.size());
#else
        std::fill(key.begin(), key.end(), '\0');
#endif
        std::lock_guard lock(state->mutex);
        if (state->cancelled)
        {
            state->events.clear(); state->buffered = 0;
            terminal = AIError{ErrorCode::Cancelled, "AI request cancelled"};
        }
        else if (std::chrono::steady_clock::now() >= state->deadline)
            terminal = AIError{ErrorCode::Timeout, "AI request deadline exceeded"};
        state->events.push_back({state->id, age(*state), std::move(terminal)});
        --Detail::networkWorkers;
        state->done = true;
    }
};

CompatibleProvider::CompatibleProvider(ProviderDefinition definition, CredentialResolver credentials) : impl_(std::make_unique<Impl>())
{
    if (!credentials) credentials = [definition](std::string_view) { return providerCredential(definition); };
    impl_->definition = std::move(definition); impl_->credentials = std::move(credentials);
}
CompatibleProvider::~CompatibleProvider() { shutdown(); }
ProviderCapabilities CompatibleProvider::capabilities() const
{ return {true,impl_->definition.responseFormat==OutputFormat::JsonSchema,true,impl_->definition.responseFormat!=OutputFormat::Text,true,true}; }
std::size_t CompatibleProvider::liveWorkers() { return Detail::networkWorkers.load(); }
Submission CompatibleProvider::submit(AIRequest request)
{
    auto& p = *impl_;
    if (p.closed) return {0, AIError{ErrorCode::ProviderClosed, "AI provider is shut down"}};
    if (auto error = validateRequest(request)) return {0, std::move(error)};
    if ((request.format==OutputFormat::JsonSchema && !capabilities().structuredOutput)
        || (request.format==OutputFormat::JsonObject && !capabilities().jsonOutput))
        return {0,AIError{ErrorCode::UnsupportedCapability,"Requested response format is not enabled for this service/model; select a supported format in model settings"}};
    if(request.format==OutputFormat::JsonSchema) {
        try {
            const auto schema=Detail::Json::parse(request.outputSchema,[](int depth,Detail::Json::parse_event_t,Detail::Json&){if(depth>32)throw std::runtime_error("depth");return true;});
            if(!schema.is_object() || schema.value("type",std::string{})!="object")throw std::runtime_error("schema");
        }catch(...){return {0,AIError{ErrorCode::InvalidRequest,"Structured output requires a valid object JSON Schema"}};}
    }
    if (p.definition.kind == ProviderKind::Mock || !Detail::definitionValid(p.definition)) return {0, AIError{ErrorCode::Configuration, "Invalid AI provider configuration"}};
    if (p.tasks.size() >= 8 || p.next == std::numeric_limits<RequestId>::max())
        return {0, AIError{ErrorCode::ResourceLimit, "AI transport capacity exceeded"}};
    std::string key;
    try
    {
        if (!p.definition.credentialRef.empty())
        {
            const auto value = p.credentials ? p.credentials(p.definition.credentialRef) : std::nullopt;
            if (!value) return {0, AIError{ErrorCode::Configuration, "AI credential reference is unavailable"}};
            key = *value;
        }
        if ((!p.definition.credentialRef.empty() && key.empty()) || key.size() > 4096 ||
            std::any_of(key.begin(), key.end(), [](unsigned char c) { return c < 33 || c > 126; }))
            return {0, AIError{ErrorCode::Configuration, "Invalid AI credential"}};
        // Validate UTF-8 before accepting/spawning work. No exception text escapes.
        for (const auto& message : request.messages) (void)Detail::Json(message.text).dump();
    }
    catch (...) { return {0, AIError{ErrorCode::Configuration, "AI request credentials or encoding are invalid"}}; }
    const auto id = p.next++;
    auto task = std::make_unique<Impl::Task>(); task->state = std::make_shared<Impl::State>();
    auto& state = *task->state; state.id = id; state.start = std::chrono::steady_clock::now(); state.deadline = state.start + request.timeout;
    auto* added = task.get(); p.tasks.emplace(id, std::move(task));
    try { added->worker = std::thread(Impl::run, added->state, p.definition, std::move(request), std::move(key)); }
    catch (...) { p.tasks.erase(id); return {0, AIError{ErrorCode::ResourceLimit, "AI worker could not start"}}; }
    return {id, std::nullopt};
}
std::vector<AIEvent> CompatibleProvider::poll()
{
    auto& p = *impl_; std::vector<AIEvent> output;
    for (auto it = p.tasks.begin(); it != p.tasks.end();)
    {
        auto& state = *it->second->state;
        bool done;
        {
            std::lock_guard lock(state.mutex);
            done = state.done;
            for (auto& event : state.events) output.push_back(std::move(event));
            state.events.clear(); state.buffered = 0;
        }
        if (done) it = p.tasks.erase(it); else ++it;
    }
    return output;
}
bool CompatibleProvider::cancel(RequestId request)
{
    const auto it = impl_->tasks.find(request);
    if (it == impl_->tasks.end()) return false;
    auto& state = *it->second->state;
    std::lock_guard lock(state.mutex);
    if (state.cancelled.exchange(true)) return false;
    if (state.done)
    {
        state.events.clear(); state.buffered = 0;
        state.events.push_back({request, Impl::age(state), AIError{ErrorCode::Cancelled, "AI request cancelled"}});
    }
    state.changed.notify_all();
    return true;
}
void CompatibleProvider::shutdown()
{
    if (impl_->closed) return;
    impl_->closed = true;
    for (const auto& [id, task] : impl_->tasks) { (void)task; cancel(id); }
}
}
