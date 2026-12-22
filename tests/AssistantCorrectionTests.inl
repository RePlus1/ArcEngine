namespace {
struct CorrectionFixture : SessionFixture {
    void queue(std::string text, Arc::AI::FinishReason reason=Arc::AI::FinishReason::Stop) {
        REQUIRE(mock->enqueueScript({{{Arc::AI::Milliseconds{100},Arc::AI::TextDelta{std::move(text)}},
            {Arc::AI::Milliseconds{100},Arc::AI::MockCompletion{reason,{10,10}}}}}));
    }
    void start(std::string text, unsigned corrections=1) {
        queue(std::move(text));
        REQUIRE(session.review(project,services,assets,scope,"Rename the shared entity",1024,
            Arc::AI::Milliseconds{30000},false,{},false,Arc::Editor::Assistant::RequestIntent::Edit,corrections));
        REQUIRE(session.sendReviewed(project,services,assets));session.tick(project,services,assets);advance();
    }
    void correct(std::string text) {
        REQUIRE(session.reviewCorrection(project,services,assets));queue(std::move(text));
        REQUIRE(session.sendReviewed(project,services,assets));session.tick(project,services,assets);advance();
    }
    std::string missingVersion() {return PlanJson{{"commands",PlanJson::array({rename()})}}.dump();}
    std::string valid() {return PlanJson{{"version",1},{"commands",PlanJson::array({rename()})}}.dump();}
};
}

TEST_CASE("Assistant format correction defaults off and requires separate request review", "[editor-ai][stage9-correction]")
{
    using namespace Arc::Editor::Assistant;
    CorrectionFixture f;
    SECTION("disabled") {
        f.start(f.missingVersion(),0);CHECK_FALSE(f.session.canReviewCorrection());
        CHECK_FALSE(f.session.reviewCorrection(f.project,f.services,f.assets));
    }
    SECTION("enabled but not sent automatically") {
        f.start(f.missingVersion());REQUIRE(f.session.canReviewCorrection());
        CHECK(f.session.correctionAttempts()==0);CHECK(f.session.usage().transportAttempts==1);
        REQUIRE(f.session.reviewCorrection(f.project,f.services,f.assets));
        CHECK(f.session.state()==SessionState::Reviewed);
        CHECK(f.session.reviewedInput().find("additional_request=1 (review before sending)")!=std::string::npos);
        CHECK(f.session.reviewedInput().find("Missing required fields: version")!=std::string::npos);
        CHECK(f.session.reviewedInput().find("max_format_corrections=1")!=std::string::npos);
        CHECK(f.session.usage().transportAttempts==1);
    }
    CHECK_FALSE(f.services.isDirty());CHECK(f.services.commandHistory().undoCount()==0);
}

TEST_CASE("Assistant corrected plan remains behind independent preview and Undo Redo", "[editor-ai][stage9-correction]")
{
    using namespace Arc::Editor::Assistant;
    CorrectionFixture f;f.start(f.missingVersion());f.correct(f.valid());
    REQUIRE(f.session.state()==SessionState::Preview);REQUIRE(f.session.plan());
    CHECK(f.session.correctionAttempts()==1);CHECK(f.session.usage().transportAttempts==2);
    REQUIRE(f.session.conversations().active()->turns.size()==1);
    const auto& turn=*f.session.conversations().active()->turns.back();
    CHECK(turn.correctionRequests==1);REQUIRE(turn.correctionSourceFailure);CHECK_FALSE(turn.failure);
    CHECK_FALSE(f.services.isDirty());CHECK(f.services.commandHistory().undoCount()==0);
    CHECK(f.session.apply(f.project,f.services,false).code==PlanError::ConfirmationRequired);
    REQUIRE(f.session.apply(f.project,f.services,true).code==PlanError::None);
    CHECK(f.services.editScene().entityName(f.entity)=="After");
    REQUIRE(f.services.undo());CHECK(f.services.editScene().entityName(f.entity)=="Before");
    REQUIRE(f.services.redo());CHECK(f.services.editScene().entityName(f.entity)=="After");
    const auto history=PlanJson::parse(conversationData(f.session.conversations(),f.services.editScene()));
    CHECK(history[0]["correctionRequests"]==1);CHECK(history[0].contains("correctionSourceFailure"));
}

