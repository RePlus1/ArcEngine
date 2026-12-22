#include <Arc/AI/ProviderSample.h>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace Arc::AI
{
AIConfiguration offlineSampleConfiguration()
{
    AIConfiguration config;config.policy.cacheEntries=8;
    for(const auto& [id,model]:std::initializer_list<std::pair<const char*,const char*>>{{"offline","scripted-v1"},{"offline-slow","mock-slow"},{"offline-timeout","mock-timeout"}}) {
        ProviderDefinition provider;provider.id=id;provider.kind=ProviderKind::Mock;provider.model=model;config.providers[id]=provider;
    }
    config.capabilities={{"offline.reply","offline"},{"offline.slow","offline-slow"},{"offline.timeout","offline-timeout"}};
    return config;
}
bool ProviderSample::load(const std::filesystem::path& path, AIError& error)
{
    try
    {
        if (busy()) { error = {ErrorCode::InvalidRequest, "Finish or cancel the current request before reloading"}; return false; }
        std::error_code ec;
        AIConfiguration candidate;
        const bool exists=std::filesystem::exists(path,ec);if(ec)throw std::runtime_error("file");
        if(!exists)candidate=offlineSampleConfiguration();
        else {
            if(std::filesystem::file_size(path,ec)>65536||ec)throw std::runtime_error("file");
            std::ifstream input(path,std::ios::binary);const std::string text((std::istreambuf_iterator<char>(input)),{});
            if(!input||!parseConfiguration(text,candidate,error))return false;
        }
        if(!manager_.configure(candidate,error))return false;
        if (session_) manager_.closeSession(session_);
        const auto identity = std::filesystem::weakly_canonical(path).generic_u8string();
        session_ = manager_.openSession(std::string(reinterpret_cast<const char*>(identity.data()), identity.size()), "provider-sample");
        identity_=std::string(reinterpret_cast<const char*>(identity.data()),identity.size());
        if (!session_) throw std::runtime_error("identity");
        configuration_ = std::move(candidate); active_ = last_ = 0; text_.clear(); status_ = "Ready";
        return true;
    }
    catch (...) { error = {ErrorCode::Configuration, "Unable to load AI sample configuration"}; return false; }
}
bool ProviderSample::selectModel(std::string_view capability, std::string model, AIError& error)
{
    if (busy()) { error = {ErrorCode::InvalidRequest, "Finish or cancel the current request before switching models"}; return false; }
    const auto route = configuration_.capabilities.find(std::string(capability));
    if (!session_ || route == configuration_.capabilities.end()) { error = {ErrorCode::Configuration, "Unknown capability"}; return false; }
    if (configuration_.providers.at(route->second).model == model) return true;
    auto candidate = configuration_; candidate.providers.at(route->second).model = std::move(model);
    if (!manager_.configure(candidate, error)) return false;
    configuration_ = std::move(candidate); return true;
}
bool ProviderSample::useConfiguration(const AIConfiguration& configuration,AIError& error)
{
    if(busy()||identity_.empty()){error={ErrorCode::InvalidRequest,"Finish or cancel the request before changing settings"};return false;}
    if(!manager_.configure(configuration,error))return false;
    if(session_)manager_.closeSession(session_);session_=manager_.openSession(identity_,"provider-sample");
    configuration_=configuration;active_=last_=0;text_.clear();status_="Ready";return session_!=0;
}
Submission ProviderSample::send(std::string capability, std::string prompt, bool cache, std::uint32_t limit, Milliseconds timeout)
{
    if (busy() || !session_) return {0, AIError{ErrorCode::InvalidRequest, "AI sample is not ready"}};
    AIRequest request; request.capability = std::move(capability); request.messages.push_back({MessageRole::User, std::move(prompt)});
    request.maxOutputTokens = limit; request.timeout = timeout; request.allowCache = cache;
    auto result = manager_.submit(session_, std::move(request));
    if (result) { active_ = last_ = result.request; text_.clear(); status_ = "Waiting"; }
    else status_ = result.error ? result.error->message : "Request rejected";
    return result;
}
bool ProviderSample::cancel() { return active_ && manager_.cancel(session_, active_); }
void ProviderSample::update()
{
    for (auto& event : manager_.poll(session_))
    {
        if (event.request != active_) continue;
        if (const auto* delta = std::get_if<TextDelta>(&event.payload)) { text_ += delta->text; status_ = "Receiving"; }
        else
        {
            if (const auto* response = std::get_if<AIResponse>(&event.payload)) { text_ = response->text; status_ = response->fromCache ? "Completed (memory cache)" : "Completed"; }
            else
            {
                const auto& error = std::get<AIError>(event.payload);
                status_ = error.code == ErrorCode::Cancelled ? "Cancelled" : error.code == ErrorCode::Timeout ? "Timed out" : "Failed: " + error.message;
            }
            active_ = 0;
        }
    }
    if (active_)
        if (const auto item = diagnostic())
            status_ = item->status == RequestStatus::RetryWait ? "Waiting to retry" : item->status == RequestStatus::Queued ? "Queued" : status_;
}
std::optional<RequestDiagnostics> ProviderSample::diagnostic() const
{
    for (const auto& item : manager_.diagnostics(session_)) if (item.request == last_) return item;
    return std::nullopt;
}
ProjectUsage ProviderSample::usage() const { return manager_.usage(session_); }
void ProviderSample::shutdown()
{
    if (session_) manager_.closeSession(session_); session_ = 0; active_ = 0;
    manager_.shutdown();
}
}
