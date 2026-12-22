#pragma once
#include <filesystem>
#include <memory>
#include <cstdint>
namespace Arc::Core {class DiagnosticJournal;class CrashCapture;}
namespace spdlog {class logger;}

namespace Arc::Player
{
// Keeps the stream alive until both SDL and spdlog have stopped using it.
class PlayerLogging final
{
public:
    explicit PlayerLogging(const std::filesystem::path& executableDirectory);
    ~PlayerLogging();
    PlayerLogging(const PlayerLogging&) = delete;
    PlayerLogging& operator=(const PlayerLogging&) = delete;
    void pump();
private:
    std::unique_ptr<Core::DiagnosticJournal> journal_;
    std::unique_ptr<Core::CrashCapture> crash_;
    std::shared_ptr<spdlog::logger> fileLogger_;
    std::uint64_t lastDropped_=0,lastEvicted_=0;
};
}
