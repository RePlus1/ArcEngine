#include <Arc/Core/AtomicFile.h>
#include <Arc/Core/Uuid.h>
#include <Arc/Core/Path.h>
#include <fstream>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#include <Windows.h>
#endif

namespace {
bool atomicTextFile(const std::filesystem::path& path,
    std::string_view text, std::string* error,bool replace)
{
    auto fail = [&](const char* message) { if (error) *error = message; return false; };
    if (path.empty() || path.filename().empty()) return fail("Empty asset path");
    const auto target=Arc::Core::nativeFilePath(path);
    std::error_code ec;
    if (!target.parent_path().empty() && !std::filesystem::is_directory(target.parent_path(), ec))
        return fail("Asset directory does not exist");
    auto temporary=target.parent_path()/(".arc-"+Arc::Core::Uuid::generate().toString()+".tmp");
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) return fail("Unable to create temporary asset file");
        output.write(text.data(), static_cast<std::streamsize>(text.size()));
        output.flush();
        if (!output)
        {
            output.close();
            std::filesystem::remove(temporary, ec);
            return fail("Unable to write asset file");
        }
    }
#ifdef _WIN32
    const bool replaced = MoveFileExW(temporary.c_str(), target.c_str(),
        (replace ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH) != 0;
#else
    if(replace)std::filesystem::rename(temporary,path,ec);
    else {std::filesystem::create_hard_link(temporary,path,ec);if(!ec)std::filesystem::remove(temporary,ec);}
    const bool replaced = !ec;
#endif
    if (!replaced)
    {
        std::filesystem::remove(temporary, ec);
        return fail("Unable to atomically replace asset file");
    }
    if (error) error->clear();
    return true;
}
}
bool Arc::Core::writeTextFileAtomic(const std::filesystem::path& path,std::string_view text,std::string* error)
{return atomicTextFile(path,text,error,true);}
bool Arc::Core::writeNewTextFileAtomic(const std::filesystem::path& path,std::string_view text,std::string* error)
{return atomicTextFile(path,text,error,false);}
