#include "IblStorage.h"
#include "IblPrefilter.h"
#include <Arc/Assets/EnvironmentImage.h>
#include <Arc/Core/AtomicFile.h>
#include <fstream>
#include <mutex>
#include <array>
#include <algorithm>
#include <sstream>

namespace Arc::Assets::IblStorage
{
namespace fs = std::filesystem;
namespace
{
struct Session { fs::path assets, cache; Core::Uuid token; };
struct Binding {
    Core::Uuid session;
    fs::path cache, package;
    std::string key;
    fs::path assets, source;
    std::string hash;
    std::uint64_t revision=0;
    bool player=false;
};
struct Registry {
    std::mutex mutex;
    std::vector<Session> sessions;
    std::map<Core::Uuid,Binding> bindings;
    std::uint64_t serial=0;
    void publish(Core::Uuid id,Binding next)
    {
        auto& old=bindings[id];
        if (old.revision && old.player==next.player && old.key==next.key && old.session==next.session &&
            old.package==next.package && old.cache==next.cache && old.source==next.source) return;
        next.revision=++serial;
        old=std::move(next);
    }
};
Registry& state() { static Registry r; return r; }

Binding binding(Core::Uuid id)
{
    auto& r=state();
    std::lock_guard lock(r.mutex);
    auto it=r.bindings.find(id);
    return it==r.bindings.end()?Binding{}:it->second;
}

std::string identity(const AssetRecord& a, std::string_view hash)
{
    AssetMetadata meta{1,a.id,a.type,a.importer,a.importerVersion,a.importSettings};
    return AssetCache::cacheKey(std::string(hash)+":"+a.id.toString()+
        (isEnvironmentImage(a.relativePath)?":linear":":srgb")+
        ":ibl1:"+std::to_string(Ibl::version)+":"+std::to_string(Ibl::defaultWidth),meta);
}

constexpr std::size_t words=std::size_t(Ibl::atlasWidth(Ibl::defaultWidth))
                            *Ibl::atlasHeight(Ibl::defaultWidth)*4;
using Atlas=std::vector<std::uint16_t>;
std::string_view bytes(const Atlas& v)
{
    return {reinterpret_cast<const char*>(v.data()),v.size()*sizeof(std::uint16_t)};
}
std::string prefix(const Binding& b,unsigned w,unsigned h)
{
    return "ARC_IBL_1 "+b.key+" "+std::to_string(w)+" "+std::to_string(h)+"\n";
}
void checkInput(Core::Uuid id,unsigned w,unsigned h,std::span<const float> pixels)
{
    if (!id.isValid() || !w || !h || w>16384 || h>16384 ||
        std::uint64_t(w)*h!=pixels.size()/4 || pixels.size()%4)
        throw std::runtime_error("IBL_INVALID_INPUT");
}
void ensureContained(const fs::path& root,const fs::path& file)
{
    const auto relative=fs::weakly_canonical(file).lexically_relative(fs::weakly_canonical(root));
    if (relative.empty() || relative.is_absolute() || *relative.begin()==".." || fs::is_symlink(file))
        throw std::runtime_error("IBL_PATH_INVALID");
}

// Fixed-size header fields after the identity line: decoded-pixel hash and
// digest over header + binary payload. Validate length before allocating.
Atlas read(const fs::path& file,const std::string& head,std::string_view pixelHash)
{
    std::error_code ec;
    if (fs::file_size(file,ec)!=head.size()+128+words*2 || ec) return {};
    std::ifstream in(file,std::ios::binary);
    std::string header(head.size()+64,'\0'),digest(64,'\0');
    if (!in.read(header.data(),header.size()) || !header.starts_with(head) ||
        (!pixelHash.empty() && !header.ends_with(pixelHash)) || !in.read(digest.data(),64)) return {};
    Atlas data(words);
    if (!in.read(reinterpret_cast<char*>(data.data()),words*2) || in.peek()!=EOF) return {};
    if (AssetCache::hashText(header+AssetCache::hashText(bytes(data)))!=digest) return {};
    return data;
}

// The package already contains linear filtered data. The source hash in
// the identity binds it to the shipped texture without decoding it again.
Atlas readPackage(const Binding& b,Core::Uuid id,unsigned w=0,unsigned h=0)
{
    const auto file=b.package/packagePath(id);
    ensureContained(b.package,file);
    if (!w) {
        std::ifstream input(file,std::ios::binary);
        char line[128]{};
        if (input.getline(line,sizeof line)) {
            std::string magic,key;
            std::istringstream fields(line);
            fields>>magic>>key>>w>>h;
        }
    }
    if (w && h && w<=16384 && h<=16384) {
        auto data=read(file,prefix(b,w,h),{});
        if (!data.empty()) return data;
    }
    throw std::runtime_error("IBL_PACKAGE_INVALID: "+id.toString());
}

Atlas obtain(const Binding& b,Core::Uuid id,unsigned w,unsigned h,std::span<const float> pixels,
             std::string* exported=nullptr)
{
    checkInput(id,w,h,pixels);
    const auto head=prefix(b,w,h);
    if (!b.package.empty()) return readPackage(b,id,w,h);
    if (b.cache.empty()) return Ibl::build(w,h,pixels);
    const auto pixelHash=AssetCache::hashText({reinterpret_cast<const char*>(pixels.data()),pixels.size_bytes()});
    const auto header=head+pixelHash;
    const auto key=AssetCache::hashText(header);
    const auto file=b.cache/AssetCache::relativePath(id,key);
    // Only equivalent inputs serialize. New inputs use distinct paths even
    // when an older generation completes after a same-UUID reimport.
    static std::array<std::mutex,64> stripes;
    std::lock_guard guard(stripes[std::hash<std::string>{}(key)%stripes.size()]);
    ensureContained(b.cache,file);
    auto data=read(file,head,pixelHash);
    if (!data.empty() && !exported) return data;
    if (data.empty()) data=Ibl::build(w,h,pixels);
    if (data.size()!=words) throw std::runtime_error("IBL_ATLAS_SIZE");
    std::string blob=header+AssetCache::hashText(header+AssetCache::hashText(bytes(data)));
    blob.append(bytes(data));
    // Export planning is read-only, including on a cold cache.
    if (exported) {
        *exported=std::move(blob);
        return {};
    }
    fs::create_directories(file.parent_path());
    std::string error;
    if (!Core::writeTextFileAtomic(file,blob,&error))
        throw std::runtime_error("IBL_CACHE_WRITE_FAILED: "+error);
    return data;
}
}

void attach(const fs::path& assets,const fs::path& cache,Core::Uuid session)
{
    auto& r=state();
    std::lock_guard lock(r.mutex);
    r.sessions.push_back({assets,cache,session});
}
void detach(Core::Uuid session) noexcept
{
    auto& r=state();
    std::lock_guard lock(r.mutex);
    std::erase_if(r.sessions,[&](const Session& s){return s.token==session;});
    std::erase_if(r.bindings,[&](const auto& p){return !p.second.player && p.second.session==session;});
}
void observe(const fs::path& assets,const AssetRecord& texture)
{
    if (texture.contentHash.empty()) return;
    auto& r=state();
    std::lock_guard lock(r.mutex);
    for (auto it=r.sessions.rbegin();it!=r.sessions.rend();++it) {
        if (it->assets!=assets.lexically_normal()) continue;
        auto old=r.bindings.find(texture.id);
        if (old!=r.bindings.end() && old->second.player) return;
        r.publish(texture.id,{it->token,it->cache,{},identity(texture,texture.contentHash),
                                it->assets,it->assets/texture.relativePath,texture.contentHash});
        return;
    }
}
fs::path packagePath(Core::Uuid id)
{
    return fs::path("RuntimeIbl")/(id.toString()+".ibl");
}
void bindPlayer(const AssetRecord& texture,const fs::path& source,const fs::path& cache,
                const fs::path& packageRoot,Core::Uuid session)
{
    auto hash=AssetCache::hashFile(source);
    if (!hash) throw std::runtime_error("IBL_SOURCE_UNREADABLE");
    Binding entry{session,cache,packageRoot,identity(texture,*hash),source.parent_path(),source,*hash};
    entry.player=true;
    // Validate before publishing even an inactive draft. Scene changes can
    // then reject a broken package while the previous scene is still live.
    if (!packageRoot.empty()) readPackage(entry,texture.id);
    auto& r=state();
    std::lock_guard lock(r.mutex);
    r.publish(texture.id,std::move(entry));
}
void unbindPlayer(Core::Uuid id,Core::Uuid session)
{
    auto& r=state();
    std::lock_guard lock(r.mutex);
    auto it=r.bindings.find(id);
    if (it!=r.bindings.end() && it->second.player && it->second.session==session) r.bindings.erase(it);
}
std::string prepareExport(const AssetRecord& texture,std::string_view sourceHash,const fs::path& cache,
                       std::uint32_t w,std::uint32_t h,std::span<const float> pixels)
{
    std::string blob;
    obtain({{},cache,{},identity(texture,sourceHash),{},{},{}},texture.id,w,h,pixels,&blob);
    return blob;
}
}

