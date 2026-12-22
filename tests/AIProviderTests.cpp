#include <catch2/catch_test_macros.hpp>

#include "AIProviderTests.inl"
#include "AIServiceTests.inl"
#include "AIPolicyTests.inl"
#include "AIReleaseTests.inl"
#include "AINativeToolsTests.inl"

#include <Arc/AI/ModelProfiles.h>
#include <Arc/Core/Uuid.h>
#include <fstream>

namespace ModelSettingsTests
{
struct Fixture
{
    std::filesystem::path directory=std::filesystem::temp_directory_path()/("arc-model-settings-"+Arc::Core::Uuid::generate().toString());
    std::map<std::string,std::string> vault;
    bool failWrite=false;
    Arc::AI::CredentialBackend backend{
        [this](std::string_view reference)->std::optional<std::string>{const auto it=vault.find(std::string(reference));return it==vault.end()?std::nullopt:std::optional(it->second);},
        [this](std::string_view reference,std::string_view blob){if(failWrite)return false;vault[std::string(reference)]=blob;return true;},
        [this](std::string_view reference){vault.erase(std::string(reference));return true;}};
    Arc::AI::ModelProfile profile;
    Arc::AI::AIError error;
    Fixture(){profile.name="My test model";profile.provider.endpoint="https://model.example.com/v1/chat/completions";profile.provider.model="test-model";}
    std::string json() const {std::ifstream input(directory/"profiles.json",std::ios::binary);return {(std::istreambuf_iterator<char>(input)),{}};}
};
}

TEST_CASE("AI model profiles store only references and scope session keys to service URLs", "[ai][model-settings]")
{
    ModelSettingsTests::Fixture fixture;Arc::AI::ModelProfileStore store(fixture.directory,fixture.backend);
    REQUIRE(store.save(fixture.profile,"NOT_A_REAL_API_KEY_session",Arc::AI::KeyStorage::Process,fixture.error));
    CHECK(fixture.vault.empty());CHECK(fixture.json().find("NOT_A_REAL_API_KEY")==std::string::npos);
    CHECK(Arc::AI::providerCredential(fixture.profile.provider,fixture.backend)=="NOT_A_REAL_API_KEY_session");
    auto wrong=fixture.profile.provider;wrong.endpoint="https://other.example.com/v1/chat/completions";
    CHECK_FALSE(Arc::AI::providerCredential(wrong,fixture.backend));
    std::vector<Arc::AI::ModelProfile> profiles;REQUIRE(store.load(profiles,fixture.error));REQUIRE(profiles.size()==1);
    CHECK(profiles[0].provider.credentialRef==fixture.profile.provider.credentialRef);
    CHECK(profiles[0].provider.model=="test-model");
    REQUIRE(store.save(fixture.profile,"",Arc::AI::KeyStorage::Windows,fixture.error));CHECK(fixture.vault.size()==1);
    REQUIRE(store.save(fixture.profile,"",Arc::AI::KeyStorage::Process,fixture.error));CHECK(fixture.vault.empty());
    REQUIRE(store.forgetKey(fixture.profile,fixture.error));CHECK_FALSE(Arc::AI::providerCredential(fixture.profile.provider,fixture.backend));
}

TEST_CASE("AI model profiles persist through injected Windows storage and rotate old references", "[ai][model-settings]")
{
    ModelSettingsTests::Fixture fixture;Arc::AI::ModelProfileStore store(fixture.directory,fixture.backend);
    REQUIRE(store.save(fixture.profile,"NOT_A_REAL_API_KEY_one",Arc::AI::KeyStorage::Windows,fixture.error));
    REQUIRE(fixture.vault.size()==1);const auto previous=fixture.profile.provider;
    CHECK(Arc::AI::providerCredential(previous,fixture.backend)=="NOT_A_REAL_API_KEY_one");
    REQUIRE(store.save(fixture.profile,"NOT_A_REAL_API_KEY_two",Arc::AI::KeyStorage::Windows,fixture.error));
    CHECK(fixture.vault.size()==1);CHECK(fixture.profile.provider.credentialRef!=previous.credentialRef);
    CHECK_FALSE(Arc::AI::providerCredential(previous,fixture.backend));
    CHECK(Arc::AI::providerCredential(fixture.profile.provider,fixture.backend)=="NOT_A_REAL_API_KEY_two");
    CHECK(fixture.json().find("NOT_A_REAL_API_KEY")==std::string::npos);
    REQUIRE(store.forgetKey(fixture.profile,fixture.error));CHECK(fixture.vault.empty());
}

