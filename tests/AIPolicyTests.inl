#include <Arc/AI/ProviderSample.h>

TEST_CASE("AI provider default output is explicit and cannot bypass configured token or cost quotas", "[ai][policy]")
{
    using namespace Arc::AI;
    AIManagerFixture fixture;auto request=fixture.request();request.maxOutputTokens=0;
    CHECK(validateRequest(request).has_value());request.providerDefaultOutput=true;CHECK_FALSE(validateRequest(request));
    SECTION("unbounded policy accepts reported service output") {
        fixture.configure();const auto session=fixture.manager.openSession("project","default-output");
        REQUIRE(fixture.made[0]->enqueueScript({{{Milliseconds{0},TextDelta{"OK"}},{Milliseconds{0},MockCompletion{FinishReason::Stop,{10,12000}}}}}));
        REQUIRE(fixture.manager.submit(session,request));const auto events=fixture.manager.poll(session);REQUIRE(events.size()==2);
        CHECK(std::holds_alternative<AIResponse>(events.back().payload));CHECK(fixture.manager.usage(session).outputTokens==12000);
    }
    SECTION("bounded policies require an explicit ceiling") {
        fixture.config.policy.maxProjectTokens=100000;fixture.configure();const auto session=fixture.manager.openSession("project","bounded");
        auto rejected=fixture.manager.submit(session,request);CHECK_FALSE(rejected);REQUIRE(rejected.error);CHECK(rejected.error->code==ErrorCode::ResourceLimit);
        CHECK(fixture.manager.usage(session).transportAttempts==0);
    }
}

TEST_CASE("AI retries honor RetryAfter and preserve logical handles and attempt accounting", "[ai][policy]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.policy.maxRetries = 1; f.config.policy.retryBaseDelay = Milliseconds{20}; f.configure();
    const auto session = f.manager.openSession("project", "play");
    REQUIRE(f.made[0]->enqueueScript({{{Milliseconds{0}, AIError{ErrorCode::RateLimited, "limited", true, Milliseconds{50}, 429}}}}));
    REQUIRE(f.made[0]->enqueueScript(successfulMock()));
    const auto request = f.manager.submit(session, f.request()); REQUIRE(request);
    CHECK(f.manager.poll(session).empty());
    auto diagnostics = f.manager.diagnostics(session); REQUIRE(diagnostics.size() == 1);
    CHECK(diagnostics[0].status == RequestStatus::RetryWait); CHECK(diagnostics[0].attempts == 1);
    f.advance(49); CHECK(f.manager.poll(session).empty()); CHECK(f.manager.usage(session).transportAttempts == 1);
    f.advance(1); CHECK(f.manager.poll(session).empty());
    const auto events = f.manager.poll(session); REQUIRE(events.size() == 2);
    CHECK(events.back().request == request.request);
    CHECK(std::holds_alternative<AIResponse>(events.back().payload));
    diagnostics = f.manager.diagnostics(session); REQUIRE(diagnostics.size() == 1);
    CHECK(diagnostics[0].attempts == 2); CHECK(diagnostics[0].usageUnknown);
    CHECK(f.manager.usage(session).unknownUsageAttempts == 2);
}

TEST_CASE("AI never retries authentication protocol or already streamed failures", "[ai][policy]")
{
    using namespace Arc::AI;
    for (const auto code : {ErrorCode::Authentication, ErrorCode::Protocol, ErrorCode::Network})
    {
        AIManagerFixture f; f.config.policy.maxRetries = 3; f.configure();
        const auto session = f.manager.openSession("project", "play");
        MockScript script;
        if (code == ErrorCode::Network) script.steps.push_back({Milliseconds{0}, TextDelta{"partial"}});
        script.steps.push_back({Milliseconds{0}, AIError{code, "injected", true}});
        REQUIRE(f.made[0]->enqueueScript(std::move(script)));
        REQUIRE(f.made[0]->enqueueScript(successfulMock()));
        REQUIRE(f.manager.submit(session, f.request()));
        const auto events = f.manager.poll(session); REQUIRE_FALSE(events.empty());
        CHECK(std::get<AIError>(events.back().payload).code == code);
        f.advance(10000); CHECK(f.manager.poll(session).empty());
        CHECK(f.manager.usage(session).transportAttempts == 1);
    }
}

