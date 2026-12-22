namespace {
struct NativeCapture final : Arc::AI::IAIProvider {
    std::shared_ptr<Arc::AI::MockProvider> mock;
    std::vector<Arc::AI::AIRequest> requests;
    bool supported=true;
    Arc::AI::ProviderCapabilities capabilities()const override{return {true,true,true,true,supported,supported};}
    Arc::AI::Submission submit(Arc::AI::AIRequest request)override {
        requests.push_back(request);return mock->submit(std::move(request));
    }
    std::vector<Arc::AI::AIEvent> poll()override{return mock->poll();}
    bool cancel(Arc::AI::RequestId id)override{return mock->cancel(id);}
    void shutdown()override{mock->shutdown();}
};
struct NativeFixture : PlanFixture {
    Arc::AI::MockProvider::TimePoint now{};
    std::shared_ptr<Arc::AI::MockProvider> mock=std::make_shared<Arc::AI::MockProvider>([this]{return now;});
    std::shared_ptr<NativeCapture> provider=std::make_shared<NativeCapture>();
    Arc::Editor::Assistant::AssistantSession session{[this](const auto&)->std::shared_ptr<Arc::AI::IAIProvider>{return provider;},[this]{return now;}};
    explicit NativeFixture(Arc::AI::OutputFormat format=Arc::AI::OutputFormat::Text) {
        provider->mock=mock;Arc::AI::AIConfiguration config;Arc::AI::ProviderDefinition definition;
        definition.id="native";definition.kind=Arc::AI::ProviderKind::Mock;definition.model="capture";definition.responseFormat=format;
        config.providers[definition.id]=definition;config.capabilities["editor.plan"]=definition.id;config.policy.inputTokenAllowance=65536;
        REQUIRE(session.configure(config));
    }
    std::string planBody()const {return PlanJson{{"version",1},{"commands",PlanJson::array({rename()})},{"explanation","等待确认"}}.dump();}
    void queue(std::string text,std::vector<Arc::AI::ToolCall> calls={},Arc::AI::FinishReason reason=Arc::AI::FinishReason::Stop) {
        REQUIRE(mock->enqueueScript({{{Arc::AI::Milliseconds{100},Arc::AI::TextDelta{std::move(text)}},
            {Arc::AI::Milliseconds{100},Arc::AI::MockCompletion{reason,{10,10},std::move(calls)}}}}));
    }
    void proposal(std::string body) {queue("",{{"call-1","propose_editor_plan",std::move(body)}},Arc::AI::FinishReason::ToolCalls);}
    void send() {
        REQUIRE(session.sendReviewed(project,services,assets));session.tick(project,services,assets);
        CHECK_FALSE(session.plan());now+=Arc::AI::Milliseconds{100};session.tick(project,services,assets);
    }
};
}

TEST_CASE("Assistant native schema is strict and manual versus automatic differs only in tool choice", "[editor-ai][native-tools]")
{
    using namespace Arc;using namespace Editor::Assistant;
    for(auto format:{AI::OutputFormat::Text,AI::OutputFormat::JsonObject,AI::OutputFormat::JsonSchema}) {
        for(auto intent:{RequestIntent::Automatic,RequestIntent::Edit}) {
            NativeFixture f(format);REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"重命名",1024,AI::Milliseconds{30000},false,{},false,intent));
            CHECK(f.session.usesNativeTools());CHECK(f.session.requestFormat()==AI::OutputFormat::Text);CHECK(f.session.configuredEditFormat()==format);
            f.proposal(f.planBody());f.send();REQUIRE(f.provider->requests.size()==1);const auto& request=f.provider->requests[0];
            CHECK(request.requireToolCall==(intent==RequestIntent::Edit));REQUIRE(request.tools.size()==1);CHECK(request.tools[0].strict);
            CHECK(request.messages.front().text.find("JSON only:")==std::string::npos);
            CHECK_FALSE(AI::validateRequest(request));CHECK(request.outputSchema.empty());
            const auto schema=PlanJson::parse(request.tools[0].parameters);CHECK(schema["additionalProperties"]==false);
            CHECK(schema["properties"].size()==3);CHECK_FALSE(schema["properties"].contains("intent"));
            REQUIRE(f.session.state()==SessionState::Preview);CHECK_FALSE(f.services.isDirty());
            CHECK(f.session.apply(f.project,f.services,false).code==PlanError::ConfirmationRequired);
            REQUIRE(f.session.apply(f.project,f.services,true).code==PlanError::None);REQUIRE(f.services.undo());REQUIRE(f.services.redo());
        }
    }
}

TEST_CASE("Assistant native automatic chat never interprets text JSON or removed editing fences", "[editor-ai][native-tools]")
{
    using namespace Arc;using namespace Editor::Assistant;
    NativeFixture f;const auto before=Scene::SceneSerializer::serialize(f.services.editScene());
    for(const auto& text:std::vector<std::string>{"我沿 +X 复制了十份，仅作说明。", "{", f.planBody(),
            "```arc-edit\n"+f.planBody()+"\n```",decisionBody("edit",PlanJson::array({f.rename()})).dump()}) {
        REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"你怎么做的"));f.queue(text);f.send();
        CHECK(f.session.state()==SessionState::Explained);CHECK(f.session.intent()==RequestIntent::Chat);CHECK(f.session.replyText()==text);
        CHECK_FALSE(f.session.plan());CHECK(f.session.apply(f.project,f.services,true).code==PlanError::InvalidState);
        CHECK(Scene::SceneSerializer::serialize(f.services.editScene())==before);CHECK(f.services.commandHistory().undoCount()==0);
    }
}

