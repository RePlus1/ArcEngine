#include <Arc/Runtime/ReplayTape.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Core/BinaryArchive.h>
#include <cmath>
#include <fstream>

namespace Arc::Runtime
{
namespace
{
constexpr std::string_view replayMagic = "ARCREPLAY";
constexpr std::uint32_t replayVersion = 1;
constexpr std::size_t maximumConfiguration = 256;
constexpr std::size_t maximumKey = 64;
constexpr std::size_t maximumValue = 4096;
}

bool ReplayTape::validHeader() const noexcept
{
    return project.isValid() && !configuration.empty() && configuration.size() <= maximumConfiguration
        && std::isfinite(timeStep) && timeStep >= 1.0 / 1000.0 && timeStep <= 0.1;
}

std::optional<std::size_t> ReplayTape::tickBytes(const ReplayTick& tick) noexcept
{
    InputState input;
    if (!input.restore(tick.input) || tick.external.size() > maximumExternalResults) return {};
    std::size_t bytes = 8 * 8 + 8 * 4 + 4 + 4 + 8;
    for (const auto& [key, value] : tick.external) {
        if (key.empty() || key.size() > maximumKey || value.size() > maximumValue) return {};
        bytes += 8 + key.size() + value.size();
    }
    return bytes;
}

bool ReplayTape::valid() const noexcept
{
    if (!validHeader() || ticks.size() > maximumTicks) return false;
    std::size_t size = 512;
    for (const auto& tick : ticks) {
        const auto bytes = tickBytes(tick);
        if (!bytes || *bytes > maximumBytes - size) return false;
        size += *bytes;
    }
    return true;
}

bool ReplayTape::save(const std::filesystem::path& path, std::string& error) const
{
    if (!valid()) { error = "Invalid replay or replay exceeds its size limit"; return false; }
    Core::BinaryWriter writer;
    writer.bytes(replayMagic);
    writer.u32(replayVersion);
    writer.u64(project.high());
    writer.u64(project.low());
    writer.text(configuration);
    writer.u64(seed);
    writer.real(timeStep);
    writer.u64(initialDigest);
    writer.u32(static_cast<std::uint32_t>(ticks.size()));
    for (const auto& tick : ticks) {
        for (auto bits : tick.input.digital) writer.u64(bits);
        for (auto coordinate : tick.input.pointer) writer.real(coordinate);
        writer.u32(tick.input.hasUiPointer ? 1 : 0);
        writer.u32(static_cast<std::uint32_t>(tick.external.size()));
        for (const auto& [key, value] : tick.external) { writer.text(key); writer.text(value); }
        writer.u64(tick.digest);
    }
    return Core::writeTextFileAtomic(path, writer.data, &error);
}

std::optional<ReplayTape> ReplayTape::load(const std::filesystem::path& path, std::string& error)
{
    const auto fail = [&](const char* message) -> std::optional<ReplayTape> { error = message; return {}; };
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (!input || size <= 0 || size > static_cast<std::streamoff>(maximumBytes))
        return fail("Unable to read replay or replay exceeds its size limit");
    std::string data(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    if (!input.read(data.data(), static_cast<std::streamsize>(data.size())))
        return fail("Replay could not be read completely");
    Core::BinaryReader reader(data);
    ReplayTape tape;
    std::uint32_t version = 0, count = 0;
    std::uint64_t high = 0, low = 0;
    if (!reader.magic(replayMagic) || !reader.u32(version) || version != replayVersion
        || !reader.u64(high) || !reader.u64(low) || !reader.text(maximumConfiguration, tape.configuration)
        || !reader.u64(tape.seed) || !reader.real(tape.timeStep)
        || !reader.u64(tape.initialDigest) || !reader.u32(count) || count > maximumTicks)
        return fail("Invalid or unsupported replay header");
    tape.project = {high, low};
    if (!tape.validHeader() || count > reader.remaining() / *tickBytes({}))
        return fail("Invalid replay metadata or tick count");
    tape.ticks.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        auto& tick = tape.ticks.emplace_back();
        for (auto& bits : tick.input.digital)
            if (!reader.u64(bits)) return fail("Truncated replay input");
        for (auto& coordinate : tick.input.pointer)
            if (!reader.real(coordinate)) return fail("Truncated replay pointer");
        std::uint32_t pointer = 0, entries = 0;
        if (!reader.u32(pointer) || pointer > 1 || !reader.u32(entries) || entries > maximumExternalResults)
            return fail("Invalid replay pointer flag or external-result count");
        tick.input.hasUiPointer = pointer != 0;
        for (std::uint32_t k = 0; k < entries; ++k) {
            std::string key, value;
            if (!reader.text(maximumKey, key) || !reader.text(maximumValue, value)
                || !tick.external.emplace(std::move(key), std::move(value)).second)
                return fail("Invalid or duplicate replay external result");
        }
        if (!reader.u64(tick.digest) || !tickBytes(tick)) return fail("Invalid replay tick");
    }
    if (reader.remaining()) return fail("Replay contains trailing data");
    error.clear();
    return tape;
}
}
