namespace {
Arc::AI::FunctionTool nativeTestTool()
{
    return {"propose_editor_plan","Test proposal",R"({"type":"object","properties":{"text":{"type":"string"}},"required":["text"],"additionalProperties":false})",true};
}
std::string nativeToolChunk(nlohmann::json part,nlohmann::json finish=nullptr)
{
    return "data: "+nlohmann::json{{"id","tool-response"},{"choices",nlohmann::json::array({{{"index",0},
        {"delta",{{"tool_calls",nlohmann::json::array({part})}}},{"finish_reason",finish}}})}}.dump()+"\n\n";
}
}

TEST_CASE("AI strict native request rejects open schemas optional properties and multiple tools", "[ai][native-tools]")
{
    using namespace Arc::AI;
    AIRequest base;base.messages={{MessageRole::User,"test"}};base.tools={nativeTestTool()};
    REQUIRE_FALSE(validateRequest(base));
    for(int scenario=0;scenario<6;++scenario) {
        auto request=base;
        switch(scenario) {
        case 0:request.tools[0].strict=false;break;
        case 1:request.tools.push_back(nativeTestTool());break;
        case 2:request.tools[0].parameters=R"({"type":"object","properties":{"x":{"type":"string"}},"required":[],"additionalProperties":false})";break;
        case 3:request.tools[0].parameters=R"({"type":"object","properties":{},"required":[],"additionalProperties":true})";break;
        case 4:request.format=OutputFormat::JsonObject;break;
        case 5:request.tools.clear();request.requireToolCall=true;break;
        }
        CAPTURE(scenario);REQUIRE(validateRequest(request));
    }
}

TEST_CASE("AI native decoder assembles fragmented arguments without exposing partial plans", "[ai][protocol][native-tools]")
{
    using namespace Arc::AI;using Json=nlohmann::json;
    const auto first=Json{{"index",0},{"id","call-1"},{"type","function"},{"function",{{"name","propose_editor_plan"},{"arguments","{\"text\":\""}}}};
    const auto middle=Json{{"index",0},{"function",{{"arguments","你"}}}};
    const auto last=Json{{"index",0},{"function",{{"arguments","OK\"}"}}}};
    const auto wire=nativeToolChunk(first)+nativeToolChunk(middle)+nativeToolChunk(last,"tool_calls")
        +"data: {\"choices\":[],\"usage\":{\"prompt_tokens\":4,\"completion_tokens\":2}}\n\n";
    ChatCompletionDecoder decoder(true,"test","model",8,true);
    std::vector<AIEventPayload> events;
    for(char byte:wire)for(auto& event:decoder.feed(std::string_view(&byte,1)))events.push_back(std::move(event));
    REQUIRE_FALSE(events.empty());for(const auto& event:events){REQUIRE(std::holds_alternative<TextDelta>(event));CHECK(std::get<TextDelta>(event).text.empty());}
    CHECK_FALSE(decoder.terminal());const auto complete=decoder.feed("data: [DONE]\n\n");REQUIRE(complete.size()==1);
    const auto* response=std::get_if<AIResponse>(&complete[0]);REQUIRE(response);REQUIRE(response->toolCalls.size()==1);
    CHECK(response->toolCalls[0].id=="call-1");CHECK(response->toolCalls[0].name=="propose_editor_plan");
    CHECK(response->toolCalls[0].arguments==R"({"text":"你OK"})");CHECK(response->text.empty());
    CHECK(response->finishReason==FinishReason::ToolCalls);CHECK(response->usage.outputTokens==2);
}

