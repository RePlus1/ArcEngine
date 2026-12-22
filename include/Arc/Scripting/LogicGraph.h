#pragma once

#include <string>
#include <string_view>
#include <cstdint>
#include <vector>

namespace Arc::Scripting
{
inline constexpr std::string_view LogicGraphSourceMarker="-- ARC_LOGIC_GRAPH_V1 ";
// Stable v1 instruction codes. AI is reserved, never accepted by this runtime.
enum class LogicOpcode : std::uint8_t { Event, Branch, Read, Write, Call, Raycast, Overlap, Debug, Wait, Cancel, ReservedAI=128 };
inline constexpr std::size_t LogicGraphEnd=static_cast<std::size_t>(-1);
struct LogicInstruction final
{
    LogicOpcode opcode=LogicOpcode::Event;
    std::string node;
    std::size_t next=LogicGraphEnd,yes=LogicGraphEnd,no=LogicGraphEnd,error=LogicGraphEnd;
    std::string operands; // bounded JSON constants/field operands; no expressions
};
struct LogicProgram final
{
    unsigned version=1;
    std::size_t budget=256,frameBudget=2048;
    std::vector<LogicInstruction> instructions;
    std::vector<std::size_t> entries;
};
// Version 1 graphs are carried by ordinary Lua assets. No new asset dependency
// or runtime service is needed. Compilation validates the entire graph first.
struct LogicGraphResult final
{
    LogicProgram program;
    std::string source;
    std::string error;
    std::string node;
    explicit operator bool() const noexcept { return error.empty(); }
};
[[nodiscard]] LogicGraphResult compileLogicGraph(std::string_view json);
[[nodiscard]] std::string logicGraphDocument(std::string_view source);
[[nodiscard]] std::string defaultLogicGraph();
}
