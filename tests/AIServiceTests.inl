#include <Arc/AI/RequestManager.h>
#include <Arc/AI/CompatibleProvider.h>
#include <Arc/AI/ProviderSample.h>
#include <Arc/AI/ChatCompletionDecoder.h>
#include <Arc/Core/Uuid.h>
#include <nlohmann/json.hpp>
#include <thread>
#include <iostream>
#include <fstream>
#include <catch2/catch_message.hpp>

namespace
{
struct AIManagerFixture
{
    Arc::AI::RequestManager::TimePoint now{};
    std::vector<std::shared_ptr<Arc::AI::MockProvider>> made;
    Arc::AI::RequestManager manager{[this](const Arc::AI::ProviderDefinition&) {
        auto provider = std::make_shared<Arc::AI::MockProvider>([this] { return now; });
        made.push_back(provider); return provider;
    }, [this] { return now; }};
    Arc::AI::AIConfiguration config;
    AIManagerFixture()
    {
        config.providers.emplace("primary", Arc::AI::ProviderDefinition{"primary", "https://example.test/chat/completions", "model-one", "TEST_AI_KEY"});
        config.capabilities.emplace("text.general", "primary");
        config.capabilities.emplace("game.dialogue", "primary");
    }
    void configure()
    {
        Arc::AI::AIError error;
        REQUIRE(manager.configure(config, error));
    }
    void advance(int milliseconds) { now += Arc::AI::Milliseconds{milliseconds}; }
    Arc::AI::AIRequest request()
    {
        Arc::AI::AIRequest value;
        value.messages.push_back({Arc::AI::MessageRole::User, "test"}); return value;
    }
};
std::string aiChunk(const char* content, const char* finish = nullptr)
{
    nlohmann::json value{{"id", "reply-1"}, {"model", "test-model"}, {"choices", nlohmann::json::array({
        {{"index", 0}, {"delta", {{"content", content}}}, {"finish_reason", finish ? nlohmann::json(finish) : nlohmann::json(nullptr)}}})}};
    return "data: " + value.dump() + "\r\n\r\n";
}
std::vector<Arc::AI::AIEvent> waitForAI(Arc::AI::IAIProvider& provider, int limitMs = 5000)
{
    std::vector<Arc::AI::AIEvent> result;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(limitMs);
    while (std::chrono::steady_clock::now() < deadline)
    {
        bool done = false;
        for (auto& event : provider.poll()) { done = done || event.terminal(); result.push_back(std::move(event)); }
        if (done) return result;
        std::this_thread::sleep_for(std::chrono::milliseconds{2});
    }
    FAIL("AI test exceeded bounded wait");
    return result;
}
Arc::AI::ProviderDefinition httpDefinition(const char* path, bool stream = true)
{
    const auto root = Arc::AI::environmentCredential("ARC_AI_TEST_ENDPOINT");
    REQUIRE(root);
    Arc::AI::ProviderDefinition definition{"test", *root + path, "test-model", "TEST_REF"};
    definition.stream = stream; definition.allowLoopbackHttp = true;
    definition.connectTimeout = Arc::AI::Milliseconds{1000}; definition.readTimeout = Arc::AI::Milliseconds{2000};
    return definition;
}
Arc::AI::CredentialResolver testCredential()
{
    return [](std::string_view) { return std::optional<std::string>{"test-key"}; };
}
}

TEST_CASE("AI configuration parses model bindings atomically and rejects secrets and unsafe URLs", "[ai][configuration]")
{
    using namespace Arc::AI;
    const std::string valid = R"({"providers":{"p":{"endpoint":"https://example.test/chat/completions","model":"model-a","credentialRef":"TEST_KEY"}},"capabilities":{"game.dialogue":"p"}})";
    AIConfiguration config; AIError error;
    REQUIRE(parseConfiguration(valid, config, error));
    CHECK(config.providers.at("p").model == "model-a");
    for (const auto& invalid : {
        std::string("{"), std::string(R"({"apiKey":"secret-value"})"),
        std::string(R"({"maxConcurrent":-1,"providers":{},"capabilities":{}})"),
        std::string(R"({"version":4294967297,"providers":{},"capabilities":{}})")})
    {
        CHECK_FALSE(parseConfiguration(invalid, config, error));
        CHECK(error.code == ErrorCode::Configuration);
        CHECK(error.message.find("secret-value") == std::string::npos);
        CHECK(config.providers.at("p").model == "model-a");
    }
    for (const auto* url : {"http://example.test/chat/completions", "https://user:password@example.test/chat/completions",
        "https://example.test/chat/completions?key=secret", "https://example.test:0/chat/completions", "https://example.test/\r\nInjected:yes"})
    {
        auto candidate = config; candidate.providers.at("p").endpoint = url;
        CHECK_FALSE(validateConfiguration(candidate, error));
    }
    auto local = config; local.providers.at("p").endpoint = "http://127.0.0.1:1234/chat/completions";
    CHECK_FALSE(validateConfiguration(local, error));
    local.providers.at("p").allowLoopbackHttp = true;
    CHECK(validateConfiguration(local, error));
    local.capabilities["missing"] = "absent"; CHECK_FALSE(validateConfiguration(local, error));
}

