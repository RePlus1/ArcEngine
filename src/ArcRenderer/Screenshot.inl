#include <Arc/Renderer/Screenshot.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Core/Path.h>
#include <spdlog/spdlog.h>
#include <fstream>
#include <set>
#include <map>
#ifndef _WIN32
#include <bx/readerwriter.h>
#endif
#include <nlohmann/json.hpp>
#include <charconv>
#include <mutex>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define Arc Win32GdiArc
#include <wincodec.h>
#undef Arc
#include <wrl/client.h>
#pragma comment(lib,"windowscodecs.lib")
#endif

namespace Arc::Rendering::Screenshot
{
namespace
{
using Json=nlohmann::json;
using Clock=std::chrono::steady_clock;
constexpr std::uint64_t MiB=1024*1024;
constexpr std::uint64_t maxImage=128*MiB;
std::string env(const char* key, std::string fallback={})
{
    if (const char* value=std::getenv(key); value && *value) return value;
    return fallback;
}

std::uint64_t number(std::string_view value, std::uint64_t limit)
{
    std::uint64_t result=0;
    auto [end,err]=std::from_chars(value.data(),value.data()+value.size(),result);
    if(err!=std::errc{} || end!=value.data()+value.size() || result>limit)
        throw std::invalid_argument("invalid screenshot limit or selector");
    return result;
}

std::vector<std::string> split(std::string list)
{
    std::vector<std::string> values;
    for(std::size_t pos=0;pos<list.size();) {
        const auto end=list.find(',',pos);
        values.push_back(list.substr(pos,end-pos));
        if(end==std::string::npos)break;
        pos=end+1;
    }
    return values;
}

std::uint32_t checksum(std::string_view bytes)
{
    static constexpr auto table=[]{
        std::array<std::uint32_t,256> entries{};
        for(std::uint32_t i=0;i<256;++i) {
            auto v=i;
            for(int n=0;n<8;++n)v=(v>>1)^((v&1)?0xedb88320U:0);
            entries[i]=v;
        }
        return entries;
    }();
    std::uint32_t crc=~0U;
    for(unsigned char b:bytes)crc=table[(crc^b)&255]^(crc>>8);
    return ~crc;
}

std::string encode(std::uint32_t w,std::uint32_t h,std::uint32_t pitch,const void* bgra,
                   std::uint64_t size,bool flip,bool bmp)
{
    if(!bgra || !w || !h || w>16384 || h>16384 || std::uint64_t(w)*h*4>maxImage ||
        pitch<std::uint64_t(w)*4 || std::uint64_t(pitch)*h>size)
        throw std::invalid_argument("invalid BGRA image or image exceeds 128 MiB");
    const auto row=[&](unsigned y){
        return static_cast<const char*>(bgra)+std::size_t(flip?h-1-y:y)*pitch;
    };
    if(bmp) {
        std::string data;
        data.reserve(54+w*h*4);
        const auto u16=[&](unsigned v){data+=char(v);data+=char(v>>8);};
        const auto u32=[&](unsigned v){u16(v);u16(v>>16);};
        data+="BM";u32(54+w*h*4);u32(0);u32(54);u32(40);u32(w);u32(0U-h);
        u16(1);u16(32);u32(0);u32(w*h*4);u32(0);u32(0);u32(0);u32(0);
        for(unsigned y=0;y<h;++y)data.append(row(y),w*4);
        return data;
    }
#ifdef _WIN32
    // bimg uses stored DEFLATE blocks. WIC compresses without a second file.
    struct ComScope {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~ComScope() { if(SUCCEEDED(hr))CoUninitialize(); }
    } scope;
    using Microsoft::WRL::ComPtr;
    const auto check=[](HRESULT hr) {
        if(FAILED(hr))throw std::runtime_error("PNG encoder HRESULT "+std::to_string(hr));
    };
    if(scope.hr!=RPC_E_CHANGED_MODE)check(scope.hr);
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    ComPtr<IStream> stream;
    check(CreateStreamOnHGlobal(nullptr,TRUE,&stream));
    ComPtr<IWICBitmapEncoder> encoder;
    check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));
    check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame,nullptr));
    check(frame->Initialize(nullptr));
    check(frame->SetSize(w,h));
    auto format=GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&format));
    if(format!=GUID_WICPixelFormat32bppBGRA)throw std::runtime_error("PNG requires BGRA");
    for(unsigned y=0;y<h;++y)
        check(frame->WritePixels(1,w*4,w*4,reinterpret_cast<BYTE*>(const_cast<char*>(row(y)))));
    check(frame->Commit());
    check(encoder->Commit());
    STATSTG info{};
    check(stream->Stat(&info,STATFLAG_NONAME));
    if(!info.cbSize.QuadPart || info.cbSize.QuadPart>2*maxImage)throw std::runtime_error("invalid PNG length");
    std::string bytes(info.cbSize.LowPart,0);
    check(stream->Seek({},STREAM_SEEK_SET,nullptr));
    ULONG got=0;
    check(stream->Read(bytes.data(),info.cbSize.LowPart,&got));
    if(got!=bytes.size())throw std::runtime_error("short PNG read");
    return bytes;
