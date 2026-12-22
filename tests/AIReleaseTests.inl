#include "../src/ArcExport/ExportPublish.h"
#include <Arc/Core/BuildInfo.h>
#include <Arc/Core/Uuid.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOGDI
#define NOGDI
#endif
#include <Windows.h>
#endif

namespace
{
std::filesystem::path stage6FixtureRoot()
{
    const auto expected=std::filesystem::canonical(std::filesystem::temp_directory_path());
    const auto root=std::filesystem::weakly_canonical(std::filesystem::temp_directory_path())/("ai6-publish-"+Arc::Core::Uuid::generate().toString());
    REQUIRE(root.is_absolute()); REQUIRE(root.parent_path()==expected);
    REQUIRE(std::filesystem::create_directory(root)); return root;
}
}

TEST_CASE("AI release export publication retries a held directory without replacing targets", "[ai][export][release]")
{
#ifdef _WIN32
    const auto root=stage6FixtureRoot(), source=root/"Staging", target=root/"Published";
    std::filesystem::create_directory(source);
    {std::ofstream file(source/"marker.txt");file<<"retained content";}
    const auto handle=CreateFileW(source.c_str(),FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    REQUIRE(handle!=INVALID_HANDLE_VALUE);
    std::jthread unlock([handle]{std::this_thread::sleep_for(std::chrono::milliseconds{150});CloseHandle(handle);});
    std::string error; REQUIRE(Arc::Export::Detail::publishDirectory(source,target,error));
    CHECK(error.empty()); CHECK_FALSE(std::filesystem::exists(source)); CHECK(std::filesystem::is_regular_file(target/"marker.txt"));
    std::filesystem::create_directory(source);
    {std::ofstream file(source/"new.txt");file<<"new content";}
    CHECK_FALSE(Arc::Export::Detail::publishDirectory(source,target,error));
    CHECK(std::filesystem::is_regular_file(source/"new.txt")); CHECK(std::filesystem::is_regular_file(target/"marker.txt"));
#endif
}

TEST_CASE("AI release cache excludes errors and output-limited responses", "[ai][release]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.policy.cacheEntries=4; f.configure();
    const auto session=f.manager.openSession("project","play"); auto request=f.request(); request.allowCache=true;
    REQUIRE(f.made[0]->enqueueScript({{{Milliseconds{0},MockCompletion{FinishReason::OutputLimit,{8,8}}}}}));
    REQUIRE(f.manager.submit(session,request)); auto events=f.manager.poll(session); REQUIRE(events.size()==1);
    CHECK(std::get<AIResponse>(events[0].payload).finishReason==FinishReason::OutputLimit);
    REQUIRE(f.made[0]->enqueueScript(successfulMock())); REQUIRE(f.manager.submit(session,request)); CHECK(f.manager.poll(session).size()==2);
    request.messages[0].text="different request";
    REQUIRE(f.made[0]->enqueueScript({{{Milliseconds{0},AIError{ErrorCode::Network,"failure"}}}}));
    REQUIRE(f.manager.submit(session,request)); REQUIRE(f.manager.poll(session).size()==1);
    REQUIRE(f.made[0]->enqueueScript(successfulMock())); REQUIRE(f.manager.submit(session,request)); CHECK(f.manager.poll(session).size()==2);
    CHECK(f.manager.usage(session).transportAttempts==4); CHECK(f.manager.usage(session).cacheHits==0);
}

TEST_CASE("AI release token rate window counts reservations across sessions", "[ai][release]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.policy.inputTokenAllowance=512; f.config.policy.requestsPerMinute=0;
    f.config.policy.tokensPerMinute=1040; f.configure();
    const auto a=f.manager.openSession("project","a"), b=f.manager.openSession("project","b");
    auto request=f.request(); request.maxOutputTokens=8; request.timeout=Milliseconds{70000};
    for(int i=0;i<3;++i)REQUIRE(f.made[0]->enqueueScript(successfulMock()));
    REQUIRE(f.manager.submit(a,request)); REQUIRE(f.manager.submit(b,request));
    CHECK(f.manager.poll(a).size()==2); CHECK(f.manager.poll(b).size()==2);
    REQUIRE(f.manager.submit(b,request)); CHECK(f.manager.poll(b).empty()); CHECK(f.manager.usage(a).transportAttempts==2);
    f.advance(60000); CHECK(f.manager.poll(b).empty()); CHECK(f.manager.poll(b).size()==2);
    CHECK(f.manager.usage(a).transportAttempts==3);
}

TEST_CASE("AI release records reported over-reservation usage and blocks subsequent budget admission", "[ai][release]")
{
    using namespace Arc::AI;
    AIManagerFixture f; f.config.policy.inputTokenAllowance=512; f.config.policy.maxProjectTokens=520; f.configure();
    const auto session=f.manager.openSession("project","play"); auto request=f.request(); request.maxOutputTokens=8;
    REQUIRE(f.made[0]->enqueueScript({{{Milliseconds{0},MockCompletion{FinishReason::Stop,{700,2}}}}}));
    REQUIRE(f.manager.submit(session,request)); REQUIRE(f.manager.poll(session).size()==1);
    CHECK(f.manager.usage(session).chargedTokens==702); CHECK(f.manager.usage(session).reservedTokens==0);
    REQUIRE(f.manager.submit(session,request)); const auto denied=f.manager.poll(session); REQUIRE(denied.size()==1);
    CHECK(std::get<AIError>(denied[0].payload).code==ErrorCode::ResourceLimit); CHECK(f.manager.usage(session).transportAttempts==1);
}

TEST_CASE("AI DeepSeek live release evaluates the fixed minimal quality latency and usage plan", "[.ai-release-live]")
{
    using namespace Arc::AI;
    using Json=nlohmann::json;
    REQUIRE(environmentCredential("DEEPSEEK_API_KEY").has_value());
    const auto root=std::filesystem::path(ARC_TEST_SOURCE_DIR);
    std::ifstream planInput(root/"tests/ai/stage6-evaluation-v1.json",std::ios::binary);
    const auto plan=Json::parse(planInput);
    REQUIRE(plan.at("maxRequests")==4); REQUIRE(plan.at("cases").size()==4);
    std::uint32_t declaredOutput=0;
    for(const auto& item:plan.at("cases")){const auto cap=item.at("maxOutputTokens").get<std::uint32_t>();REQUIRE(cap<=16);declaredOutput+=cap;}
    REQUIRE(declaredOutput==40); REQUIRE_FALSE(environmentCredential("ARC_AI_EVALUATION_NO_FIFTH_KEY").has_value());
    const auto destination=environmentCredential("ARC_AI_EVALUATION_REPORT"); REQUIRE(destination);
    const auto reportPath=std::filesystem::path(*destination);
    REQUIRE(reportPath.is_absolute()); REQUIRE(std::filesystem::weakly_canonical(reportPath.parent_path())==std::filesystem::weakly_canonical(root/"build/windows-vcpkg"));
    std::ifstream settingsInput(root/"examples/AIProviderSample/Settings/AI.json",std::ios::binary);
    auto settings=Json::parse(settingsInput);
    REQUIRE(settings.at("providers").at("deepseek").at("endpoint")=="https://api.deepseek.com/chat/completions");
    REQUIRE(settings.at("providers").at("deepseek").at("credentialRef")=="DEEPSEEK_API_KEY");
    REQUIRE(settings.at("capabilities").at("text.general")=="deepseek");
    settings["policy"]["maxRetries"]=0; settings["policy"]["cacheEntries"]=0;
    settings["policy"]["requestsPerMinute"]=4; settings["policy"]["tokensPerMinute"]=5000; settings["policy"]["maxProjectTokens"]=5000;
    const auto model=environmentCredential("ARC_AI_LIVE_MODEL").value_or("deepseek-flash");
    settings["providers"]["deepseek"]["model"]=model;
    settings["providers"]["deepseek"]["disableThinking"]=true;
    const auto temporary=std::filesystem::temp_directory_path()/("ai6-evaluation-"+Arc::Core::Uuid::generate().toString()+".json");
    ProviderSample sample; AIError error;
    Json report{{"engineVersion",Arc::Core::version()},{"planVersion",1},{"model",model},{"cases",Json::array()},
        {"retries",0},{"thinking",false},{"cache",false},{"plannedRequests",4},{"outputTokenCap",40},{"completed",false}};
    auto save=[&] {std::ofstream file(reportPath,std::ios::binary|std::ios::trunc);file<<report.dump(2);REQUIRE(file.good());};
    std::vector<long long> firstTimes,totalTimes;
    std::uint64_t inputTokens=0,outputTokens=0; double ownerMaxMs=0; std::size_t passed=0;
    for(const auto& test:plan.at("cases"))
    {
        const auto id=test.at("id").get<std::string>(); INFO("evaluation case="<<id);
        settings["providers"]["deepseek"]["stream"]=test.at("stream");
        {std::ofstream file(temporary,std::ios::binary);file<<settings.dump(2);REQUIRE(file.good());}
        REQUIRE(sample.load(temporary,error));
        auto before=std::chrono::steady_clock::now();
        const auto submitted=sample.send("text.general",test.at("prompt").get<std::string>(),false,test.at("maxOutputTokens").get<std::uint32_t>(),Milliseconds{plan.at("requestTimeoutMs").get<int>()});
        ownerMaxMs=std::max(ownerMaxMs,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-before).count());
        REQUIRE(submitted);
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(16);
        while(sample.busy() && std::chrono::steady_clock::now()<until)
        {
            before=std::chrono::steady_clock::now();sample.update();
            ownerMaxMs=std::max(ownerMaxMs,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-before).count());
            std::this_thread::sleep_for(Milliseconds{2});
        }
        const auto diagnostic=sample.diagnostic();
        const bool completed=!sample.busy() && diagnostic && diagnostic->status==RequestStatus::Completed;
        Json row{{"id",id},{"stream",test.at("stream")},{"completed",completed}};
        if(!completed)
        {
            row["passed"]=false; if(diagnostic && diagnostic->error)row["errorCode"]=static_cast<int>(*diagnostic->error);
            report["cases"].push_back(row);save();FAIL("Live evaluation request failed; diagnostic report retained");
        }
        const bool known=diagnostic->usage.inputTokens.has_value() && diagnostic->usage.outputTokens.has_value();
        const auto first=diagnostic->firstToken.value_or(diagnostic->elapsed).count();
        const auto total=diagnostic->elapsed.count(); firstTimes.push_back(first);totalTimes.push_back(total);
        auto text=sample.text(); const auto left=text.find_first_not_of(" \t\r\n"),right=text.find_last_not_of(" \t\r\n");
        text=left==std::string::npos?std::string{}:text.substr(left,right-left+1);
        bool correct=false;
        if(test.contains("expected"))correct=text==test.at("expected").get<std::string>();
        else {const auto decoded=Json::parse(text,nullptr,false);correct=!decoded.is_discarded() && decoded==test.at("jsonObject");}
        if(correct)++passed;
        inputTokens+=diagnostic->usage.inputTokens.value_or(0);outputTokens+=diagnostic->usage.outputTokens.value_or(0);
        row.update(Json{{"passed",correct},{"knownUsage",known},{"firstTextMs",first},{"totalMs",total},
            {"inputTokens",diagnostic->usage.inputTokens.value_or(0)},{"outputTokens",diagnostic->usage.outputTokens.value_or(0)},
            {"attempts",diagnostic->attempts},{"actualModel",diagnostic->model},{"costKnown",diagnostic->costKnown}});
        report["cases"].push_back(row);report["qualityPasses"]=passed;report["inputTokens"]=inputTokens;report["outputTokens"]=outputTokens;save();
        REQUIRE(correct);REQUIRE(known);CHECK(diagnostic->attempts==1);CHECK_FALSE(diagnostic->cacheHit);
        CHECK(*diagnostic->usage.outputTokens<=test.at("maxOutputTokens").get<std::uint32_t>());
    }
    // Missing credentials are a second guard: a rate regression cannot bill a fifth call.
    settings["providers"]["deepseek"]["credentialRef"]="ARC_AI_EVALUATION_NO_FIFTH_KEY";
    {std::ofstream file(temporary,std::ios::binary);file<<settings.dump(2);REQUIRE(file.good());}
    REQUIRE(sample.load(temporary,error));
    // A fifth logical request must time out in the local rate queue; no fifth API call.
    REQUIRE(sample.send("text.general","Do not send a fifth network request.",false,8,Milliseconds{100}));
    const auto gateDeadline=std::chrono::steady_clock::now()+Milliseconds{1000};
    while(sample.busy() && std::chrono::steady_clock::now()<gateDeadline){sample.update();std::this_thread::sleep_for(Milliseconds{2});}
    const auto gate=sample.diagnostic();REQUIRE(gate);
    const auto usage=sample.usage();
    const bool gateBlocked=gate->status==RequestStatus::TimedOut && gate->attempts==0 && usage.transportAttempts==4;
    auto percentile=[](std::vector<long long> values,std::size_t percent){std::sort(values.begin(),values.end());return values[(values.size()*percent+99)/100-1];};
    report["firstTextP50Ms"]=percentile(firstTimes,50);report["firstTextP95Ms"]=percentile(firstTimes,95);
    report["totalP50Ms"]=percentile(totalTimes,50);report["totalP95Ms"]=percentile(totalTimes,95);
    report["ownerCallMaxMs"]=ownerMaxMs;report["rateGateBlockedWithoutNetwork"]=gateBlocked;
    report["transportAttempts"]=usage.transportAttempts;report["chargedTokens"]=usage.chargedTokens;
    report["reservedTokens"]=usage.reservedTokens;report["unknownUsageAttempts"]=usage.unknownUsageAttempts;
    report["completed"]=true;
    const bool budgets=passed==plan.at("requiredPasses").get<std::size_t>() && outputTokens<=plan.at("maxTotalOutputTokens").get<std::uint64_t>() &&
        percentile(firstTimes,95)<=plan.at("firstTextP95BudgetMs").get<long long>() && percentile(totalTimes,95)<=plan.at("totalP95BudgetMs").get<long long>() &&
        ownerMaxMs<=plan.at("ownerCallMaxBudgetMs").get<double>() && gateBlocked && usage.unknownUsageAttempts==0 && usage.reservedTokens==0 && usage.chargedTokens==inputTokens+outputTokens;
    report["passed"]=budgets;save();
    CHECK(budgets);
    std::cout<<"AI6_EVALUATION requests="<<usage.transportAttempts<<" passed="<<passed<<" input_tokens="<<inputTokens<<" output_tokens="<<outputTokens
        <<" first_p95_ms="<<percentile(firstTimes,95)<<" total_p95_ms="<<percentile(totalTimes,95)<<" owner_max_ms="<<ownerMaxMs<<'\n';
    sample.shutdown();CHECK(CompatibleProvider::liveWorkers()==0);
}
