#include "AssetThumbnailService.h"
#include <cstdlib>

#include <Arc/Core/Uuid.h>

#include <bimg/bimg.h>
#include <bimg/decode.h>
#include <bx/allocator.h>
#include <bx/readerwriter.h>

#include <QCoreApplication>
#include <QObject>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

TEST_CASE("Texture thumbnails are generated off the editor thread", "[assets][thumbnail]")
{
    int argumentCount = 1;
    char executableName[] = "ArcThumbnailTests";
    char* arguments[] = {executableName, nullptr};
    QCoreApplication application(argumentCount, arguments);
    const Arc::Core::Uuid id = Arc::Core::Uuid::generate();
    const std::filesystem::path root = std::filesystem::temp_directory_path()
        / ("arcengine-thumbnail-" + id.toString());
    std::filesystem::create_directories(root / "Assets");
    std::filesystem::create_directories(root / "Library");
    const std::filesystem::path source = root / "Assets" / "large.png";
    constexpr std::uint16_t width = 320;
    constexpr std::uint16_t height = 160;
    std::vector<unsigned char> pixels(width * height * 4U, 0);
    for (std::size_t offset = 0; offset < pixels.size(); offset += 4)
    {
        pixels[offset] = 40;
        pixels[offset + 1] = 120;
        pixels[offset + 2] = 220;
        pixels[offset + 3] = 255;
    }
    bx::DefaultAllocator allocator;
    bx::MemoryBlock encodedBlock(&allocator);
    bx::MemoryWriter encodedWriter(&encodedBlock);
    const std::int32_t sourceSize = bimg::imageWritePng(
        &encodedWriter, width, height, width * 4U, pixels.data(),
        bimg::TextureFormat::RGBA8, false);
    REQUIRE(sourceSize > 0);
    std::ofstream sourceOutput(source, std::ios::binary);
    sourceOutput.write(static_cast<const char*>(encodedBlock.more()), sourceSize);
    sourceOutput.close();
    REQUIRE(std::filesystem::file_size(source)
        == static_cast<std::uintmax_t>(sourceSize));
    std::ifstream sourceInput(source, std::ios::binary);
    const std::vector<unsigned char> sourceBytes(
        std::istreambuf_iterator<char>{sourceInput},
        std::istreambuf_iterator<char>{});
    sourceInput.close();
    bimg::ImageContainer* decoded = bimg::imageParse(
        &allocator, sourceBytes.data(), static_cast<std::uint32_t>(sourceBytes.size()),
        bimg::TextureFormat::RGBA8);
    REQUIRE(decoded != nullptr);
    bimg::imageFree(decoded);

    QObject context;
    AssetThumbnailService thumbnails(root / "Library");
    QImage deliveredThumbnail;
    QImage deliveredTexture;
    thumbnails.request(id, source, std::string(64, 'a'), &context,
        [&deliveredThumbnail,&deliveredTexture](Arc::Core::Uuid,
            const std::filesystem::path&, QImage image, QImage texture) {
            deliveredThumbnail = std::move(image);
            deliveredTexture = std::move(texture);
        });
    thumbnails.waitIdle();
    QCoreApplication::processEvents();
    REQUIRE_FALSE(deliveredThumbnail.isNull());
    CHECK(deliveredTexture.isNull());
    CHECK(thumbnails.pendingRequests()==0);
    CHECK(deliveredThumbnail.width() <= 96);
    CHECK(deliveredThumbnail.height() <= 96);

    // A cached thumbnail must not reopen or decode the full source image.
    const auto held=root/"source-held.png";
    std::filesystem::rename(source,held);
    deliveredThumbnail={};
    thumbnails.request(id,source,std::string(64,'a'),&context,
        [&](Arc::Core::Uuid,const std::filesystem::path&,QImage image,QImage texture){deliveredThumbnail=std::move(image);deliveredTexture=std::move(texture);});
    thumbnails.waitIdle();QCoreApplication::processEvents();
    REQUIRE_FALSE(deliveredThumbnail.isNull());CHECK(deliveredTexture.isNull());
    std::filesystem::rename(held,source);
    thumbnails.request(id,source,std::string(64,'a'),&context,
        [&](Arc::Core::Uuid,const std::filesystem::path&,QImage image,QImage texture){deliveredThumbnail=std::move(image);deliveredTexture=std::move(texture);},true);
    thumbnails.waitIdle();QCoreApplication::processEvents();
    REQUIRE_FALSE(deliveredTexture.isNull());CHECK(deliveredTexture.width()==width);CHECK(deliveredTexture.height()==height);
    CHECK(deliveredThumbnail.width()<=96);CHECK(thumbnails.pendingRequests()==0);
    const auto broken=root/"broken.png";
    {std::ofstream file(broken,std::ios::binary);file.write(reinterpret_cast<const char*>(sourceBytes.data()),static_cast<std::streamsize>(sourceBytes.size()/2));}
    std::string failure;bool completed=false;
    thumbnails.request(Arc::Core::Uuid::generate(),broken,std::string(64,'b'),&context,
        [&](Arc::Core::Uuid,const std::filesystem::path&,QImage,QImage){completed=true;},false,
        [&](Arc::Core::Uuid,std::string message){failure=std::move(message);});
    thumbnails.waitIdle();QCoreApplication::processEvents();
    CHECK_FALSE(completed);CHECK_FALSE(failure.empty());CHECK(thumbnails.pendingRequests()==0);
    // Optional, read-only reproduction of the exact broken Glitch PNG.
    if(const char* real=std::getenv("ARC_REAL_BROKEN_PNG")) {
        failure.clear();
        thumbnails.request(Arc::Core::Uuid::generate(),std::filesystem::path(real),std::string(64,'c'),&context,
            [&](Arc::Core::Uuid,const std::filesystem::path&,QImage,QImage){completed=true;},false,
            [&](Arc::Core::Uuid,std::string message){failure=std::move(message);});
        thumbnails.waitIdle();QCoreApplication::processEvents();
        CHECK_FALSE(completed);CHECK_FALSE(failure.empty());
    }
    thumbnails.shutdown();

    const std::filesystem::path generated = root / "Library" / "Thumbnails"
        / id.toString() / (std::string(64, 'a') + ".png");
    std::ifstream thumbnail(generated, std::ios::binary);
    std::vector<unsigned char> header(24);
    thumbnail.read(reinterpret_cast<char*>(header.data()),
        static_cast<std::streamsize>(header.size()));
    REQUIRE(thumbnail.gcount() == static_cast<std::streamsize>(header.size()));
    const std::vector<unsigned char> pngSignature{
        0x89U, 0x50U, 0x4eU, 0x47U, 0x0dU, 0x0aU, 0x1aU, 0x0aU};
    CHECK(std::equal(pngSignature.begin(), pngSignature.end(), header.begin()));
    const std::uint32_t thumbnailWidth =
        (static_cast<std::uint32_t>(header[16]) << 24U)
        | (static_cast<std::uint32_t>(header[17]) << 16U)
        | (static_cast<std::uint32_t>(header[18]) << 8U)
        | header[19];
    const std::uint32_t thumbnailHeight =
        (static_cast<std::uint32_t>(header[20]) << 24U)
        | (static_cast<std::uint32_t>(header[21]) << 16U)
        | (static_cast<std::uint32_t>(header[22]) << 8U)
        | header[23];
    CHECK(thumbnailWidth <= 96);
    CHECK(thumbnailHeight <= 96);

    thumbnail.close();
    std::error_code error;
    // Retain the fixture: directory cleanup requires explicit user approval.
}
