namespace {
std::string recoveryFileBytes(const std::filesystem::path& path)
{
    std::ifstream file(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(file),{}};
}
struct FailureRecoveryFixture : CorrectionFixture {
    std::filesystem::path scriptPath=project.scriptsPath()/"Stable.lua";
    Arc::Core::Uuid script;
    FailureRecoveryFixture() {
        {std::ofstream file(scriptPath,std::ios::binary);file<<"return { stable = true }\r\n";}
        const auto id=assets.registerAsset(Arc::Assets::AssetType::Script,"Scripts/Stable.lua");REQUIRE(id);script=*id;
        scope.assets.push_back(script);REQUIRE(services.selectEntity(entity));
    }
    PlanJson mixedCommands() {
        return PlanJson::array({rename(),PlanJson{{"id","script.propose"},{"script",script.toString()},
            {"text","return { repaired = true }\n"}}});
    }
    std::string mixed(bool version=true) {
        PlanJson value{{"commands",mixedCommands()}};if(version)value["version"]=1;return value.dump();
    }
};
struct FailureSnapshot {
    std::string scene;
    std::map<std::filesystem::path,std::string> files;
    std::vector<Arc::Scene::Entity> selection;
    std::size_t undo=0,redo=0;
    bool dirty=false;
    explicit FailureSnapshot(const FailureRecoveryFixture& f)
        : scene(Arc::Scene::SceneSerializer::serialize(f.services.editScene())),selection(f.services.selectedEntities()),
          undo(f.services.commandHistory().undoCount()),redo(f.services.commandHistory().redoCount()),dirty(f.services.isDirty())
    {
        for(const auto& entry:std::filesystem::recursive_directory_iterator(f.project.root()))
            if(entry.is_regular_file())files[entry.path().lexically_relative(f.project.root())]=recoveryFileBytes(entry.path());
    }
    void unchanged(const FailureRecoveryFixture& f) const {
        const FailureSnapshot after(f);
        CHECK(after.scene==scene);CHECK(after.files==files);CHECK(after.selection==selection);
        CHECK(after.undo==undo);CHECK(after.redo==redo);CHECK(after.dirty==dirty);
    }
};
}

TEST_CASE("Assistant failure matrix preserves scene files selection dirty and existing redo", "[editor-ai][stage9-recovery]")
{
    using namespace Arc;
    using namespace Editor::Assistant;
    for(int scenario=0;scenario<10;++scenario) {
        CAPTURE(scenario);FailureRecoveryFixture f;
        REQUIRE(f.services.executeCommand(std::make_unique<Editor::RenameEntityCommand>(f.entity,"Temporary")));
        REQUIRE(f.services.undo());REQUIRE(f.services.commandHistory().redoCount()==1);
        auto commands=f.mixedCommands();commands.push_back(f.rename("Never"));
        auto body=PlanJson{{"version",1},{"commands",commands}};
        PlanError expected=PlanError::Schema;AI::FinishReason reason=AI::FinishReason::Stop;
        std::string raw;
        switch(scenario) {
        case 0:body["commands"][2]["id"]="invented.rename";expected=PlanError::Forbidden;break;
        case 1:body.erase("version");break;
        case 2:raw="{\"version\":1,\"commands\":[],\"explanation\":\"bad\\q\"}";expected=PlanError::InvalidJson;break;
        case 3:reason=AI::FinishReason::OutputLimit;expected=PlanError::IncompleteResponse;break;
        case 4:raw=" ";expected=PlanError::InvalidJson;break;
        case 5:body["commands"][2]["entity"]=f.services.editScene().createEntity("Private").id.toString();expected=PlanError::Forbidden;break;
        case 6:body["commands"][2].erase("name");break;
        case 7:body["version"]=2;break;
        case 8:raw="{\"version\":1,\"version\":1,\"commands\":[]}";break;
        case 9:body["commands"][1]["text"]="return {";expected=PlanError::InvalidValue;break;
        }
        if(raw.empty())raw=body.dump();const FailureSnapshot before(f);
        f.queue(raw,reason);
        REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"Rename",1024,AI::Milliseconds{30000},false,{},false,RequestIntent::Edit,1));
        REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));f.session.tick(f.project,f.services,f.assets);f.advance();
        REQUIRE(f.session.state()==SessionState::Failed);REQUIRE(f.session.latestFailure());
        CHECK(f.session.latestFailure()->code==static_cast<int>(expected));
        CHECK_FALSE(f.session.plan());CHECK(f.session.usage().transportAttempts==1);
        CHECK(f.session.apply(f.project,f.services,true).code==PlanError::InvalidState);before.unchanged(f);
        if(scenario==0 || scenario==5 || scenario==6) {
            CHECK(f.session.latestFailure()->command==2);
            CHECK(PlanJson::parse(failureData(*f.session.latestFailure()))["command"]==3);
        }
        // A fresh request can recover; the failed turn is never auto-applied.
        f.queue(f.valid());REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"Rename",1024,AI::Milliseconds{30000},false,{},false,RequestIntent::Edit));
        REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));f.session.tick(f.project,f.services,f.assets);f.advance();
        CHECK(f.session.state()==SessionState::Preview);before.unchanged(f);
    }
}

