#include "AIInternal.h"
#include <Arc/AI/ModelProfiles.h>
#include <fstream>
#include <mutex>
#include <random>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#include <Windows.h>
#include <wincred.h>
#endif
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cctype>
#include <stdexcept>

namespace Arc::AI
{
namespace Detail
{
bool identifier(std::string_view value, std::size_t limit)
{
    return !value.empty() && value.size() <= limit && std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '_' || c == '-' || c == '.' || c == ':' || c == '/';
    });
}
bool endpoint(const ProviderDefinition& definition, Endpoint& output)
{
    const auto& url = definition.endpoint;
    if (url.size() > 2048) return false;
    const bool secure = url.starts_with("https://");
    if (!secure && !url.starts_with("http://")) return false;
    const auto start = secure ? 8u : 7u;
    const auto slash = url.find('/', start);
    if (slash == std::string::npos || slash == start) return false;
    const auto authority = url.substr(start, slash - start);
    if (url.find_first_of("@?#\\\r\n\t ") != std::string::npos ||
        std::any_of(url.begin(), url.end(), [](unsigned char c) { return c < 33 || c > 126; })) return false;
    std::string host = authority;
    unsigned int port = secure ? 443u : 80u;
    if (const auto colon = authority.find(':'); colon != std::string::npos)
    {
        host = authority.substr(0, colon);
        const auto portText = std::string_view(authority).substr(colon + 1);
        const auto result = std::from_chars(portText.data(), portText.data() + portText.size(), port);
        if (result.ec != std::errc{} || result.ptr != portText.data() + portText.size() || port == 0 || port > 65535) return false;
    }
    if (host.empty() || host.size() > 253 || !std::all_of(host.begin(), host.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
    })) return false;
    if (!secure && (!definition.allowLoopbackHttp || (host != "127.0.0.1" && host != "localhost"))) return false;
    output = {host, url.substr(slash), static_cast<unsigned short>(port), secure};
    return true;
}
bool definitionValid(const ProviderDefinition& value)
{
    Endpoint ignored;
    const bool reference = value.credentialRef.empty() || (value.credentialRef.size() <= 128 &&
        std::all_of(value.credentialRef.begin(), value.credentialRef.end(), [](unsigned char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        }));
    const auto& price = value.pricing;
    const bool pricing = !price.known ? price.currency.empty() && price.version.empty() && !price.inputMicrosPerMillion && !price.outputMicrosPerMillion :
        identifier(price.currency, 16) && identifier(price.version, 64) && price.inputMicrosPerMillion <= 1000000000000ULL && price.outputMicrosPerMillion <= 1000000000000ULL;
    if (!identifier(value.id) || !identifier(value.model) || !pricing
        || (value.responseFormat!=OutputFormat::Text && value.responseFormat!=OutputFormat::JsonObject && value.responseFormat!=OutputFormat::JsonSchema)) return false;
    if (value.kind == ProviderKind::Mock) return value.endpoint.empty() && value.credentialRef.empty() && !value.disableThinking;
    if (value.kind != ProviderKind::Compatible && value.kind != ProviderKind::Local) return false;
    if (!endpoint(value, ignored)) return false;
    if (value.kind == ProviderKind::Local && ignored.host != "127.0.0.1" && ignored.host != "localhost") return false;
    return reference &&
        (!ignored.secure || value.kind == ProviderKind::Local || !value.credentialRef.empty()) && value.connectTimeout.count() > 0 &&
        value.connectTimeout <= std::chrono::seconds(60) && value.readTimeout.count() > 0 &&
        value.readTimeout <= std::chrono::seconds(60);
}
bool keys(const Json& object, std::initializer_list<std::string_view> allowed)
{
    if (!object.is_object()) return false;
    for (const auto& [key, value] : object.items())
    {
        (void)value;
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end()) return false;
    }
    return true;
}
}