TEST_CASE("Assistant structural repair supports local identifiers and uniquely matched unknown command names", "[editor-ai][stage9-correction]")
{
    using namespace Arc::Editor::Assistant;
    CorrectionFixture f;
    auto command=f.rename();
    SECTION("unknown rename name") {command["id"]="rename_selected_entity";}
    SECTION("missing local identifier") {command={{"id","entity.create"},{"name","New"}};}
    SECTION("unknown script proposal") {command={{"id","script.create"},{"path","Assets/Scripts/Repair.lua"},{"text","return {}"}};}
    const auto original=PlanJson{{"version",1},{"commands",PlanJson::array({command})}}.dump();
    Arc::AI::AIResponse response;response.text=original;
    const auto failed=f.raw(original);REQUIRE_FALSE(failed);
    const auto expected=preparePlanCorrection(response,failed.diagnostic,f.context(),f.project,f.services,f.assets);REQUIRE(expected);
    f.start(original);REQUIRE(f.session.canReviewCorrection());f.correct(*expected);
    CHECK(f.session.state()==SessionState::Preview);CHECK_FALSE(f.services.isDirty());
    CHECK_FALSE(std::filesystem::exists(f.project.scriptsPath()/"Repair.lua"));
}

TEST_CASE("Assistant never offers correction for forbidden semantic or ambiguous batches", "[editor-ai][stage9-correction]")
{
    CorrectionFixture f;auto command=f.rename();PlanJson envelope;
    SECTION("missing target") {command.erase("entity");}
    SECTION("unknown target") {command["entity"]=Arc::Core::Uuid::generate().toString();}
    SECTION("unshared entity hidden by missing version") {
        const auto privateEntity=f.services.editScene().createEntity("Private");command["entity"]=privateEntity.id.toString();
    }
    SECTION("later semantic failure hidden by missing version") {
        auto second=f.rename();second["entity"]=Arc::Core::Uuid::generate().toString();
        envelope={{"commands",PlanJson::array({command,second})}};
    }
    SECTION("ambiguous operation") {command={{"id","invented"},{"entities",PlanJson::array({f.entity.id.toString()})},{"component","Sprite"}};}
    SECTION("wrong existing version") {envelope={{"version",2},{"commands",PlanJson::array({command})}};}
    SECTION("invalid property value") {command=f.property("Transform","translation3D",PlanJson::array({1,2}));}
    SECTION("Lua syntax error") {command={{"id","script.propose"},{"path","Assets/Scripts/Bad.lua"},{"text","return {"}};}
    SECTION("missing local ID must not rescue an unresolved reference") {
        command={{"id","entity.create"},{"name","New"}};
        auto second=f.rename();second["entity"]="format_repair_0";
        envelope={{"version",1},{"commands",PlanJson::array({command,second})}};
    }
    if(envelope.is_null())envelope={{"commands",PlanJson::array({command})}};
    f.start(envelope.dump());CHECK_FALSE(f.session.canReviewCorrection());
    CHECK(f.session.usage().transportAttempts==1);CHECK_FALSE(f.session.plan());
    CHECK(f.services.commandHistory().undoCount()==0);
}

TEST_CASE("Assistant correction cannot change references operations or repeat after failure", "[editor-ai][stage9-correction]")
{
    using namespace Arc::Editor::Assistant;
    CorrectionFixture f;f.start(f.missingVersion());auto corrected=PlanJson::parse(f.valid());
    SECTION("changes a value") {corrected["commands"][0]["name"]="Different";}
    SECTION("guesses another reference") {corrected["commands"][0]["entity"]=Arc::Core::Uuid::generate().toString();}
    SECTION("adds an operation") {corrected["commands"].push_back(f.rename());}
    SECTION("still missing version") {corrected.erase("version");}
    f.correct(corrected.dump());CHECK(f.session.state()==SessionState::Failed);CHECK_FALSE(f.session.plan());
    CHECK_FALSE(f.session.canReviewCorrection());CHECK_FALSE(f.session.reviewCorrection(f.project,f.services,f.assets));
    CHECK(f.session.correctionAttempts()==1);CHECK(f.session.usage().transportAttempts==2);
    CHECK_FALSE(f.services.isDirty());CHECK(f.services.commandHistory().undoCount()==0);
}

