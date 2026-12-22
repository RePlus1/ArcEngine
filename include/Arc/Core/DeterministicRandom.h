#pragma once

#include <Arc/Core/Uuid.h>

namespace Arc::Core
{
// SplitMix64 with explicit unsigned arithmetic. Streams belong to one simulation.
class DeterministicRandom final
{
public:
    explicit DeterministicRandom(std::uint64_t seed = 0) : state_(seed) {}
    [[nodiscard]] std::uint64_t state() const noexcept { return state_; }
    std::uint64_t next() noexcept
    {
        auto value = (state_ += 0x9e3779b97f4a7c15ULL);
        value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
        value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
        return value ^ (value >> 31);
    }
    std::uint64_t below(std::uint64_t bound) noexcept
    {
        if (!bound) return next();
        const auto threshold = (std::uint64_t{0} - bound) % bound;
        auto value = next();
        while (value < threshold) value = next();
        return value % bound;
    }
    double unit() noexcept { return static_cast<double>(next() >> 11) * 0x1p-53; }

private:
    std::uint64_t state_;
};

// Uses a separate stream from gameplay random values. Bound only on the
// simulation thread while starting or committing a deterministic tick.
class ScopedDeterministicIds final
{
public:
    explicit ScopedDeterministicIds(DeterministicRandom& stream) noexcept;
    ~ScopedDeterministicIds();
    ScopedDeterministicIds(const ScopedDeterministicIds&) = delete;
    ScopedDeterministicIds& operator=(const ScopedDeterministicIds&) = delete;

private:
    DeterministicRandom* previous_;
};
}