#else
    bx::DefaultAllocator allocator;
    bx::MemoryBlock block(&allocator);
    bx::MemoryWriter writer(&block);
    bx::Error error;
    const auto count=bimg::imageWritePng(&writer,w,h,pitch,bgra,bimg::TextureFormat::BGRA8,flip,&error);
    if(!error.isOk() || count<=0 || std::uint32_t(count)>block.getSize())
        throw std::runtime_error("PNG encoding failed");
    return {static_cast<const char*>(block.more()),std::size_t(count)};
#endif
}

struct State {
    Path dir;
    std::ofstream log;
    std::string format, test;
    std::map<std::string,Json> ready;
    std::map<std::string,std::pair<int,unsigned>> pending;
    std::map<std::pair<std::uint32_t,std::size_t>,std::string> byContent;
    std::vector<std::string> order;
    std::set<unsigned> frames,views;
    std::set<std::string> events,seenEvents;
    std::set<std::pair<unsigned,unsigned>> received;
    std::uint64_t limit=0,reserve=0,used=0;
    unsigned maxCount=0;
    bool stopped=false,finished=false;
    Clock::time_point start=Clock::now();

    void record(Json entry) {
        entry["case"]=test;
        entry["us"]=std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count();
        log<<entry.dump()<<'\n'<<std::flush;
        if(!log)throw std::runtime_error("screenshot manifest write failed");
    }
    bool fail(const std::string& name,const std::string& reason) {
        if(!stopped) {
            stopped=true;
            spdlog::error("Screenshot incomplete [{}]: {}",name,reason);
            if(log.is_open())try {record({{"status","failed"},{"name",name},{"reason",reason}});}catch(...){}
        }
        return false;
    }
    void space(std::uint64_t bytes) const {
        if(bytes>limit-used)throw std::runtime_error("screenshot batch byte limit");
        const auto available=std::filesystem::space(dir).available;
        if(available==std::uintmax_t(-1) || available<reserve+bytes)
            throw std::runtime_error("screenshot free space reserve");
    }
    std::string key(std::string name) const {
        if(name.ends_with(".bmp") || name.ends_with(".png"))name.resize(name.size()-4);
        if(name.empty() || name=="." || name==".." || name.find_first_of("/\\:")!=std::string::npos ||
            name.find('\0')!=std::string::npos || name.size()>200)throw std::invalid_argument("invalid screenshot name");
        return name+"."+format;
    }
    void open(const Path& directory) {
        if(!dir.empty()) {
            if(dir!=directory.lexically_normal() || finished)throw std::runtime_error("screenshot batch changed or closed");
            return;
        }
        if(!directory.is_absolute() || !std::filesystem::is_directory(directory))
            throw std::runtime_error("screenshot directory must exist and be absolute");
        dir=directory.lexically_normal();
        const auto manifest=dir/"screenshots.jsonl";
        if(!Core::writeNewTextFileAtomic(manifest,""))throw std::runtime_error("screenshot batch exists or is not writable");
        log.open(manifest,std::ios::binary|std::ios::app);
        format=env("ARC_SCREENSHOT_FORMAT","png");
        const auto utf=dir.filename().u8string();
        test=env("ARC_SCREENSHOT_CASE",std::string(utf.begin(),utf.end()));
        const auto reason=env("ARC_SCREENSHOT_REASON");
        if(format!="png" && (format!="bmp" || reason.empty()))
            throw std::invalid_argument("BMP requires ARC_SCREENSHOT_REASON; expected png or bmp");
        limit=number(env("ARC_SCREENSHOT_MAX_BYTES","1073741824"),1ULL<<50);
        reserve=number(env("ARC_SCREENSHOT_MIN_FREE","536870912"),1ULL<<50);
        maxCount=unsigned(number(env("ARC_SCREENSHOT_MAX_COUNT","1024"),100000));
        for(const auto& v:split(env("ARC_SCREENSHOT_VIEWS")))views.insert(unsigned(number(v,65535)));
        for(const auto& f:split(env("ARC_SCREENSHOT_FRAME"))) {
            const auto n=unsigned(number(f,1000000));
            if(!n)throw std::invalid_argument("screenshot frames start at one");
            frames.insert(n);
        }
        for(const auto& e:split(env("ARC_SCREENSHOT_EVENTS"))) {
            if(e!="transition" && e!="game" && e!="physics" && e!="marquee" && e!="gizmo")
                throw std::invalid_argument("unknown screenshot event");
            events.insert(e);
        }
        if(!env("ARC_SCREENSHOT_GIZMOS").empty())events.insert("gizmo");
        record({{"status","started"},{"format",format},{"reason",reason},{"frames",frames},{"views",views},
                {"events",events},{"maxBytes",limit},{"minFree",reserve},{"maxCount",maxCount}});
        space(0);
    }
    void publish(std::string name,Json info) {
        if(ready.size()>=maxCount)throw std::runtime_error("screenshot count limit");
        info["status"]="saved";info["name"]=name;
        record(info);
        order.push_back(name);
        ready.emplace(name,std::move(info));
    }
};
struct Session : State { std::mutex mutex; };
Session session;
}