TEST_CASE("AI manager routes logical capabilities and enforces session ownership", "[ai][manager]")
{
    AIManagerFixture f; f.configure();
    const auto a = f.manager.openSession("project-a", "same-uuid"), b = f.manager.openSession("project-b", "same-uuid");
    REQUIRE(a); REQUIRE(b); CHECK(a != b);
    REQUIRE(f.made[0]->enqueueScript(successfulMock()));
    auto request = f.request(); request.capability = "game.dialogue";
    const auto submission = f.manager.submit(a, request); REQUIRE(submission);
    CHECK_FALSE(f.manager.cancel(b, submission.request));
    CHECK(f.manager.poll(b).empty());
    const auto events = f.manager.poll(a); REQUIRE(events.size() == 2);
    CHECK(events[0].request == submission.request);
    CHECK(std::get<Arc::AI::AIResponse>(events[1].payload).text == "hello");
    CHECK(f.manager.poll(a).empty());
    CHECK_FALSE(f.manager.cancel(a, submission.request));
}

TEST_CASE("AI manager bounds queues and deadlines include queued time", "[ai][manager]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.maxConcurrent = 1; f.config.maxQueued = 1; f.configure();
    const auto session = f.manager.openSession("project", "play");
    REQUIRE(f.made[0]->enqueueScript({})); REQUIRE(f.made[0]->enqueueScript(successfulMock()));
    const auto first = f.manager.submit(session, f.request()); REQUIRE(first);
    auto request = f.request(); request.timeout = Milliseconds{10};
    const auto second = f.manager.submit(session, request); REQUIRE(second);
    const auto full = f.manager.submit(session, f.request()); REQUIRE(full.error);
    CHECK(full.error->code == ErrorCode::ResourceLimit);
    f.advance(10);
    const auto events = f.manager.poll(session); REQUIRE(events.size() == 1);
    CHECK(events[0].request == second.request);
    CHECK(std::get<AIError>(events[0].payload).code == ErrorCode::Timeout);
    REQUIRE(f.manager.cancel(session, first.request));
    CHECK(f.manager.poll(session).size() == 1);
    // Timed-out queued work never consumed the next provider script.
    REQUIRE(f.manager.submit(session, f.request()));
    CHECK(f.manager.poll(session).size() == 2);
}

TEST_CASE("AI manager cancellation and shutdown emit one terminal per accepted request", "[ai][manager]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.maxConcurrent = 1; f.configure();
    const auto session = f.manager.openSession("project", "play");
    REQUIRE(f.made[0]->enqueueScript({}));
    const auto first = f.manager.submit(session, f.request()); REQUIRE(first);
    const auto queued = f.manager.submit(session, f.request()); REQUIRE(queued);
    REQUIRE(f.manager.cancel(session, queued.request)); CHECK_FALSE(f.manager.cancel(session, queued.request));
    f.manager.shutdown(); f.manager.shutdown();
    const auto events = f.manager.poll(session); REQUIRE(events.size() == 2);
    for (const auto& event : events) CHECK(std::get<AIError>(event.payload).code == ErrorCode::Cancelled);
    CHECK(f.manager.poll(session).empty());
    CHECK_FALSE(f.manager.submit(session, f.request())); CHECK(f.manager.openSession("new", "play") == 0);
}

TEST_CASE("AI manager closes session generations and drops buffered and late results", "[ai][manager]")
{
    AIManagerFixture f; f.configure();
    const auto old = f.manager.openSession("project", "same-uuid");
    REQUIRE(f.made[0]->enqueueScript(successfulMock()));
    REQUIRE(f.manager.submit(old, f.request()));
    f.manager.update(); // Response ready but not yet delivered to its caller.
    f.manager.closeSession(old);
    const auto fresh = f.manager.openSession("project", "same-uuid");
    CHECK(old != fresh); CHECK(f.manager.poll(old).empty()); CHECK(f.manager.poll(fresh).empty());
    REQUIRE(f.made[0]->enqueueScript(successfulMock(Arc::AI::Milliseconds{5})));
    REQUIRE(f.manager.submit(fresh, f.request())); f.manager.closeSession(fresh);
    f.advance(10); f.manager.update();
    CHECK(f.manager.poll(fresh).empty());
}