TEST_CASE("AI model settings reject invalid endpoints and keep metadata on credential failure", "[ai][model-settings]")
{
    ModelSettingsTests::Fixture fixture;Arc::AI::ModelProfileStore store(fixture.directory,fixture.backend);
    fixture.profile.provider.endpoint="http://remote.example.com/v1/chat/completions";
    CHECK_FALSE(store.save(fixture.profile,"NOT_REAL",Arc::AI::KeyStorage::Process,fixture.error));
    CHECK_FALSE(std::filesystem::exists(fixture.directory/"profiles.json"));
    fixture.profile.provider.endpoint="https://model.example.com/v1/chat/completions";fixture.failWrite=true;
    CHECK_FALSE(store.save(fixture.profile,"NOT_REAL",Arc::AI::KeyStorage::Windows,fixture.error));CHECK(fixture.profile.id.empty());
    CHECK_FALSE(std::filesystem::exists(fixture.directory/"profiles.json"));
    fixture.failWrite=false;REQUIRE(store.save(fixture.profile,"NOT_REAL",Arc::AI::KeyStorage::Process,fixture.error));
    const auto before=fixture.json();auto changed=fixture.profile;changed.provider.endpoint="https://changed.example.com/v1/chat/completions";
    CHECK_FALSE(store.save(changed,"",Arc::AI::KeyStorage::Keep,fixture.error));CHECK(fixture.json()==before);
}

TEST_CASE("AI model settings clean a newly staged credential if profile commit fails", "[ai][model-settings]")
{
    ModelSettingsTests::Fixture fixture;
    fixture.backend.write=[&](std::string_view ref,std::string_view blob){fixture.vault[std::string(ref)]=blob;std::filesystem::create_directories(fixture.directory/"profiles.json");return true;};
    Arc::AI::ModelProfileStore store(fixture.directory,fixture.backend);
    CHECK_FALSE(store.save(fixture.profile,"NOT_A_REAL_API_KEY",Arc::AI::KeyStorage::Windows,fixture.error));
    CHECK(fixture.profile.id.empty());CHECK(fixture.vault.empty());
}

TEST_CASE("AI shared model profile binds one capability and preserves offline routes", "[ai][model-settings]")
{
    ModelSettingsTests::Fixture fixture;Arc::AI::ModelProfileStore store(fixture.directory,fixture.backend);
    REQUIRE(store.save(fixture.profile,"NOT_REAL",Arc::AI::KeyStorage::Process,fixture.error));
    Arc::AI::AIConfiguration sample;Arc::AI::ProviderDefinition offline;offline.id="offline";offline.kind=Arc::AI::ProviderKind::Mock;offline.model="mock";
    sample.providers["offline"]=offline;sample.capabilities["offline.reply"]="offline";
    REQUIRE(Arc::AI::bindModelProfile(sample,fixture.profile,"sample.custom",fixture.error));
    CHECK(sample.capabilities.at("offline.reply")=="offline");CHECK(sample.providers.at("offline").kind==Arc::AI::ProviderKind::Mock);
    Arc::AI::AIConfiguration editor;REQUIRE(Arc::AI::bindModelProfile(editor,fixture.profile,"editor.plan",fixture.error));
    CHECK(editor.providers.at(fixture.profile.id).credentialRef==sample.providers.at(fixture.profile.id).credentialRef);
    REQUIRE(Arc::AI::saveConfiguration(fixture.directory/"Settings/AI.json",sample,fixture.error));
    std::ifstream input(fixture.directory/"Settings/AI.json");const std::string text((std::istreambuf_iterator<char>(input)),{});
    Arc::AI::AIConfiguration loaded;REQUIRE(Arc::AI::parseConfiguration(text,loaded,fixture.error));
    CHECK(loaded.capabilities==sample.capabilities);CHECK(text.find("NOT_REAL")==std::string::npos);
}