TEST_CASE("Assistant corrected response retains exact failure category and never partially applies", "[editor-ai][stage9-recovery]")
{
    using namespace Arc;
    using namespace Editor::Assistant;
    FailureRecoveryFixture f;const FailureSnapshot before(f);f.start(f.mixed(false));
    REQUIRE(f.session.canReviewCorrection());REQUIRE(f.session.reviewCorrection(f.project,f.services,f.assets));
    std::string body;auto reason=AI::FinishReason::Stop;auto expected=PlanError::Forbidden;
    SECTION("truncated correction") {body=f.mixed();reason=AI::FinishReason::OutputLimit;expected=PlanError::IncompleteResponse;}
    SECTION("bad escaping") {body=R"({"version":1,"commands":[],"explanation":"bad\q"})";expected=PlanError::InvalidJson;}
    SECTION("missing version again") {body=f.mixed(false);expected=PlanError::Schema;}
    SECTION("still unknown command") {auto value=PlanJson::parse(f.mixed());value["commands"][0]["id"]="invented.rename";body=value.dump();}
    SECTION("still unauthorized") {auto value=PlanJson::parse(f.mixed());value["commands"][0]["entity"]=Core::Uuid::generate().toString();body=value.dump();}
    SECTION("empty response") {body="";expected=PlanError::InvalidJson;}
    f.queue(body,reason);REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));
    f.session.tick(f.project,f.services,f.assets);f.advance();
    REQUIRE(f.session.latestFailure());CHECK(f.session.latestFailure()->code==static_cast<int>(expected));
    CHECK(f.session.state()==SessionState::Failed);CHECK_FALSE(f.session.plan());CHECK_FALSE(f.session.canReviewCorrection());
    CHECK_FALSE(f.session.reviewCorrection(f.project,f.services,f.assets));CHECK(f.session.correctionAttempts()==1);
    CHECK(f.session.usage().transportAttempts==2);before.unchanged(f);
}

TEST_CASE("Assistant mixed preview cancel busy and confirmation boundaries leave all files untouched", "[editor-ai][stage9-recovery]")
{
    using namespace Arc::Editor::Assistant;
    FailureRecoveryFixture f;const FailureSnapshot before(f);f.start(f.mixed());
    REQUIRE(f.session.state()==SessionState::Preview);before.unchanged(f);
    CHECK(f.session.apply(f.project,f.services,false).code==PlanError::ConfirmationRequired);before.unchanged(f);
    SECTION("cancel preview") {f.session.cancel();CHECK(f.session.apply(f.project,f.services,true).code==PlanError::InvalidState);}
    SECTION("busy transaction") {
        REQUIRE(f.services.beginTransaction("User operation"));
        CHECK(f.session.apply(f.project,f.services,true).code==PlanError::Busy);
        CHECK(f.session.state()==SessionState::Preview);REQUIRE(f.services.cancelTransaction());
    }
    before.unchanged(f);
}

TEST_CASE("Assistant corrected mixed batch applies as one command and restores exact script bytes", "[editor-ai][stage9-recovery]")
{
    using namespace Arc::Editor::Assistant;
    FailureRecoveryFixture f;const FailureSnapshot before(f);const auto scriptBefore=recoveryFileBytes(f.scriptPath);
    f.start(f.mixed(false));f.correct(f.mixed());REQUIRE(f.session.state()==SessionState::Preview);before.unchanged(f);
    REQUIRE(f.session.apply(f.project,f.services,true).code==PlanError::None);
    CHECK(f.services.commandHistory().undoCount()==before.undo+1);CHECK(f.services.editScene().entityName(f.entity)=="After");
    CHECK(recoveryFileBytes(f.scriptPath)=="return { repaired = true }\n");
    CHECK(f.session.apply(f.project,f.services,true).code==PlanError::InvalidState);
    REQUIRE(f.services.undo());CHECK(recoveryFileBytes(f.scriptPath)==scriptBefore);
    CHECK(Arc::Scene::SceneSerializer::serialize(f.services.editScene())==before.scene);
    CHECK(f.services.selectedEntities()==before.selection);CHECK(f.services.commandHistory().redoCount()==1);
    REQUIRE(f.services.redo());CHECK(recoveryFileBytes(f.scriptPath)=="return { repaired = true }\n");
    CHECK(f.services.editScene().entityName(f.entity)=="After");
    REQUIRE(f.services.undo());CHECK(recoveryFileBytes(f.scriptPath)==scriptBefore);
}

