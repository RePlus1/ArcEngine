#include "PlayerLogging.h"
#include <SDL3/SDL_log.h>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <Arc/Core/Diagnostics.h>
#include <Arc/Core/CrashCapture.h>
#include <Arc/Core/BuildInfo.h>
#include <memory>
#include <stdexcept>

namespace Arc::Player
{
PlayerLogging::PlayerLogging(const std::filesystem::path& directory)
{
    std::filesystem::create_directories(directory / "Logs");
    // Four bounded files, retaining the previous run rather than truncating it.
    auto sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>((directory/"Logs/Player.log").string(),512*1024,3,true);
    fileLogger_=std::make_shared<spdlog::logger>("PlayerFile",sink);
    auto logger=std::make_shared<spdlog::logger>("Player",Core::makeDiagnosticLogSink(Core::diagnostics()));
    spdlog::set_default_logger(std::move(logger));
    try{journal_=std::make_unique<Core::DiagnosticJournal>(directory/"Logs/Diagnostics");}
    catch(const std::exception& e){fileLogger_->warn("Diagnostic journal unavailable: {}",e.what());}
    crash_=std::make_unique<Core::CrashCapture>();std::string error;
    if(!crash_->install(directory/"Logs/Crashes",std::string(Core::version())+"-"+__DATE__+"-"+__TIME__,error)) {
        Core::Diagnostic d;d.code=Core::DiagnosticCode::CrashCaptureUnavailable;d.severity=Core::DiagnosticSeverity::Warning;
        d.message=error;Core::diagnostics().publish(std::move(d));spdlog::warn("Crash capture unavailable: {}",error);
    }
    SDL_SetLogOutputFunction([](void*, int, SDL_LogPriority priority, const char* text) {
        const auto level = priority >= SDL_LOG_PRIORITY_ERROR ? spdlog::level::err
            : priority == SDL_LOG_PRIORITY_WARN ? spdlog::level::warn : spdlog::level::info;
        spdlog::log(level, "{}", text ? text : "");
    }, nullptr);
}
PlayerLogging::~PlayerLogging()
{
    SDL_SetLogOutputFunction(nullptr, nullptr);
    for(int batch=0;batch<8;++batch){pump();if(!Core::diagnostics().stats().pending)break;}
    spdlog::shutdown();
}
void PlayerLogging::pump() {
    if(!fileLogger_)return;
    const auto batch=Core::diagnostics().drain();
    if(batch.events.empty() && batch.stats.dropped==lastDropped_ && batch.stats.evictedProblems==lastEvicted_)return;
    if(batch.stats.dropped!=lastDropped_ || batch.stats.evictedProblems!=lastEvicted_)
        fileLogger_->warn("Diagnostic overflow: dropped={} evictedProblems={}",batch.stats.dropped,batch.stats.evictedProblems);
    lastDropped_=batch.stats.dropped;lastEvicted_=batch.stats.evictedProblems;
    for(const auto& d:batch.events) {
        const auto level=d.severity==Core::DiagnosticSeverity::Fatal?spdlog::level::critical:d.severity==Core::DiagnosticSeverity::Error?spdlog::level::err:
            d.severity==Core::DiagnosticSeverity::Warning?spdlog::level::warn:spdlog::level::info;
        fileLogger_->log(level,"{}{}",d.message,d.repeats>1?" [repeated "+std::to_string(d.repeats)+"]":"");
    }
    fileLogger_->flush();
    std::string error;if(journal_ && !journal_->append(batch,error)){fileLogger_->warn("Diagnostic journal unavailable: {}",error);journal_.reset();}
}
}