TEST_CASE("AI model remapping changes only new requests including queued binding snapshots", "[ai][manager]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.maxConcurrent = 1; f.configure();
    const auto session = f.manager.openSession("project", "play");
    auto old = f.made[0];
    REQUIRE(old->enqueueScript(successfulMock(Milliseconds{10})));
    REQUIRE(old->enqueueScript({{{Milliseconds{0}, TextDelta{"old-queued"}}, {Milliseconds{0}, MockCompletion{}}}}));
    REQUIRE(f.manager.submit(session, f.request())); REQUIRE(f.manager.submit(session, f.request()));
    f.config.providers.at("primary").model = "model-two"; f.configure();
    REQUIRE(f.made.size() == 2);
    REQUIRE(f.made[1]->enqueueScript({{{Milliseconds{0}, TextDelta{"new-model"}}, {Milliseconds{0}, MockCompletion{}}}}));
    REQUIRE(f.manager.submit(session, f.request()));
    f.advance(10);
    auto events = f.manager.poll(session); REQUIRE(events.size() == 2);
    CHECK(std::get<AIResponse>(events.back().payload).text == "hello");
    events = f.manager.poll(session); REQUIRE(events.size() == 2);
    CHECK(std::get<AIResponse>(events.back().payload).text == "old-queued");
    events = f.manager.poll(session); REQUIRE(events.size() == 2);
    CHECK(std::get<AIResponse>(events.back().payload).text == "new-model");
    CHECK(f.manager.poll(session).empty());
}

TEST_CASE("AI manager rejects missing routes unsupported schemas and invalid reloads", "[ai][manager]")
{
    using namespace Arc::AI;
    AIManagerFixture f;
    const auto session = f.manager.openSession("project", "play");
    auto rejected = f.manager.submit(session, f.request()); REQUIRE(rejected.error);
    CHECK(rejected.error->code == ErrorCode::Configuration);
    f.configure();
    auto request = f.request(); request.capability = "missing";
    rejected = f.manager.submit(session, request); REQUIRE(rejected.error);
    CHECK(rejected.error->code == ErrorCode::UnsupportedCapability);
    request = f.request(); request.format = OutputFormat::JsonSchema;
    rejected = f.manager.submit(session, request); REQUIRE(rejected.error);
    CHECK(rejected.error->code == ErrorCode::UnsupportedCapability);
    auto invalid = f.config; invalid.maxConcurrent = 0; AIError error;
    CHECK_FALSE(f.manager.configure(invalid, error));
    REQUIRE(f.made[0]->enqueueScript(successfulMock()));
    REQUIRE(f.manager.submit(session, f.request())); CHECK(f.manager.poll(session).size() == 2);
}

TEST_CASE("AI manager times out active requests and retains undrained capacity", "[ai][manager]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.maxOutstanding = 1; f.config.maxConcurrent = 1; f.configure();
    const auto session = f.manager.openSession("project", "play");
    REQUIRE(f.made[0]->enqueueScript({}));
    auto request = f.request(); request.timeout = Milliseconds{5};
    REQUIRE(f.manager.submit(session, request));
    f.advance(5); f.manager.update();
    CHECK_FALSE(f.manager.submit(session, f.request()));
    const auto events = f.manager.poll(session); REQUIRE(events.size() == 1);
    CHECK(std::get<AIError>(events[0].payload).code == ErrorCode::Timeout);
    REQUIRE(f.made[0]->enqueueScript(successfulMock()));
    REQUIRE(f.manager.submit(session, f.request())); CHECK(f.manager.poll(session).size() == 2);
}

TEST_CASE("AI SSE decoder handles byte fragmentation Chinese and usage-only final chunks", "[ai][protocol]")
{
    using namespace Arc::AI;
    const auto wire = std::string(": keep-alive\r\n\r\n") + aiChunk("\xE4\xBD\xA0") + aiChunk("", "stop") +
        "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":4,\"completion_tokens\":1}}\r\n\r\ndata: [DONE]\r\n\r\n";
    ChatCompletionDecoder decoder(true, "provider", "requested", 8);
    std::vector<AIEventPayload> events;
    for (const char c : wire) for (auto& event : decoder.feed(std::string_view(&c, 1))) events.push_back(std::move(event));
    REQUIRE(events.size() == 2);
    CHECK(std::get<TextDelta>(events[0]).text == "\xE4\xBD\xA0");
    const auto& response = std::get<AIResponse>(events[1]);
    CHECK(response.text == "\xE4\xBD\xA0"); CHECK(response.model == "test-model");
    CHECK(response.usage.inputTokens == 4); CHECK(response.usage.outputTokens == 1);
    CHECK(decoder.terminal()); CHECK(decoder.finish().empty()); CHECK(decoder.feed(wire).empty());
}