std::optional<AIError> validateRequest(const AIRequest& request)
{
    auto invalid = [] { return AIError{ErrorCode::InvalidRequest, "Invalid AI request"}; };
    if (request.version != ContractVersion || !Detail::identifier(request.capability) || request.messages.empty() ||
        request.messages.size() > 1024 || request.timeout.count() <= 0 || request.timeout > std::chrono::hours(24) ||
        (request.providerDefaultOutput ? request.maxOutputTokens != 0 : request.maxOutputTokens == 0)
        || request.maxOutputTokens > 1048576) return invalid();
    if (request.format != OutputFormat::Text && request.format != OutputFormat::JsonSchema && request.format != OutputFormat::JsonObject) return invalid();
    if (request.format != OutputFormat::JsonSchema && !request.outputSchema.empty()) return invalid();
    if (request.outputSchema.size() > 65536) return invalid();
    if(request.tools.size()>1 || (request.requireToolCall && request.tools.empty()))return invalid();
    if(!request.tools.empty()) {
        if(request.format!=OutputFormat::Text || !request.outputSchema.empty())return invalid();
        const auto& tool=request.tools.front();
        if(tool.name.empty() || tool.name.size()>64 || !tool.strict || tool.description.size()>4096 || tool.parameters.size()>65536
            || !std::all_of(tool.name.begin(),tool.name.end(),[](unsigned char c){return std::isalnum(c)||c=='_'||c=='-';}))return invalid();
        try {
            const auto schema=Detail::Json::parse(tool.parameters,[](int depth,Detail::Json::parse_event_t,Detail::Json&){if(depth>32)throw std::runtime_error("depth");return true;});
            if(!schema.is_object() || schema.value("type",std::string{})!="object")return invalid();
            const auto check=[&](auto&& self,const Detail::Json& node)->bool {
                if(node.is_object()) {
                    if(node.contains("properties") || (node.contains("type") && node["type"]=="object")) {
                        if(!node.contains("additionalProperties") || node["additionalProperties"]!=false
                            || !node.contains("properties") || !node["properties"].is_object()
                            || !node.contains("required") || !node["required"].is_array()
                            || node["required"].size()!=node["properties"].size())return false;
                        for(const auto& [name,value]:node["properties"].items()) {
                            (void)value;if(std::count(node["required"].begin(),node["required"].end(),Detail::Json(name))!=1)return false;
                        }
                    }
                    for(const auto& [key,value]:node.items()) {
                        if(key=="enum" || key=="required")continue;
                        if(key=="properties") {for(const auto& [name,field]:value.items()){(void)name;if(!self(self,field))return false;}}
                        else if(!self(self,value))return false;
                    }
                } else if(node.is_array())for(const auto& item:node)if(!self(self,item))return false;
                return true;
            };
            if(!check(check,schema))return invalid();
        }catch(...){return invalid();}
    }
    std::size_t bytes = 0;
    for (const auto& message : request.messages)
    {
        if (message.role != MessageRole::System && message.role != MessageRole::User && message.role != MessageRole::Assistant) return invalid();
        if (message.text.size() > Detail::MaxBytes - bytes) return AIError{ErrorCode::ResourceLimit, "AI input limit exceeded"};
        bytes += message.text.size();
    }
    return std::nullopt;
}

bool validateConfiguration(const AIConfiguration& configuration, AIError& error)
{
    auto fail = [&] { error = {ErrorCode::Configuration, "Invalid AI configuration"}; return false; };
    if (configuration.version != ContractVersion || configuration.providers.empty() || configuration.providers.size() > 32 ||
        configuration.capabilities.empty() || configuration.capabilities.size() > 128 || configuration.maxConcurrent == 0 ||
        configuration.maxConcurrent > 8 || configuration.maxQueued > 128 || configuration.maxOutstanding == 0 ||
        configuration.maxOutstanding > 128 || configuration.maxConcurrent > configuration.maxOutstanding) return fail();
    const auto& policy = configuration.policy;
    if (policy.maxRetries > 3 || policy.retryBaseDelay.count() <= 0 || policy.maxRetryDelay < policy.retryBaseDelay ||
        policy.maxRetryDelay > std::chrono::seconds(60) || policy.requestsPerMinute > 4096 || policy.tokensPerMinute > 1000000000ULL ||
        policy.inputTokenAllowance < 256 || policy.inputTokenAllowance > 1048576 || policy.maxProjectTokens > 1000000000000ULL ||
        policy.maxProjectCostMicros > 1000000000000000ULL || policy.cacheEntries > 128 || policy.cacheMaxBytes > 64 * Detail::MaxBytes ||
        policy.cacheTtl.count() <= 0 || policy.cacheTtl > std::chrono::hours(24)) return fail();
    std::string currency;
    for (const auto& [id, definition] : configuration.providers)
    {
        if (id != definition.id || !Detail::definitionValid(definition)) return fail();
        if (policy.maxProjectCostMicros)
        {
            if (!definition.pricing.known) return fail();
            if (currency.empty()) currency = definition.pricing.currency;
            if (currency != definition.pricing.currency) return fail();
        }
    }
    for (const auto& [capability, provider] : configuration.capabilities)
        if (!Detail::identifier(capability) || !configuration.providers.contains(provider)) return fail();
    error = {};
    return true;
}

