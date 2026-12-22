#include <Arc/Assets/AssetDatabaseSerializer.h>
#include <Arc/Assets/AssetFileOperations.h>
#include <Arc/Assets/AssetImportQueue.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
std::vector<unsigned char> pngHeader(const std::uint32_t width)
{
    std::vector<unsigned char> bytes(24, 0);
    const unsigned char signature[]{
        0x89U, 0x50U, 0x4eU, 0x47U, 0x0dU, 0x0aU, 0x1aU, 0x0aU};
    std::copy(std::begin(signature), std::end(signature), bytes.begin());
    bytes[16] = static_cast<unsigned char>(width >> 24U);
    bytes[17] = static_cast<unsigned char>(width >> 16U);
    bytes[18] = static_cast<unsigned char>(width >> 8U);
    bytes[19] = static_cast<unsigned char>(width);
    bytes[23] = 16;
    return bytes;
}

void writeBytes(
    const std::filesystem::path& path,
    const std::vector<unsigned char>& bytes)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
}
}

TEST_CASE("Asset pipeline preserves identity cache and last good artifact end to end",
    "[assets][pipeline]")
{
    using namespace Arc::Assets;
    const std::filesystem::path root = std::filesystem::temp_directory_path()
        / ("arcengine-pipeline-" + Arc::Core::Uuid::generate().toString());
    const std::filesystem::path assets = root / "Assets";
    const std::filesystem::path library = root / "Library";
    const std::filesystem::path original = assets / "Textures" / "Hero.png";
    writeBytes(original, pngHeader(32));

    AssetRegistry registry;
    REQUIRE(AssetScanner(assets, registry).scan().succeeded());
    const AssetRecord* discovered = registry.find("Textures/Hero.png");
    REQUIRE(discovered != nullptr);
    const Arc::Core::Uuid stableId = discovered->id;

    AssetImportQueue queue(assets, library);
    queue.enqueue(*discovered);
    queue.waitIdle();
    auto firstResults = queue.drainCompleted();
    REQUIRE(firstResults.size() == 1);
    REQUIRE(queue.commit(firstResults.front(), registry));
    const AssetRecord first = *registry.find(stableId);
    REQUIRE(first.status == AssetImportStatus::Ready);
    REQUIRE(std::filesystem::is_regular_file(library / first.cachePath));

    writeBytes(original, pngHeader(64));
    REQUIRE(AssetScanner(assets, registry).scan().succeeded());
    REQUIRE(registry.find("Textures/Hero.png")->id == stableId);
    queue.enqueue(*registry.find(stableId));
    queue.waitIdle();
    auto changedResults = queue.drainCompleted();
    REQUIRE(changedResults.size() == 1);
    REQUIRE(queue.commit(changedResults.front(), registry));
    const AssetRecord changed = *registry.find(stableId);
    CHECK(changed.contentHash != first.contentHash);
    CHECK(changed.cachePath != first.cachePath);
    CHECK_FALSE(std::filesystem::exists(library / first.cachePath));
    REQUIRE(std::filesystem::is_regular_file(library / changed.cachePath));

    AssetFileOperations operations(assets, registry);
    REQUIRE(operations.move(stableId, "Art/HeroRenamed.png"));
    REQUIRE(registry.find("Art/HeroRenamed.png")->id == stableId);
    REQUIRE(std::filesystem::is_regular_file(assets / "Art/HeroRenamed.png.meta"));

    writeBytes(assets / "Art/HeroRenamed.png", {0x00U, 0x01U, 0x02U});
    queue.enqueue(*registry.find(stableId));
    queue.waitIdle();
    auto failedResults = queue.drainCompleted();
    REQUIRE(failedResults.size() == 1);
    REQUIRE(queue.commit(failedResults.front(), registry));
    const AssetRecord failed = *registry.find(stableId);
    CHECK(failed.status == AssetImportStatus::Failed);
    CHECK(failed.contentHash == changed.contentHash);
    CHECK(failed.cachePath == changed.cachePath);
    CHECK(std::filesystem::is_regular_file(library / failed.cachePath));

    const std::filesystem::path database = library / "AssetDatabase.json";
    REQUIRE(AssetDatabaseSerializer::saveAtomic(registry, database));
    const auto loaded = AssetDatabaseSerializer::load(database);
    REQUIRE(loaded);
    REQUIRE(loaded.records->size() == 1);
    CHECK(loaded.records->front().id == stableId);

    queue.shutdown();
    std::error_code error;
    // Retain the fixture: directory cleanup requires explicit user approval.
}
