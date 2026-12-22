#pragma once
#include <Arc/Core/Uuid.h>
#include <Arc/Core/SpriteUv.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <queue>
#include <limits>

namespace Arc::Animation {
struct Frame { Core::Uuid texture; double duration=0.1; glm::vec4 uvRect{0,0,1,1}; };
struct Marker { double time=0; std::string name; std::string payload; };
struct Clip { std::string name; bool loop=true; std::vector<Frame> frames; std::vector<Marker> markers; };
struct Flipbook { std::vector<Clip> clips; };
inline double duration(const Clip& clip) { double result=0;for(const auto& f:clip.frames)result+=f.duration;return result; }
inline bool valid(const Flipbook& asset,std::string& error) {
    const auto fail=[&](const char* text){error=text;return false;};
    if(asset.clips.empty()||asset.clips.size()>64)return fail("Flipbook requires 1 to 64 named clips");
    std::vector<std::string> names;std::size_t total=0,totalMarkers=0;
    for(const auto& clip:asset.clips) {
        if(clip.name.empty()||clip.name.size()>64||std::find(names.begin(),names.end(),clip.name)!=names.end())return fail("Invalid or duplicate animation state name");
        names.push_back(clip.name);
        if(clip.frames.empty()||clip.frames.size()>4096||((total+=clip.frames.size())>16384))return fail("Animation frame limit exceeded");
        for(const auto& frame:clip.frames)if(!frame.texture.isValid()||!std::isfinite(frame.duration)||frame.duration<0.001||frame.duration>60)return fail("Invalid animation texture or frame duration");
        for(const auto& frame:clip.frames)if(!Core::validSpriteUv(frame.uvRect))return fail("Invalid animation frame UV rectangle");
        const auto length=duration(clip);if(length>3600||clip.markers.size()>256||(totalMarkers+=clip.markers.size())>4096)return fail("Animation duration or marker limit exceeded");
        double previous=-1;
        for(const auto& marker:clip.markers) {
            if(!std::isfinite(marker.time)||marker.time<0||marker.time>=length||marker.time<previous||marker.name.empty()||marker.name.size()>64||marker.payload.size()>256)return fail("Invalid or unordered animation marker");
            previous=marker.time;
        }
    }
    error.clear();return true;
}
struct Sample { Core::Uuid texture; std::size_t frame=0; double time=0; std::string state; bool finished=false; glm::vec4 uvRect{0,0,1,1}; };
struct Event { std::string name,payload,state; std::size_t frame=0; std::uint64_t cycle=0; };
// CPU-only immutable asset and independent frame playback.
class FlipbookPlayer {
public:
    bool bind(std::shared_ptr<const Flipbook> asset,std::size_t state=0) {
        std::string error;if(!asset||!valid(*asset,error)||state>=asset->clips.size())return false;
        asset_=std::move(asset);state_=state;reset();return true;
    }
    bool play(std::string_view name,bool restart=false) {
        if(!asset_)return false;
        for(std::size_t i=0;i<asset_->clips.size();++i)if(asset_->clips[i].name==name) {
            if(i!=state_||restart){state_=i;reset();}playing_=true;return true;
        }
        return false;
    }
    bool seek(double time) {
        if(!asset_||!std::isfinite(time)||time<0||time>duration(clip()))return false;
        time_=time;entry_=false;events_.clear();finished_=false;return true;
    }
    bool setSpeed(double value){if(!std::isfinite(value)||value<0||value>100)return false;speed_=value;return true;}
    bool setLoopMode(int value){if(value<0||value>2)return false;loopMode_=value;return true;}
    void setPaused(bool value){paused_=value;}
    void stop(){playing_=false;events_.clear();}
    [[nodiscard]] const std::vector<Event>& events()const{return events_;}
    [[nodiscard]] std::uint64_t droppedEvents()const{return dropped_;}
    [[nodiscard]] bool bound()const{return bool(asset_);}
    [[nodiscard]] Sample sample()const {
        if(!asset_)return {};
        const auto index=frameAt(time_);return {clip().frames[index].texture,index,time_,clip().name,finished_,clip().frames[index].uvRect};
    }
    bool advance(double seconds,double timeScale=1) {
        events_.clear();
        if(!std::isfinite(seconds)||seconds<0||seconds>3600||!std::isfinite(timeScale)||timeScale<0||timeScale>100)return false;
        return advanceStep(seconds*speed_*timeScale);
    }
private:
    friend class AnimationGraphPlayer;
    bool advanceStep(double step) {
        events_.clear();
        if(!asset_||paused_||!playing_||finished_||step==0)return true;
        const double length=duration(clip()),old=time_;
        const bool loop=loopMode_==1||(loopMode_==0&&clip().loop);
        const double end=loop?old+step:std::min(length,old+step);
        const double epsilon=8*std::numeric_limits<double>::epsilon()*std::max(1.0,end);
        const double oldEpsilon=8*std::numeric_limits<double>::epsilon()*std::max(1.0,old);
        struct Due {double time;std::size_t marker;std::uint64_t cycle;};
        const auto compare=[](const Due& a,const Due& b){return a.time==b.time?a.marker>b.marker:a.time>b.time;};
        std::priority_queue<Due,std::vector<Due>,decltype(compare)> due(compare);
        std::uint64_t count=0;
        for(std::size_t i=0;i<clip().markers.size();++i) {
            const double t=clip().markers[i].time;
            std::uint64_t cycle=0;
            if(!entry_&&t<=old+oldEpsilon) {
                if(!loop)continue;
                cycle=std::uint64_t(std::floor(std::max(0.0,old-t)/length))+1;
            }
            const double first=t+double(cycle)*length;
            if(first>end+epsilon)continue;
            const auto n=loop?std::uint64_t(std::floor((end+epsilon-first)/length))+1:1;
            count+=n;due.push({first,i,cycle});
        }
        while(!due.empty()&&events_.size()<256) {
            const auto item=due.top();due.pop();const auto& marker=clip().markers[item.marker];
            events_.push_back({marker.name,marker.payload,clip().name,frameAt(marker.time),cycles_+item.cycle});
            const double next=marker.time+double(item.cycle+1)*length;
            if(loop&&next<=end+epsilon)due.push({next,item.marker,item.cycle+1});
        }
        dropped_+=count-events_.size();entry_=false;
        if(loop){const auto crossed=std::uint64_t(std::floor((end+epsilon)/length));cycles_+=crossed;time_=std::max(0.0,end-double(crossed)*length);if(time_<=epsilon)time_=0;}
        else {finished_=end+epsilon>=length;time_=finished_?length:end;}
        return true;
    }
    const Clip& clip()const{return asset_->clips[state_];}
    std::size_t frameAt(double time)const {const double epsilon=8*std::numeric_limits<double>::epsilon()*std::max(1.0,time);const auto found=std::upper_bound(ends_.begin(),ends_.end(),time+epsilon);return std::min<std::size_t>(std::size_t(found-ends_.begin()),ends_.size()-1);}
    void reset(){time_=0;cycles_=0;finished_=false;entry_=true;playing_=true;events_.clear();ends_.clear();double sum=0;for(const auto& f:clip().frames){sum+=f.duration;ends_.push_back(sum);}}
    std::shared_ptr<const Flipbook> asset_;std::size_t state_=0;double time_=0,speed_=1;
    int loopMode_=0;bool paused_=false,playing_=true,finished_=false,entry_=true;
    std::uint64_t cycles_=0,dropped_=0;std::vector<double> ends_;std::vector<Event> events_;
};
using FlipbookProvider=std::function<std::shared_ptr<const Flipbook>(Core::Uuid,std::string&)>;
}
