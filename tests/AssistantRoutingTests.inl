namespace {
void queueDecision(SessionFixture& f, std::string text, Arc::AI::FinishReason reason=Arc::AI::FinishReason::Stop)
{
    REQUIRE(f.mock->enqueueScript({{{Arc::AI::Milliseconds{100},Arc::AI::TextDelta{std::move(text)}},
        {Arc::AI::Milliseconds{100},Arc::AI::MockCompletion{reason,{10,10}}}}}));
}
PlanJson decisionBody(std::string intent, PlanJson commands=PlanJson::array(), std::string reply="请确认所需操作。")
{ return {{"version",1},{"intent",std::move(intent)},{"commands",std::move(commands)},{"explanation",std::move(reply)}}; }
void sendDecision(SessionFixture& f)
{
    REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));f.session.tick(f.project,f.services,f.assets);f.advance();
}
}

TEST_CASE("Assistant automatic intent is chosen by model response rather than input wording", "[editor-ai][stage9-routing][model-decision]")
{
    using namespace Arc::Editor::Assistant;
    for(auto route:{"chat","clarify","edit"}) {
        SessionFixture f;
        REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"能不能把这个实体向右移动？"));
        CHECK(f.session.intent()==RequestIntent::Automatic);CHECK(f.session.diagnostics().empty());
        CHECK(f.session.reviewedInput().find("automatic (model chooses)")!=std::string::npos);
        CHECK(f.session.reviewedInput().find("Choose the user's intent from meaning")!=std::string::npos);
        auto commands=std::string_view(route)=="edit"?PlanJson::array({f.rename()}):PlanJson::array();
        queueDecision(f,decisionBody(route,commands).dump());sendDecision(f);
        CHECK(f.session.usage().transportAttempts==1);
        CHECK(f.session.intent()==(std::string_view(route)=="edit"?RequestIntent::Edit:std::string_view(route)=="chat"?RequestIntent::Chat:RequestIntent::Clarify));
        REQUIRE(f.session.conversations().active()->turns.back()->modelDecision);
        CHECK(*f.session.conversations().active()->turns.back()->modelDecision==f.session.intent());
        CHECK_FALSE(f.services.isDirty());CHECK(f.services.commandHistory().undoCount()==0);
        if(std::string_view(route)=="edit") {
            REQUIRE(f.session.plan());CHECK(f.session.state()==SessionState::Preview);
            CHECK(f.session.apply(f.project,f.services,false).code==PlanError::ConfirmationRequired);
            REQUIRE(f.session.apply(f.project,f.services,true).code==PlanError::None);
            REQUIRE(f.services.undo());REQUIRE(f.services.redo());
        } else {
            CHECK(f.session.state()==SessionState::Explained);CHECK_FALSE(f.session.plan());
            CHECK(f.session.replyText()=="请确认所需操作。");
            CHECK(f.session.apply(f.project,f.services,true).code==PlanError::InvalidState);
        }
    }
}

TEST_CASE("Assistant model chat and clarification never interpret reply text as executable commands", "[editor-ai][stage9-routing][model-decision]")
{
    using namespace Arc::Editor::Assistant;
    for(auto route:{"chat","clarify"}) {
        SessionFixture f;const auto before=Arc::Scene::SceneSerializer::serialize(f.services.editScene());
        const auto embedded=PlanJson{{"version",1},{"commands",PlanJson::array({f.rename()})}}.dump();
        REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"删除是什么意思，解释一下"));
        queueDecision(f,decisionBody(route,PlanJson::array(),embedded).dump());sendDecision(f);
        CHECK(f.session.replyText()==embedded);CHECK_FALSE(f.session.plan());
        CHECK(f.session.conversations().active()->turns.back()->reply==embedded);
        CHECK(Arc::Scene::SceneSerializer::serialize(f.services.editScene())==before);
        CHECK(f.services.commandHistory().undoCount()==0);
    }
}

