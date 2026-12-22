#pragma once
#include <Arc/Core/DiagnosticPath.h>
#include <sstream>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Core/Path.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>
namespace Arc::Player {
inline const auto measurementProcessStart=std::chrono::steady_clock::now();
class PlayerMeasurements {
    using Clock=std::chrono::steady_clock;
    Clock::time_point loadStart_=Clock::now();
    std::filesystem::path output_;
    std::vector<double> frames_;
    double startup_=0,load_=0;
    std::size_t seen_=0;
    struct Phase {std::string name;double ms;};
    std::vector<Phase> phases_;
    Clock::time_point phaseStart_=measurementProcessStart;
    bool profilePhases_=false;
public:
    PlayerMeasurements(){if(const auto* path=std::getenv("ARC_PLAYER_PERFORMANCE_FILE")) {
        auto output=Arc::Core::pathFromUtf8(path);if(Arc::Core::newDiagnosticPath(output))output_=std::move(output);
        frames_.reserve(600);
        const auto* flag=std::getenv("ARC_PLAYER_PROFILE_PHASES");
        profilePhases_=flag&&std::string_view(flag)=="1";
        if(profilePhases_)phases_.reserve(8);
    }}
    void phase(std::string_view name){if(!profilePhases_)return;const auto now=Clock::now();
        phases_.push_back({std::string(name),std::chrono::duration<double,std::milli>(now-phaseStart_).count()});phaseStart_=now;}
    void beginLoad(){loadStart_=Clock::now();}
    void ready(){const auto now=Clock::now();startup_=std::chrono::duration<double,std::milli>(now-measurementProcessStart).count();load_=std::chrono::duration<double,std::milli>(now-loadStart_).count();
        if(profilePhases_)phases_.push_back({"script_runtime",std::chrono::duration<double,std::milli>(now-phaseStart_).count()});}
    void frame(double seconds){if(!output_.empty() && seen_++>=5 && frames_.size()<600)frames_.push_back(seconds*1000);}
    void finish(){if(output_.empty())return;auto sorted=frames_;std::sort(sorted.begin(),sorted.end());
        std::ostringstream out;out<<"{\"startup_ms\":"<<startup_<<",\"load_ms\":"<<load_<<",\"frames\":"<<sorted.size()<<",\"frame_p95_ms\":"<<(sorted.empty()?0:sorted[(sorted.size()*95+99)/100-1])<<",\"frame_ms\":[";
        for(std::size_t i=0;i<frames_.size();++i){if(i)out<<',';out<<frames_[i];}out<<']';
        if(profilePhases_){out<<",\"startup_phases_ms\":[";for(std::size_t i=0;i<phases_.size();++i){if(i)out<<',';out<<"{\"name\":\""<<phases_[i].name<<"\",\"ms\":"<<phases_[i].ms<<'}';}out<<']';}
        out<<"}\n";
        (void)Arc::Core::writeNewTextFileAtomic(output_,out.str());
    }
};
}
