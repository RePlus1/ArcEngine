#include <Arc/Core/Diagnostics.h>
#include <Arc/Core/AtomicFile.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <charconv>
#include <deque>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <spdlog/sinks/base_sink.h>
#if defined(_WIN32)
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

namespace Arc::Core {
namespace {
using DiagJson=nlohmann::json;
std::uint64_t diagnosticNow() {return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());}
bool sameProblem(const Diagnostic& a,const Diagnostic& b) {
    return a.fingerprint==b.fingerprint && a.scope==b.scope && a.system==b.system && a.stage==b.stage && a.code==b.code && a.detailCode==b.detailCode
        && a.location==b.location && a.operation==b.operation && a.command==b.command;
}
DiagJson diagnosticMetadata(const Diagnostic& d) {
    return {{"code",static_cast<int>(d.code)},{"severity",static_cast<int>(d.severity)},{"system",static_cast<int>(d.system)},{"stage",static_cast<int>(d.stage)},
        {"scope",{{"project",d.scope.project.toString()},{"session",d.scope.session.toString()},{"document",d.scope.document.toString()},{"generation",d.scope.generation},{"activity",d.scope.activity},{"runtimeGeneration",d.scope.runtimeGeneration},{"running",d.scope.running}}},
        {"location",{{"entity",d.location.entity.toString()},{"asset",d.location.asset.toString()},{"instance",d.location.scriptInstance.toString()},{"hasGraphNode",!d.location.graphNode.empty()},{"line",d.location.line}}},
        {"command",d.command?DiagJson(*d.command):DiagJson(nullptr)},
        {"operation",d.operation.toString()},{"detailCode",d.detailCode},{"disposition",static_cast<int>(d.disposition)},
        {"sequence",d.sequence},{"firstUtcMs",d.firstUtcMs},{"lastUtcMs",d.lastUtcMs},{"repeats",d.repeats},{"resolved",d.resolved}};
}
// The journal schema contains only integers, booleans, null and canonical UUID
// strings. Emit that closed schema directly, avoiding a temporary JSON tree per
// record. Keep the same sorted key order as diagnosticMetadata(d).dump(); never
// append free text, paths, graph node names or stacks to this metadata writer.
void journalMetadata(std::string& out,const Diagnostic& d) {
    out.clear();
    const auto number=[&](auto value) {
        char buffer[32];const auto result=std::to_chars(buffer,buffer+sizeof(buffer),value);
        if(result.ec!=std::errc{})throw std::runtime_error("Diagnostic integer formatting failed");
        out.append(buffer,result.ptr);
    };
    const auto uuid=[&](Uuid value) {out+='"';out+=value.toString();out+='"';};
    const auto boolean=[&](bool value) {out+=value?"true":"false";};
    out+="{\"code\":";number(static_cast<int>(d.code));
    out+=",\"command\":";if(d.command)number(*d.command);else out+="null";
    out+=",\"detailCode\":";number(d.detailCode);
    out+=",\"disposition\":";number(static_cast<int>(d.disposition));
    out+=",\"firstUtcMs\":";number(d.firstUtcMs);
    out+=",\"lastUtcMs\":";number(d.lastUtcMs);
    out+=",\"location\":{\"asset\":";uuid(d.location.asset);
    out+=",\"entity\":";uuid(d.location.entity);
    out+=",\"hasGraphNode\":";boolean(!d.location.graphNode.empty());
    out+=",\"instance\":";uuid(d.location.scriptInstance);
    out+=",\"line\":";number(d.location.line);out+='}';
    out+=",\"operation\":";uuid(d.operation);
    out+=",\"repeats\":";number(d.repeats);
    out+=",\"resolved\":";boolean(d.resolved);
    out+=",\"scope\":{\"activity\":";number(d.scope.activity);
    out+=",\"document\":";uuid(d.scope.document);
    out+=",\"generation\":";number(d.scope.generation);
    out+=",\"project\":";uuid(d.scope.project);
    out+=",\"running\":";boolean(d.scope.running);
    out+=",\"runtimeGeneration\":";number(d.scope.runtimeGeneration);
    out+=",\"session\":";uuid(d.scope.session);out+='}';
    out+=",\"sequence\":";number(d.sequence);
    out+=",\"severity\":";number(static_cast<int>(d.severity));
    out+=",\"stage\":";number(static_cast<int>(d.stage));
    out+=",\"system\":";number(static_cast<int>(d.system));out+='}';
}
}
class DiagnosticHub::Impl {
public:
    mutable std::mutex mutex;
    std::deque<Diagnostic> pending,issues;
    std::size_t pendingLimit,problemLimit;
    std::uint64_t sequence=0;
    DiagnosticStats counts;
    Impl(std::size_t p,std::size_t i):pendingLimit(p),problemLimit(i){}
    void queue(const Diagnostic& d) {
        auto found=std::find_if(pending.begin(),pending.end(),[&](const auto& prior){return prior.sequence==d.sequence;});
        if(found!=pending.end()){*found=d;return;}
        if(pending.size()==pendingLimit){pending.pop_front();++counts.dropped;}
        pending.push_back(d);
    }
    void publish(Diagnostic d) {
        ++counts.published;d.message.resize(std::min<std::size_t>(d.message.size(),4096));
        d.recommendation.resize(std::min<std::size_t>(d.recommendation.size(),4096));d.location.source.resize(std::min<std::size_t>(d.location.source.size(),1024));
        d.scriptStack.resize(std::min<std::size_t>(d.scriptStack.size(),4096));
        d.location.graphNode.resize(std::min<std::size_t>(d.location.graphNode.size(),128));
        d.location.sourceRevision.resize(std::min<std::size_t>(d.location.sourceRevision.size(),128));
        d.stack.resize(std::min<std::size_t>(d.stack.size(),32));d.lastUtcMs=diagnosticNow();d.resolved=false;
        if(d.severity==DiagnosticSeverity::Info) {
            auto prior=std::find_if(pending.begin(),pending.end(),[&](const auto& p){return p.severity==d.severity && sameProblem(p,d) && p.message==d.message;});
            if(prior!=pending.end()){prior->lastUtcMs=d.lastUtcMs;if(prior->repeats!=UINT64_MAX)++prior->repeats;++counts.coalesced;}
            else {d.firstUtcMs=d.lastUtcMs;d.sequence=++sequence;queue(d);}return;
        }
        auto prior=std::find_if(issues.begin(),issues.end(),[&](const auto& item){return sameProblem(item,d);});
        if(prior!=issues.end()) {
            d.firstUtcMs=prior->firstUtcMs;d.sequence=prior->sequence;
            d.repeats=std::max(d.repeats,prior->repeats==UINT64_MAX?UINT64_MAX:prior->repeats+1);++counts.coalesced;
            *prior=std::move(d);queue(*prior);
        } else {
            d.firstUtcMs=d.lastUtcMs;d.sequence=++sequence;d.repeats=std::max<std::uint64_t>(1,d.repeats);
            if(issues.size()==problemLimit){issues.pop_front();++counts.evictedProblems;}
            issues.push_back(std::move(d));queue(issues.back());
        }
    }
    DiagnosticStats stats()const {auto result=counts;result.pending=pending.size();result.problems=issues.size();return result;}
};
DiagnosticHub::DiagnosticHub(std::size_t pending,std::size_t problems):impl_(std::make_unique<Impl>(pending,problems)) {
    if(!pending || pending>1024 || !problems || problems>512)throw std::invalid_argument("Diagnostic limits exceed fixed bounds");
}
DiagnosticHub::~DiagnosticHub()=default;
void DiagnosticHub::publish(Diagnostic d){const std::lock_guard lock(impl_->mutex);impl_->publish(std::move(d));}
void DiagnosticHub::reconcile(const DiagnosticScope& scope,DiagnosticSystem system,std::vector<Diagnostic> current) {
    const std::lock_guard lock(impl_->mutex);
    std::erase_if(current,[](const auto& d){return d.resolved;});
    if(current.size()>impl_->problemLimit){impl_->counts.dropped+=current.size()-impl_->problemLimit;current.resize(impl_->problemLimit);}
    for(auto& prior:impl_->issues)if(prior.scope==scope && prior.system==system && !prior.resolved) {
        const auto exists=std::any_of(current.begin(),current.end(),[&](auto& d){d.scope=scope;d.system=system;return sameProblem(prior,d);});
        if(!exists){prior.resolved=true;prior.lastUtcMs=diagnosticNow();impl_->queue(prior);}
    }
    for(auto& d:current){d.scope=scope;d.system=system;
        auto prior=std::find_if(impl_->issues.begin(),impl_->issues.end(),[&](const auto& p){return sameProblem(p,d);});
        // Polling unchanged snapshots is not a new occurrence.
        if(prior!=impl_->issues.end() && !prior->resolved && prior->message==d.message && prior->repeats>=d.repeats)continue;
        impl_->publish(std::move(d));
    }
}
void DiagnosticHub::resolve(const DiagnosticScope& scope,DiagnosticSystem system){reconcile(scope,system,{});}
void DiagnosticHub::closeSession(Uuid project,Uuid session) {
    const std::lock_guard lock(impl_->mutex);
    for(auto& d:impl_->issues)if(d.scope.project==project && d.scope.session==session && !d.resolved){d.resolved=true;d.lastUtcMs=diagnosticNow();impl_->queue(d);}
}
std::vector<Diagnostic> DiagnosticHub::problems(const DiagnosticFilter& f)const {
    const std::lock_guard lock(impl_->mutex);std::vector<Diagnostic> result;
    for(const auto& d:impl_->issues)if((f.includeResolved||!d.resolved) && (!f.system||*f.system==d.system) && (!f.scope||*f.scope==d.scope) && d.severity>=f.minimum)result.push_back(d);
    return result;
}
DiagnosticBatch DiagnosticHub::drain(std::size_t maximum) {
    const std::lock_guard lock(impl_->mutex);DiagnosticBatch batch;maximum=std::min<std::size_t>(maximum,128);
    while(maximum-- && !impl_->pending.empty()){batch.events.push_back(std::move(impl_->pending.front()));impl_->pending.pop_front();}
    batch.stats=impl_->stats();return batch;
}
DiagnosticStats DiagnosticHub::stats()const{const std::lock_guard lock(impl_->mutex);return impl_->stats();}
bool DiagnosticHub::canNavigate(const Diagnostic& d,const DiagnosticScope& current,const std::function<bool(const DiagnosticLocation&)>& exists)const {
    if(d.resolved || !d.scope.session.isValid() || d.scope!=current || !exists)return false;
    {const std::lock_guard lock(impl_->mutex);
        if(std::none_of(impl_->issues.begin(),impl_->issues.end(),[&](const auto& issue){return issue.sequence==d.sequence && !issue.resolved && sameProblem(issue,d);}))return false;}
    return exists(d.location);
}
std::string DiagnosticHub::bundlePreview()const {
    const std::lock_guard lock(impl_->mutex);DiagJson events=DiagJson::array();for(const auto& d:impl_->issues)events.push_back(diagnosticMetadata(d));
    return DiagJson{{"formatVersion",diagnosticFormatVersion},{"engineVersion",version()},{"buildDate",__DATE__ " " __TIME__},
        {"privacy","metadata-only; no free text, paths, source, raw AI context, credentials or dumps"},
        {"dropped",impl_->counts.dropped},{"evictedProblems",impl_->counts.evictedProblems},{"events",events}}.dump(2);
}
bool DiagnosticHub::exportBundle(const std::filesystem::path& path,std::string& error)const {
    std::error_code ec;if(std::filesystem::exists(path,ec)||ec){error="Diagnostic destination already exists or is unavailable";return false;}
    const auto text=bundlePreview();return writeNewTextFileAtomic(path,text,&error);
}
DiagnosticHub& diagnostics(){static DiagnosticHub hub;return hub;}
namespace {
class BoundedDiagnosticLogSink final:public spdlog::sinks::base_sink<std::mutex> {
    DiagnosticHub* hub_;DiagnosticScope scope_;DiagnosticSystem system_;
public:
    BoundedDiagnosticLogSink(DiagnosticHub& hub,DiagnosticScope scope,DiagnosticSystem system):hub_(&hub),scope_(scope),system_(system){}
protected:
    void sink_it_(const spdlog::details::log_msg& message)override {
        Diagnostic d;d.scope=scope_;d.system=system_;d.message.assign(message.payload.data(),std::min<std::size_t>(message.payload.size(),4096));
        d.severity=message.level>=spdlog::level::critical?DiagnosticSeverity::Fatal:message.level>=spdlog::level::err?DiagnosticSeverity::Error:
            message.level>=spdlog::level::warn?DiagnosticSeverity::Warning:DiagnosticSeverity::Info;
        d.code=d.severity==DiagnosticSeverity::Info?DiagnosticCode::Message:DiagnosticCode::OperationFailed;d.disposition=DiagnosticDisposition::None;
        d.fingerprint=14695981039346656037ULL;for(unsigned char c:d.message){d.fingerprint^=c;d.fingerprint*=1099511628211ULL;}
        if(message.source.filename)d.location.source=std::string(message.source.filename).substr(0,1024);
        d.location.line=message.source.line>0?static_cast<std::uint32_t>(message.source.line):0;
        hub_->publish(std::move(d));
    }
    void flush_()override{}
};
}
std::shared_ptr<spdlog::sinks::sink> makeDiagnosticLogSink(DiagnosticHub& hub,DiagnosticScope scope,DiagnosticSystem system) {
    return std::make_shared<BoundedDiagnosticLogSink>(hub,scope,system);
}
void reportDiagnosticFailure(DiagnosticSystem system,DiagnosticCode code,const DiagnosticScope& scope,
    std::string_view message,DiagnosticDisposition disposition,DiagnosticLocation location,DiagnosticStage stage)noexcept {
    try {Diagnostic d;d.system=system;d.code=code;d.scope=scope;d.message=message.substr(0,4096);
        d.stage=stage;d.disposition=disposition;d.location=std::move(location);d.stack=captureDiagnosticStack();diagnostics().publish(std::move(d));}catch(...){}
}
std::vector<std::uint64_t> captureDiagnosticStack() {
    std::vector<std::uint64_t> result;
#if defined(_WIN32)
    void* frames[32]{};const auto count=CaptureStackBackTrace(1,32,frames,nullptr);
    for(USHORT i=0;i<count;++i)result.push_back(reinterpret_cast<std::uintptr_t>(frames[i]));
#endif
    return result;
}
class DiagnosticJournal::Impl {
public:
    std::filesystem::path directory;std::size_t limit,bytes=0;std::uint64_t slot=0;std::ofstream stream;
    Uuid run=Uuid::generate();
#if defined(_WIN32)
    struct Lease {HANDLE handle=INVALID_HANDLE_VALUE;~Lease(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}}lease;
#endif
    void advance() {
        ++slot;stream.close();stream.open(directory/("diagnostics-"+std::to_string(slot%4)+".jsonl"),std::ios::binary|std::ios::trunc);
        if(!stream)throw std::runtime_error("Cannot open diagnostic journal slot");bytes=0;
        std::string error;if(!writeTextFileAtomic(directory/"journal-index.json",DiagJson{{"formatVersion",1},{"slot",slot},{"engineVersion",version()}}.dump(),&error))throw std::runtime_error(error);
        const auto header=DiagJson{{"session",run.toString()},{"formatVersion",1},{"engineVersion",version()},{"buildDate",__DATE__ " " __TIME__},{"utcMs",diagnosticNow()},{"slot",slot}}.dump()+"\n";
        stream<<header;bytes=header.size();
    }
    Impl(std::filesystem::path p,std::size_t l):directory(std::move(p)),limit(l) {
        if(limit<4096 || limit>512*1024)throw std::invalid_argument("Journal slot limit is outside fixed bounds");
        std::filesystem::create_directories(directory);
#if defined(_WIN32)
        lease.handle=CreateFileW((directory/"journal.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(lease.handle==INVALID_HANDLE_VALUE)throw std::runtime_error("Diagnostic journal already has a writer");
#endif
        const auto index=directory/"journal-index.json";if(std::filesystem::exists(index)) {
            if(std::filesystem::file_size(index)>4096)throw std::runtime_error("Journal index exceeds bounds");
            std::ifstream in(index);DiagJson json;in>>json;if(json.at("formatVersion")!=1)throw std::runtime_error("Unsupported journal index version");slot=json.at("slot").get<std::uint64_t>();if(slot==UINT64_MAX)throw std::runtime_error("Journal sequence exhausted");
        }
        advance();
    }
};
DiagnosticJournal::DiagnosticJournal(const std::filesystem::path& p,std::size_t bytes):impl_(std::make_unique<Impl>(p,bytes)){}
DiagnosticJournal::~DiagnosticJournal()=default;
bool DiagnosticJournal::append(const DiagnosticBatch& batch,std::string& error) {
    try {
        std::string text;text.reserve(1024);
        for(const auto& event:batch.events) {
            // Local file logs share the metadata-only default; rich text stays in bounded memory.
            journalMetadata(text,event);text+='\n';if(text.size()>impl_->limit)throw std::runtime_error("Diagnostic journal record too large");
            if(impl_->bytes+text.size()>impl_->limit)impl_->advance();impl_->stream<<text;impl_->bytes+=text.size();
        }
        const auto counters=DiagJson{{"dropped",batch.stats.dropped},{"evictedProblems",batch.stats.evictedProblems},{"published",batch.stats.published}}.dump()+"\n";
        if(impl_->bytes+counters.size()>impl_->limit)impl_->advance();impl_->stream<<counters;impl_->bytes+=counters.size();impl_->stream.flush();
        if(!impl_->stream)throw std::runtime_error("Diagnostic journal write failed");error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}
}
