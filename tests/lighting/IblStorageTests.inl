#include "../../src/ArcAssets/IblStorage.h"
#include <future>

TEST_CASE("IBL cache follows source, settings and project lifetime and repairs damaged data",
          "[ibl-storage][assets]")
{
    using namespace Assets;
    const auto root=std::filesystem::temp_directory_path()/("arc-ibl-"+Core::Uuid::generate().toString());
    const auto assets=root/"Assets",cache=root/"Cache";
    const auto path=assets/"sky.hdr";
    write(path,Tests::linearHdr());
    AssetRegistry registry;
    REQUIRE(AssetScanner(assets,registry).scan().succeeded());
    const auto* found=registry.find(std::filesystem::path("sky.hdr"));
    REQUIRE(found);
    auto record=*found;
    record.contentHash=AssetCache::hashFile(path).value();
    const auto id=record.id;
    CHECK_FALSE(observedIbl(id));
    CHECK(iblRevision(id)==0);
    const auto session=Core::Uuid::generate();
    {
        AssetImportQueue queue(assets,cache,session);
        IblStorage::observe(assets,record);
        const auto rev=iblRevision(id);
        REQUIRE(rev!=0);
        CHECK_FALSE(packagedIbl(id));
        IblStorage::observe(assets,record);
        CHECK(iblRevision(id)==rev);
        const auto image=IblStorage::panorama(path);
        auto worker=std::async(std::launch::async,[id]{return loadOrBuildObservedIbl(id);});
        auto atlas=loadOrBuildIbl(id,image.width,image.height,image.rgba);
        REQUIRE_FALSE(atlas.empty());
        auto same=worker.get();
        REQUIRE((atlas==same));
        const auto folder=cache/"AssetCache"/id.toString();
        REQUIRE(std::filesystem::is_directory(folder));
        const auto artifact=std::filesystem::directory_iterator(folder)->path();
        const auto first=AssetCache::hashFile(artifact);
        REQUIRE(first);
        write(artifact,"truncated");
        CHECK((loadOrBuildObservedIbl(id)==atlas));
        CHECK(AssetCache::hashFile(artifact)==first);
        record.importSettings["ibl.test"]=std::int64_t(2);
        IblStorage::observe(assets,record);
        const auto revised=iblRevision(id);
        CHECK(revised!=rev);
        auto changed=Tests::linearHdr();
        changed.back()=char(0x82);
        write(path,changed);
        REQUIRE_THROWS_AS(loadOrBuildObservedIbl(id),std::runtime_error);
        record.contentHash=AssetCache::hashFile(path).value();
        IblStorage::observe(assets,record);
        CHECK(iblRevision(id)!=revised);
        CHECK((loadOrBuildObservedIbl(id)!=atlas));
        CHECK(AssetCache::hashFile(artifact)==first);
        REQUIRE_THROWS_AS(loadOrBuildIbl(id,1,1,{}),std::runtime_error);
    }
    CHECK_FALSE(observedIbl(id));
    CHECK_THROWS_AS(loadOrBuildObservedIbl(id),std::runtime_error);
}

TEST_CASE("Windows package carries HDR and LDR IBL including inactive drafts without a development cache",
          "[ibl-storage][export]")
{
    namespace Store=Assets::IblStorage;
    ExportFixture f;
    const auto assets=f.source/"Assets";
    write(assets/"sky.hdr",Tests::linearHdr());
    write(assets/"room.png",Tests::lightingTextureBytes().at("panorama"));
    Assets::AssetRegistry registry;
    REQUIRE(Assets::AssetScanner(assets,registry).scan().succeeded());
    const auto* sky=registry.find(std::filesystem::path("sky.hdr"));
    const auto* room=registry.find(std::filesystem::path("room.png"));
    REQUIRE(sky);
    REQUIRE(room);
    const auto hdr=*sky,ldr=*room;
    Scene::Scene scene;
    scene.addComponent<Scene::CameraComponent>(scene.createEntity()).primary=true;
    auto env=scene.environmentSettings();
    env.sky.texture=hdr.id;
    env.ibl.texture=ldr.id;
    env.setSource(Scene::EnvironmentSource::Sky);
    REQUIRE(scene.setEnvironmentSettings(env));
    std::string error;
    REQUIRE(Scene::SceneSerializer::save(scene,assets/"Scenes/Ibl.arcscene",&error));
    REQUIRE(Assets::AssetScanner(assets,registry).scan().succeeded());
    auto options=f.options();
    options.startupScene=registry.find(std::filesystem::path("Scenes/Ibl.arcscene"))->id;
    Export::WindowsExportPlan plan;
    const auto out=f.root/"Game";
    const auto package=out/"project";
    const bool planned=Export::planWindowsExport(*f.project.context(),options,out,plan,error);
    INFO(error);
    REQUIRE(planned);
    for (const auto id:{hdr.id,ldr.id}) {
        CHECK_FALSE(std::filesystem::exists(f.project.context()->cachePath()/"AssetCache"/id.toString()));
        REQUIRE(plan.generatedFiles.contains(std::filesystem::path("project")/Store::packagePath(id)));
    }
    REQUIRE(Export::writeWindowsExport(plan,error));
    REQUIRE(Export::validateWindowsPackage(out,error));
    const auto cache=f.root/"NoDevelopmentCache";
    const auto session=Core::Uuid::generate();
    for (const auto& texture:{hdr,ldr}) {
        const auto source=package/"Assets"/texture.relativePath;
        Store::bindPlayer(texture,source,cache,package,session);
        CHECK(Assets::packagedIbl(texture.id));
        const auto rev=Assets::iblRevision(texture.id);
        Store::bindPlayer(texture,source,cache,package,session);
        CHECK(Assets::iblRevision(texture.id)==rev);
        auto atlas=Assets::loadOrBuildObservedIbl(texture.id);
        REQUIRE_FALSE(atlas.empty());
        const auto file=package/Store::packagePath(texture.id);
        std::fstream bytes(file,std::ios::binary|std::ios::in|std::ios::out);
        bytes.seekg(-1,std::ios::end);
        const auto value=bytes.get();
        REQUIRE(value!=EOF);
        bytes.seekp(-1,std::ios::end);
        bytes.put(char(value^1));
        bytes.close();
        REQUIRE_THROWS_AS(Assets::loadOrBuildObservedIbl(texture.id),std::runtime_error);
        CHECK_FALSE(std::filesystem::exists(cache));
        Store::unbindPlayer(texture.id,session);
        CHECK_FALSE(Assets::observedIbl(texture.id));
    }
    CHECK_FALSE(Export::validateWindowsPackage(out,error));
}
