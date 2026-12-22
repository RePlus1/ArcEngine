#include <Arc/Core/CrashCapture.h>
#include <Arc/Core/Path.h>
#include <atomic>
#if defined(_WIN32)
#include <DbgHelp.h>
#endif
namespace Arc::Core {
class CrashCapture::Impl {
public:
    std::filesystem::path dump,pending,metadata,nativeDump,statusPath;
    bool active=false;
    bool pendingOwned=false,statusOwned=false,metadataOwned=false;
#if defined(_WIN32)
    using WriteDump=BOOL(WINAPI*)(HANDLE,DWORD,HANDLE,MINIDUMP_TYPE,PMINIDUMP_EXCEPTION_INFORMATION,PMINIDUMP_USER_STREAM_INFORMATION,PMINIDUMP_CALLBACK_INFORMATION);
    static inline std::atomic<Impl*> owner=nullptr;
    HMODULE library=nullptr;WriteDump write=nullptr;
    HANDLE file=INVALID_HANDLE_VALUE,status=INVALID_HANDLE_VALUE,request=nullptr,done=nullptr,thread=nullptr;
    LPTOP_LEVEL_EXCEPTION_FILTER previous=nullptr;
    std::atomic<bool> stopping=false,crashing=false;
    EXCEPTION_POINTERS* exception=nullptr;DWORD faultThread=0;
    static DWORD WINAPI worker(void* context) noexcept {
        auto& state=*static_cast<Impl*>(context);
        if(WaitForSingleObject(state.request,INFINITE)!=WAIT_OBJECT_0 || state.stopping.load())return 0;
        MINIDUMP_EXCEPTION_INFORMATION info{state.faultThread,state.exception,FALSE};
        auto ok=state.write(GetCurrentProcess(),GetCurrentProcessId(),state.file,MiniDumpNormal,&info,nullptr,nullptr);
        DWORD dumpError=ok?0:GetLastError(),renameError=0;
        if(!FlushFileBuffers(state.file)){ok=FALSE;dumpError=GetLastError();}
        CloseHandle(state.file);state.file=INVALID_HANDLE_VALUE;
        if(ok && !MoveFileExW(state.pending.c_str(),state.nativeDump.c_str(),MOVEFILE_WRITE_THROUGH)){renameError=GetLastError();ok=FALSE;}
        DWORD words[4]={1,ok?1UL:0UL,dumpError,renameError},written=0;
        SetFilePointer(state.status,0,nullptr,FILE_BEGIN);WriteFile(state.status,words,sizeof(words),&written,nullptr);FlushFileBuffers(state.status);
        CloseHandle(state.status);state.status=INVALID_HANDLE_VALUE;
        SetEvent(state.done);return 0;
    }
    static LONG WINAPI filter(EXCEPTION_POINTERS* exception) noexcept {
        auto* state=owner.load(std::memory_order_acquire);
        if(!state || state->crashing.exchange(true))return EXCEPTION_EXECUTE_HANDLER;
        state->faultThread=GetCurrentThreadId();state->exception=exception;
        SetEvent(state->request);WaitForSingleObject(state->done,5000);
        return EXCEPTION_EXECUTE_HANDLER;
    }
    void close()noexcept {
        if(active){SetUnhandledExceptionFilter(previous);owner.store(nullptr,std::memory_order_release);active=false;}
        stopping.store(true);if(request)SetEvent(request);
        if(thread){WaitForSingleObject(thread,INFINITE);CloseHandle(thread);thread=nullptr;}
        if(file!=INVALID_HANDLE_VALUE){CloseHandle(file);file=INVALID_HANDLE_VALUE;}
        if(status!=INVALID_HANDLE_VALUE){CloseHandle(status);status=INVALID_HANDLE_VALUE;}
        if(request){CloseHandle(request);request=nullptr;}if(done){CloseHandle(done);done=nullptr;}
        if(library){FreeLibrary(library);library=nullptr;}
        // Only this object's empty reserved FILE, never a dump, directory or cache.
        if(!crashing.load()) {
            if(pendingOwned)DeleteFileW(pending.c_str());if(metadataOwned)DeleteFileW(metadata.c_str());if(statusOwned)DeleteFileW(statusPath.c_str());
        }
        pendingOwned=statusOwned=metadataOwned=false;
    }
#else
    void close()noexcept{}
#endif
    ~Impl(){close();}
};
CrashCapture::CrashCapture():impl_(std::make_unique<Impl>()){}
CrashCapture::~CrashCapture()=default;
bool CrashCapture::available()const noexcept{return impl_->active;}
const std::filesystem::path& CrashCapture::dumpPath()const noexcept{return impl_->dump;}
bool CrashCapture::install(const std::filesystem::path& directory,std::string buildId,std::string& error) {
#if defined(_WIN32)
    auto& state=*impl_;
    if(state.active || Impl::owner.load()){error="Crash capture already installed";return false;}
    if(!directory.is_absolute() || buildId.empty() || buildId.size()>128){error="Absolute crash directory and bounded build identifier required";return false;}
    try {
        std::filesystem::create_directories(directory);
        std::size_t retained=0;for(const auto& entry:std::filesystem::directory_iterator(directory))if(entry.path().filename().wstring().ends_with(L".dmp.json"))++retained;
        if(retained>=32){error="Crash retention limit reached; existing dumps were retained";return false;}
        state.library=LoadLibraryExW(L"dbghelp.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!state.library){error="System DbgHelp unavailable";return false;}
        state.write=reinterpret_cast<Impl::WriteDump>(GetProcAddress(state.library,"MiniDumpWriteDump"));
        if(!state.write){error="MiniDumpWriteDump unavailable";state.close();return false;}
        state.dump=directory/("crash-"+Uuid::generate().toString()+".dmp");state.nativeDump=nativeFilePath(state.dump);state.pending=state.nativeDump;state.pending+=".pending";
        state.file=CreateFileW(state.pending.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        state.pendingOwned=state.file!=INVALID_HANDLE_VALUE;
        state.statusPath=state.nativeDump;state.statusPath+=".status";
        state.status=CreateFileW(state.statusPath.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        state.statusOwned=state.status!=INVALID_HANDLE_VALUE;
        state.request=CreateEventW(nullptr,TRUE,FALSE,nullptr);state.done=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(state.file==INVALID_HANDLE_VALUE || state.status==INVALID_HANDLE_VALUE || !state.request || !state.done){error="Crash capture handles unavailable";state.close();return false;}
        DWORD pendingStatus[4]={1,0,ERROR_IO_PENDING,0},written=0;
        if(!WriteFile(state.status,pendingStatus,sizeof(pendingStatus),&written,nullptr)||written!=sizeof(pendingStatus)||!FlushFileBuffers(state.status)) {error="Crash status reservation failed";state.close();return false;}
        state.metadata=state.nativeDump;state.metadata+=".json";
        if(!writeNewTextFileAtomic(state.metadata,DiagJson{{"formatVersion",1},{"engineVersion",version()},{"buildId",buildId},
            {"architecture","x64"},{"dump",state.dump.filename().string()},{"kind","MiniDumpNormal"},
            {"sensitiveMemory",true},{"automaticUpload",false},{"timeoutMs",5000},{"statusFile",state.statusPath.filename().string()},
            {"statusLayout","four little-endian uint32: version, complete, dumpError, renameError; IO_PENDING means capture unfinished"},
            {"limitations","In-process dedicated writer; forced termination and severe corruption may prevent capture"}}.dump(2),&error)){state.close();return false;}
        state.metadataOwned=true;
        state.thread=CreateThread(nullptr,0,&Impl::worker,&state,0,nullptr);
        if(!state.thread){error="Crash writer thread unavailable";state.close();return false;}
        state.stopping.store(false);state.crashing.store(false);
        Impl* empty=nullptr;if(!Impl::owner.compare_exchange_strong(empty,&state)){error="Crash capture owner changed";state.close();return false;}
        state.previous=SetUnhandledExceptionFilter(&Impl::filter);state.active=true;error.clear();return true;
    }catch(const std::exception& e){error=e.what();state.close();return false;}
#else
    (void)directory;(void)buildId;error="Native crash capture requires Windows";return false;
#endif
}
bool copyCrashAttachment(const std::filesystem::path& source,const std::filesystem::path& destination,bool confirmed,std::string& error) {
    if(!confirmed){error="A separate confirmation is required to include potentially sensitive dump memory";return false;}
    try {
        if(!source.is_absolute()||!destination.is_absolute()||source.extension()!=".dmp"||destination.extension()!=".dmp"
            || std::filesystem::is_symlink(source)||std::filesystem::file_size(source)>64ULL*1024*1024)
            throw std::runtime_error("Invalid dump selection or dump exceeds 64 MiB attachment bound");
        std::ifstream input(nativeFilePath(source),std::ios::binary);char magic[4]{};input.read(magic,4);
        if(!input || std::string_view(magic,4)!="MDMP")throw std::runtime_error("Selected file is not a native minidump");
        std::filesystem::copy_file(nativeFilePath(source),nativeFilePath(destination));error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}
}
