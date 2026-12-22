#include <Arc/Core/Diagnostics.h>
#include <Arc/Core/CrashCapture.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Scripting/ScriptEngine.h>
#include <nlohmann/json.hpp>
#include <thread>
#include <fstream>
#include <cstdlib>
#include <chrono>
#include <limits>
#include <sstream>
#include <spdlog/logger.h>
#if defined(_WIN32)
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif
namespace {
std::filesystem::path stage9Fixture(std::string_view label) {
    auto path=std::filesystem::temp_directory_path()/("arc-stage9-"+std::string(label)+"-"+Arc::Core::Uuid::generate().toString());
    std::filesystem::create_directories(path);return path;
}
std::string stage9Read(const std::filesystem::path& path){std::ifstream in(path,std::ios::binary);return {std::istreambuf_iterator<char>{in},{}};}
Arc::Core::Diagnostic stage9Diagnostic() {
    Arc::Core::Diagnostic d;d.code=Arc::Core::DiagnosticCode::ScriptFailed;d.system=Arc::Core::DiagnosticSystem::Scripting;
    d.scope={Arc::Core::Uuid::generate(),Arc::Core::Uuid::generate(),Arc::Core::Uuid::generate(),4};
    d.location.entity=Arc::Core::Uuid::generate();d.message="Script failed";return d;
}
}
TEST_CASE("Stage9 diagnostics bound ingress aggregate repeats and expose loss counters", "[stage9][diagnostics]") {
    using namespace Arc::Core;DiagnosticHub hub(4,3);auto d=stage9Diagnostic();d.message=std::string(8192,'a');
    for(int i=0;i<20;++i)hub.publish(d);
    REQUIRE(hub.stats().pending==1);REQUIRE(hub.problems().size()==1);CHECK(hub.problems()[0].repeats==20);
    CHECK(hub.problems()[0].message.size()==4096);CHECK(hub.stats().coalesced==19);
    for(int i=0;i<10;++i){d.location.entity=Uuid::generate();hub.publish(d);}
    CHECK(hub.stats().pending==4);CHECK(hub.stats().problems==3);CHECK(hub.stats().dropped>0);CHECK(hub.stats().evictedProblems>0);
    auto batch=hub.drain(1000);CHECK(batch.events.size()==4);CHECK(batch.stats.pending==0);
    d.severity=DiagnosticSeverity::Info;DiagnosticHub info;for(int i=0;i<100;++i)info.publish(d);
    CHECK(info.problems().empty());CHECK(info.drain().events[0].repeats==100);
}
TEST_CASE("Stage9 Problems reconcile fixes close sessions and reject stale navigation", "[stage9][diagnostics]") {
    using namespace Arc::Core;DiagnosticHub hub;auto d=stage9Diagnostic();hub.reconcile(d.scope,d.system,{d});
    for(int i=0;i<10;++i)hub.reconcile(d.scope,d.system,{d});CHECK(hub.problems()[0].repeats==1);
    const auto issue=hub.problems()[0];CHECK(hub.canNavigate(issue,d.scope,[](const auto&){return true;}));
    auto other=d.scope;other.session=Uuid::generate();CHECK_FALSE(hub.canNavigate(issue,other,[](const auto&){return true;}));
    CHECK_FALSE(hub.canNavigate(issue,d.scope,[](const auto&){return false;}));
    hub.resolve(d.scope,d.system);CHECK(hub.problems().empty());CHECK(hub.problems({{},DiagnosticSeverity::Info,true})[0].resolved);
    hub.reconcile(d.scope,d.system,{d});CHECK_FALSE(hub.problems().empty());hub.closeSession(d.scope.project,d.scope.session);CHECK(hub.problems().empty());
}
TEST_CASE("Stage9 diagnostic bundles omit secrets source raw context and dumps without overwriting files", "[stage9][diagnostics]") {
    using namespace Arc::Core;DiagnosticHub hub;auto d=stage9Diagnostic();d.message="sk-PRIVATE_KEY return secretSource()";
    d.recommendation="Bearer PRIVATE";d.scriptStack="PRIVATE_STACK";d.location.source="D:/Private/source.lua";d.location.graphNode="PRIVATE_NODE";d.stack={123456789};hub.publish(d);
    const auto text=hub.bundlePreview();for(auto value:{"PRIVATE","secretSource","source.lua","123456789"})CHECK(text.find(value)==std::string::npos);
    auto json=nlohmann::json::parse(text);CHECK(json["formatVersion"]==1);CHECK(json["events"].size()==1);
    const auto path=stage9Fixture("bundle")/"diagnostics.json";std::string error;REQUIRE(hub.exportBundle(path,error));
    CHECK(stage9Read(path)==text);CHECK_FALSE(hub.exportBundle(path,error));CHECK(stage9Read(path)==text);
    CHECK_FALSE(writeNewTextFileAtomic(path,"overwrite",&error));CHECK(stage9Read(path)==text);
}
TEST_CASE("Stage9 journals retain prior sessions enforce exclusive ownership and stay bounded", "[stage9][diagnostics]") {
    using namespace Arc::Core;const auto path=stage9Fixture("journal");std::string error;std::string previous;
    {DiagnosticJournal journal(path,4096);DiagnosticHub hub;auto d=stage9Diagnostic();hub.publish(d);REQUIRE(journal.append(hub.drain(),error));
        previous=stage9Read(path/"diagnostics-1.jsonl");CHECK_FALSE(previous.empty());
#if defined(_WIN32)
        CHECK_THROWS(DiagnosticJournal(path,4096));
#endif
    }
    {DiagnosticJournal journal(path,4096);CHECK(stage9Read(path/"diagnostics-1.jsonl")==previous);
        DiagnosticHub hub;auto d=stage9Diagnostic();for(int batch=0;batch<100;++batch){d.location.entity=Uuid::generate();hub.publish(d);REQUIRE(journal.append(hub.drain(),error));}}
    std::size_t slots=0;for(const auto& entry:std::filesystem::directory_iterator(path))if(entry.path().extension()==".jsonl"){++slots;CHECK(entry.file_size()<=4096);}CHECK(slots==4);
}
TEST_CASE("Stage9 journal bytes match exported metadata including numeric boundaries", "[stage9][diagnostics]") {
    using namespace Arc::Core;
    for(bool commandPresent:{false,true}) {
        DiagnosticHub hub;auto d=stage9Diagnostic();
        d.scope.generation=UINT64_MAX;d.scope.activity=UINT64_MAX;d.scope.runtimeGeneration=UINT64_MAX;
        d.scope.running=commandPresent;d.detailCode=commandPresent?INT64_MAX:INT64_MIN;
        d.location.asset={UINT64_MAX,UINT64_MAX};d.location.scriptInstance={0,1};d.operation={1,0};
        d.location.line=UINT32_MAX;d.location.graphNode="PRIVATE_NODE_\"\\\n";
        d.location.source="PRIVATE_PATH";d.scriptStack="PRIVATE_STACK";d.message="PRIVATE_TEXT";
        d.recommendation="PRIVATE_RECOMMENDATION";d.stack={UINT64_MAX};d.repeats=UINT64_MAX;
        d.command=commandPresent?std::optional<std::uint32_t>(UINT32_MAX):std::nullopt;
        hub.publish(d);
        auto expected=nlohmann::json::parse(hub.bundlePreview()).at("events").at(0);
        auto batch=hub.drain();
        batch.events.front().resolved=commandPresent;expected["resolved"]=commandPresent;
        batch.events.front().firstUtcMs=UINT64_MAX;expected["firstUtcMs"]=UINT64_MAX;
        batch.events.front().lastUtcMs=UINT64_MAX;expected["lastUtcMs"]=UINT64_MAX;
        batch.events.front().sequence=UINT64_MAX;expected["sequence"]=UINT64_MAX;
        const auto directory=stage9Fixture("journal-parity");
        std::string error;{DiagnosticJournal journal(directory,4096);REQUIRE(journal.append(batch,error));}
        std::istringstream lines(stage9Read(directory/"diagnostics-1.jsonl"));std::string header,line,counters;
        REQUIRE(static_cast<bool>(std::getline(lines,header)));
        CHECK(nlohmann::json::parse(header).at("formatVersion")==1);
        REQUIRE(static_cast<bool>(std::getline(lines,line)));CHECK(line==expected.dump());
        CHECK(line.find("PRIVATE")==std::string::npos);
        REQUIRE(static_cast<bool>(std::getline(lines,counters)));
        CHECK(nlohmann::json::parse(counters).at("published")==batch.stats.published);
    }
}
TEST_CASE("Stage9 diagnostic ingress supports concurrent producers without lost occurrences", "[stage9][diagnostics]") {
    using namespace Arc::Core;DiagnosticHub hub;const auto d=stage9Diagnostic();std::vector<std::thread> threads;
    for(int i=0;i<4;++i)threads.emplace_back([&]{for(int n=0;n<10000;++n)hub.publish(d);});
    for(auto& thread:threads)thread.join();CHECK(hub.stats().published==40000);REQUIRE(hub.problems().size()==1);CHECK(hub.problems()[0].repeats==40000);
}
TEST_CASE("Stage9 Lua print floods have bounded source diagnostics and visible drop counts", "[stage9][diagnostics]") {
    using namespace Arc;Scene::Scene scene;const auto entity=scene.createEntity();const auto id=Core::Uuid::generate();scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset=id;
    Scripting::ScriptEngineConfig config;config.instructionLimitPerCallback=10000000;
    Scripting::ScriptEngine engine(scene,[&](auto requested,auto& source,auto&){source=Scripting::ScriptSource{requested,"flood.lua","return {on_create=function(self) for i=1,2000 do print('unique-log-'..i) end end}"};return true;},nullptr,nullptr,config);
    REQUIRE(engine.start());CHECK(engine.diagnostics().size()<=1024);CHECK(engine.droppedDiagnostics()>=976);engine.stop();
}
TEST_CASE("Stage9 spdlog ingress bounds events before any UI delivery and coalesces repeats", "[stage9][diagnostics]") {
    Arc::Core::DiagnosticHub hub;spdlog::logger logger("stage9-ingress",Arc::Core::makeDiagnosticLogSink(hub));
    for(int i=0;i<5000;++i)logger.info("unique {}",i);
    CHECK(hub.stats().pending==1024);CHECK(hub.stats().dropped==3976);CHECK(hub.problems().empty());
    for(int i=0;i<5000;++i)logger.error("same failure");REQUIRE(hub.problems().size()==1);CHECK(hub.problems()[0].repeats==5000);
    const auto batch=hub.drain();CHECK(batch.events.size()<=128);
}
TEST_CASE("Stage9 dump attachments require separate consent and never replace a destination", "[stage9][diagnostics]") {
    const auto path=stage9Fixture("dump-choice");const auto source=path/"selected.dmp",target=path/"attachment.dmp";std::ofstream(source,std::ios::binary)<<"MDMPexample";std::string error;
    CHECK_FALSE(Arc::Core::copyCrashAttachment(source,target,false,error));CHECK_FALSE(std::filesystem::exists(target));
    REQUIRE(Arc::Core::copyCrashAttachment(source,target,true,error));CHECK(stage9Read(target)=="MDMPexample");
    CHECK_FALSE(Arc::Core::copyCrashAttachment(source,target,true,error));CHECK(stage9Read(target)=="MDMPexample");
}
TEST_CASE("Stage9 diagnostic throughput batch and bundle budgets", "[.stage9-performance]") {
    using namespace Arc::Core;using Clock=std::chrono::steady_clock;
    const auto* destination=std::getenv("ARC_STAGE9_PERFORMANCE_FILE");if(!destination)SKIP("Explicit output required");
    const auto output=std::filesystem::path(destination);REQUIRE(output.is_absolute());REQUIRE_FALSE(std::filesystem::exists(output));
    DiagnosticHub hub;auto d=stage9Diagnostic();auto begin=Clock::now();for(int i=0;i<100000;++i)hub.publish(d);
    const auto ingress=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();CHECK(ingress<=5000);
    std::vector<std::thread> workers;begin=Clock::now();for(int i=0;i<4;++i)workers.emplace_back([&]{for(int n=0;n<25000;++n)hub.publish(d);});for(auto& thread:workers)thread.join();
    const auto concurrent=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();CHECK(concurrent<=10000);
    std::vector<double> batches;for(int round=0;round<30;++round){for(int i=0;i<512;++i){d.location.entity=Uuid::generate();hub.publish(d);}while(hub.stats().pending){begin=Clock::now();auto batch=hub.drain();batches.push_back(std::chrono::duration<double,std::milli>(Clock::now()-begin).count());CHECK(batch.events.size()<=128);}}
    auto sorted=batches;std::sort(sorted.begin(),sorted.end());const auto p95=sorted[(sorted.size()*95+99)/100-1];CHECK(p95<=8);
    std::vector<double> bundles;std::string error;for(int i=0;i<3;++i){begin=Clock::now();auto path=output;path+=".bundle-"+std::to_string(i)+".json";REQUIRE(hub.exportBundle(path,error));bundles.push_back(std::chrono::duration<double,std::milli>(Clock::now()-begin).count());CHECK(bundles.back()<=250);}
    std::ofstream file(output);file<<nlohmann::json{{"ingress_100000_ms",ingress},{"concurrent_100000_ms",concurrent},{"batch_p95_ms",p95},{"batch_samples_ms",batches},{"bundle_samples_ms",bundles},{"pending",hub.stats().pending},{"problems",hub.stats().problems}}.dump(2);
}
#if defined(_WIN32)
extern "C" __declspec(noinline) DWORD WINAPI arc_stage9_native_crash_probe(void*) {
    volatile std::uintptr_t address=1;*reinterpret_cast<volatile int*>(address)=42;return 0;
}
#endif
TEST_CASE("Stage9 isolated native crash probe", "[.stage9-crash]") {
    const auto* directory=std::getenv("ARC_STAGE9_CRASH_DIRECTORY");const auto* allowed=std::getenv("ARC_STAGE9_ISOLATED");
    if(!directory || !allowed || std::string_view(allowed)!="explicit-isolated-stage9")SKIP("Only the isolated crash runner may launch this probe");
    const auto path=std::filesystem::path(directory);REQUIRE(path.is_absolute());
    REQUIRE(stage9Read(path/"allow-crash")=="explicit-isolated-stage9");
#if defined(_WIN32)
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    Arc::Core::CrashCapture capture;std::string error;REQUIRE(capture.install(path,"stage9-matching-binary-and-PDB-index",error));
    const auto thread=CreateThread(nullptr,0,&arc_stage9_native_crash_probe,nullptr,0,nullptr);REQUIRE(thread);WaitForSingleObject(thread,INFINITE);
    FAIL("Native crash probe unexpectedly returned");
#else
    SKIP("Windows native crash probe");
#endif
}
