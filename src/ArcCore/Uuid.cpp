#include <Arc/Core/Uuid.h>
#include <Arc/Core/DeterministicRandom.h>

#include <array>
#include <charconv>
#include <random>

namespace Arc::Core
{
namespace { thread_local DeterministicRandom* deterministicIds = nullptr; }

ScopedDeterministicIds::ScopedDeterministicIds(DeterministicRandom& stream) noexcept
    : previous_(deterministicIds)
{ deterministicIds = &stream; }

ScopedDeterministicIds::~ScopedDeterministicIds()
{ deterministicIds = previous_; }

Uuid Uuid::generate()
{
    if (deterministicIds) {
        const auto high = deterministicIds->next();
        const auto low = deterministicIds->next();
        return {high, low};
    }
    thread_local std::mt19937_64 generator(std::random_device{}());
    Uuid result;
    do
    {
        result = Uuid(generator(), generator());
    } while (!result.isValid());
    return result;
}

std::optional<Uuid> Uuid::parse(const std::string_view text) noexcept
{
    if (text.size() != 36
        || text[8] != '-'
        || text[13] != '-'
        || text[18] != '-'
        || text[23] != '-')
    {
        return std::nullopt;
    }

    std::array<char, 32> compact{};
    std::size_t target = 0;
    for (const char character : text)
    {
        if (character != '-')
        {
            compact[target++] = character;
        }
    }

    std::uint64_t high = 0;
    std::uint64_t low = 0;
    const auto highResult = std::from_chars(compact.data(), compact.data() + 16, high, 16);
    const auto lowResult = std::from_chars(compact.data() + 16, compact.data() + 32, low, 16);
    if (highResult.ec != std::errc{} || highResult.ptr != compact.data() + 16
        || lowResult.ec != std::errc{} || lowResult.ptr != compact.data() + 32)
    {
        return std::nullopt;
    }

    const Uuid result(high, low);
    return result.isValid() ? std::optional<Uuid>(result) : std::nullopt;
}

std::string Uuid::toString() const
{
    constexpr char digits[] = "0123456789abcdef";
    std::array<char, 36> result{};
    const auto writePart = [&result, &digits](std::uint64_t value, std::size_t offset, std::size_t count) {
        for (std::size_t index = 0; index < count; ++index)
        {
            const std::size_t shift = (count - index - 1) * 4;
            result[offset + index] = digits[(value >> shift) & 0x0fU];
        }
    };

    writePart(high_ >> 32U, 0, 8);
    result[8] = '-';
    writePart((high_ >> 16U) & 0xffffU, 9, 4);
    result[13] = '-';
    writePart(high_ & 0xffffU, 14, 4);
    result[18] = '-';
    writePart(low_ >> 48U, 19, 4);
    result[23] = '-';
    writePart(low_ & 0xffffffffffffU, 24, 12);
    return std::string(result.data(), result.size());
}
}
