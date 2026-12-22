#pragma once

#include <Arc/AI/AIConfiguration.h>

#include <cstddef>
#include <memory>
#include <nlohmann/json.hpp>

namespace Arc::AI::Detail
{
using Json = nlohmann::json;
inline constexpr std::size_t MaxBytes = 1024 * 1024;
struct Endpoint { std::string host, path; unsigned short port = 443; bool secure = true; };

bool identifier(std::string_view value, std::size_t limit = 128);
bool endpoint(const ProviderDefinition& definition, Endpoint& output);
bool definitionValid(const ProviderDefinition& value);
std::uint64_t addSaturated(std::uint64_t a, std::uint64_t b);
std::uint64_t price(const TokenPricing& pricing, std::uint64_t input, std::uint64_t output);
std::uint64_t inputEstimate(const AIRequest& request);
std::string cacheKey(const std::string& project, const ProviderDefinition& definition,
    const AIRequest& request, std::uint64_t epoch);
std::shared_ptr<IAIProvider> makeOfflineProvider(ProviderDefinition definition);
}