TEST_CASE("AI retry bounds cancellation and remaining deadline prevent extra attempts", "[ai][policy]")
{
    using namespace Arc::AI;
    for (const bool cancel : {false, true})
    {
        AIManagerFixture f; f.config.policy.maxRetries = 1; f.config.policy.retryBaseDelay = Milliseconds{20}; f.configure();
        const auto session = f.manager.openSession("project", "play");
        REQUIRE(f.made[0]->enqueueScript({{{Milliseconds{0}, AIError{ErrorCode::Network, "temporary", true}}}}));
        REQUIRE(f.made[0]->enqueueScript({{{Milliseconds{0}, AIError{ErrorCode::Network, "temporary", true}}}}));
        const auto submitted = f.manager.submit(session, f.request()); REQUIRE(submitted);
        CHECK(f.manager.poll(session).empty());
        if (cancel) REQUIRE(f.manager.cancel(session, submitted.request));
        f.advance(100); auto events = f.manager.poll(session);
        if (!cancel) events = f.manager.poll(session);
        REQUIRE(events.size() == 1); CHECK(std::get<AIError>(events[0].payload).code == (cancel ? ErrorCode::Cancelled : ErrorCode::Network));
        CHECK(f.manager.usage(session).transportAttempts == (cancel ? 1 : 2));
    }
    AIManagerFixture f; f.config.policy.maxRetries = 1; f.configure();
    const auto session = f.manager.openSession("project", "play");
    REQUIRE(f.made[0]->enqueueScript({{{Milliseconds{0}, AIError{ErrorCode::RateLimited, "wait", true, Milliseconds{6000}}}}}));
    REQUIRE(f.manager.submit(session, f.request()));
    REQUIRE(f.manager.poll(session).size() == 1); CHECK(f.manager.usage(session).transportAttempts == 1);
}

TEST_CASE("AI reservations prevent concurrent budget overspend and survive session reopening", "[ai][policy]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.policy.inputTokenAllowance = 512; f.config.policy.maxProjectTokens = 520; f.configure();
    const auto a = f.manager.openSession("project", "first"), b = f.manager.openSession("project", "second");
    auto request = f.request(); request.maxOutputTokens = 8;
    REQUIRE(f.made[0]->enqueueScript({})); const auto first = f.manager.submit(a, request); REQUIRE(first);
    CHECK(f.manager.usage(a).reservedTokens == 520);
    REQUIRE(f.manager.submit(b, request));
    const auto denied = f.manager.poll(b); REQUIRE(denied.size() == 1);
    CHECK(std::get<AIError>(denied[0].payload).code == ErrorCode::ResourceLimit);
    CHECK(f.manager.usage(a).transportAttempts == 1);
    REQUIRE(f.manager.cancel(a, first.request)); REQUIRE(f.manager.poll(a).size() == 1);
    CHECK(f.manager.usage(a).reservedTokens == 0); CHECK(f.manager.usage(a).chargedTokens == 520);
    f.manager.closeSession(a); const auto reopened = f.manager.openSession("project", "first");
    REQUIRE(f.manager.submit(reopened, request)); REQUIRE(f.manager.poll(reopened).size() == 1);
    CHECK(f.manager.usage(reopened).transportAttempts == 1);
    const auto other = f.manager.openSession("other-project", "first");
    REQUIRE(f.made[0]->enqueueScript(successfulMock()));
    REQUIRE(f.manager.submit(other, request)); CHECK(f.manager.poll(other).size() == 2);
}