TEST_CASE("Assistant correction cancellation and stale context discard all pending results", "[editor-ai][stage9-correction]")
{
    using namespace Arc::Editor::Assistant;
    CorrectionFixture f;f.start(f.missingVersion());REQUIRE(f.session.reviewCorrection(f.project,f.services,f.assets));
    SECTION("cancel before send") {f.session.cancel();CHECK(f.session.state()==SessionState::Cancelled);}
    SECTION("context changes before send") {
        f.services.editScene().setEntityName(f.entity,"User edit");
        CHECK_FALSE(f.session.sendReviewed(f.project,f.services,f.assets));CHECK(f.session.state()==SessionState::Stale);
    }
    SECTION("cancel in flight") {
        f.queue(f.valid());REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));
        f.session.tick(f.project,f.services,f.assets);f.session.cancel();f.advance();
        CHECK(f.session.state()==SessionState::Cancelled);
    }
    SECTION("switch conversation") {REQUIRE(f.session.newConversation("Other"));f.advance();CHECK_FALSE(f.session.latestFailure());}
    CHECK_FALSE(f.session.plan());CHECK(f.services.commandHistory().undoCount()==0);
    CHECK_FALSE(f.session.canReviewCorrection());
}

TEST_CASE("Assistant correction obeys existing project budget without increasing allowances", "[editor-ai][stage9-correction]")
{
    CorrectionFixture f;
    Arc::AI::AIConfiguration config;Arc::AI::ProviderDefinition provider;
    provider.id="offline";provider.kind=Arc::AI::ProviderKind::Mock;provider.model="budget";
    config.providers[provider.id]=provider;config.capabilities["editor.plan"]=provider.id;
    config.policy.inputTokenAllowance=65536;config.policy.maxProjectTokens=66560;
    f.mock=std::make_shared<Arc::AI::MockProvider>([&f]{return f.now;});
    REQUIRE(f.session.configure(config));f.start(f.missingVersion());
    REQUIRE(f.session.canReviewCorrection());REQUIRE(f.session.reviewCorrection(f.project,f.services,f.assets));
    // The first result reports 20 tokens; the next reservation exceeds the
    // original 65536+1024 ceiling. No transport or automatic budget increase.
    REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));
    f.session.tick(f.project,f.services,f.assets);
    CHECK(f.session.state()==Arc::Editor::Assistant::SessionState::Failed);
    CHECK(f.session.correctionAttempts()==1);CHECK_FALSE(f.session.canReviewCorrection());
    CHECK(f.session.usage().transportAttempts==1);CHECK_FALSE(f.session.plan());
    CHECK(f.services.commandHistory().undoCount()==0);
}

TEST_CASE("Assistant truncation invalid JSON and chat cannot start format correction", "[editor-ai][stage9-correction]")
{
    CorrectionFixture f;std::string body="{";auto reason=Arc::AI::FinishReason::Stop;
    SECTION("invalid JSON") {}
    SECTION("truncated") {body=f.missingVersion();reason=Arc::AI::FinishReason::OutputLimit;}
    SECTION("chat") {
        REQUIRE(f.session.review(f.project,f.services,f.assets,{},"说中文",1024,Arc::AI::Milliseconds{30000},false,{},false,
            Arc::Editor::Assistant::RequestIntent::Chat,1));
        f.queue(f.missingVersion());REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));
        f.session.tick(f.project,f.services,f.assets);f.advance();CHECK_FALSE(f.session.canReviewCorrection());return;
    }
    f.queue(body,reason);
    REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"Rename",1024,Arc::AI::Milliseconds{30000},false,{},false,
        Arc::Editor::Assistant::RequestIntent::Edit,1));
    REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));f.session.tick(f.project,f.services,f.assets);f.advance();
    CHECK_FALSE(f.session.canReviewCorrection());CHECK(f.session.usage().transportAttempts==1);
}