TEST_CASE("AI JSON decoder validates successful responses and output limits", "[ai][protocol]")
{
    using namespace Arc::AI;
    ChatCompletionDecoder decoder(false, "test", "requested", 8);
    CHECK(decoder.feed(R"({"model":"actual","choices":[{"index":0,"message":{"role":"assistant","content":"ok"},"finish_reason":"length"}],"usage":{"prompt_tokens":2,"completion_tokens":8}})").empty());
    const auto events = decoder.finish(); REQUIRE(events.size() == 1);
    const auto& response = std::get<AIResponse>(events[0]);
    CHECK(response.text == "ok"); CHECK(response.model == "actual"); CHECK(response.finishReason == FinishReason::OutputLimit);
    CHECK(response.usage.outputTokens == 8);
}

TEST_CASE("AI decoder refuses malformed truncated tool and over-budget responses", "[ai][protocol]")
{
    using namespace Arc::AI;
    for (const auto& wire : {
        std::string("data: not-json\n\n"), std::string("data: [DONE]\n\n"), aiChunk("partial"),
        aiChunk("", "tool_calls"), aiChunk("", "content_filter"),
        std::string("data: {\"choices\":[],\"usage\":{\"completion_tokens\":-1}}\n\n"),
        aiChunk("ok", "stop") + std::string("data: {\"choices\":[],\"usage\":{\"completion_tokens\":99}}\n\ndata: [DONE]\n\n")})
    {
        ChatCompletionDecoder decoder(true, "test", "model", 8);
        auto events = decoder.feed(wire);
        for (auto& event : decoder.finish()) events.push_back(std::move(event));
        REQUIRE_FALSE(events.empty()); CHECK(std::holds_alternative<AIError>(events.back()));
        CHECK(decoder.feed("data: [DONE]\n\n").empty());
    }
    ChatCompletionDecoder limit(true, "test", "model", 8);
    const auto events = limit.feed(std::string(1024 * 1024 + 1, 'x'));
    REQUIRE(events.size() == 1); CHECK(std::get<AIError>(events[0]).code == ErrorCode::ResourceLimit);
}

TEST_CASE("AI compatible provider rejects missing credentials and header injection before networking", "[ai][http]")
{
    using namespace Arc::AI;
    ProviderDefinition definition{"test", "https://example.test/chat/completions", "model", "REF"};
    MockFixture f;
    for (const auto& key : {std::optional<std::string>{}, std::optional<std::string>{"bad\r\nheader"}})
    {
        CompatibleProvider provider(definition, [key](std::string_view) { return key; });
        const auto result = provider.submit(f.request()); REQUIRE(result.error);
        CHECK(result.error->code == ErrorCode::Configuration); CHECK(provider.poll().empty());
    }
    CHECK(CompatibleProvider::liveWorkers() == 0);
}

TEST_CASE("AI WinHTTP sends ordinary and fragmented streaming requests", "[.ai-http]")
{
    using namespace Arc::AI;
    for (const bool streaming : {false, true})
    {
        INFO("streaming=" << streaming);
        CompatibleProvider provider(httpDefinition(streaming ? "/stream" : "/json", streaming), testCredential());
        MockFixture f; auto request = f.request(); request.maxOutputTokens = 8;
        const auto submitted = provider.submit(request); REQUIRE(submitted);
        const auto events = waitForAI(provider); REQUIRE_FALSE(events.empty());
        if (const auto* error = std::get_if<AIError>(&events.back().payload))
            FAIL("transport code=" << static_cast<int>(error->code) << " message=" << error->message << " events=" << events.size());
        REQUIRE(std::holds_alternative<AIResponse>(events.back().payload));
        const auto& response = std::get<AIResponse>(events.back().payload);
        CHECK(response.text == "\xE4\xBD\xA0OK"); CHECK(response.usage.outputTokens == 2);
        CHECK(response.model == "test-model");
        CHECK(events.back().request == submitted.request);
        CHECK(provider.poll().empty()); CHECK_FALSE(provider.cancel(submitted.request));
    }
    CHECK(CompatibleProvider::liveWorkers() == 0);
}

