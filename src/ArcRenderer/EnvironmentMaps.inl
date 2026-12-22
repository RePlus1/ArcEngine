// One producer per renderer. Only the render thread owns bgfx handles.
// A removed/replaced source loses its ticket even if its UUID is reused.
class EnvironmentMaps final {
    using Clock=std::chrono::steady_clock;
    using Pixels=std::vector<std::uint16_t>;
    static constexpr unsigned size=Assets::Ibl::defaultWidth;
    static constexpr unsigned width=Assets::Ibl::atlasWidth(size),height=Assets::Ibl::atlasHeight(size);
    struct Entry {
        std::uint64_t revision=0,ticket=0;
        bool failed=false;
        bgfx::TextureHandle handle=BGFX_INVALID_HANDLE;
    };
    std::map<Core::Uuid,Entry> entries;
    std::future<Pixels> worker;
    std::uint64_t serial=0,active=0;
    Core::Uuid loading;
    Clock::time_point started;

    static void upload(Entry& entry,Core::Uuid id,const Pixels& data,Clock::time_point start)
    {
        if(data.size()!=width*height*4) throw std::runtime_error("IBL_ATLAS_SIZE");
        const auto before=Clock::now();
        auto handle=bgfx::createTexture2D(width,height,false,1,bgfx::TextureFormat::RGBA16F,
            BGFX_SAMPLER_U_CLAMP|BGFX_SAMPLER_V_CLAMP,bgfx::copy(data.data(),width*height*8));
        if(!bgfx::isValid(handle)) throw std::runtime_error("IBL_UPLOAD_FAILED");
        entry.handle=handle;
        spdlog::info("IBL_READY {} width={} bytes={} prepare_ms={} submit_us={}",id.toString(),size,
            width*height*8,std::chrono::duration<double,std::milli>(before-start).count(),
            std::chrono::duration<double,std::micro>(Clock::now()-before).count());
    }
    void poll()
    {
        if(!worker.valid() || worker.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
        auto it=entries.find(loading);
        const bool current=it!=entries.end() && it->second.ticket==active &&
            it->second.revision==Assets::iblRevision(loading);
        try {
            auto data=worker.get();
            if(current) upload(it->second,loading,data,started);
        } catch(const std::exception& e) {
            if(current) {
                it->second.failed=true;
                spdlog::warn("IBL_RAW_FALLBACK {}: {}",loading.toString(),e.what());
            }
        }
    }
public:
    void remove(Core::Uuid id)
    {
        auto it=entries.find(id);
        if(it==entries.end()) return;
        if(bgfx::isValid(it->second.handle)) bgfx::destroy(it->second.handle);
        entries.erase(it);
    }
    void clear()
    {
        while(!entries.empty()) remove(entries.begin()->first);
        if(worker.valid()) worker.wait();
        worker={};
    }
    bgfx::TextureHandle resolve(Core::Uuid id)
    {
        poll();
        const auto revision=Assets::iblRevision(id);
        if(auto it=entries.find(id);it!=entries.end() && it->second.revision!=revision) remove(id);
        auto& entry=entries[id];
        if(entry.failed || bgfx::isValid(entry.handle)) return entry.handle;
        entry.revision=revision;
        const bool packaged=Assets::packagedIbl(id);
        if(!packaged && worker.valid()) return entry.handle;
        try {
            if(!revision) throw std::runtime_error("IBL_SOURCE_UNREGISTERED");
            if(!bgfx::isTextureValid(0,false,1,bgfx::TextureFormat::RGBA16F,0) ||
               bgfx::getCaps()->limits.maxTextureSize<height)
                throw std::runtime_error("IBL_ATLAS_UNSUPPORTED");
            if(packaged) {
                const auto start=Clock::now();
                upload(entry,id,Assets::loadOrBuildObservedIbl(id),start);
            } else {
                active=entry.ticket=++serial;
                loading=id;
                started=Clock::now();
                worker=std::async(std::launch::async,[id]{return Assets::loadOrBuildObservedIbl(id);});
                spdlog::info("IBL_PENDING {} using source until ready",id.toString());
            }
        } catch(const std::exception& e) {
            if(packaged) throw;
            entry.failed=true;
            spdlog::warn("IBL_RAW_FALLBACK {}: {}",id.toString(),e.what());
        }
        return entry.handle;
    }
};
