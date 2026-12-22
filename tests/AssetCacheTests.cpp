#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetImporter.h>
#include <Arc/Assets/AssetImportService.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

namespace
{
class TemporaryCacheRoot final
{
public:
    TemporaryCacheRoot()
        : path_(std::filesystem::temp_directory_path()
              / ("arcengine-cache-" + Arc::Core::Uuid::generate().toString()))
    {
        std::filesystem::create_directories(path_);
    }

    ~TemporaryCacheRoot()
    {
        std::error_code error;
        // Retain the fixture: directory cleanup requires explicit user approval.
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    std::filesystem::path write(
        const std::filesystem::path& relative,
        const std::vector<unsigned char>& bytes) const
    {
        const auto result = path_ / relative;
        std::filesystem::create_directories(result.parent_path());
        std::ofstream output(result, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        return result;
    }

private:
    std::filesystem::path path_;
};

std::vector<unsigned char> pngHeader(const unsigned char width)
{
    std::vector<unsigned char> bytes(24, 0);
    const unsigned char signature[] = {
        0x89U, 0x50U, 0x4eU, 0x47U, 0x0dU, 0x0aU, 0x1aU, 0x0aU};
    std::copy(std::begin(signature), std::end(signature), bytes.begin());
    bytes[19] = width;
    bytes[23] = 16;
    return bytes;
}
}

TEST_CASE("Asset cache hashes source content with SHA-256", "[assets][cache]")
{
    TemporaryCacheRoot root;
    const auto source = root.write("abc.bin", {'a', 'b', 'c'});
    const auto hash = Arc::Assets::AssetCache::hashFile(source);
    REQUIRE(hash.has_value());
    REQUIRE(*hash == "ba7816bf8f01cfea414140de5dae2223"
        "b00361a396177a9cb410ff61f20015ad");
}

TEST_CASE("Asset cache SHA-256 preserves padding and streaming boundaries", "[assets][cache]")
{
    TemporaryCacheRoot root;
    const std::pair<std::size_t, const char*> vectors[] = {
        {0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {55, "463eb28e72f82e0a96c0a4cc53690c571281131f672aa229e0d45ae59b598b59"},
        {56, "da2ae4d6b36748f2a318f23e7ab1dfdf45acdc9d049bd80e59de82a60895f562"},
        {63, "29af2686fd53374a36b0846694cc342177e428d1647515f078784d69cdb9e488"},
        {64, "fdeab9acf3710362bd2658cdc9a29e8f9c757fcf9811603a8c447cd1d9151108"},
        {65, "4bfd2c8b6f1eec7a2afeb48b934ee4b2694182027e6d0fc075074f2fabb31781"},
        {65535, "dda402a2c028f0cbbdbc5c6ebae965eed9c75f71236e7022b0386d3455d5ae2f"},
        {65536, "4b640d85ab3ba30fd02c9fc9db4a8928f416322ad27022ea58a65aaee68a4df2"},
        {65537, "237356e18b503616912abb8ffaed3a72591e397d4ac294c4637917d48a3f529d"},
        {1000000, "2c030d49ec131bfbbb446ad21e7a2f12cdb4f2f4f3fda3ac709dd2e68a4646c7"}};
    // Expected digests independently generated with Python hashlib.
    for (const auto& [size, expected] : vectors)
    {
        INFO(size);
        std::vector<unsigned char> bytes(size);
        for (std::size_t index = 0; index < size; ++index)
            bytes[index] = static_cast<unsigned char>(index % 251);
        const auto path = root.write(std::to_string(size) + ".bin", bytes);
        std::string error = "stale error";
        REQUIRE(Arc::Assets::AssetCache::hashFile(path, &error) == expected);
        REQUIRE(error.empty());
    }
    std::string error;
    REQUIRE_FALSE(Arc::Assets::AssetCache::hashFile(root.path() / "missing.bin", &error));
    REQUIRE_FALSE(error.empty());
}

TEST_CASE("Asset cache keys include source settings and importer version", "[assets][cache]")
{
    using namespace Arc::Assets;
    AssetMetadata metadata;
    metadata.id = Arc::Core::Uuid::generate();
    metadata.type = AssetType::Texture;
    metadata.importer = "TextureImporter";
    metadata.importerVersion = 1;
    metadata.importSettings.emplace("srgb", true);
    const std::string first = AssetCache::cacheKey("source-a", metadata);
    metadata.importSettings["srgb"] = false;
    const std::string settingsChanged = AssetCache::cacheKey("source-a", metadata);
    metadata.importerVersion = 2;
    const std::string versionChanged = AssetCache::cacheKey("source-a", metadata);
    const std::string sourceChanged = AssetCache::cacheKey("source-b", metadata);

    REQUIRE(first.size() == 64);
    REQUIRE(first == "dfd5f6eaa14aad3e248ae901256190058bfb94b54d9376a052ab25d2d282831c");
    REQUIRE(settingsChanged != first);
    REQUIRE(versionChanged != settingsChanged);
    REQUIRE(sourceChanged != versionChanged);
}

TEST_CASE("Asset cache keys preserve legacy setting bytes", "[assets][cache]")
{
    Arc::Assets::AssetMetadata metadata;
    metadata.type=Arc::Assets::AssetType::Model;
    metadata.importer="Imp";
    metadata.importerVersion=std::numeric_limits<std::uint32_t>::max();
    metadata.importSettings={{"boolean",true},{"double",0.1},
        {"max",std::numeric_limits<std::int64_t>::max()},
        {"min",std::numeric_limits<std::int64_t>::min()},
        {"text",std::string("x:\n=\0z",6)}};
    // hashlib of the frozen legacy canonical bytes, including the embedded NUL.
    REQUIRE(Arc::Assets::AssetCache::cacheKey("source-a",metadata)==
        "b59a09b936f75b65d5dbd448223e659fc28f82a82ab51ed58b3e5979159597f4");
}

TEST_CASE("Asset cache stores atomically and clears only its own directory", "[assets][cache]")
{
    using namespace Arc::Assets;
    TemporaryCacheRoot root;
    const auto source = root.write("assets/Textures/Hero.png", pngHeader(32));
    const auto sentinel = root.write("Library/keep.txt", {'k', 'e', 'e', 'p'});
    AssetCache cache(root.path() / "Library");
    const Arc::Core::Uuid id = Arc::Core::Uuid::generate();
    AssetMetadata metadata;
    metadata.id = id;
    metadata.type = AssetType::Texture;
    metadata.importer = "TextureImporter";
    metadata.importerVersion = 1;
    const auto hash = AssetCache::hashFile(source);
    REQUIRE(hash.has_value());
    const std::string key = AssetCache::cacheKey(*hash, metadata);
    std::filesystem::path relative;
    std::string cacheError;
    const bool stored = cache.storeAtomic(source, id, key, relative, &cacheError);
    INFO(cacheError);
    REQUIRE(stored);
    REQUIRE(cache.contains(relative));
    REQUIRE(relative == AssetCache::relativePath(id, key));

    REQUIRE(cache.clear());
    REQUIRE_FALSE(cache.contains(relative));
    REQUIRE(std::filesystem::is_regular_file(sentinel));
}

TEST_CASE("Cache hits skip import and failed refresh keeps the previous artifact", "[assets][cache]")
{
    using namespace Arc::Assets;
    TemporaryCacheRoot root;
    const auto source = root.write("Textures/Hero.png", pngHeader(32));
    AssetRegistry registry;
    REQUIRE(AssetScanner(root.path(), registry).scan().succeeded());
    const Arc::Core::Uuid id = registry.find("Textures/Hero.png")->id;
    const AssetImporterRegistry importers = AssetImporterRegistry::createDefaults();
    AssetCache cache(root.path() / "Library");
    AssetImportService service(root.path(), registry, importers, cache);

    const AssetImportExecutionResult first = service.import(id);
    INFO(registry.find(id)->errorMessage);
    REQUIRE(first.succeeded);
    REQUIRE_FALSE(first.cacheHit);
    const std::string previousHash = registry.find(id)->contentHash;
    const std::filesystem::path previousCache = registry.find(id)->cachePath;
    REQUIRE(cache.contains(previousCache));

    const AssetImportExecutionResult second = service.import(id);
    REQUIRE(second.succeeded);
    REQUIRE(second.cacheHit);

    REQUIRE(cache.remove(previousCache));
    const AssetImportExecutionResult cacheMissing = service.import(id);
    REQUIRE(cacheMissing.succeeded);
    REQUIRE_FALSE(cacheMissing.cacheHit);
    REQUIRE(cache.contains(previousCache));

    root.write("Textures/Hero.png", {'b', 'r', 'o', 'k', 'e', 'n'});
    const AssetImportExecutionResult failed = service.import(id);
    REQUIRE_FALSE(failed.succeeded);
    REQUIRE(registry.find(id)->status == AssetImportStatus::Failed);
    REQUIRE(registry.find(id)->contentHash == previousHash);
    REQUIRE(registry.find(id)->cachePath == previousCache);
    REQUIRE(cache.contains(previousCache));
    REQUIRE(std::filesystem::is_regular_file(source));
}