TEST_CASE("AI WinHTTP service default omits max tokens and preserves provider finish reasons", "[.ai-http]")
{
    using namespace Arc::AI;
    for(const auto* path:{"/default-json","/default-stream","/default-length"}) {
        const bool stream=std::string_view(path)=="/default-stream";
        CompatibleProvider provider(httpDefinition(path,stream),testCredential());
        AIRequest request;request.messages={{MessageRole::User,"test"}};request.maxOutputTokens=0;request.providerDefaultOutput=true;
        REQUIRE(provider.submit(request));const auto events=waitForAI(provider);
        REQUIRE_FALSE(events.empty());REQUIRE(std::holds_alternative<AIResponse>(events.back().payload));
        const auto& response=std::get<AIResponse>(events.back().payload);
        CHECK(response.finishReason==(std::string_view(path)=="/default-length"?FinishReason::OutputLimit:FinishReason::Stop));
        CHECK(response.usage.outputTokens==2);
    }
}

TEST_CASE("AI WinHTTP maps HTTP failures and blocks redirects without exposing bodies", "[.ai-http]")
{
    using namespace Arc::AI;
    for (const auto& [path, expected] : std::vector<std::pair<const char*, ErrorCode>>{
        {"/401", ErrorCode::Authentication}, {"/402", ErrorCode::ResourceLimit}, {"/429", ErrorCode::RateLimited},
        {"/503", ErrorCode::Network}, {"/redirect", ErrorCode::Protocol}, {"/badtype", ErrorCode::Protocol},
        {"/truncated", ErrorCode::Protocol}})
    {
        CompatibleProvider provider(httpDefinition(path), testCredential());
        MockFixture f; REQUIRE(provider.submit(f.request()));
        const auto events = waitForAI(provider); REQUIRE_FALSE(events.empty());
        REQUIRE(std::holds_alternative<AIError>(events.back().payload));
        const auto& error = std::get<AIError>(events.back().payload);
        CHECK(error.code == expected); CHECK(error.message.find("test-key") == std::string::npos);
    }
    CHECK(CompatibleProvider::liveWorkers() == 0);
}

TEST_CASE("AI WinHTTP cancellation interrupts pending headers and cleans up workers", "[.ai-http]")
{
    using namespace Arc::AI;
    CompatibleProvider provider(httpDefinition("/slowheaders"), testCredential());
    MockFixture f;
    const auto before = std::chrono::steady_clock::now();
    const auto submitted = provider.submit(f.request()); REQUIRE(submitted);
    CHECK(provider.poll().empty());
    CHECK(std::chrono::steady_clock::now() - before < std::chrono::milliseconds{1000});
    std::this_thread::sleep_for(std::chrono::milliseconds{40});
    REQUIRE(provider.cancel(submitted.request)); CHECK_FALSE(provider.cancel(submitted.request));
    const auto events = waitForAI(provider, 2000); REQUIRE(events.size() == 1);
    CHECK(std::get<AIError>(events[0].payload).code == ErrorCode::Cancelled);
    CHECK(CompatibleProvider::liveWorkers() == 0);
}

TEST_CASE("AI WinHTTP enforces total and read timeouts while receiving slow responses", "[.ai-http]")
{
    using namespace Arc::AI;
    for (const bool total : {false, true})
    {
        auto definition = httpDefinition("/slowread");
        definition.readTimeout = Milliseconds{total ? 2000 : 100};
        CompatibleProvider provider(definition, testCredential());
        MockFixture f; auto request = f.request(); request.timeout = Milliseconds{total ? 100 : 3000};
        REQUIRE(provider.submit(request));
        const auto events = waitForAI(provider, 2000); REQUIRE_FALSE(events.empty());
        REQUIRE(std::holds_alternative<AIError>(events.back().payload));
        CHECK(std::get<AIError>(events.back().payload).code == ErrorCode::Timeout);
    }
    CHECK(CompatibleProvider::liveWorkers() == 0);
}

TEST_CASE("AI WinHTTP destruction cancels in-flight work and joins request workers", "[.ai-http]")
{
    using namespace Arc::AI;
    const auto before = std::chrono::steady_clock::now();
    {
        CompatibleProvider provider(httpDefinition("/slowheaders"), testCredential());
        MockFixture f;
        REQUIRE(provider.submit(f.request())); REQUIRE(provider.submit(f.request()));
        std::this_thread::sleep_for(std::chrono::milliseconds{40});
        provider.shutdown(); provider.shutdown();
        CHECK_FALSE(provider.submit(f.request()));
    }
    CHECK(CompatibleProvider::liveWorkers() == 0);
    CHECK(std::chrono::steady_clock::now() - before < std::chrono::milliseconds{2000});
}