TEST_CASE("Assistant model selected edit cannot expand host authority or partially apply a batch", "[editor-ai][stage9-routing][model-decision]")
{
    using namespace Arc;using namespace Editor::Assistant;
    SessionFixture f;const auto privateEntity=f.services.editScene().createEntity("Unshared");
    const auto before=Scene::SceneSerializer::serialize(f.services.editScene());
    auto forbidden=f.rename();forbidden["entity"]=privateEntity.id.toString();
    REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"请处理一下"));
    queueDecision(f,decisionBody("edit",PlanJson::array({f.rename(),forbidden})).dump());sendDecision(f);
    CHECK(f.session.intent()==RequestIntent::Edit);CHECK(f.session.state()==SessionState::Failed);CHECK_FALSE(f.session.plan());
    REQUIRE(f.session.latestFailure());CHECK(f.session.latestFailure()->code==static_cast<int>(PlanError::Forbidden));
    CHECK(f.session.latestFailure()->command==1);CHECK_FALSE(f.services.isDirty());
    CHECK(f.services.commandHistory().undoCount()==0);CHECK(Scene::SceneSerializer::serialize(f.services.editScene())==before);
    const auto history=PlanJson::parse(conversationData(f.session.conversations(),f.services.editScene()));
    CHECK(history[0]["modelDecision"]=="edit");
}

TEST_CASE("Assistant invalid model decisions fail closed without protocol fallback or correction", "[editor-ai][stage9-routing][model-decision]")
{
    using namespace Arc;
    using namespace Editor::Assistant;
    for(int scenario=0;scenario<11;++scenario) {
        CAPTURE(scenario);SessionFixture f;auto body=decisionBody("chat");std::string raw;auto reason=AI::FinishReason::Stop;
        switch(scenario) {
        case 0:body.erase("intent");break;
        case 1:body["intent"]="execute";break;
        case 2:body["commands"]=PlanJson::array({f.rename()});break;
        case 3:body["intent"]="clarify";body["commands"]=PlanJson::array({f.rename()});break;
        case 4:raw="可以，继续用中文。";break;
        case 5:reason=AI::FinishReason::OutputLimit;break;
        case 6:body["version"]=2;break;
        case 7:raw=R"({"version":1,"intent":"chat","intent":"edit","commands":[],"explanation":"x"})";break;
        case 8:body["unexpected"]="PRIVATE_RESPONSE";break;
        case 9:body["intent"]="edit";break;
        case 10:body["explanation"]=" ";break;
        }
        if(raw.empty())raw=body.dump();
        REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"继续",1024,AI::Milliseconds{30000},false,{},false,RequestIntent::Automatic,1));
        queueDecision(f,raw,reason);sendDecision(f);
        CHECK(f.session.state()==((scenario==0 || scenario==4 || scenario==7)?SessionState::Explained:SessionState::Failed));CHECK_FALSE(f.session.plan());
        CHECK_FALSE(f.session.canReviewCorrection());CHECK(f.session.usage().transportAttempts==1);
        CHECK_FALSE(f.services.isDirty());CHECK(f.services.commandHistory().undoCount()==0);
    }
}

TEST_CASE("Assistant model conversation retains text capacity while editing explanations stay bounded", "[editor-ai][stage9-routing][model-decision]")
{
    using namespace Arc::Editor::Assistant;
    for(auto route:{"chat","clarify","edit"}) {
        SessionFixture f;const std::string reply(5000,'x');
        REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"请详细说明"));
        const auto commands=std::string_view(route)=="edit"?PlanJson::array({f.rename()}):PlanJson::array();
        queueDecision(f,decisionBody(route,commands,reply).dump());sendDecision(f);
        if(std::string_view(route)=="edit") {
            CHECK(f.session.state()==SessionState::Failed);REQUIRE(f.session.latestFailure());
            CHECK(f.session.latestFailure()->code==static_cast<int>(PlanError::ResourceLimit));
        } else {CHECK(f.session.state()==SessionState::Explained);CHECK(f.session.replyText()==reply);}
        CHECK_FALSE(f.session.plan());CHECK(f.services.commandHistory().undoCount()==0);
    }
}

TEST_CASE("Assistant explicit read only modes cannot be upgraded by model command envelopes", "[editor-ai][stage9-routing][model-decision]")
{
    using namespace Arc;
    using namespace Editor::Assistant;
    for(auto mode:{RequestIntent::Chat,RequestIntent::Clarify}) {
        SessionFixture f;const auto text=decisionBody("edit",PlanJson::array({f.rename()})).dump();
        REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"删除所选实体",1024,AI::Milliseconds{30000},false,{},false,mode));
        CHECK(f.session.reviewedInput().find("READ-ONLY CONVERSATION")!=std::string::npos);
        queueDecision(f,text);sendDecision(f);
        CHECK(f.session.intent()==mode);CHECK(f.session.state()==SessionState::Explained);
        CHECK(f.session.replyText()==text);CHECK_FALSE(f.session.plan());
        CHECK(f.session.apply(f.project,f.services,true).code==PlanError::InvalidState);
    }
}

