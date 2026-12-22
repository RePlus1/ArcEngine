#pragma once
#include <Arc/AI/AIConfiguration.h>
#include <memory>

namespace Arc::AI
{
// Chat Completions JSON/SSE subset. Serialized public calls; WinHTTP asynchronous
// operations run on bounded request workers. No automatic retries or redirects.
class CompatibleProvider final : public IAIProvider
{
public:
    explicit CompatibleProvider(ProviderDefinition definition,
        CredentialResolver credentials = {});
    ~CompatibleProvider() override;
    CompatibleProvider(const CompatibleProvider&) = delete;
    CompatibleProvider& operator=(const CompatibleProvider&) = delete;
    ProviderCapabilities capabilities() const override;
    Submission submit(AIRequest request) override;
    std::vector<AIEvent> poll() override;
    bool cancel(RequestId request) override;
    void shutdown() override;
    static std::size_t liveWorkers(); // Diagnostics; includes all provider instances.
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