TEST_CASE("AI WinHTTP delivers text before EOF and cancellation suppresses later deltas", "[.ai-http]")
{
    using namespace Arc::AI;
    CompatibleProvider provider(httpDefinition("/paced"), testCredential());
    MockFixture f; const auto submission = provider.submit(f.request()); REQUIRE(submission);
    const auto deadline = std::chrono::steady_clock::now() + Milliseconds{1000};
    std::vector<AIEvent> first;
    while (first.empty() && std::chrono::steady_clock::now() < deadline)
    {
        first = provider.poll();
        if (first.empty()) std::this_thread::sleep_for(Milliseconds{2});
    }
    REQUIRE(first.size() == 1); REQUIRE(std::holds_alternative<TextDelta>(first[0].payload));
    CHECK(std::get<TextDelta>(first[0].payload).text == "\xE4\xBD\xA0");
    REQUIRE(provider.cancel(submission.request));
    const auto end = waitForAI(provider, 2000); REQUIRE(end.size() == 1);
    CHECK(std::get<AIError>(end[0].payload).code == ErrorCode::Cancelled);
    CHECK(CompatibleProvider::liveWorkers() == 0);
}

TEST_CASE("AI DeepSeek live smoke limits requests and reports only usage", "[.ai-live]")
{
    using namespace Arc::AI;
    REQUIRE(environmentCredential("DEEPSEEK_API_KEY").has_value());
    const auto model = environmentCredential("ARC_AI_LIVE_MODEL").value_or("deepseek-flash");
    std::uint64_t input = 0, output = 0;
    for (const bool stream : {false, true})
    {
        ProviderDefinition definition{"deepseek", "https://api.deepseek.com/chat/completions", model, "DEEPSEEK_API_KEY"};
        definition.stream = stream; definition.disableThinking = true;
        definition.readTimeout = Milliseconds{20000};
        CompatibleProvider provider(definition);
        AIRequest request; request.messages.push_back({MessageRole::User, "Reply OK."});
        request.maxOutputTokens = 8; request.timeout = Milliseconds{30000};
        const auto submission = provider.submit(request); REQUIRE(submission);
        const auto events = waitForAI(provider, 35000); REQUIRE_FALSE(events.empty());
        if (const auto* error = std::get_if<AIError>(&events.back().payload))
            FAIL("DeepSeek request failed: " << error->message);
        REQUIRE(std::holds_alternative<AIResponse>(events.back().payload));
        const auto& response = std::get<AIResponse>(events.back().payload);
        REQUIRE(response.usage.outputTokens); REQUIRE(response.usage.inputTokens);
        CHECK(*response.usage.outputTokens <= 8);
        CHECK_FALSE(response.text.empty());
        input += *response.usage.inputTokens; output += *response.usage.outputTokens;
    }
    std::cout << "AI_LIVE_USAGE requests=2 input_tokens=" << input << " output_tokens=" << output << '\n';
    CHECK(CompatibleProvider::liveWorkers() == 0);
}

TEST_CASE("AI WinHTTP local adapter works without credentials and reports unknown usage", "[.ai-http]")
{
    using namespace Arc::AI;
    auto definition=httpDefinition("/local"); definition.kind=ProviderKind::Local; definition.credentialRef.clear(); definition.includeUsage=false;
    AIConfiguration config; config.providers.emplace("test",definition); config.capabilities.emplace("local.reply","test");
    RequestManager manager; AIError error; REQUIRE(manager.configure(config,error));
    const auto session=manager.openSession("local-project","play"); MockFixture f; auto request=f.request(); request.capability="local.reply"; request.maxOutputTokens=8;
    REQUIRE(manager.submit(session,request));
    std::vector<AIEvent> events; const auto deadline=std::chrono::steady_clock::now()+Milliseconds{3000};
    while ((events.empty() || !events.back().terminal()) && std::chrono::steady_clock::now()<deadline)
    { for(auto& item:manager.poll(session))events.push_back(std::move(item)); std::this_thread::sleep_for(Milliseconds{2}); }
    REQUIRE_FALSE(events.empty()); REQUIRE(std::holds_alternative<AIResponse>(events.back().payload));
    CHECK_FALSE(std::get<AIResponse>(events.back().payload).usage.inputTokens);
    CHECK_FALSE(std::get<AIResponse>(events.back().payload).usage.outputTokens);
    CHECK(manager.usage(session).unknownUsageAttempts==1); CHECK(manager.usage(session).transportAttempts==1);
    CHECK(manager.usage(session).chargedTokens==8200); CHECK(CompatibleProvider::liveWorkers()==0);
}