TEST_CASE("AI native JSON decoder separates assistant text from one complete tool call", "[ai][protocol][native-tools]")
{
    using namespace Arc::AI;using Json=nlohmann::json;
    const auto body=Json{{"choices",Json::array({{{"index",0},{"message",{{"role","assistant"},{"content","提案说明"},
        {"tool_calls",Json::array({{{"id","call-json"},{"type","function"},{"function",{{"name","propose_editor_plan"},{"arguments","{\"text\":\"ok\"}"}}}}})}}},
        {"finish_reason","tool_calls"}}})}}.dump();
    ChatCompletionDecoder decoder(false,"test","model",8,true);CHECK(decoder.feed(body).empty());const auto events=decoder.finish();
    REQUIRE(events.size()==1);const auto* response=std::get_if<AIResponse>(&events[0]);REQUIRE(response);
    CHECK(response->text=="提案说明");REQUIRE(response->toolCalls.size()==1);CHECK(response->toolCalls[0].arguments==R"({"text":"ok"})");
}

TEST_CASE("AI native decoder rejects extra calls inconsistent headers and incomplete streams", "[ai][protocol][native-tools]")
{
    using namespace Arc::AI;using Json=nlohmann::json;
    for(int scenario=0;scenario<7;++scenario) {
        auto part=Json{{"index",0},{"id","call-1"},{"type","function"},{"function",{{"name","propose_editor_plan"},{"arguments","{}"}}}};
        std::string wire;
        switch(scenario) {
        case 0:part["index"]=1;break;
        case 1:part.erase("id");break;
        case 2:part["type"]="other";break;
        case 3:part["function"]["arguments"]=Json::object();break;
        case 4:wire=nativeToolChunk(part);part["id"]="call-changed";break;
        case 5:wire=nativeToolChunk(part);break;
        case 6:part.erase("type");break;
        }
        wire+=nativeToolChunk(part,"tool_calls");if(scenario!=5)wire+="data: [DONE]\n\n";
        ChatCompletionDecoder decoder(true,"test","model",8,true);auto events=decoder.feed(wire);
        for(auto& event:decoder.finish())events.push_back(std::move(event));
        CAPTURE(scenario);REQUIRE_FALSE(events.empty());CHECK(std::holds_alternative<AIError>(events.back()));
    }
}

TEST_CASE("AI native tool schema participates in budget admission and unsupported providers never downgrade", "[ai][native-tools]")
{
    using namespace Arc::AI;
    AIManagerFixture f;f.config.policy.inputTokenAllowance=256;f.configure();
    const auto session=f.manager.openSession("native-project","native-session");auto request=f.request();request.tools={nativeTestTool()};
    const auto denied=f.manager.submit(session,request);REQUIRE(denied.error);CHECK(denied.error->code==ErrorCode::ResourceLimit);
    CHECK(f.manager.usage(session).transportAttempts==0);
}

TEST_CASE("AI WinHTTP sends strict native tools and decodes JSON and streaming tool calls", "[.ai-http][native-tools-http]")
{
    using namespace Arc::AI;
    for(bool streaming:{false,true}) {
        CompatibleProvider provider(httpDefinition(streaming?"/native-stream":"/native-json",streaming),testCredential());
        MockFixture f;auto request=f.request();request.maxOutputTokens=8;request.tools={nativeTestTool()};
        REQUIRE(provider.submit(request));const auto events=waitForAI(provider);REQUIRE_FALSE(events.empty());
        const auto* response=std::get_if<AIResponse>(&events.back().payload);REQUIRE(response);REQUIRE(response->toolCalls.size()==1);
        CHECK(response->finishReason==FinishReason::ToolCalls);CHECK(response->toolCalls[0].arguments==R"({"text":"你OK"})");
        provider.shutdown();
    }
}

TEST_CASE("AI WinHTTP strict native tool rejection is explicit with no text fallback", "[.ai-http][native-tools-http]")
{
    using namespace Arc::AI;
    CompatibleProvider provider(httpDefinition("/native-reject",false),testCredential());MockFixture f;auto request=f.request();
    request.maxOutputTokens=8;request.tools={nativeTestTool()};REQUIRE(provider.submit(request));const auto events=waitForAI(provider);
    REQUIRE_FALSE(events.empty());const auto* error=std::get_if<AIError>(&events.back().payload);REQUIRE(error);CHECK(error->httpStatus==400);
    CHECK(provider.poll().empty());provider.shutdown();
}
