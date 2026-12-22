#pragma once
#include <Arc/AI/AIProvider.h>
#include <functional>
#include <map>
#include <string_view>

namespace Arc::AI
{
enum class ProviderKind { Compatible, Local, Mock };
struct TokenPricing
{
    bool known = false;
    std::string currency, version;
    std::uint64_t inputMicrosPerMillion = 0, outputMicrosPerMillion = 0;
};

struct RequestPolicy
{
    std::uint32_t maxRetries = 0; // Explicit opt-in; retries are never unbounded.
    Milliseconds retryBaseDelay{200}, maxRetryDelay{5000};
    std::uint32_t requestsPerMinute = 60;
    std::uint64_t tokensPerMinute = 0;
    std::uint32_t inputTokenAllowance = 8192; // Reserved ceiling, not a tokenizer.
    std::uint64_t maxProjectTokens = 0, maxProjectCostMicros = 0; // Zero = unlimited.
    std::size_t cacheEntries = 0, cacheMaxBytes = 4 * 1024 * 1024;
    Milliseconds cacheTtl{60000};
};

struct ProviderDefinition
{
    std::string id;
    std::string endpoint; // Full /chat/completions URL, no embedded credentials.
    std::string model;
    std::string credentialRef; // Environment variable name, never the credential.
    bool stream = true;
    bool allowLoopbackHttp = false; // Explicit test/local-service exception only.
    bool disableThinking = false; // DeepSeek extension; omitted for other services.
    Milliseconds connectTimeout{5000};
    Milliseconds readTimeout{10000};
    ProviderKind kind = ProviderKind::Compatible;
    TokenPricing pricing;
    bool includeUsage = true; // Disable for local endpoints without stream_options.
    // Explicit service/model capability; never auto-probe or silently downgrade.
    OutputFormat responseFormat = OutputFormat::Text;
};

struct AIConfiguration
{
    std::uint32_t version = ContractVersion;
    std::map<std::string, ProviderDefinition> providers;
    std::map<std::string, std::string> capabilities; // Capability -> provider definition ID.
    std::size_t maxConcurrent = 2;
    std::size_t maxQueued = 32;
    std::size_t maxOutstanding = 128; // Includes completed but uncollected results.
    RequestPolicy policy;
};

using CredentialResolver = std::function<std::optional<std::string>(std::string_view)>;
// Strict, atomic parsing. Unknown/credential-value fields are rejected. Diagnostics
// contain no input text, endpoints, keys or provider response bodies.
bool parseConfiguration(std::string_view json, AIConfiguration& output, AIError& error);
bool validateConfiguration(const AIConfiguration& configuration, AIError& error);
std::optional<std::string> environmentCredential(std::string_view reference);
std::optional<AIError> validateRequest(const AIRequest& request);
}