TEST_CASE("AI WinHTTP local missing model and resource failures stay local", "[.ai-http]")
{
    using namespace Arc::AI;
    for(const auto& [path,expected]:std::vector<std::pair<const char*,ErrorCode>>{{"/local-404",ErrorCode::UnsupportedCapability},{"/local-507",ErrorCode::ResourceLimit},{"/local-503",ErrorCode::Network}})
    {
        auto definition=httpDefinition(path); definition.kind=ProviderKind::Local; definition.credentialRef.clear();
        CompatibleProvider provider(definition); MockFixture f; REQUIRE(provider.submit(f.request()));
        const auto events=waitForAI(provider); REQUIRE_FALSE(events.empty()); REQUIRE(std::holds_alternative<AIError>(events.back().payload));
        CHECK(std::get<AIError>(events.back().payload).code==expected);
    }
    const auto port=environmentCredential("ARC_AI_CLOSED_PORT"); REQUIRE(port);
    auto unavailable=httpDefinition("/local"); unavailable.kind=ProviderKind::Local; unavailable.credentialRef.clear();
    unavailable.endpoint="http://127.0.0.1:"+*port+"/v1/chat/completions";
    unavailable.connectTimeout=Milliseconds{250}; unavailable.readTimeout=Milliseconds{250};
    CompatibleProvider provider(unavailable); MockFixture f; REQUIRE(provider.submit(f.request()));
    const auto failure=waitForAI(provider,2000); REQUIRE(failure.size()==1); REQUIRE(std::holds_alternative<AIError>(failure[0].payload));
    CHECK((std::get<AIError>(failure[0].payload).code==ErrorCode::Network || std::get<AIError>(failure[0].payload).code==ErrorCode::Timeout));
    CHECK(CompatibleProvider::liveWorkers()==0);
}

TEST_CASE("AI WinHTTP retry classification integrates with request policy without duplicate output", "[.ai-http]")
{
    using namespace Arc::AI;
    AIConfiguration config; config.providers.emplace("test",httpDefinition("/retry-once")); config.capabilities.emplace("text.general","test");
    config.policy.maxRetries=1; config.policy.retryBaseDelay=Milliseconds{20};
    RequestManager manager([](const ProviderDefinition& definition){return std::make_shared<CompatibleProvider>(definition,testCredential());});
    AIError error; REQUIRE(manager.configure(config,error)); const auto session=manager.openSession("project","play");
    MockFixture f; auto request=f.request(); request.maxOutputTokens=8; REQUIRE(manager.submit(session,request));
    std::vector<AIEvent> events; const auto deadline=std::chrono::steady_clock::now()+Milliseconds{3000};
    while ((events.empty() || !events.back().terminal()) && std::chrono::steady_clock::now()<deadline)
    { for(auto& item:manager.poll(session))events.push_back(std::move(item)); std::this_thread::sleep_for(Milliseconds{2}); }
    REQUIRE_FALSE(events.empty()); REQUIRE(std::holds_alternative<AIResponse>(events.back().payload));
    CHECK(std::get<AIResponse>(events.back().payload).text=="\xE4\xBD\xA0OK");
    CHECK(manager.usage(session).transportAttempts==2); CHECK(manager.usage(session).unknownUsageAttempts==1);
    const auto diagnostics=manager.diagnostics(session); REQUIRE(diagnostics.size()==1); CHECK(diagnostics[0].attempts==2);
    CHECK(CompatibleProvider::liveWorkers()==0);
}

TEST_CASE("AI WinHTTP sends explicit JSON object and strict schema modes without downgrade", "[.ai-http]")
{
    using namespace Arc::AI;
    for(const bool stream:{false,true})for(const auto format:{OutputFormat::JsonObject,OutputFormat::JsonSchema}) {
        auto definition=httpDefinition(format==OutputFormat::JsonSchema?"/format-schema":"/format-object",stream);
        definition.responseFormat=format;CompatibleProvider provider(definition,testCredential());
        CHECK(provider.capabilities().jsonOutput);CHECK(provider.capabilities().structuredOutput==(format==OutputFormat::JsonSchema));
        MockFixture fixture;auto request=fixture.request();request.maxOutputTokens=8;request.format=format;
        if(format==OutputFormat::JsonSchema)request.outputSchema=R"({"type":"object","properties":{"version":{"type":"integer","enum":[1]}},"required":["version"],"additionalProperties":false})";
        REQUIRE(provider.submit(request));const auto events=waitForAI(provider);REQUIRE_FALSE(events.empty());
        REQUIRE(std::holds_alternative<AIResponse>(events.back().payload));
        CHECK(std::get<AIResponse>(events.back().payload).finishReason==FinishReason::Stop);
    }
    auto definition=httpDefinition("/format-schema-reject");definition.responseFormat=OutputFormat::JsonSchema;
    CompatibleProvider provider(definition,testCredential());MockFixture fixture;auto request=fixture.request();request.format=OutputFormat::JsonSchema;
    request.outputSchema=R"({"type":"object","properties":{"version":{"type":"integer"}},"required":["version"],"additionalProperties":false})";
    REQUIRE(provider.submit(request));const auto events=waitForAI(provider);REQUIRE_FALSE(events.empty());
    REQUIRE(std::holds_alternative<AIError>(events.back().payload));CHECK(std::get<AIError>(events.back().payload).httpStatus==400);
    CHECK(CompatibleProvider::liveWorkers()==0);
    auto plainDefinition=httpDefinition("/format-object");CompatibleProvider plain(plainDefinition,testCredential());
    const auto rejected=plain.submit(request);REQUIRE(rejected.error);CHECK(rejected.error->code==ErrorCode::UnsupportedCapability);
    request.outputSchema="not JSON";CHECK_FALSE(provider.submit(request));CHECK(CompatibleProvider::liveWorkers()==0);
}

