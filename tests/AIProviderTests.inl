#include <Arc/AI/MockProvider.h>

namespace
{
using namespace Arc::AI;
struct MockFixture
{
    MockProvider::TimePoint now{};
    MockProvider provider{[this] { return now; }};
    AIRequest request()
    {
        AIRequest value;
        value.messages.push_back({MessageRole::User, "hello"});
        return value;
    }
    void advance(int milliseconds) { now += Milliseconds{milliseconds}; }
};
MockScript successfulMock(Milliseconds delay = Milliseconds{0})
{
    return {{{delay, TextDelta{"hello"}}, {delay, MockCompletion{}}}};
}
}

TEST_CASE("AI contract submits and drains a complete response through the provider interface", "[ai][provider]")
{
    MockFixture f;
    IAIProvider& api = f.provider;
    CHECK(api.capabilities().streaming);
    CHECK_FALSE(api.capabilities().structuredOutput);
    REQUIRE(f.provider.enqueueScript(successfulMock()));
    const auto submission = api.submit(f.request());
    REQUIRE(submission);
    const auto events = api.poll();
    REQUIRE(events.size() == 2);
    CHECK(events[0].request == submission.request);
    CHECK_FALSE(events[0].terminal());
    CHECK(events[1].terminal());
    const auto& result = std::get<AIResponse>(events[1].payload);
    CHECK(result.version == ContractVersion);
    CHECK(result.text == "hello");
    CHECK(result.provider == "mock");
    CHECK(result.model == "scripted-v1");
    CHECK_FALSE(result.usage.inputTokens);
    CHECK_FALSE(result.usage.outputTokens);
    CHECK(api.poll().empty());
    CHECK_FALSE(api.cancel(submission.request));
}

TEST_CASE("AI Mock streams split UTF8 bytes without sleeping", "[ai][provider]")
{
    MockFixture f;
    REQUIRE(f.provider.enqueueScript({{{Milliseconds{10}, TextDelta{"\xE4"}},
        {Milliseconds{20}, TextDelta{"\xBD\xA0"}}, {Milliseconds{30}, MockCompletion{}}}}));
    REQUIRE(f.provider.submit(f.request()));
    CHECK(f.provider.poll().empty());
    f.advance(10);
    auto events = f.provider.poll();
    REQUIRE(events.size() == 1);
    CHECK(std::get<TextDelta>(events[0].payload).text == "\xE4");
    f.advance(10);
    events = f.provider.poll();
    REQUIRE(events.size() == 1);
    CHECK(std::get<TextDelta>(events[0].payload).text == "\xBD\xA0");
    f.advance(10);
    events = f.provider.poll();
    REQUIRE(events.size() == 1);
    CHECK(std::get<AIResponse>(events[0].payload).text == "\xE4\xBD\xA0");
    CHECK(events[0].elapsed == Milliseconds{30});
}

TEST_CASE("AI Mock delayed polling preserves events before the deadline", "[ai][provider]")
{
    MockFixture f;
    REQUIRE(f.provider.enqueueScript(successfulMock(Milliseconds{9})));
    auto request = f.request(); request.timeout = Milliseconds{10};
    REQUIRE(f.provider.submit(request));
    f.advance(100);
    const auto events = f.provider.poll();
    REQUIRE(events.size() == 2);
    CHECK(std::holds_alternative<AIResponse>(events.back().payload));
    CHECK(events.back().elapsed == Milliseconds{9});
    CHECK(f.provider.poll().empty());
}

TEST_CASE("AI Mock deadline wins a completion tie and stalled requests time out", "[ai][provider]")
{
    for (const bool stalled : {false, true})
    {
        MockFixture f;
        REQUIRE(f.provider.enqueueScript(stalled ? MockScript{} : successfulMock(Milliseconds{10})));
        auto request = f.request(); request.timeout = Milliseconds{10};
        REQUIRE(f.provider.submit(request));
        f.advance(9); CHECK(f.provider.poll().empty());
        f.advance(1);
        const auto events = f.provider.poll();
        REQUIRE(events.size() == 1);
        CHECK(std::get<AIError>(events[0].payload).code == ErrorCode::Timeout);
        CHECK(events[0].elapsed == Milliseconds{10});
        f.advance(100); CHECK(f.provider.poll().empty());
    }
}

