#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Arc::AI
{
inline constexpr std::uint32_t ContractVersion = 1;
using RequestId = std::uint64_t; // Zero is never a valid handle; IDs are provider-local.
using Milliseconds = std::chrono::milliseconds;

enum class MessageRole { System, User, Assistant };
enum class OutputFormat { Text, JsonSchema, JsonObject };
enum class FinishReason { Stop, OutputLimit, ToolCalls };
enum class ErrorCode
{
    InvalidRequest, UnsupportedCapability, Configuration, Authentication,
    RateLimited, Timeout, Cancelled, Network, Protocol, ResourceLimit, ProviderClosed
};

struct AIMessage
{
    MessageRole role = MessageRole::User;
    std::string text;
};

struct FunctionTool {
    std::string name;
    std::string description;
    std::string parameters; // Strict, closed object JSON Schema.
    bool strict = true;
};
struct ToolCall {
    std::string id;
    std::string name;
    std::string arguments; // Bounded raw JSON, never executable by itself.
};

struct AIRequest
{
    std::uint32_t version = ContractVersion;
    std::string capability = "text.general";
    std::vector<AIMessage> messages;
    OutputFormat format = OutputFormat::Text;
    std::string outputSchema; // Used only with JsonSchema; never executable code.
    Milliseconds timeout{30000}; // End-to-end deadline, starting at acceptance.
    std::uint32_t maxOutputTokens = 256;
    bool allowCache = false; // Explicit opt-in; never caches by default.
    // Explicit opt-in: maxOutputTokens must be zero; omit max_tokens on the wire.
    // Services still impose their own limits. Incompatible with bounded token/cost policies.
    bool providerDefaultOutput = false;
    std::vector<FunctionTool> tools;
    bool requireToolCall = false;
};

struct AIUsage
{
    // Missing usage is unknown, not zero. A real adapter supplies provider usage.
    std::optional<std::uint64_t> inputTokens;
    std::optional<std::uint64_t> outputTokens;
};

struct AIResponse
{
    std::uint32_t version = ContractVersion;
    std::string provider;
    std::string model;
    std::string text;
    FinishReason finishReason = FinishReason::Stop;
    AIUsage usage;
    bool fromCache = false;
    std::vector<ToolCall> toolCalls;
};

struct AIError
{
    ErrorCode code = ErrorCode::Protocol;
    std::string message; // Diagnostic only; credentials must never be included.
    bool retryable = false;
    std::optional<Milliseconds> retryAfter;
    std::optional<unsigned int> httpStatus;
};

struct TextDelta { std::string text; }; // UTF-8 bytes; consumers join before decoding.
using AIEventPayload = std::variant<TextDelta, AIResponse, AIError>;
struct AIEvent
{
    RequestId request = 0;
    Milliseconds elapsed{0};
    AIEventPayload payload;
    [[nodiscard]] bool terminal() const { return !std::holds_alternative<TextDelta>(payload); }
};

struct ProviderCapabilities
{
    bool streaming = false;
    bool structuredOutput = false;
    bool usage = false;
    bool jsonOutput = false;
    bool functionCalling = false;
    bool strictFunctionCalling = false;
};

struct Submission
{
    RequestId request = 0;
    std::optional<AIError> error;
    [[nodiscard]] explicit operator bool() const { return request != 0 && !error; }
};

// Calls are serialized by the owner. No callbacks, Qt types, Scene references or
// credential storage. poll() drains ready events without waiting for network I/O.
// Rejected submissions produce no events. Accepted requests produce exactly one
// terminal event when polled through completion/cancellation/timeout/shutdown.
// After a terminal event, no further events for that handle may be delivered.
class IAIProvider
{
public:
    virtual ~IAIProvider() = default;
    [[nodiscard]] virtual ProviderCapabilities capabilities() const = 0;
    virtual Submission submit(AIRequest request) = 0;
    virtual std::vector<AIEvent> poll() = 0;
    virtual bool cancel(RequestId request) = 0;
    virtual void shutdown() = 0; // Reject new work; poll() drains cancellations.
};
}