TEST_CASE("AI budgets settle known usage prices and reserve unknown attempts conservatively", "[ai][policy]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.policy.inputTokenAllowance = 512;
    f.config.providers.at("primary").pricing = {true, "UNIT", "test-v1", 1000000, 2000000};
    f.config.policy.maxProjectCostMicros = 1000; f.configure();
    const auto session = f.manager.openSession("project", "play"); auto request = f.request(); request.maxOutputTokens = 8;
    REQUIRE(f.made[0]->enqueueScript({{{Milliseconds{0}, MockCompletion{FinishReason::Stop, {5, 2}}}}}));
    REQUIRE(f.manager.submit(session, request)); REQUIRE(f.manager.poll(session).size() == 1);
    auto usage = f.manager.usage(session); CHECK(usage.inputTokens == 5); CHECK(usage.outputTokens == 2);
    CHECK(usage.chargedTokens == 7); CHECK(usage.costMicros.at("UNIT") == 9); CHECK(usage.reservedTokens == 0);
    auto diagnostic = f.manager.diagnostics(session); REQUIRE(diagnostic.size() == 1);
    CHECK(diagnostic[0].costKnown); CHECK_FALSE(diagnostic[0].costEstimated); CHECK(diagnostic[0].priceVersion == "test-v1");
    REQUIRE(f.made[0]->enqueueScript(successfulMock()));
    REQUIRE(f.manager.submit(session, request)); REQUIRE(f.manager.poll(session).size() == 2);
    usage = f.manager.usage(session); CHECK(usage.unknownUsageAttempts == 1); CHECK(usage.costMicros.at("UNIT") == 537);
    diagnostic = f.manager.diagnostics(session); CHECK(diagnostic.back().costEstimated); CHECK(diagnostic.back().usageUnknown);
}

TEST_CASE("AI retry attempts must each fit the remaining budget", "[ai][policy]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.policy.inputTokenAllowance = 512; f.config.policy.maxProjectTokens = 1000;
    f.config.policy.maxRetries = 1; f.configure();
    const auto session = f.manager.openSession("project", "play");
    REQUIRE(f.made[0]->enqueueScript({{{Milliseconds{0}, AIError{ErrorCode::Network, "temporary", true}}}}));
    REQUIRE(f.made[0]->enqueueScript(successfulMock()));
    auto request = f.request(); request.maxOutputTokens = 8;
    REQUIRE(f.manager.submit(session, request)); CHECK(f.manager.poll(session).empty());
    f.advance(1000); const auto events = f.manager.poll(session); REQUIRE(events.size() == 1);
    CHECK(std::get<AIError>(events[0].payload).code == ErrorCode::ResourceLimit);
    CHECK(f.manager.usage(session).transportAttempts == 1);
}

TEST_CASE("AI request rate limits queue within the original deadline and allow cancellation", "[ai][policy]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.policy.requestsPerMinute = 1; f.configure();
    const auto session = f.manager.openSession("project", "play");
    REQUIRE(f.made[0]->enqueueScript(successfulMock())); REQUIRE(f.made[0]->enqueueScript(successfulMock()));
    REQUIRE(f.manager.submit(session, f.request())); REQUIRE(f.manager.poll(session).size() == 2);
    auto request = f.request(); request.timeout = Milliseconds{70000};
    REQUIRE(f.manager.submit(session, request)); CHECK(f.manager.poll(session).empty());
    f.advance(59999); CHECK(f.manager.poll(session).empty()); CHECK(f.manager.usage(session).transportAttempts == 1);
    f.advance(1); CHECK(f.manager.poll(session).empty()); CHECK(f.manager.poll(session).size() == 2);
    const auto queued = f.manager.submit(session, request); REQUIRE(queued);
    REQUIRE(f.manager.cancel(session, queued.request)); REQUIRE(f.manager.poll(session).size() == 1);
    CHECK(f.manager.usage(session).transportAttempts == 2);
}

TEST_CASE("AI cache is explicit project isolated parameter aware and free of new transport charges", "[ai][policy]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.policy.cacheEntries = 4; f.configure();
    const auto a = f.manager.openSession("project", "one"), b = f.manager.openSession("project", "two"), other = f.manager.openSession("other", "one");
    auto request = f.request(); request.allowCache = true;
    REQUIRE(f.made[0]->enqueueScript(successfulMock())); REQUIRE(f.manager.submit(a, request)); REQUIRE(f.manager.poll(a).size() == 2);
    REQUIRE(f.manager.submit(b, request)); auto events = f.manager.poll(b); REQUIRE(events.size() == 1);
    CHECK(std::get<AIResponse>(events[0].payload).fromCache); CHECK(f.manager.usage(a).transportAttempts == 1); CHECK(f.manager.usage(a).cacheHits == 1);
    REQUIRE(f.made[0]->enqueueScript(successfulMock())); REQUIRE(f.manager.submit(other, request)); REQUIRE(f.manager.poll(other).size() == 2);
    request.maxOutputTokens = 8;
    REQUIRE(f.made[0]->enqueueScript(successfulMock())); REQUIRE(f.manager.submit(a, request)); REQUIRE(f.manager.poll(a).size() == 2);
    request.allowCache = false;
    REQUIRE(f.made[0]->enqueueScript(successfulMock())); REQUIRE(f.manager.submit(a, request)); REQUIRE(f.manager.poll(a).size() == 2);
    CHECK(f.manager.usage(a).transportAttempts == 3);
}

