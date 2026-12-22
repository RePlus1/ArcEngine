#pragma once

#include <Arc/Core/Uuid.h>

namespace Arc::Core
{
class StateDigest final
{
public:
    void append(std::uint64_t value)
    {
        for (unsigned i = 0; i < 8; ++i) byte(static_cast<unsigned char>(value >> (8 * i)));
    }
    void append(std::string_view text)
    {
        append(text.size());
        for (unsigned char character : text) byte(character);
    }
    void append(Uuid id) { append(id.high()); append(id.low()); }
    [[nodiscard]] std::uint64_t value() const noexcept { return value_; }

private:
    void byte(unsigned char value) { value_ = (value_ ^ value) * 1099511628211ULL; }
    std::uint64_t value_ = 14695981039346656037ULL;
};
}