TEST_CASE("AI Mock preserves partial text before a network failure or timeout", "[ai][provider]")
{
    for (const bool network : {false, true})
    {
        MockFixture f;
        MockScript script{{{Milliseconds{1}, TextDelta{"partial"}}}};
        if (network) script.steps.push_back({Milliseconds{2}, AIError{ErrorCode::Network, "Disconnected"}});
        REQUIRE(f.provider.enqueueScript(std::move(script)));
        auto request = f.request(); request.timeout = Milliseconds{3};
        REQUIRE(f.provider.submit(request));
        f.advance(5);
        const auto events = f.provider.poll();
        REQUIRE(events.size() == 2);
        CHECK(std::get<TextDelta>(events[0].payload).text == "partial");
        CHECK(std::get<AIError>(events[1].payload).code == (network ? ErrorCode::Network : ErrorCode::Timeout));
        CHECK(f.provider.poll().empty());
    }
}

TEST_CASE("AI Mock cancellation wins over due but unpolled completion", "[ai][provider]")
{
    MockFixture f;
    REQUIRE(f.provider.enqueueScript(successfulMock()));
    const auto submission = f.provider.submit(f.request()); REQUIRE(submission);
    CHECK_FALSE(f.provider.cancel(0));
    CHECK_FALSE(f.provider.cancel(submission.request + 1));
    REQUIRE(f.provider.cancel(submission.request));
    CHECK_FALSE(f.provider.cancel(submission.request));
    const auto events = f.provider.poll();
    REQUIRE(events.size() == 1);
    CHECK(std::get<AIError>(events[0].payload).code == ErrorCode::Cancelled);
    CHECK(f.provider.poll().empty());
}

TEST_CASE("AI Mock cancellation after a text delta prevents further text", "[ai][provider]")
{
    MockFixture f;
    REQUIRE(f.provider.enqueueScript({{{Milliseconds{0}, TextDelta{"first"}},
        {Milliseconds{10}, TextDelta{"second"}}, {Milliseconds{20}, MockCompletion{}}}}));
    const auto submission = f.provider.submit(f.request()); REQUIRE(submission);
    REQUIRE(f.provider.poll().size() == 1);
    f.advance(5); REQUIRE(f.provider.cancel(submission.request));
    f.advance(100);
    const auto events = f.provider.poll();
    REQUIRE(events.size() == 1);
    CHECK(events[0].elapsed == Milliseconds{5});
    CHECK(std::get<AIError>(events[0].payload).code == ErrorCode::Cancelled);
    CHECK(f.provider.poll().empty());
}

TEST_CASE("AI Mock shutdown cancels all work once and rejects new work", "[ai][provider]")
{
    MockFixture f;
    REQUIRE(f.provider.enqueueScript(successfulMock()));
    REQUIRE(f.provider.enqueueScript(successfulMock()));
    const auto a = f.provider.submit(f.request()); REQUIRE(a);
    const auto b = f.provider.submit(f.request()); REQUIRE(b);
    CHECK(a.request != b.request);
    f.provider.shutdown(); f.provider.shutdown();
    const auto rejected = f.provider.submit(f.request());
    CHECK_FALSE(rejected);
    REQUIRE(rejected.error);
    CHECK(rejected.error->code == ErrorCode::ProviderClosed);
    CHECK_FALSE(f.provider.enqueueScript(successfulMock()));
    const auto events = f.provider.poll();
    REQUIRE(events.size() == 2);
    CHECK(events[0].request == a.request);
    CHECK(events[1].request == b.request);
    for (const auto& event : events) CHECK(std::get<AIError>(event.payload).code == ErrorCode::Cancelled);
    CHECK(f.provider.poll().empty());
}

TEST_CASE("AI Mock injects authentication rate limit and protocol failures", "[ai][provider]")
{
    MockFixture f;
    for (const auto code : {ErrorCode::Authentication, ErrorCode::RateLimited, ErrorCode::Protocol})
    {
        REQUIRE(f.provider.enqueueScript({{{Milliseconds{0}, AIError{code, "Scripted failure"}}}}));
        REQUIRE(f.provider.submit(f.request()));
        const auto events = f.provider.poll();
        REQUIRE(events.size() == 1);
        CHECK(std::get<AIError>(events[0].payload).code == code);
        CHECK(f.provider.poll().empty());
    }
}