bool failed() { std::scoped_lock lock(session.mutex);return session.stopped; }

bool save(const Path& directory,std::string name,std::uint32_t width,std::uint32_t height,
          std::uint32_t pitch,const void* bgra,std::uint64_t size,bool flip,int view,std::uint32_t frame)
{
    auto& s=session;
    std::scoped_lock lock(s.mutex);
    if(s.stopped)return false;
    try {
        s.open(directory);
        name=s.key(name);
        if(auto it=s.pending.find(name);it!=s.pending.end()) {
            view=it->second.first;frame=it->second.second;
            s.pending.erase(it);
        }
        if(s.ready.contains(name))return s.fail(name,"duplicate screenshot name");
        if(s.ready.size()>=s.maxCount)return s.fail(name,"screenshot count limit");
        s.space(0);
        const auto begin=Clock::now();
        const auto bytes=encode(width,height,pitch,bgra,size,flip,s.format=="bmp");
        const auto crc=checksum(bytes);
        const auto hash=std::make_pair(crc,bytes.size());
        std::string path=name;
        if(const auto it=s.byContent.find(hash);it!=s.byContent.end()) {
            std::ifstream previous(s.dir/Core::pathFromUtf8(it->second),std::ios::binary);
            std::array<char,16384> buffer;
            for(std::size_t i=0;i<bytes.size();) {
                const auto count=std::min(buffer.size(),bytes.size()-i);
                if(!previous.read(buffer.data(),count) || std::memcmp(buffer.data(),bytes.data()+i,count))break;
                i+=count;
                if(i==bytes.size() && previous.peek()==EOF)path=it->second;
            }
        }
        if(path==name) {
            s.space(bytes.size());
            std::string error;
            if(!Core::writeNewTextFileAtomic(s.dir/Core::pathFromUtf8(path),bytes,&error))return s.fail(name,error);
            s.used+=bytes.size();
            s.byContent.emplace(hash,path);
        }
        s.publish(name,{{"path",path},{"view",view},{"frame",frame},{"width",width},{"height",height},
            {"format",s.format},{"bytes",bytes.size()},{"crc32",crc},{"stored",path==name},
            {"writeUs",std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-begin).count()}});
        if(view>=0 && frame)s.received.emplace(unsigned(view),frame);
        return true;
    } catch(const std::exception& e){return s.fail(name,e.what());}
}

bool alias(const Path& directory,std::string name,std::string source)
{
    auto& s=session;
    std::scoped_lock lock(s.mutex);
    if(s.stopped)return false;
    try {
        s.open(directory);
        name=s.key(name);
        source=s.key(source);
        if(s.ready.contains(name) || !s.ready.contains(source))return s.fail(name,"duplicate alias or source missing");
        auto copy=s.ready.at(source);
        copy["stored"]=false;copy["source"]=source;copy["writeUs"]=0;
        s.publish(name,std::move(copy));
        return true;
    } catch(const std::exception& e){return s.fail(name,e.what());}
}

std::vector<std::string> names(const Path& directory)
{
    std::scoped_lock lock(session.mutex);
    if(directory.lexically_normal()!=session.dir)return {};
    return session.order;
}

Path file(const Path& directory,std::string name)
{
    auto& s=session;
    std::scoped_lock lock(s.mutex);
    if(directory.lexically_normal()!=s.dir){spdlog::warn("unexpected screenshot folder {}",directory.string());return {};}
    try {
        const auto it=s.ready.find(s.key(name));
        if(it!=s.ready.end()) {
            auto result=s.dir/Core::pathFromUtf8(it->second.at("path").get<std::string>());
            return result;
        }
    }catch(const std::exception&){ }
    return {};
}

