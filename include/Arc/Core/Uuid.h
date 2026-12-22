#pragma once

#include <compare>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace Arc::Core
{
class Uuid final
{
public:
    constexpr Uuid() noexcept = default;
    constexpr Uuid(std::uint64_t high, std::uint64_t low) noexcept
        : high_(high), low_(low)
    {
    }

    [[nodiscard]] static Uuid generate();
    [[nodiscard]] static std::optional<Uuid> parse(std::string_view text) noexcept;

    [[nodiscard]] std::string toString() const;
    [[nodiscard]] constexpr bool isValid() const noexcept
    {
        return high_ != 0 || low_ != 0;
    }
    [[nodiscard]] constexpr std::uint64_t high() const noexcept { return high_; }
    [[nodiscard]] constexpr std::uint64_t low() const noexcept { return low_; }

    auto operator<=>(const Uuid&) const = default;

private:
    std::uint64_t high_ = 0;
    std::uint64_t low_ = 0;
};
}

template<>
struct std::hash<Arc::Core::Uuid>
{
    std::size_t operator()(const Arc::Core::Uuid& id) const noexcept
    {
        const std::size_t high = std::hash<std::uint64_t>{}(id.high());
        const std::size_t low = std::hash<std::uint64_t>{}(id.low());
        return high ^ (low + 0x9e3779b9U + (high << 6U) + (high >> 2U));
    }
};
