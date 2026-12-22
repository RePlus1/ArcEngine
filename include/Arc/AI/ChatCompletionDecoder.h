#pragma once
#include <Arc/AI/AIProvider.h>
#include <memory>
#include <string_view>

namespace Arc::AI
{
// Incremental wire decoder shared by real transport and offline protocol tests.
// Each instance has bounded response bytes/events; response text is never logged.
class ChatCompletionDecoder final
{
public:
    ChatCompletionDecoder(bool stream, std::string provider, std::string requestedModel,
        std::uint32_t maxOutputTokens, bool allowTools = false);
    ~ChatCompletionDecoder();
    ChatCompletionDecoder(const ChatCompletionDecoder&) = delete;
    ChatCompletionDecoder& operator=(const ChatCompletionDecoder&) = delete;
    std::vector<AIEventPayload> feed(std::string_view bytes);
    std::vector<AIEventPayload> finish(); // EOF; truncated streams fail.
    bool terminal() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