bool parseConfiguration(std::string_view text, AIConfiguration& output, AIError& error)
{
    try
    {
        if (text.size() > 65536) throw std::runtime_error("limit");
        // Reject excessive nesting before constructing deeply recursive JSON values.
        const auto json = Detail::Json::parse(text, [](int depth, Detail::Json::parse_event_t, Detail::Json&) {
            if (depth > 16) throw std::runtime_error("depth"); return true;
        });
        if (!Detail::keys(json, {"version", "providers", "capabilities", "maxConcurrent", "maxQueued", "maxOutstanding", "policy"}))
            throw std::runtime_error("fields");
        AIConfiguration candidate;
        auto size = [](const Detail::Json& object, const char* key, std::uint64_t fallback) {
            if (!object.contains(key)) return fallback;
            if (!object.at(key).is_number_unsigned()) throw std::runtime_error("integer");
            return object.at(key).get<std::uint64_t>();
        };
        const auto version = size(json, "version", ContractVersion);
        if (version != ContractVersion) throw std::runtime_error("version");
        candidate.maxConcurrent = static_cast<std::size_t>(size(json, "maxConcurrent", 2));
        candidate.maxQueued = static_cast<std::size_t>(size(json, "maxQueued", 32));
        candidate.maxOutstanding = static_cast<std::size_t>(size(json, "maxOutstanding", 128));
        if (json.contains("policy"))
        {
            const auto& policy = json.at("policy");
            if (!Detail::keys(policy, {"maxRetries", "retryBaseDelayMs", "maxRetryDelayMs", "requestsPerMinute", "tokensPerMinute",
                "inputTokenAllowance", "maxProjectTokens", "maxProjectCostMicros", "cacheEntries", "cacheMaxBytes", "cacheTtlMs"})) throw std::runtime_error("policy fields");
            auto bounded = [&](const char* key, std::uint64_t fallback, std::uint64_t limit) {
                const auto value = size(policy, key, fallback); if (value > limit) throw std::runtime_error("policy limit"); return value;
            };
            auto& p = candidate.policy;
            p.maxRetries = static_cast<std::uint32_t>(bounded("maxRetries", 0, 3));
            p.retryBaseDelay = Milliseconds{bounded("retryBaseDelayMs", 200, 60000)};
            p.maxRetryDelay = Milliseconds{bounded("maxRetryDelayMs", 5000, 60000)};
            p.requestsPerMinute = static_cast<std::uint32_t>(bounded("requestsPerMinute", 60, 4096));
            p.tokensPerMinute = bounded("tokensPerMinute", 0, 1000000000ULL);
            p.inputTokenAllowance = static_cast<std::uint32_t>(bounded("inputTokenAllowance", 8192, 1048576));
            p.maxProjectTokens = bounded("maxProjectTokens", 0, 1000000000000ULL);
            p.maxProjectCostMicros = bounded("maxProjectCostMicros", 0, 1000000000000000ULL);
            p.cacheEntries = static_cast<std::size_t>(bounded("cacheEntries", 0, 128));
            p.cacheMaxBytes = static_cast<std::size_t>(bounded("cacheMaxBytes", 4 * Detail::MaxBytes, 64 * Detail::MaxBytes));
            p.cacheTtl = Milliseconds{bounded("cacheTtlMs", 60000, 86400000)};
        }
        const auto& providers = json.at("providers");
        if (!providers.is_object()) throw std::runtime_error("providers");
        for (const auto& [id, object] : providers.items())
        {
            if (!Detail::keys(object, {"endpoint", "model", "credentialRef", "stream", "allowLoopbackHttp", "disableThinking", "connectTimeoutMs", "readTimeoutMs", "kind", "pricing", "includeUsage", "responseFormat"}))
                throw std::runtime_error("provider fields");
            ProviderDefinition definition;
            definition.id = id;
            definition.endpoint = object.value("endpoint", std::string{});
            definition.model = object.at("model").get<std::string>();
            definition.credentialRef = object.value("credentialRef", std::string{});
            definition.stream = object.value("stream", true);
            definition.allowLoopbackHttp = object.value("allowLoopbackHttp", false);
            definition.disableThinking = object.value("disableThinking", false);
            definition.includeUsage = object.value("includeUsage", true);
            const auto responseFormat=object.value("responseFormat",std::string("text"));
            if(responseFormat!="text" && responseFormat!="json_object" && responseFormat!="json_schema")throw std::runtime_error("format");
            definition.responseFormat=responseFormat=="json_schema"?OutputFormat::JsonSchema:responseFormat=="json_object"?OutputFormat::JsonObject:OutputFormat::Text;
            const auto kind = object.value("kind", std::string("compatible"));
            if (kind == "mock") definition.kind = ProviderKind::Mock;
            else if (kind == "local") definition.kind = ProviderKind::Local;
            else if (kind != "compatible") throw std::runtime_error("provider kind");
            if (object.contains("pricing"))
            {
                const auto& price = object.at("pricing");
                if (!Detail::keys(price, {"currency", "version", "inputMicrosPerMillion", "outputMicrosPerMillion"})) throw std::runtime_error("price fields");
                definition.pricing.known = true;
                definition.pricing.currency = price.at("currency").get<std::string>();
                definition.pricing.version = price.at("version").get<std::string>();
                if (!price.contains("inputMicrosPerMillion") || !price.contains("outputMicrosPerMillion")) throw std::runtime_error("price missing");
                definition.pricing.inputMicrosPerMillion = size(price, "inputMicrosPerMillion", 0);
                definition.pricing.outputMicrosPerMillion = size(price, "outputMicrosPerMillion", 0);
            }
            const auto connect = size(object, "connectTimeoutMs", 5000), read = size(object, "readTimeoutMs", 10000);
            if (connect > 60000 || read > 60000) throw std::runtime_error("timeouts");
            definition.connectTimeout = Milliseconds{connect}; definition.readTimeout = Milliseconds{read};
            candidate.providers.emplace(id, std::move(definition));
        }
        const auto& routes = json.at("capabilities");
        if (!routes.is_object()) throw std::runtime_error("routes");
        for (const auto& [capability, value] : routes.items()) candidate.capabilities.emplace(capability, value.get<std::string>());
        if (!validateConfiguration(candidate, error)) return false;
        output = std::move(candidate);
        return true;
    }
    catch (...) { error = {ErrorCode::Configuration, "Invalid AI configuration JSON"}; return false; }
}