TEST_CASE("AI Mock rejects invalid inputs without consuming the next script", "[ai][provider]")
{
    MockFixture f;
    REQUIRE(f.provider.enqueueScript(successfulMock()));
    auto invalid = [&](AIRequest request, ErrorCode expected = ErrorCode::InvalidRequest)
    {
        const auto result = f.provider.submit(std::move(request));
        CHECK_FALSE(result); REQUIRE(result.error);
        CHECK(result.request == 0);
        CHECK(result.error->code == expected);
        CHECK(f.provider.poll().empty());
    };
    auto request = f.request(); request.version = 0; invalid(request);
    request = f.request(); request.timeout = Milliseconds{0}; invalid(request);
    request.timeout = Milliseconds{-1}; invalid(request);
    request.timeout = std::chrono::hours(25); invalid(request);
    request = f.request(); request.messages.clear(); invalid(request);
    request = f.request(); request.messages[0].role = static_cast<MessageRole>(99); invalid(request);
    request = f.request(); request.maxOutputTokens = 0; invalid(request);
    request = f.request(); request.capability.clear(); invalid(request);
    request = f.request(); request.capability = "text.structured"; invalid(request, ErrorCode::UnsupportedCapability);
    request = f.request(); request.format = OutputFormat::JsonSchema; invalid(request, ErrorCode::UnsupportedCapability);
    request = f.request(); request.format = static_cast<OutputFormat>(99); invalid(request);
    request = f.request(); request.outputSchema = "{}"; invalid(request);
    request = f.request(); request.messages[0].text.resize(MockProvider::MaxTextBytes + 1);
    invalid(request, ErrorCode::ResourceLimit);
    REQUIRE(f.provider.submit(f.request()));
    CHECK(f.provider.poll().size() == 2);
    const auto missing = f.provider.submit(f.request()); REQUIRE(missing.error);
    CHECK(missing.error->code == ErrorCode::Configuration);
}

TEST_CASE("AI Mock validates script ordering terminal uniqueness and byte limits", "[ai][provider]")
{
    MockFixture f;
    CHECK_FALSE(f.provider.enqueueScript({{{Milliseconds{-1}, TextDelta{"bad"}}}}));
    CHECK_FALSE(f.provider.enqueueScript({{{Milliseconds{2}, TextDelta{"a"}}, {Milliseconds{1}, TextDelta{"b"}}}}));
    CHECK_FALSE(f.provider.enqueueScript({{{Milliseconds{0}, MockCompletion{}}, {Milliseconds{1}, TextDelta{"late"}}}}));
    CHECK_FALSE(f.provider.enqueueScript({{{Milliseconds{0}, AIError{}}, {Milliseconds{1}, MockCompletion{}}}}));
    CHECK_FALSE(f.provider.enqueueScript({{{Milliseconds{0}, TextDelta{std::string(MockProvider::MaxTextBytes + 1, 'x')}}}}));
    MockScript oversized; oversized.steps.resize(MockProvider::MaxSteps + 1);
    CHECK_FALSE(f.provider.enqueueScript(std::move(oversized)));
    REQUIRE(f.provider.enqueueScript(successfulMock()));
    REQUIRE(f.provider.submit(f.request()));
    CHECK(f.provider.poll().size() == 2);
}

TEST_CASE("AI Mock usage stays explicit and cannot exceed the requested output budget", "[ai][provider]")
{
    for (const auto tokens : {std::uint64_t{2}, std::uint64_t{3}})
    {
        MockFixture f;
        REQUIRE(f.provider.enqueueScript({{{Milliseconds{0}, TextDelta{"ok"}},
            {Milliseconds{0}, MockCompletion{FinishReason::OutputLimit, {5, tokens}}}}}));
        auto request = f.request(); request.maxOutputTokens = 2;
        REQUIRE(f.provider.submit(request));
        const auto events = f.provider.poll(); REQUIRE(events.size() == 2);
        if (tokens == 2)
        {
            const auto& response = std::get<AIResponse>(events[1].payload);
            CHECK(response.finishReason == FinishReason::OutputLimit);
            CHECK(response.usage.inputTokens == 5);
            CHECK(response.usage.outputTokens == 2);
        }
        else CHECK(std::get<AIError>(events[1].payload).code == ErrorCode::Protocol);
    }
}