TEST_CASE("AI settings serialization preserves pricing budgets and provider options", "[ai][model-settings]")
{
    ModelSettingsTests::Fixture fixture;Arc::AI::AIConfiguration source;
    auto provider=fixture.profile.provider;provider.id="service";provider.credentialRef="TEST_ENV_KEY";provider.disableThinking=true;provider.includeUsage=false;
    provider.pricing={true,"USD","test-v1",10,20};source.providers["service"]=provider;source.capabilities["editor.plan"]="service";
    source.policy.maxRetries=2;source.policy.maxProjectCostMicros=1000;source.policy.cacheEntries=3;
    Arc::AI::AIConfiguration loaded;REQUIRE(Arc::AI::parseConfiguration(Arc::AI::serializeConfiguration(source),loaded,fixture.error));
    CHECK(loaded.policy.maxRetries==2);CHECK(loaded.policy.maxProjectCostMicros==1000);CHECK(loaded.policy.cacheEntries==3);
    CHECK(loaded.providers.at("service").pricing.version=="test-v1");CHECK(loaded.providers.at("service").disableThinking);
    CHECK_FALSE(loaded.providers.at("service").includeUsage);
}

TEST_CASE("AI settings keep malformed catalogs intact and allow unauthenticated local services", "[ai][model-settings]")
{
    ModelSettingsTests::Fixture fixture;std::filesystem::create_directories(fixture.directory);
    {std::ofstream output(fixture.directory/"profiles.json");output<<"{bad catalog";}
    Arc::AI::ModelProfileStore store(fixture.directory,fixture.backend);std::vector<Arc::AI::ModelProfile> profiles;
    CHECK_FALSE(store.load(profiles,fixture.error));CHECK_FALSE(store.save(fixture.profile,"NOT_REAL",Arc::AI::KeyStorage::Process,fixture.error));
    CHECK(fixture.json()=="{bad catalog");
    Arc::AI::ModelProfileStore localStore(fixture.directory/"local",fixture.backend);
    fixture.profile.provider.kind=Arc::AI::ProviderKind::Local;fixture.profile.provider.endpoint="http://127.0.0.1:1234/v1/chat/completions";fixture.profile.provider.allowLoopbackHttp=true;
    REQUIRE(localStore.save(fixture.profile,"",Arc::AI::KeyStorage::Keep,fixture.error));CHECK(fixture.profile.provider.credentialRef.empty());CHECK(fixture.vault.empty());
}

TEST_CASE("AI sample starts offline without a settings file and applies GUI configuration in memory", "[ai][model-settings]")
{
    ModelSettingsTests::Fixture fixture;Arc::AI::ProviderSample sample;const auto path=fixture.directory/"Settings/AI.json";
    REQUIRE(sample.load(path,fixture.error));CHECK_FALSE(std::filesystem::exists(path));
    CHECK(sample.configuration().providers.at(sample.configuration().capabilities.at("offline.reply")).kind==Arc::AI::ProviderKind::Mock);
    Arc::AI::ModelProfileStore store(fixture.directory/"profiles",fixture.backend);
    REQUIRE(store.save(fixture.profile,"NOT_REAL",Arc::AI::KeyStorage::Process,fixture.error));
    auto config=sample.configuration();REQUIRE(Arc::AI::bindModelProfile(config,fixture.profile,"sample.custom",fixture.error));
    REQUIRE(sample.useConfiguration(config,fixture.error));CHECK(sample.configuration().capabilities.at("sample.custom")==fixture.profile.id);
    CHECK(sample.configuration().capabilities.at("offline.reply")=="offline");CHECK_FALSE(std::filesystem::exists(path));
    sample.shutdown();
}