std::optional<std::string> environmentCredential(std::string_view reference)
{
    if (reference.empty()) return std::nullopt;
    const std::string name(reference);
#ifdef _MSC_VER
    char* buffer = nullptr; std::size_t length = 0;
    if (_dupenv_s(&buffer, &length, name.c_str()) != 0 || !buffer) return std::nullopt;
    std::string value(buffer); std::fill_n(buffer, length, '\0'); std::free(buffer);
#else
    const auto* buffer = std::getenv(name.c_str());
    if (!buffer) return std::nullopt;
    std::string value(buffer);
#endif
    if (value.empty()) return std::nullopt;
    return value;
}
}

namespace Arc::AI
{
namespace
{
using ProfileJson = nlohmann::json;
std::mutex profileMutex;
std::mutex profileCatalogMutex;
struct ProcessCredential { std::string endpoint, key; };
std::map<std::string, ProcessCredential> processCredentials;
bool managed(std::string_view reference) { return reference.starts_with("ARC_GUI_") && Detail::identifier(reference); }
void wipe(std::string& value) { volatile char* data=value.data(); for(std::size_t i=0;i<value.size();++i)data[i]=0; value.clear(); }
std::string profileId()
{
    std::random_device random; constexpr char hex[]="0123456789abcdef";std::string result;
    for(int i=0;i<8;++i) {auto value=random();for(int j=0;j<8;++j){result+=hex[value&15];value>>=4;}}
    return result;
}
bool profileFailure(AIError& error) {error={ErrorCode::Configuration,"Unable to validate or save model settings"};return false;}
ProfileJson providerJson(const ProviderDefinition& provider)
{
    ProfileJson result{{"kind",provider.kind==ProviderKind::Mock?"mock":provider.kind==ProviderKind::Local?"local":"compatible"},
        {"endpoint",provider.endpoint},{"model",provider.model},{"credentialRef",provider.credentialRef},
        {"stream",provider.stream},{"allowLoopbackHttp",provider.allowLoopbackHttp},{"disableThinking",provider.disableThinking},
        {"connectTimeoutMs",provider.connectTimeout.count()},{"readTimeoutMs",provider.readTimeout.count()},{"includeUsage",provider.includeUsage},{"responseFormat",provider.responseFormat==OutputFormat::JsonSchema?"json_schema":provider.responseFormat==OutputFormat::JsonObject?"json_object":"text"}};
    if(provider.pricing.known)result["pricing"]={{"currency",provider.pricing.currency},{"version",provider.pricing.version},
        {"inputMicrosPerMillion",provider.pricing.inputMicrosPerMillion},{"outputMicrosPerMillion",provider.pricing.outputMicrosPerMillion}};
    return result;
}
bool profileAtomic(const std::filesystem::path& path,std::string_view text)
{
    std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);if(ec)return false;
    auto temp=path;temp+="."+profileId()+".tmp";
    {std::ofstream output(temp,std::ios::binary|std::ios::trunc);output.write(text.data(),static_cast<std::streamsize>(text.size()));output.flush();if(!output){output.close();std::filesystem::remove(temp,ec);return false;}}
#ifdef _WIN32
    const bool ok=MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
#else
    std::filesystem::rename(temp,path,ec);const bool ok=!ec;
#endif
    if(!ok)std::filesystem::remove(temp,ec);return ok;
}
#ifdef _WIN32
struct WinCredentials
{
    HMODULE module=LoadLibraryExW(L"advapi32.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    decltype(&CredReadW) read=module?reinterpret_cast<decltype(&CredReadW)>(GetProcAddress(module,"CredReadW")):nullptr;
    decltype(&CredWriteW) write=module?reinterpret_cast<decltype(&CredWriteW)>(GetProcAddress(module,"CredWriteW")):nullptr;
    decltype(&CredDeleteW) erase=module?reinterpret_cast<decltype(&CredDeleteW)>(GetProcAddress(module,"CredDeleteW")):nullptr;
    decltype(&CredFree) free=module?reinterpret_cast<decltype(&CredFree)>(GetProcAddress(module,"CredFree")):nullptr;
};
WinCredentials& vault() {static WinCredentials value;return value;}
std::wstring vaultTarget(std::string_view ref) {return L"ArcEngine/Models/"+std::wstring(ref.begin(),ref.end());}
#endif
CredentialBackend effectiveBackend(CredentialBackend backend)
{
    if(backend.read&&backend.write&&backend.erase)return backend;
    if(backend.read||backend.write||backend.erase)return {
        [](std::string_view)->std::optional<std::string>{return {};},
        [](std::string_view,std::string_view){return false;},[](std::string_view){return false;}};
    return {
        [](std::string_view ref)->std::optional<std::string>{
#ifdef _WIN32
            auto& api=vault();PCREDENTIALW credential=nullptr;
            if(!managed(ref)||!api.read||!api.free||!api.read(vaultTarget(ref).c_str(),CRED_TYPE_GENERIC,0,&credential))return {};
            std::optional<std::string> text;
            if(credential->CredentialBlobSize<=CRED_MAX_CREDENTIAL_BLOB_SIZE)
                text=std::string(reinterpret_cast<char*>(credential->CredentialBlob),credential->CredentialBlobSize);
            if(credential->CredentialBlob)SecureZeroMemory(credential->CredentialBlob,credential->CredentialBlobSize);
            api.free(credential);return text;
#else
            (void)ref;return {};
#endif
        },
        [](std::string_view ref,std::string_view text){
#ifdef _WIN32
            auto& api=vault();if(!managed(ref)||!api.write||text.size()>CRED_MAX_CREDENTIAL_BLOB_SIZE)return false;
            auto target=vaultTarget(ref);CREDENTIALW credential{};credential.Type=CRED_TYPE_GENERIC;
            credential.TargetName=target.data();credential.Persist=CRED_PERSIST_LOCAL_MACHINE;
            credential.CredentialBlobSize=static_cast<DWORD>(text.size());credential.CredentialBlob=reinterpret_cast<LPBYTE>(const_cast<char*>(text.data()));
            return api.write(&credential,0)!=FALSE;
#else
            (void)ref;(void)text;return false;
#endif
        },
        [](std::string_view ref){
#ifdef _WIN32
            auto& api=vault();return managed(ref)&&api.erase&&(api.erase(vaultTarget(ref).c_str(),CRED_TYPE_GENERIC,0)||GetLastError()==ERROR_NOT_FOUND);
#else
            (void)ref;return true;
#endif
        }};
}
void eraseProcessKey(std::string_view ref)
{
    const std::lock_guard lock(profileMutex);const auto it=processCredentials.find(std::string(ref));
    if(it!=processCredentials.end()){wipe(it->second.key);processCredentials.erase(it);}
}
bool writeProfiles(const std::filesystem::path& directory,const std::vector<ModelProfile>& profiles)
{
    ProfileJson list=ProfileJson::array();
    for(const auto& profile:profiles)list.push_back({{"id",profile.id},{"name",profile.name},{"provider",providerJson(profile.provider)}});
    const auto text=ProfileJson{{"version",1},{"profiles",list}}.dump(2);
    return text.size()<=65536&&profileAtomic(directory/"profiles.json",text);
}
struct ProfileWriteLock
{
#ifdef _WIN32
    HANDLE handle=INVALID_HANDLE_VALUE;
    explicit ProfileWriteLock(const std::filesystem::path& directory) {
        if(directory.empty())return;std::error_code ec;std::filesystem::create_directories(directory,ec);if(ec)return;
        handle=CreateFileW((directory/"profiles.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    }
    explicit operator bool() const{return handle!=INVALID_HANDLE_VALUE;}
    ~ProfileWriteLock(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
#else
    std::unique_lock<std::mutex> lock{profileCatalogMutex};
    explicit ProfileWriteLock(const std::filesystem::path&){}
    explicit operator bool() const{return true;}
#endif
};
}

ModelProfileStore::ModelProfileStore(std::filesystem::path directory,CredentialBackend backend)
    :directory_(std::move(directory)),backend_(effectiveBackend(std::move(backend))){}
std::filesystem::path modelProfileDirectory()
{
#ifdef _WIN32
    std::wstring path(32768,L'\0');const auto count=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
    if(count==0||count>=path.size())return {};path.resize(count);auto directory=std::filesystem::path(path).parent_path();
    if((directory.filename()=="Debug"||directory.filename()=="Release")&&directory.parent_path().filename()=="bin")directory=directory.parent_path();
    return directory/"AIProfiles";
#else
    std::error_code ec;const auto executable=std::filesystem::read_symlink("/proc/self/exe",ec);
    return ec?std::filesystem::path{}:executable.parent_path()/"AIProfiles";
#endif
}
std::optional<std::string> providerCredential(const ProviderDefinition& provider,CredentialBackend backend)
{
    const auto& ref=provider.credentialRef;
    if(!managed(ref))return environmentCredential(ref);
    {const std::lock_guard lock(profileMutex);const auto it=processCredentials.find(ref);
        if(it!=processCredentials.end())return it->second.endpoint==provider.endpoint?std::optional(it->second.key):std::nullopt;}
    auto text=effectiveBackend(std::move(backend)).read(ref);if(!text)return {};
    try {
        const auto json=ProfileJson::parse(*text);wipe(*text);
        if(json.size()!=2||json.at("endpoint")!=provider.endpoint||!json.at("key").is_string())return {};
        return json.at("key").get<std::string>();
    }catch(...){wipe(*text);return {};}
}
bool ModelProfileStore::load(std::vector<ModelProfile>& profiles,AIError& error) const
{
    try {
        if(directory_.empty())return profileFailure(error);
        const auto path=directory_/"profiles.json";std::error_code ec;
        if(!std::filesystem::exists(path,ec)&&!ec){profiles.clear();return true;}
        if(ec||std::filesystem::file_size(path,ec)>65536||ec)return profileFailure(error);
        std::ifstream input(path,std::ios::binary);const std::string text((std::istreambuf_iterator<char>(input)),{});
        auto json=ProfileJson::parse(text,[](int depth,auto,auto&){if(depth>16)throw std::runtime_error("depth");return true;});
        if(!input||json.size()!=2||json.at("version")!=1||!json.at("profiles").is_array()||json.at("profiles").size()>32)return profileFailure(error);
        std::vector<ModelProfile> result;std::map<std::string,bool> ids;
        for(const auto& item:json.at("profiles")) {
            if(item.size()!=3)return profileFailure(error);
            ModelProfile profile;profile.id=item.at("id").get<std::string>();profile.name=item.at("name").get<std::string>();
            if(!Detail::identifier(profile.id)||profile.name.empty()||profile.name.size()>128||!ids.emplace(profile.id,true).second)return profileFailure(error);
            AIConfiguration config;const auto serialized=ProfileJson{{"version",1},{"providers",{{profile.id,item.at("provider")}}},{"capabilities",{{"profile",profile.id}}}}.dump();
            if(!parseConfiguration(serialized,config,error)||config.providers.at(profile.id).kind==ProviderKind::Mock)return profileFailure(error);
            profile.provider=config.providers.at(profile.id);result.push_back(std::move(profile));
        }
        profiles=std::move(result);return true;
    }catch(...){return profileFailure(error);}
}
bool ModelProfileStore::save(ModelProfile& profile,std::string_view key,KeyStorage storage,AIError& error)
{
    auto candidate=profile;std::string newReference;
    std::string carriedKey;struct KeyGuard{std::string& value;~KeyGuard(){wipe(value);}} keyGuard{carriedKey};
    try {
        ProfileWriteLock catalogLock(directory_);if(!catalogLock)return profileFailure(error);
        std::vector<ModelProfile> profiles;if(!load(profiles,error))return false;
        if(key.empty()&&storage!=KeyStorage::Keep) {
            auto available=providerCredential(candidate.provider,backend_);
            if(available){carriedKey=std::move(*available);key=carriedKey;}
            else if(storage==KeyStorage::Windows){error={ErrorCode::Configuration,"Enter a key before selecting Windows credential storage"};return false;}
        }
        if(candidate.id.empty())candidate.id="gui_"+profileId();candidate.provider.id=candidate.id;
        if(candidate.name.empty()||candidate.name.size()>128||candidate.provider.kind==ProviderKind::Mock)return profileFailure(error);
        if(!key.empty()) {
            if(storage==KeyStorage::Keep||key.size()>1024||std::any_of(key.begin(),key.end(),[](unsigned char c){return c<=32||c>=127;}))return profileFailure(error);
            newReference="ARC_GUI_"+profileId();candidate.provider.credentialRef=newReference;
        }
        if(candidate.provider.kind==ProviderKind::Compatible&&candidate.provider.credentialRef.empty())
            candidate.provider.credentialRef="ARC_GUI_"+profileId(); // Allows configuring the model before entering its key.
        AIConfiguration validation;validation.providers[candidate.id]=candidate.provider;validation.capabilities["profile"]=candidate.id;
        if(!validateConfiguration(validation,error))return false;
        auto it=std::find_if(profiles.begin(),profiles.end(),[&](const auto& item){return item.id==candidate.id;});
        const std::string previousRef=it==profiles.end()?std::string{}:it->provider.credentialRef;
        if(it!=profiles.end()&&key.empty()&&candidate.provider.credentialRef==previousRef&&managed(previousRef)&&it->provider.endpoint!=candidate.provider.endpoint)
            {error={ErrorCode::Configuration,"Enter a new key when changing the service URL"};return false;}
        if(it==profiles.end()){if(profiles.size()>=32)return profileFailure(error);profiles.push_back(candidate);}else *it=candidate;
        if(!key.empty()) {
            if(storage==KeyStorage::Windows) {
                auto blob=ProfileJson{{"endpoint",candidate.provider.endpoint},{"key",key}}.dump();
                const bool saved=backend_.write(newReference,blob);wipe(blob);if(!saved)return profileFailure(error);
            }else {const std::lock_guard lock(profileMutex);processCredentials[newReference]={candidate.provider.endpoint,std::string(key)};}
        }
        if(!writeProfiles(directory_,profiles)) {
            if(!newReference.empty()){eraseProcessKey(newReference);if(storage==KeyStorage::Windows)backend_.erase(newReference);}
            return profileFailure(error);
        }
        if(!previousRef.empty()&&previousRef!=candidate.provider.credentialRef&&managed(previousRef)) {
            eraseProcessKey(previousRef);backend_.erase(previousRef);
        }
        profile=std::move(candidate);return true;
    }catch(...){if(!newReference.empty()){eraseProcessKey(newReference);if(storage==KeyStorage::Windows)backend_.erase(newReference);}return profileFailure(error);}
}
bool ModelProfileStore::forgetKey(ModelProfile& profile,AIError& error)
{
    ProfileWriteLock catalogLock(directory_);if(!catalogLock)return profileFailure(error);
    std::vector<ModelProfile> profiles;if(!load(profiles,error))return false;
    const auto current=std::find_if(profiles.begin(),profiles.end(),[&](const auto& value){return value.id==profile.id;});
    if(current==profiles.end()||!managed(current->provider.credentialRef)){error={ErrorCode::Configuration,"This key is not managed by this model profile"};return false;}
    if(!backend_.erase(current->provider.credentialRef))return profileFailure(error);
    eraseProcessKey(current->provider.credentialRef);profile=*current;return true;
}
bool bindModelProfile(AIConfiguration& configuration,const ModelProfile& profile,std::string capability,AIError& error)
{
    auto candidate=configuration;candidate.providers[profile.id]=profile.provider;candidate.providers[profile.id].id=profile.id;
    candidate.capabilities[std::move(capability)]=profile.id;
    if(!validateConfiguration(candidate,error))return false;configuration=std::move(candidate);return true;
}
std::string serializeConfiguration(const AIConfiguration& config)
{
    ProfileJson providers=ProfileJson::object();for(const auto& [id,definition]:config.providers)providers[id]=providerJson(definition);
    const auto& policy=config.policy;
    return ProfileJson{{"version",config.version},{"providers",providers},{"capabilities",config.capabilities},
        {"maxConcurrent",config.maxConcurrent},{"maxQueued",config.maxQueued},{"maxOutstanding",config.maxOutstanding},
        {"policy",{{"maxRetries",policy.maxRetries},{"retryBaseDelayMs",policy.retryBaseDelay.count()},{"maxRetryDelayMs",policy.maxRetryDelay.count()},
            {"requestsPerMinute",policy.requestsPerMinute},{"tokensPerMinute",policy.tokensPerMinute},{"inputTokenAllowance",policy.inputTokenAllowance},
            {"maxProjectTokens",policy.maxProjectTokens},{"maxProjectCostMicros",policy.maxProjectCostMicros},{"cacheEntries",policy.cacheEntries},
            {"cacheMaxBytes",policy.cacheMaxBytes},{"cacheTtlMs",policy.cacheTtl.count()}}}}.dump(2);
}
bool saveConfiguration(const std::filesystem::path& path,const AIConfiguration& config,AIError& error)
{
    try {if(!validateConfiguration(config,error))return false;const auto text=serializeConfiguration(config);
        if(text.size()>65536||!profileAtomic(path,text))return profileFailure(error);return true;
    }catch(...){return profileFailure(error);}
}
}
