#pragma once

#include <bit>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

namespace Arc::Core
{
// Fixed little-endian encoding, independent of structure padding and locale.
class BinaryWriter final
{
public:
    void bytes(std::string_view value) { data.append(value); }
    void u32(std::uint32_t value) { number(value, 4); }
    void u64(std::uint64_t value) { number(value, 8); }
    void real(float value) { u32(std::bit_cast<std::uint32_t>(value)); }
    void real(double value) { u64(std::bit_cast<std::uint64_t>(value)); }
    void text(std::string_view value) { u32(static_cast<std::uint32_t>(value.size())); bytes(value); }
    std::string data;

private:
    void number(std::uint64_t value, unsigned width)
    {
        for (unsigned i = 0; i < width; ++i) data.push_back(static_cast<char>((value >> (i * 8)) & 0xff));
    }
};

class BinaryReader final
{
public:
    explicit BinaryReader(std::string_view data) : data_(data) {}
    [[nodiscard]] std::size_t remaining() const noexcept { return data_.size(); }
    bool bytes(std::size_t size, std::string_view& value)
    {
        if (size > data_.size()) return false;
        value = data_.substr(0, size);
        data_.remove_prefix(size);
        return true;
    }
    bool magic(std::string_view expected)
    {
        std::string_view found;
        return bytes(expected.size(), found) && found == expected;
    }
    bool u32(std::uint32_t& value)
    {
        std::uint64_t word = 0;
        if (!number(4, word)) return false;
        value = static_cast<std::uint32_t>(word);
        return true;
    }
    bool u64(std::uint64_t& value) { return number(8, value); }
    bool real(float& value)
    {
        std::uint32_t word = 0;
        if (!u32(word)) return false;
        value = std::bit_cast<float>(word);
        return true;
    }
    bool real(double& value)
    {
        std::uint64_t word = 0;
        if (!u64(word)) return false;
        value = std::bit_cast<double>(word);
        return true;
    }
    bool text(std::size_t maximum, std::string& value)
    {
        std::uint32_t size = 0;
        std::string_view view;
        if (!u32(size) || size > maximum || !bytes(size, view)) return false;
        value.assign(view);
        return true;
    }

private:
    bool number(unsigned width, std::uint64_t& value)
    {
        std::string_view view;
        if (!bytes(width, view)) return false;
        value = 0;
        for (unsigned i = 0; i < width; ++i) value |= std::uint64_t{static_cast<unsigned char>(view[i])} << (i * 8);
        return true;
    }
    std::string_view data_;
};
}