TEST_CASE("AI cache obeys TTL LRU model reload and byte ceilings", "[ai][policy]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.policy.cacheEntries = 1; f.config.policy.cacheTtl = Milliseconds{10}; f.configure();
    const auto session = f.manager.openSession("project", "play"); auto request = f.request(); request.allowCache = true;
    auto run = [&](AIRequest value) { REQUIRE(f.made.back()->enqueueScript(successfulMock())); REQUIRE(f.manager.submit(session, value)); REQUIRE(f.manager.poll(session).size() == 2); };
    run(request); auto changed = request; changed.messages[0].text = "different"; run(changed); run(request);
    f.advance(10); run(request);
    f.config.providers.at("primary").model = "another-model"; f.configure(); run(request);
    CHECK(f.manager.usage(session).transportAttempts == 5);
    f.config.policy.cacheMaxBytes = 1; f.configure(); run(request); run(request);
    CHECK(f.manager.usage(session).transportAttempts == 7);
}

TEST_CASE("AI configuration validates local mock policies and explicit versioned prices", "[ai][policy]")
{
    using namespace Arc::AI;
    AIConfiguration config; AIError error;
    const std::string valid = R"({"policy":{"maxRetries":1,"inputTokenAllowance":512,"maxProjectCostMicros":1000},"providers":{"mock":{"kind":"mock","model":"scripted-v1","pricing":{"currency":"UNIT","version":"v1","inputMicrosPerMillion":0,"outputMicrosPerMillion":0}}},"capabilities":{"offline.reply":"mock"}})";
    REQUIRE(parseConfiguration(valid, config, error)); CHECK(config.providers.at("mock").kind == ProviderKind::Mock);
    auto invalid = config; invalid.policy.maxRetries = 4; CHECK_FALSE(validateConfiguration(invalid, error));
    invalid = config; invalid.providers.at("mock").pricing.known = false; CHECK_FALSE(validateConfiguration(invalid, error));
    AIManagerFixture f; auto local = f.config; local.providers.at("primary").kind = ProviderKind::Local;
    CHECK_FALSE(validateConfiguration(local, error));
    local.providers.at("primary").endpoint = "http://127.0.0.1:11434/v1/chat/completions";
    local.providers.at("primary").allowLoopbackHttp = true; local.providers.at("primary").credentialRef.clear();
    CHECK(validateConfiguration(local, error));
}

TEST_CASE("AI sample shares the offline pipeline and diagnostics omit request text", "[ai][sample]")
{
    using namespace Arc::AI;
    ProviderSample sample; AIError error;
    REQUIRE(sample.load(std::filesystem::path(ARC_TEST_SOURCE_DIR)/"examples/AIProviderSample/Settings/AI.json", error));
    REQUIRE(sample.send("offline.reply", "PRIVATE-PROMPT-MARKER", true));
    const auto deadline = std::chrono::steady_clock::now() + Milliseconds{1000};
    while (sample.busy() && std::chrono::steady_clock::now() < deadline) { sample.update(); std::this_thread::sleep_for(Milliseconds{2}); }
    REQUIRE_FALSE(sample.busy()); CHECK(sample.text() == "Mock OK");
    auto item = sample.diagnostic(); REQUIRE(item); CHECK(item->attempts == 1); CHECK(item->firstToken.has_value());
    CHECK(item->model.find("PRIVATE-PROMPT") == std::string::npos); CHECK(item->capability.find("PRIVATE-PROMPT") == std::string::npos);
    REQUIRE(sample.send("offline.reply", "PRIVATE-PROMPT-MARKER", true)); sample.update();
    REQUIRE_FALSE(sample.busy()); item = sample.diagnostic(); REQUIRE(item); CHECK(item->cacheHit); CHECK(item->attempts == 0);
    CHECK(sample.usage().transportAttempts == 1); CHECK(CompatibleProvider::liveWorkers() == 0);
    sample.shutdown(); CHECK_FALSE(sample.send("offline.reply", "test", false));
}
