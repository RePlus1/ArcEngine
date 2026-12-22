#pragma once

#include <Arc/Core/Uuid.h>
#include <Arc/Runtime/InputState.h>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Arc::Runtime
{
using ReplayExternalResults = std::map<std::string, std::string, std::less<>>;

struct ReplayTick final
{
    InputState::Snapshot input;
    ReplayExternalResults external;
    std::uint64_t digest = 0;
};

struct ReplayTape final
{
    static constexpr std::size_t maximumBytes = 64 * 1024 * 1024;
    static constexpr std::size_t maximumTicks = 100'000;
    static constexpr std::size_t maximumExternalResults = 16;
    Core::Uuid project;
    std::string configuration;
    std::uint64_t seed = 0;
    double timeStep = 1.0 / 60.0;
    std::uint64_t initialDigest = 0;
    std::vector<ReplayTick> ticks;

    [[nodiscard]] bool validHeader() const noexcept;
    [[nodiscard]] static std::optional<std::size_t> tickBytes(const ReplayTick& tick) noexcept;
    [[nodiscard]] bool valid() const noexcept;
    [[nodiscard]] bool save(const std::filesystem::path& path, std::string& error) const;
    [[nodiscard]] static std::optional<ReplayTape> load(const std::filesystem::path& path, std::string& error);
};

enum class ReplayStepStatus { Processed, Finished, Diverged, Rejected };
struct ReplayStep final
{
    ReplayStepStatus status = ReplayStepStatus::Rejected;
    std::size_t tick = 0;
    std::uint64_t expected = 0, actual = 0;
    std::string message;
};
}