TEST_CASE("Assistant partial streamed mixed plan cancellation and replacement never leak an old plan", "[editor-ai][stage9-recovery]")
{
    using namespace Arc;
    using namespace Editor::Assistant;
    FailureRecoveryFixture f;const FailureSnapshot before(f);
    REQUIRE(f.mock->enqueueScript({{{AI::Milliseconds{100},AI::TextDelta{f.mixed()}},
        {AI::Milliseconds{300},AI::MockCompletion{}}}}));
    REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"Rename",1024,AI::Milliseconds{30000},false,{},false,RequestIntent::Edit));
    REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));f.session.tick(f.project,f.services,f.assets);f.advance();
    CHECK(f.session.state()==SessionState::Waiting);CHECK_FALSE(f.session.plan());before.unchanged(f);
    f.session.cancel();f.advance(500);CHECK(f.session.state()==SessionState::Cancelled);before.unchanged(f);
    f.queue(f.valid());REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"Rename",1024,AI::Milliseconds{30000},false,{},false,RequestIntent::Edit));
    REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));f.session.tick(f.project,f.services,f.assets);f.advance();
    REQUIRE(f.session.plan());CHECK(f.session.plan()->changes().size()==1);before.unchanged(f);
}

TEST_CASE("Assistant mixed plan revalidates source and asset guards before confirmation", "[editor-ai][stage9-recovery]")
{
    using namespace Arc::Editor::Assistant;
    FailureRecoveryFixture f;f.start(f.mixed());REQUIRE(f.session.state()==SessionState::Preview);
    SECTION("external script edit") {std::ofstream file(f.scriptPath,std::ios::binary);file<<"return { external = true }";}
    SECTION("asset metadata changed") {REQUIRE(f.assets.updatePath(f.script,"Scripts/Moved.lua"));}
    const FailureSnapshot afterExternalEdit(f);
    CHECK(f.session.apply(f.project,f.services,true).code==PlanError::Stale);
    CHECK(f.session.state()==SessionState::Failed);afterExternalEdit.unchanged(f);
}

TEST_CASE("Assistant explicit transport retry exhaustion never creates another format correction", "[editor-ai][stage9-recovery]")
{
    using namespace Arc;
    using namespace Editor::Assistant;
    FailureRecoveryFixture f;
    f.mock=std::make_shared<AI::MockProvider>([&f]{return f.now;});
    AI::AIConfiguration config;AI::ProviderDefinition provider;
    provider.id="retry";provider.kind=AI::ProviderKind::Mock;provider.model="recovery";
    config.providers[provider.id]=provider;config.capabilities["editor.plan"]=provider.id;
    config.policy.maxRetries=1;config.policy.retryBaseDelay=AI::Milliseconds{1};config.policy.maxRetryDelay=AI::Milliseconds{1};
    REQUIRE(f.session.configure(config));const FailureSnapshot before(f);bool correcting=false;
    SECTION("original request") {}
    SECTION("correction request") {correcting=true;f.start(f.mixed(false));REQUIRE(f.session.reviewCorrection(f.project,f.services,f.assets));}
    for(int attempt=0;attempt<2;++attempt)
        REQUIRE(f.mock->enqueueScript({{{AI::Milliseconds{100},AI::AIError{AI::ErrorCode::Network,"PRIVATE_RETRY_BODY",true}}}}));
    if(!correcting)REQUIRE(f.session.review(f.project,f.services,f.assets,f.scope,"Rename",1024,AI::Milliseconds{30000},false,{},false,RequestIntent::Edit,1));
    REQUIRE(f.session.sendReviewed(f.project,f.services,f.assets));f.session.tick(f.project,f.services,f.assets);
    for(int tick=0;tick<5;++tick)f.advance(100);
    CHECK(f.session.state()==SessionState::Failed);CHECK_FALSE(f.session.plan());CHECK_FALSE(f.session.canReviewCorrection());
    CHECK(f.session.usage().transportAttempts==(correcting?3:2));
    const auto attempts=f.session.usage().transportAttempts;f.advance(1000);CHECK(f.session.usage().transportAttempts==attempts);
    CHECK(f.session.status().find("PRIVATE_RETRY_BODY")==std::string::npos);before.unchanged(f);
    const auto history=conversationData(f.session.conversations(),f.services.editScene());CHECK(history.find("PRIVATE_RETRY_BODY")==std::string::npos);
}
