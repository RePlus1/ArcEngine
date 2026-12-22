#include <Arc/AI/ChatCompletionDecoder.h>
#include "AIInternal.h"
#include <utility>

namespace Arc::AI
{
struct ChatCompletionDecoder::Impl
{
    bool stream = false, ended = false, sawFinish = false;
    std::string provider, model, line, data, body, text, responseId;
    std::uint32_t maxTokens = 0;
    std::size_t wireBytes = 0, deltas = 0;
    FinishReason reason = FinishReason::Stop;
    AIUsage usage;
    bool allowTools=false, toolTypeSeen=false;
    std::vector<ToolCall> toolCalls;

    void fail(std::vector<AIEventPayload>& output, ErrorCode code = ErrorCode::Protocol)
    {
        if (!ended) { ended = true; output.emplace_back(AIError{code, "Invalid or incomplete AI response"}); }
    }
    void complete(std::vector<AIEventPayload>& output)
    {
        if (!sawFinish || (maxTokens && usage.outputTokens && *usage.outputTokens > maxTokens)) { fail(output); return; }
        if((reason==FinishReason::ToolCalls && toolCalls.size()!=1)
            || (!toolCalls.empty() && reason==FinishReason::Stop)) {fail(output);return;}
        if(!toolCalls.empty() && (!toolTypeSeen || toolCalls[0].id.empty() || toolCalls[0].name.empty())) {fail(output);return;}
        ended = true;
        output.emplace_back(AIResponse{ContractVersion, provider, model, std::move(text), reason, usage, false, std::move(toolCalls)});
    }
    void chunk(std::string_view bytes, std::vector<AIEventPayload>& output)
    {
        if (ended) return;
        if (bytes == "[DONE]") { complete(output); return; }
        try
        {
            const auto json = Detail::Json::parse(bytes, [](int depth, Detail::Json::parse_event_t, Detail::Json&) {
                if (depth > 16) throw std::runtime_error("depth"); return true;
            });
            if (!json.is_object() || json.contains("error")) { fail(output); return; }
            if (json.contains("id"))
            {
                const auto id = json.at("id").get<std::string>();
                if (id.size() > 256 || (!responseId.empty() && id != responseId)) { fail(output); return; }
                responseId = id;
            }
            if (json.contains("model"))
            {
                const auto reported = json.at("model").get<std::string>();
                if (!Detail::identifier(reported)) { fail(output); return; }
                model = reported;
            }
            if (json.contains("usage") && !json.at("usage").is_null())
            {
                const auto& value = json.at("usage");
                if (!value.is_object()) { fail(output); return; }
                auto read = [&](const char* key, std::optional<std::uint64_t>& destination) {
                    if (!value.contains(key)) return;
                    if (!value.at(key).is_number_unsigned()) throw std::runtime_error("usage");
                    destination = value.at(key).get<std::uint64_t>();
                };
                read("prompt_tokens", usage.inputTokens); read("completion_tokens", usage.outputTokens);
            }
            const auto& choices = json.at("choices");
            if (!choices.is_array() || choices.size() > 1 || (!stream && choices.size() != 1)) { fail(output); return; }
            if (choices.empty()) return; // Compatible usage-only chunk.
            const auto& choice = choices.at(0);
            if (!choice.at("index").is_number_integer() || choice.at("index") != 0) { fail(output); return; }
            const auto& content = choice.at(stream ? "delta" : "message");
            if (!content.is_object() || (content.contains("role") && content.at("role") != "assistant") ||
                (content.contains("function_call") && !content.at("function_call").is_null()))
            { fail(output, ErrorCode::UnsupportedCapability); return; }
            if(content.contains("tool_calls") && !content.at("tool_calls").is_null() && !content.at("tool_calls").empty()) {
                if(!allowTools){fail(output,ErrorCode::UnsupportedCapability);return;}
                const auto& calls=content.at("tool_calls");
                if(sawFinish || !calls.is_array() || calls.size()!=1){fail(output);return;}
                const auto& part=calls[0];
                if(!part.is_object() || (stream && !part.contains("index"))
                    || (part.contains("index") && (!part["index"].is_number_integer() || part["index"]!=0))){fail(output);return;}
                if(toolCalls.empty())toolCalls.emplace_back();auto& call=toolCalls.front();
                const auto header=[&](const Detail::Json& object,const char* key,std::string& target,std::size_t limit) {
                    if(!object.contains(key))return;
                    const auto value=object.at(key).get<std::string>();
                    if(value.empty() || value.size()>limit || (!target.empty() && target!=value))throw std::runtime_error("tool header");
                    target=value;
                };
                header(part,"id",call.id,256);
                if(part.contains("type")){if(part["type"]!="function"){fail(output);return;}toolTypeSeen=true;}
                if(part.contains("function")) {
                    const auto& function=part.at("function");if(!function.is_object()){fail(output);return;}
                    header(function,"name",call.name,64);
                    if(function.contains("arguments")) {
                        const auto fragment=function.at("arguments").get<std::string>();
                        if(fragment.size()>Detail::MaxBytes-call.arguments.size()){fail(output,ErrorCode::ResourceLimit);return;}
                        call.arguments+=fragment;
                    }
                }
                if(call.id.size()+call.name.size()+call.arguments.size()+text.size()>Detail::MaxBytes || ++deltas>2048)
                    {fail(output,ErrorCode::ResourceLimit);return;}
                // Progress only: never expose incomplete arguments as chat text
                // or a plan. It also prevents retry after partial tool output.
                if(stream)output.emplace_back(TextDelta{});
            }
            if (content.contains("content") && !content.at("content").is_null())
            {
                const auto delta = content.at("content").get<std::string>();
                if (!delta.empty())
                {
                    if (sawFinish) { fail(output); return; }
                    if (delta.size() > Detail::MaxBytes - text.size() || ++deltas > 2048)
                    { fail(output, ErrorCode::ResourceLimit); return; }
                    text += delta;
                    if (stream) output.emplace_back(TextDelta{delta});
                }
            }
            const auto& finish = choice.at("finish_reason");
            if (!finish.is_null())
            {
                if (sawFinish || !finish.is_string() || (finish != "stop" && finish != "length" && !(allowTools && finish=="tool_calls"))) { fail(output); return; }
                sawFinish = true; reason = finish == "length" ? FinishReason::OutputLimit : finish=="tool_calls"?FinishReason::ToolCalls:FinishReason::Stop;
            }
            if (!stream) complete(output);
        }
        catch (...) { fail(output); }
    }
    void consumeLine(std::vector<AIEventPayload>& output)
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty())
        {
            if (!data.empty())
            {
                data.pop_back(); // SSE joins data fields with LF.
                chunk(data, output); data.clear();
            }
        }
        else if (line.starts_with("data:"))
        {
            auto field = std::string_view(line).substr(5);
            if (field.starts_with(' ')) field.remove_prefix(1);
            if (data.size() + field.size() > Detail::MaxBytes) { fail(output, ErrorCode::ResourceLimit); return; }
            data.append(field); data += '\n';
        }
        line.clear();
    }
};