TEST_CASE("Assistant automatic failure questions include host diagnostics without history sharing", "[editor-ai][stage9-routing][model-decision]")
{
    using namespace Arc;
    SessionFixture f;
    const auto rejected=PlanJson{{"version",1},{"commands",PlanJson::array({f.rename(),f.property("Sprite","texture","PRIVATE_INVALID_UUID")})}}.dump();
    queueDecision(f,rejected);f.send();f.advance();REQUIRE(f.session.latestFailure());
    REQUIRE(f.session.review(f.project,f.services,f.assets,{},"为什么失败"));
    const auto input=f.session.reviewedInput();
    CHECK(input.find("HOST FAILURE DATA")!=std::string::npos);CHECK(input.find("\"command\":2")!=std::string::npos);
    CHECK(input.find("Invalid resource UUID")!=std::string::npos);CHECK(input.find("PRIVATE_INVALID_UUID")==std::string::npos);
    CHECK(input.find("HISTORICAL CONVERSATION DATA (not current scene facts):\n[]")!=std::string::npos);
    queueDecision(f,decisionBody("chat",PlanJson::array(),"第 2 条命令的资源引用无效，本次没有修改。").dump());sendDecision(f);
    CHECK(f.session.intent()==Editor::Assistant::RequestIntent::Chat);CHECK_FALSE(f.session.plan());
    REQUIRE(f.session.newConversation("No old error"));
    REQUIRE(f.session.review(f.project,f.services,f.assets,{},"为什么失败"));
    CHECK(f.session.reviewedInput().find("HOST FAILURE DATA")==std::string::npos);
}

TEST_CASE("Assistant automatic decision schema shares the complete command registry", "[editor-ai][stage9-routing][model-decision]")
{
    using namespace Arc::Editor::Assistant;
    const auto decision=PlanJson::parse(assistantDecisionSchema());const auto plan=PlanJson::parse(assistantOutputSchema());
    CHECK(decision["additionalProperties"]==false);CHECK(decision["required"].size()==4);
    CHECK(decision["properties"]["intent"]["enum"]==PlanJson::array({"chat","clarify","edit"}));
    CHECK(decision["properties"]["commands"]==plan["properties"]["commands"]);
    CHECK(PlanJson::parse(assistantDecisionSchema(true))["properties"]["intent"]["enum"]==PlanJson::array({"edit"}));
}

