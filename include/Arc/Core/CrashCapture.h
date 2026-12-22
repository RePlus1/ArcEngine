#pragma once
#include <filesystem>
#include <memory>
#include <string>
namespace Arc::Core {
// One process-wide capture owner. Installation happens while the process is healthy.
// No guarantee for forced termination, loader/heap corruption or a debugger-owned crash.
class CrashCapture final {
public:
    CrashCapture();
    ~CrashCapture();
    CrashCapture(const CrashCapture&)=delete;
    CrashCapture& operator=(const CrashCapture&)=delete;
    [[nodiscard]] bool install(const std::filesystem::path& directory,std::string buildId,std::string& error);
    [[nodiscard]] bool available()const noexcept;
    [[nodiscard]] const std::filesystem::path& dumpPath()const noexcept;
private:
    class Impl;std::unique_ptr<Impl> impl_;
};
// Separate human choice: default diagnostic metadata export never attaches memory dumps.
[[nodiscard]] bool copyCrashAttachment(const std::filesystem::path& source,const std::filesystem::path& destination,
    bool sensitiveMemoryConfirmed,std::string& error);
}