TEST_CASE("Assistant correction retains configured response format schema output and timeout", "[editor-ai][stage9-correction]")
{
    using namespace Arc;
    using namespace Editor::Assistant;
    struct Capture final:AI::IAIProvider {
        std::vector<AI::AIRequest> seen;std::shared_ptr<AI::MockProvider> mock;
        AI::ProviderCapabilities capabilities()const override{return {true,true,true,true};}
        AI::Submission submit(AI::AIRequest request)override {
            seen.push_back(request);request.format=AI::OutputFormat::Text;request.outputSchema.clear();return mock->submit(std::move(request));
        }
        std::vector<AI::AIEvent> poll()override{return mock->poll();}
        bool cancel(AI::RequestId id)override{return mock->cancel(id);}
        void shutdown()override{mock->shutdown();}
    };
    for(auto format:{AI::OutputFormat::Text,AI::OutputFormat::JsonObject,AI::OutputFormat::JsonSchema}) {
        CorrectionFixture f;auto provider=std::make_shared<Capture>();provider->mock=f.mock;
        AssistantSession session([provider](const auto&)->std::shared_ptr<AI::IAIProvider>{return provider;},[&f]{return f.now;},{},false);
        AI::AIConfiguration config;AI::ProviderDefinition definition;
        definition.id="capture";definition.kind=AI::ProviderKind::Mock;definition.model="correction";definition.responseFormat=format;
        config.providers[definition.id]=definition;config.capabilities["editor.plan"]=definition.id;config.policy.inputTokenAllowance=65536;
        REQUIRE(session.configure(config));f.queue(f.missingVersion());
        REQUIRE(session.review(f.project,f.services,f.assets,f.scope,"Rename",2048,AI::Milliseconds{5000},false,{},false,RequestIntent::Edit,1));
        REQUIRE(session.sendReviewed(f.project,f.services,f.assets));session.tick(f.project,f.services,f.assets);
        f.now+=AI::Milliseconds{100};session.tick(f.project,f.services,f.assets);
        REQUIRE(session.reviewCorrection(f.project,f.services,f.assets));f.queue(f.valid());
        REQUIRE(session.sendReviewed(f.project,f.services,f.assets));session.tick(f.project,f.services,f.assets);
        f.now+=AI::Milliseconds{100};session.tick(f.project,f.services,f.assets);
        REQUIRE(provider->seen.size()==2);
        CHECK(provider->seen[0].format==format);CHECK(provider->seen[1].format==format);
        CHECK(provider->seen[0].outputSchema==provider->seen[1].outputSchema);
        CHECK(provider->seen[1].timeout==AI::Milliseconds{5000});CHECK(provider->seen[1].maxOutputTokens==2048);
        CHECK_FALSE(provider->seen[1].allowCache);CHECK(session.state()==SessionState::Preview);
    }
}

TEST_CASE("Assistant failed correction transport or timeout cannot cause a third generation", "[editor-ai][stage9-correction]")
{
    using namespace Arc;
    using namespace Editor::Assistant;
    CorrectionFixture f;f.start(f.missingVersion());REQUIRE(f.session.reviewCorrection(f.project,f.services,f.assets));
    SECTION("timeout") {REQUIRE(f.mock->enqueueScript({}));}
    SECTION("provider error") {REQUIRE(f.mock->enqueueScript({{{AI::Milliseconds{100},AI::AIError{AI::ErrorCode::Network,"PRIVATE_PROVIDER_BODY"}}}}));}
    REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));f.session.tick(f.project,f.services,f.assets);f.advance(31000);
    CHECK(f.session.state()==SessionState::Failed);CHECK_FALSE(f.session.canReviewCorrection());
    CHECK(f.session.correctionAttempts()==1);CHECK(f.session.usage().transportAttempts==2);
    CHECK(f.session.status().find("PRIVATE_PROVIDER_BODY")==std::string::npos);
    CHECK_FALSE(f.session.plan());CHECK(f.services.commandHistory().undoCount()==0);
}