TEST_CASE("Assistant native host rejects missing calls wrong tools extra calls truncation and unshared references", "[editor-ai][native-tools]")
{
    using namespace Arc;using namespace Editor::Assistant;
    for(int scenario=0;scenario<7;++scenario) {
        CAPTURE(scenario);NativeFixture f;const auto privateEntity=f.services.editScene().createEntity("Private");
        const auto before=Scene::SceneSerializer::serialize(f.services.editScene());
        REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"编辑",1024,AI::Milliseconds{30000},false,{},false,RequestIntent::Edit));
        std::vector<AI::ToolCall> calls={{"call-1","propose_editor_plan",f.planBody()}};auto reason=AI::FinishReason::ToolCalls;
        switch(scenario) {
        case 0:calls.clear();reason=AI::FinishReason::Stop;break;
        case 1:calls[0].name="execute";break;
        case 2:calls.push_back(calls[0]);break;
        case 3:reason=AI::FinishReason::OutputLimit;break;
        case 4:{auto body=PlanJson::parse(calls[0].arguments);body["commands"][0]["entity"]=privateEntity.id.toString();calls[0].arguments=body.dump();break;}
        case 5:calls[0].arguments="{";break;
        case 6:calls[0].id.clear();break;
        }
        f.queue("说明",calls,reason);f.send();CHECK(f.session.state()==SessionState::Failed);CHECK_FALSE(f.session.plan());
        CHECK(Scene::SceneSerializer::serialize(f.services.editScene())==before);CHECK(f.services.commandHistory().undoCount()==0);
    }
}

TEST_CASE("Assistant native duplicate ten followed by explanations never requires chat JSON", "[editor-ai][native-tools]")
{
    using namespace Arc;using namespace Editor::Assistant;
    NativeFixture f;f.scope.includeSubtrees=true;auto duplicate=copyPlan(f,10);duplicate["step"]=PlanJson::array({1,0,0});
    REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"把这个复制10个到右面依次紧挨着"));
    f.proposal(PlanJson{{"version",1},{"commands",PlanJson::array({duplicate})},{"explanation","向右复制十份"}}.dump());f.send();
    REQUIRE(f.session.state()==SessionState::Preview);REQUIRE(f.session.apply(f.project,f.services,true).code==PlanError::None);
    CHECK(f.services.editScene().entityCount()==11);const auto before=Scene::SceneSerializer::serialize(f.services.editScene());
    for(auto prompt:{"你怎么做的","你刚才是怎么做的","为什么判断为聊天"}) {
        REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,prompt,2048,AI::Milliseconds{30000},true));
        f.queue("之前沿 +X 复制了十份；这次只是解释。\n**无需编辑**。");f.send();CHECK(f.session.state()==SessionState::Explained);
        CHECK(Scene::SceneSerializer::serialize(f.services.editScene())==before);
    }
    REQUIRE(f.services.undo());CHECK(f.services.editScene().entityCount()==1);REQUIRE(f.services.redo());CHECK(f.services.editScene().entityCount()==11);
}

TEST_CASE("Assistant native correction remains required reviewed bounded and separate from application", "[editor-ai][native-tools]")
{
    using namespace Arc;using namespace Editor::Assistant;NativeFixture f;
    REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"重命名",1024,AI::Milliseconds{30000},false,{},false,RequestIntent::Edit,1));
    auto body=PlanJson::parse(f.planBody());body.erase("version");f.proposal(body.dump());f.send();
    REQUIRE(f.session.canReviewCorrection());REQUIRE(f.session.reviewCorrection(f.project,f.services,f.assets));CHECK(f.provider->requests.size()==1);
    f.proposal(f.planBody());f.send();CHECK(f.provider->requests.back().requireToolCall);CHECK(f.session.correctionAttempts()==1);
    REQUIRE(f.session.state()==SessionState::Preview);CHECK_FALSE(f.services.isDirty());
    REQUIRE(f.session.apply(f.project,f.services,true).code==PlanError::None);
}

TEST_CASE("Assistant native unsupported capability never downgrades and errors explain without tools", "[editor-ai][native-tools]")
{
    using namespace Arc;using namespace Editor::Assistant;NativeFixture f;f.provider->supported=false;
    REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"编辑"));CHECK_FALSE(f.session.sendReviewed(f.project,f.services,f.assets));
    CHECK(f.provider->requests.empty());REQUIRE(f.session.latestFailure());
    REQUIRE(f.session.reviewFailure(f.project,f.services,f.assets));CHECK_FALSE(f.session.usesNativeTools());
    f.queue("服务未声明严格工具调用支持，这次没有修改场景。");f.send();CHECK(f.session.state()==SessionState::Explained);
    REQUIRE(f.provider->requests.size()==1);CHECK(f.provider->requests[0].tools.empty());CHECK_FALSE(f.session.plan());
}

TEST_CASE("Assistant native cancellation and stale context discard complete proposals", "[editor-ai][native-tools]")
{
    using namespace Arc;using namespace Editor::Assistant;
    for(bool cancel:{false,true}) {
        NativeFixture f;REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"编辑"));f.proposal(f.planBody());
        REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));f.session.tick(f.project,f.services,f.assets);
        if(cancel)f.session.cancel();else f.services.editScene().setEntityName(f.entity,"Changed");
        f.now+=AI::Milliseconds{100};f.session.tick(f.project,f.services,f.assets);
        CHECK_FALSE(f.session.plan());CHECK_FALSE(f.services.isDirty());CHECK(f.services.commandHistory().undoCount()==0);
    }
}