namespace Arc::Assets
{
bool packagedIbl(Core::Uuid id) { return !IblStorage::binding(id).package.empty(); }
bool observedIbl(Core::Uuid id) { return iblRevision(id)!=0; }
std::uint64_t iblRevision(Core::Uuid id)
{
    auto& r=IblStorage::state();
    std::lock_guard lock(r.mutex);
    auto it=r.bindings.find(id);
    return it==r.bindings.end()?0:it->second.revision;
}
std::vector<std::uint16_t> loadOrBuildObservedIbl(Core::Uuid id)
try
{
    const auto b=IblStorage::binding(id);
    if (b.source.empty()) throw std::runtime_error("IBL_SOURCE_UNREGISTERED");
    IblStorage::ensureContained(b.assets,b.source);
    if (AssetCache::hashFile(b.source)!=b.hash) throw std::runtime_error("IBL_SOURCE_CHANGED");
    std::vector<std::uint16_t> data;
    if (!b.package.empty()) data=IblStorage::readPackage(b,id);
    else {
        const auto image=IblStorage::panorama(b.source);
        if (AssetCache::hashFile(b.source)!=b.hash) throw std::runtime_error("IBL_SOURCE_CHANGED");
        data=IblStorage::obtain(b,id,image.width,image.height,image.rgba);
    }
    const auto current=IblStorage::binding(id);
    if (current.revision!=b.revision)
        throw std::runtime_error("IBL_OBSERVATION_EXPIRED");
    return data;
}
catch (const std::runtime_error&) { throw; }
catch (const std::exception& e) { throw std::runtime_error(e.what()); }
std::vector<std::uint16_t> loadOrBuildIbl(Core::Uuid id,std::uint32_t w,std::uint32_t h,
                                         std::span<const float> pixels)
{
    try { return IblStorage::obtain(IblStorage::binding(id),id,w,h,pixels); }
    catch (const std::runtime_error&) { throw; }
    catch (const std::exception& e) { throw std::runtime_error(e.what()); }
}
}