TEST_CASE("AI Mock instances and concurrent handles keep response state separate", "[ai][provider]")
{
    MockFixture a, b;
    REQUIRE(a.provider.enqueueScript(successfulMock(Milliseconds{10})));
    REQUIRE(a.provider.enqueueScript({{{Milliseconds{0}, TextDelta{"other"}}, {Milliseconds{0}, MockCompletion{}}}}));
    REQUIRE(b.provider.enqueueScript(successfulMock()));
    const auto first = a.provider.submit(a.request()); REQUIRE(first);
    const auto second = a.provider.submit(a.request()); REQUIRE(second);
    const auto isolated = b.provider.submit(b.request()); REQUIRE(isolated);
    CHECK(first.request == isolated.request); // IDs are scoped by provider ownership.
    REQUIRE(a.provider.cancel(first.request));
    const auto events = a.provider.poll(); REQUIRE(events.size() == 3);
    CHECK(events[0].request == first.request);
    CHECK(std::get<AIError>(events[0].payload).code == ErrorCode::Cancelled);
    CHECK(events[2].request == second.request);
    CHECK(std::get<AIResponse>(events[2].payload).text == "other");
    const auto separate = b.provider.poll(); REQUIRE(separate.size() == 2);
    CHECK(std::get<AIResponse>(separate[1].payload).text == "hello");
}

TEST_CASE("AI Mock bounds outstanding requests and releases capacity after draining", "[ai][provider]")
{
    MockFixture f;
    for (std::size_t i = 0; i < MockProvider::MaxScripts; ++i) REQUIRE(f.provider.enqueueScript({}));
    CHECK_FALSE(f.provider.enqueueScript({}));
    for (std::size_t i = 0; i < MockProvider::MaxRequests; ++i) REQUIRE(f.provider.submit(f.request()));
    REQUIRE(f.provider.enqueueScript(successfulMock()));
    const auto full = f.provider.submit(f.request()); REQUIRE(full.error);
    CHECK(full.error->code == ErrorCode::ResourceLimit);
    REQUIRE(f.provider.cancel(1));
    // Undrained terminal state still occupies its slot.
    CHECK_FALSE(f.provider.submit(f.request()));
    REQUIRE(f.provider.poll().size() == 1);
    const auto next = f.provider.submit(f.request()); REQUIRE(next);
    CHECK(next.request > MockProvider::MaxRequests);
    REQUIRE(f.provider.poll().size() == 2);
    f.provider.shutdown();
    CHECK(f.provider.poll().size() == MockProvider::MaxRequests - 1);
    CHECK(f.provider.poll().empty());
}

TEST_CASE("AI Mock event history is independent of polling cadence", "[ai][provider]")
{
    auto history = [](bool frequent)
    {
        MockFixture f;
        REQUIRE(f.provider.enqueueScript({{{Milliseconds{2}, TextDelta{"a"}},
            {Milliseconds{4}, TextDelta{"b"}}, {Milliseconds{6}, MockCompletion{}}}}));
        REQUIRE(f.provider.submit(f.request()));
        std::vector<AIEvent> result;
        for (int i = 0; i < (frequent ? 8 : 1); ++i)
        {
            f.advance(frequent ? 1 : 8);
            for (auto& event : f.provider.poll()) result.push_back(std::move(event));
        }
        return result;
    };
    const auto slow = history(false), fast = history(true);
    REQUIRE(slow.size() == 3); REQUIRE(fast.size() == slow.size());
    for (std::size_t i = 0; i < slow.size(); ++i)
    {
        CHECK(slow[i].request == fast[i].request);
        CHECK(slow[i].elapsed == fast[i].elapsed);
        CHECK(slow[i].payload.index() == fast[i].payload.index());
        if (const auto* text = std::get_if<TextDelta>(&slow[i].payload))
            CHECK(text->text == std::get<TextDelta>(fast[i].payload).text);
        else CHECK(std::get<AIResponse>(slow[i].payload).text == std::get<AIResponse>(fast[i].payload).text);
    }
}