bool begin(const Path& directory,unsigned width,unsigned height)
{
    auto& s=session;
    std::scoped_lock lock(s.mutex);
    try {
        if(s.finished)static_cast<State&>(s)=State{};
        s.open(directory);
        const auto selected=s.frames.size()*std::max<std::size_t>(1,s.views.size());
        const auto planned=number(env("ARC_SCREENSHOT_ESTIMATE_COUNT","1"),100000);
        const auto parallel=number(env("ARC_SCREENSHOT_PARALLEL","1"),64);
        width=std::max(width,unsigned(number(env("ARC_SCREENSHOT_WIDTH","0"),16384)));
        height=std::max(height,unsigned(number(env("ARC_SCREENSHOT_HEIGHT","0"),16384)));
        const auto count=std::max<std::uint64_t>(planned,selected);
        if(!parallel || !count || selected>s.maxCount || width>16384 || height>16384)
            return s.fail("preflight","invalid dimensions or screenshot count exceeds limit");
        const auto estimate=std::uint64_t(width)*height*4*count;
        s.record({{"status","estimate"},{"width",width},{"height",height},{"planned",count},
                  {"parallel",parallel},{"rawBytes",estimate*parallel}});
        s.space(selected ? estimate : std::uint64_t(width)*height*4);
        if(std::filesystem::space(s.dir).available < s.reserve+estimate*parallel)
            return s.fail("preflight","insufficient space for planned concurrent captures");
        return true;
    }catch(const std::exception& e){return s.fail("preflight",e.what());}
}

// Selection sets are immutable after begin, before the renderer thread starts.
bool wants(unsigned view,unsigned frame,std::string_view event={})
{
    const auto& s=session;
    return (s.views.empty() || s.views.contains(view)) &&
        (event.empty()?s.frames.contains(frame):s.events.contains(std::string(event)));
}

std::string queueRequest(unsigned view,unsigned frame,const std::string& label)
{
    auto& s=session;
    std::string name;
    {
        std::scoped_lock lock(s.mutex);
        if(s.stopped || s.finished)return {};
        try {
            name=s.key("view-"+std::to_string(view)+label);
            if(s.pending.size()>=8 || s.pending.size()+s.ready.size()>=s.maxCount ||
               s.ready.contains(name) || !s.pending.emplace(name,std::make_pair(view,frame)).second) {
                s.fail(name,"request queue full, count limit or duplicate name");
                return {};
            }
            for(const auto& event:s.events) {
                const auto prefix=event=="transition"?"-projection-transition-":"-"+event;
                if(label.starts_with(prefix))s.seenEvents.insert(event);
            }
            s.record({{"status","requested"},{"view",view},{"frame",frame},{"name",name}});
        } catch(const std::exception& e){s.fail(label,e.what());return {};}
    }
    return name;
}

int finish(int exitCode)
{
    auto& s=session;
    std::scoped_lock lock(s.mutex);
    if(!s.dir.empty() && !s.finished) {
        try {
            for(const auto& [name,at]:s.pending)
                s.record({{"status","missing"},{"name",name},{"view",at.first},{"frame",at.second},{"reason","callback not received"}});
            if(!s.pending.empty())s.fail("finish","missing GPU callbacks");
            for(auto frame:s.frames) {
                const auto check=[&](int view,bool present) {
                    if(!present) {
                        s.record({{"status","missing"},{"frame",frame},{"view",view},{"reason","requested frame not captured"}});
                        s.fail("finish","missing required frame");
                    }
                };
                if(s.views.empty())check(-1,std::ranges::any_of(s.received,[&](auto p){return p.second==frame;}));
                else for(auto view:s.views)check(int(view),s.received.contains({view,frame}));
            }
            for(const auto& event:s.events)if(!s.seenEvents.contains(event)) {
                s.record({{"status","missing"},{"event",event},{"reason","event did not occur"}});
                s.fail(event,"missing requested GPU event");
            }
            if(s.log.is_open())s.record({{"status",s.stopped?"incomplete":exitCode?"failed":"complete"},
                {"exit",exitCode?exitCode:s.stopped?4:0},{"bytes",s.used},{"count",s.ready.size()}});
        }catch(const std::exception& e){s.fail("finish",e.what());}
        s.finished=true;
        s.log.close();
    }
    return exitCode?exitCode:s.stopped?4:0;
}
}