TEST_CASE("AI response format configuration is explicit backward compatible and validated", "[ai][configuration]")
{
    using namespace Arc::AI;
    nlohmann::json data{{"version",1},{"providers",{{"test",{{"kind","local"},{"endpoint","http://127.0.0.1:1234/v1/chat/completions"},{"model","model"},{"allowLoopbackHttp",true}}}}},
        {"capabilities",{{"editor.plan","test"}}}};
    AIConfiguration config;AIError error;REQUIRE(parseConfiguration(data.dump(),config,error));CHECK(config.providers.at("test").responseFormat==OutputFormat::Text);
    for(const auto& name:{"json_object","json_schema"}) {
        data["providers"]["test"]["responseFormat"]=name;REQUIRE(parseConfiguration(data.dump(),config,error));
        CHECK(config.providers.at("test").responseFormat==(std::string_view(name)=="json_schema"?OutputFormat::JsonSchema:OutputFormat::JsonObject));
    }
    data["providers"]["test"]["responseFormat"]="auto";CHECK_FALSE(parseConfiguration(data.dump(),config,error));
    AIRequest request;request.messages={{MessageRole::User,"JSON"}};request.format=OutputFormat::JsonObject;
    CHECK_FALSE(validateRequest(request));request.outputSchema="{}";REQUIRE(validateRequest(request));
}

TEST_CASE("AI DeepSeek live sample uses one bounded request through the shared sample service", "[.ai-sample-live]")
{
    using namespace Arc::AI;
    REQUIRE(environmentCredential("DEEPSEEK_API_KEY").has_value());
    const auto configPath=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples/AIProviderSample/Settings/AI.json";
    std::ifstream input(configPath,std::ios::binary); auto json=nlohmann::json::parse(input);
    json["policy"]["maxRetries"]=0;
    const auto temporary=std::filesystem::temp_directory_path()/("ai567-live-"+Arc::Core::Uuid::generate().toString()+".json");
    {std::ofstream output(temporary,std::ios::binary);output<<json.dump(2);REQUIRE(output.good());}
    ProviderSample sample; AIError error; REQUIRE(sample.load(temporary,error));
    const auto model=environmentCredential("ARC_AI_LIVE_MODEL").value_or("deepseek-flash");
    REQUIRE(sample.selectModel("text.general",model,error));
    REQUIRE(sample.send("text.general","Reply OK.",false,8,Milliseconds{30000}));
    const auto deadline=std::chrono::steady_clock::now()+Milliseconds{35000};
    while(sample.busy() && std::chrono::steady_clock::now()<deadline){sample.update();std::this_thread::sleep_for(Milliseconds{2});}
    REQUIRE_FALSE(sample.busy()); const auto diagnostic=sample.diagnostic(); REQUIRE(diagnostic);
    if(diagnostic->status!=RequestStatus::Completed) FAIL("Shared sample request failed: "<<sample.status());
    REQUIRE(diagnostic->usage.inputTokens);REQUIRE(diagnostic->usage.outputTokens);
    CHECK(*diagnostic->usage.outputTokens<=8);CHECK(diagnostic->attempts==1);CHECK_FALSE(diagnostic->cacheHit);
    REQUIRE(diagnostic->firstToken);CHECK_FALSE(sample.text().empty());
    const auto usage=sample.usage();CHECK(usage.transportAttempts==1);CHECK(usage.unknownUsageAttempts==0);CHECK(usage.reservedTokens==0);
    CHECK(usage.chargedTokens==*diagnostic->usage.inputTokens+*diagnostic->usage.outputTokens);
    std::cout<<"AI_SAMPLE_LIVE_USAGE requests=1 input_tokens="<<*diagnostic->usage.inputTokens<<" output_tokens="<<*diagnostic->usage.outputTokens
        <<" first_ms="<<diagnostic->firstToken->count()<<" total_ms="<<diagnostic->elapsed.count()<<'\n';
    sample.shutdown();CHECK(CompatibleProvider::liveWorkers()==0);
}