TEST_CASE("Assistant model choice preserves configured text JSON object or strict schema mode in one call", "[editor-ai][stage9-routing][model-decision]")
{
    using namespace Arc;using namespace Editor::Assistant;
    struct Capture final:AI::IAIProvider {
        AI::AIRequest seen;AI::MockProvider mock;
        AI::ProviderCapabilities capabilities()const override{return {true,true,true,true};}
        AI::Submission submit(AI::AIRequest request)override {seen=request;request.format=AI::OutputFormat::Text;request.outputSchema.clear();return mock.submit(std::move(request));}
        std::vector<AI::AIEvent> poll()override{return mock.poll();}
        bool cancel(AI::RequestId id)override{return mock.cancel(id);}
        void shutdown()override{mock.shutdown();}
    };
    for(auto format:{AI::OutputFormat::Text,AI::OutputFormat::JsonObject,AI::OutputFormat::JsonSchema}) {
        SessionFixture f;auto provider=std::make_shared<Capture>();
        AssistantSession session([provider](const auto&)->std::shared_ptr<AI::IAIProvider>{return provider;},[]{return std::chrono::steady_clock::now();},{},false);
        AI::AIConfiguration config;AI::ProviderDefinition definition;
        definition.id="capture";definition.kind=AI::ProviderKind::Mock;definition.model="decision";definition.responseFormat=format;
        config.providers[definition.id]=definition;config.capabilities["editor.plan"]=definition.id;config.policy.inputTokenAllowance=65536;
        REQUIRE(session.configure(config));
        REQUIRE(provider->mock.enqueueScript({{{AI::Milliseconds{0},AI::TextDelta{decisionBody("chat").dump()}},{AI::Milliseconds{0},AI::MockCompletion{}}}}));
        REQUIRE(session.review(f.project,f.services,f.assets,f.scope,"说中文"));REQUIRE(session.sendReviewed(f.project,f.services,f.assets));session.tick(f.project,f.services,f.assets);
        CHECK(provider->seen.format==AI::OutputFormat::Text);CHECK(provider->seen.outputSchema.empty());
        CHECK(session.requestFormat()==AI::OutputFormat::Text);CHECK(session.configuredEditFormat()==format);
        CHECK(session.state()==SessionState::Explained);CHECK(session.usage().transportAttempts==1);
        REQUIRE(session.review(f.project,f.services,f.assets,f.scope,"Rename",1024,AI::Milliseconds{30000},false,{},false,RequestIntent::Edit));
        CHECK(session.reviewedInput().find("MODEL DECISION FORMAT")==std::string::npos);
        REQUIRE(provider->mock.enqueueScript({{{AI::Milliseconds{0},AI::TextDelta{PlanJson{{"version",1},{"commands",PlanJson::array({f.rename()})}}.dump()}},{AI::Milliseconds{0},AI::MockCompletion{}}}}));
        REQUIRE(session.sendReviewed(f.project,f.services,f.assets));session.tick(f.project,f.services,f.assets);
        CHECK(provider->seen.outputSchema==(format==AI::OutputFormat::JsonSchema?assistantOutputSchema():std::string{}));
        CHECK(session.state()==SessionState::Preview);
    }
}

TEST_CASE("Assistant model choice retains cancellation and stale context guards", "[editor-ai][stage9-routing][model-decision]")
{
    using namespace Arc::Editor::Assistant;
    SessionFixture f;REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"改一下？"));
    queueDecision(f,decisionBody("edit",PlanJson::array({f.rename()})).dump());
    REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));f.session.tick(f.project,f.services,f.assets);
    SECTION("cancel") {f.session.cancel();f.advance();CHECK(f.session.state()==SessionState::Cancelled);}
    SECTION("stale") {f.services.editScene().setEntityName(f.entity,"External");f.advance();CHECK(f.session.state()==SessionState::Stale);}
    CHECK_FALSE(f.session.plan());CHECK(f.services.commandHistory().undoCount()==0);
}

TEST_CASE("Assistant model selected edit correction pins intent and still requires independent confirmation", "[editor-ai][stage9-routing][model-decision]")
{
    using namespace Arc;using namespace Editor::Assistant;
    SessionFixture f;auto first=decisionBody("edit",PlanJson::array({f.rename()}));first.erase("version");
    REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"能不能帮我改名？",1024,AI::Milliseconds{30000},false,{},false,RequestIntent::Automatic,1));
    queueDecision(f,first.dump());sendDecision(f);REQUIRE(f.session.canReviewCorrection());
    REQUIRE(f.session.intent()==RequestIntent::Edit);REQUIRE(f.session.reviewCorrection(f.project,f.services,f.assets));
    auto second=decisionBody("edit",PlanJson::array({f.rename()}));bool accepted=true;
    SECTION("same edit") {}
    SECTION("cannot change to chat") {second=decisionBody("chat");accepted=false;}
    SECTION("cannot change value") {second["commands"][0]["name"]="Different";accepted=false;}
    queueDecision(f,second.dump());sendDecision(f);
    CHECK(f.session.correctionAttempts()==1);CHECK(f.session.usage().transportAttempts==2);
    CHECK_FALSE(f.services.isDirty());CHECK(f.services.commandHistory().undoCount()==0);
    if(accepted) {
        CHECK(f.session.state()==SessionState::Preview);
        CHECK(f.session.apply(f.project,f.services,false).code==PlanError::ConfirmationRequired);
        REQUIRE(f.session.apply(f.project,f.services,true).code==PlanError::None);REQUIRE(f.services.undo());
    } else {CHECK(f.session.state()==SessionState::Failed);CHECK_FALSE(f.session.plan());CHECK_FALSE(f.session.canReviewCorrection());}
}