ChatCompletionDecoder::ChatCompletionDecoder(bool stream, std::string provider, std::string requestedModel, std::uint32_t maxTokens,bool allowTools)
    : impl_(std::make_unique<Impl>())
{
    impl_->stream = stream; impl_->provider = std::move(provider); impl_->model = std::move(requestedModel); impl_->maxTokens = maxTokens;
    impl_->allowTools=allowTools;
}
ChatCompletionDecoder::~ChatCompletionDecoder() = default;
bool ChatCompletionDecoder::terminal() const { return impl_->ended; }
std::vector<AIEventPayload> ChatCompletionDecoder::feed(std::string_view bytes)
{
    auto& p = *impl_; std::vector<AIEventPayload> output;
    if (p.ended) return output;
    if (bytes.size() > 4 * Detail::MaxBytes - p.wireBytes) { p.fail(output, ErrorCode::ResourceLimit); return output; }
    p.wireBytes += bytes.size();
    if (!p.stream) { p.body.append(bytes); return output; }
    for (const char c : bytes)
    {
        if (c == '\n') p.consumeLine(output);
        else p.line += c;
        if (p.line.size() > Detail::MaxBytes) p.fail(output, ErrorCode::ResourceLimit);
        if (p.ended) break;
    }
    return output;
}
std::vector<AIEventPayload> ChatCompletionDecoder::finish()
{
    auto& p = *impl_; std::vector<AIEventPayload> output;
    if (!p.ended)
    {
        if (!p.stream) p.chunk(p.body, output);
        if (!p.ended) p.fail(output);
    }
    return output;
}
}
