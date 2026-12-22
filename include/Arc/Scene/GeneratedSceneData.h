#pragma once

#include <Arc/Core/BinaryArchive.h>
#include <Arc/Core/Uuid.h>
#include <optional>

namespace Arc::Scene
{
// Persistent generation recipe for a Scene entity. B5 can rebuild its runtime
// InstancePool with the exact rule revision rather than storing every instance.
struct ScatterRecipe final
{
    Core::Uuid owner;
    Core::Uuid resource;
    Core::Uuid rule;
    std::uint64_t seed = 0;
    std::uint32_t ruleVersion = 0;
    std::string parameters;
    bool operator==(const ScatterRecipe&) const = default;

    static constexpr std::size_t maximumParameters = 64 * 1024;
    [[nodiscard]] bool valid() const noexcept
    { return owner.isValid() && resource.isValid() && rule.isValid() && ruleVersion && parameters.size() <= maximumParameters; }
};

inline void writeArchiveUuid(Core::BinaryWriter& writer, Core::Uuid id)
{ writer.u64(id.high()); writer.u64(id.low()); }

inline bool readArchiveUuid(Core::BinaryReader& reader, Core::Uuid& id)
{
    std::uint64_t high = 0, low = 0;
    if (!reader.u64(high) || !reader.u64(low)) return false;
    id = {high, low};
    return id.isValid();
}

[[nodiscard]] inline std::optional<std::string> serializeScatterRecipe(const ScatterRecipe& recipe)
{
    if (!recipe.valid()) return {};
    Core::BinaryWriter writer;
    writer.bytes("ARCSCATTER");
    writer.u32(1);
    writeArchiveUuid(writer, recipe.owner);
    writeArchiveUuid(writer, recipe.resource);
    writeArchiveUuid(writer, recipe.rule);
    writer.u64(recipe.seed);
    writer.u32(recipe.ruleVersion);
    writer.text(recipe.parameters);
    return std::move(writer.data);
}

[[nodiscard]] inline std::optional<ScatterRecipe> deserializeScatterRecipe(std::string_view bytes)
{
    Core::BinaryReader reader(bytes);
    ScatterRecipe recipe;
    std::uint32_t version = 0;
    if (!reader.magic("ARCSCATTER") || !reader.u32(version) || version != 1
        || !readArchiveUuid(reader, recipe.owner) || !readArchiveUuid(reader, recipe.resource)
        || !readArchiveUuid(reader, recipe.rule) || !reader.u64(recipe.seed) || !reader.u32(recipe.ruleVersion)
        || !reader.text(ScatterRecipe::maximumParameters, recipe.parameters) || reader.remaining() || !recipe.valid())
        return {};
    return recipe;
}

struct RuntimeGrid final
{
    std::uint32_t width = 0, height = 0, cellBytes = 0;
    // Row-major bytes. The producer defines the byte encoding of each cell.
    std::string cells;
    bool operator==(const RuntimeGrid&) const = default;
};

namespace GeneratedData
{
inline constexpr std::size_t maximumGridBytes = 128 * 1024 * 1024;
inline std::optional<std::size_t> gridBytes(const RuntimeGrid& grid)
{
    if (!grid.width || !grid.height || !grid.cellBytes || grid.cellBytes > 32) return {};
    const auto cells = std::uint64_t{grid.width} * grid.height;
    if (cells > maximumGridBytes / grid.cellBytes) return {};
    return static_cast<std::size_t>(cells * grid.cellBytes);
}

inline std::uint64_t checksum(std::string_view bytes) noexcept
{
    std::uint64_t value = 14695981039346656037ULL;
    for (unsigned char byte : bytes) value = (value ^ byte) * 1099511628211ULL;
    return value;
}
}

// RLE for repeated bytes with raw fallback. Version and layout are independent of .arcscene.
[[nodiscard]] inline std::optional<std::string> serializeRuntimeGrid(const RuntimeGrid& grid)
{
    const auto expected = GeneratedData::gridBytes(grid);
    if (!expected || *expected != grid.cells.size()) return {};
    std::string runs;
    std::size_t begin = 0;
    while (begin < grid.cells.size() && runs.size() + 2 < grid.cells.size()) {
        std::size_t length = 1;
        while (length < 255 && length < grid.cells.size() - begin
            && grid.cells[begin + length] == grid.cells[begin]) ++length;
        runs.push_back(static_cast<char>(length));
        runs.push_back(grid.cells[begin]);
        begin += length;
    }
    const bool compressed = begin == grid.cells.size();
    Core::BinaryWriter writer;
    writer.bytes("ARCGRID");
    writer.u32(1);
    writer.u32(grid.width);
    writer.u32(grid.height);
    writer.u32(grid.cellBytes);
    writer.u32(compressed ? 1 : 0);
    writer.u64(GeneratedData::checksum(grid.cells));
    writer.bytes(compressed ? runs : grid.cells);
    return std::move(writer.data);
}

[[nodiscard]] inline std::optional<RuntimeGrid> deserializeRuntimeGrid(std::string_view bytes)
{
    Core::BinaryReader reader(bytes);
    RuntimeGrid grid;
    std::uint32_t version = 0, codec = 0;
    std::uint64_t checksum = 0;
    if (!reader.magic("ARCGRID") || !reader.u32(version) || version != 1
        || !reader.u32(grid.width) || !reader.u32(grid.height) || !reader.u32(grid.cellBytes)
        || !reader.u32(codec) || codec > 1 || !reader.u64(checksum)) return {};
    const auto expected = GeneratedData::gridBytes(grid);
    if (!expected || reader.remaining() > *expected) return {};
    std::string_view body;
    if (!reader.bytes(reader.remaining(), body)) return {};
    if (codec == 0) {
        if (body.size() != *expected) return {};
        grid.cells.assign(body);
    } else {
        if (body.size() % 2 || body.size() / 2 * 255 < *expected) return {};
        grid.cells.reserve(*expected);
        for (std::size_t i = 0; i < body.size(); i += 2) {
            const auto length = static_cast<unsigned char>(body[i]);
            if (!length || length > *expected - grid.cells.size()) return {};
            grid.cells.append(length, body[i+1]);
        }
    }
    if (grid.cells.size() != *expected || GeneratedData::checksum(grid.cells) != checksum) return {};
    return grid;
}
}
