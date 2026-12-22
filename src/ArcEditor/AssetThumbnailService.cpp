#include "AssetThumbnailService.h"

#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMetaObject>
#include <QPointer>
#include <QSaveFile>
#include <QThreadPool>

#include <bimg/decode.h>
#include <bimg/bimg.h>
#include <bx/allocator.h>
#include <bx/error.h>
#include <bx/readerwriter.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>
#include <spdlog/spdlog.h>

namespace
{
constexpr int ThumbnailExtent = 96;

bool validContentHash(const std::string& hash)
{
    return hash.size() == 64
        && std::ranges::all_of(hash, [](const unsigned char character) {
            return std::isxdigit(character) != 0;
        });
}

QImage decodeImage(const std::filesystem::path& path, bool thumbnailOnly, std::string* message=nullptr)
{
    std::error_code error;
    const auto sourceBytes=std::filesystem::file_size(path,error);
    if(error||sourceBytes>256ULL*1024*1024){if(message)*message=error?error.message():"Image exceeds the decode budget";return {};}
    QImageReader reader(QString::fromStdWString(path.wstring()));
    const auto size=reader.size();
    if(size.isValid()) {
        if(size.width()>8192||size.height()>8192||std::uint64_t(size.width())*size.height()*4>256ULL*1024*1024)return {};
        if(thumbnailOnly)reader.setScaledSize(size.scaled(ThumbnailExtent,ThumbnailExtent,Qt::KeepAspectRatio));
        if(auto image=reader.read();!image.isNull())return image;
    }
    std::ifstream input(path, std::ios::binary);
    const std::vector<unsigned char> bytes(
        std::istreambuf_iterator<char>{input},
        std::istreambuf_iterator<char>{});
    if (input.bad() || bytes.empty()
        || bytes.size() > std::numeric_limits<std::uint32_t>::max())
    {
        return {};
    }
    bx::DefaultAllocator allocator;
    bx::Error decodeError;
    bimg::ImageContainer* decoded = bimg::imageParse(
        &allocator,
        bytes.data(),
        static_cast<std::uint32_t>(bytes.size()),
        bimg::TextureFormat::RGBA8,&decodeError);
    if (!decodeError.isOk() || decoded == nullptr || decoded->m_width == 0 || decoded->m_height == 0)
    {
        if(message)*message=decodeError.isOk()?"Invalid image dimensions":std::string(decodeError.getMessage().getCPtr(),decodeError.getMessage().getLength());
        if (decoded != nullptr)
            bimg::imageFree(decoded);
        return {};
    }
    QImage image(
        static_cast<const unsigned char*>(decoded->m_data),
        static_cast<int>(decoded->m_width),
        static_cast<int>(decoded->m_height),
        static_cast<int>(decoded->m_width * 4U),
        QImage::Format_RGBA8888);
    image = image.copy();
    bimg::imageFree(decoded);
    return image;
}
}

struct AssetThumbnailService::Impl final
{
    explicit Impl(std::filesystem::path root)
        : thumbnailRoot(
              std::filesystem::absolute(std::move(root)).lexically_normal()
              / "Thumbnails")
    {
        pool.setMaxThreadCount(2);
        pool.setExpiryTimeout(5'000);
    }

    ~Impl() { stop(); }

    void stop()
    {
        if (!alive.exchange(false))
            return;
        {
            std::lock_guard lock(mutex);
            ++epoch;
            generations.clear();
        }
        pool.clear();
        pool.waitForDone();
    }

    std::filesystem::path thumbnailRoot;
    QThreadPool pool;
    std::atomic_bool alive{true};
    std::mutex mutex;
    std::uint64_t epoch = 0;
    std::unordered_map<Arc::Core::Uuid, std::uint64_t> generations;
    std::shared_ptr<std::atomic_size_t> pending=std::make_shared<std::atomic_size_t>(0);
};

AssetThumbnailService::AssetThumbnailService(std::filesystem::path libraryRoot)
    : impl_(std::make_unique<Impl>(std::move(libraryRoot)))
{
}

AssetThumbnailService::~AssetThumbnailService() = default;

void AssetThumbnailService::request(
    const Arc::Core::Uuid id,
    std::filesystem::path sourcePath,
    std::string contentHash,
    QObject* completionContext,
    Completion completion,
    bool includeFullTexture,
    Failure failure)
{
    if (!id.isValid() || sourcePath.empty() || !validContentHash(contentHash)
        || completionContext == nullptr || !completion || !impl_->alive)
    {
        return;
    }
    std::uint64_t generation = 0;
    std::uint64_t requestEpoch = 0;
    {
        std::lock_guard lock(impl_->mutex);
        generation = ++impl_->generations[id];
        requestEpoch = impl_->epoch;
    }
    const std::filesystem::path outputDirectory =
        impl_->thumbnailRoot / id.toString();
    const std::filesystem::path outputPath =
        outputDirectory / (contentHash + ".png");
    QPointer<QObject> context(completionContext);
    Impl* implementation = impl_.get();
    ++*implementation->pending;
    auto ticket=std::shared_ptr<void>(nullptr,[pending=implementation->pending](void*){--*pending;});
    impl_->pool.start([
        implementation,
        ticket=std::move(ticket),
        includeFullTexture,
        failure=std::move(failure),
        id,
        generation,
        requestEpoch,
        sourcePath = std::move(sourcePath),
        outputDirectory,
        outputPath,
        context,
        completion = std::move(completion)]() mutable {
        if (!implementation->alive)
            return;
        bool current = false;
        {
            std::lock_guard lock(implementation->mutex);
            const auto found = implementation->generations.find(id);
            current = implementation->epoch == requestEpoch
                && found != implementation->generations.end()
                && found->second == generation;
        }
        if (!current)
            return;
        const auto reportFailure=[&](std::string message){
            {
                std::lock_guard lock(implementation->mutex);
                const auto found=implementation->generations.find(id);
                if(!implementation->alive||implementation->epoch!=requestEpoch||found==implementation->generations.end()||found->second!=generation)return;
            }
            if(context.isNull()||!failure)return;
            QMetaObject::invokeMethod(context,[context,id,failure=std::move(failure),message=std::move(message)]()mutable{
                if(!context.isNull())failure(id,std::move(message));
            },Qt::QueuedConnection);
        };

        const QString outputName = QString::fromStdWString(outputPath.wstring());
        QImage image=decodeImage(outputPath,true);
        if(image.width()>ThumbnailExtent||image.height()>ThumbnailExtent)image={};
        const bool cached=!image.isNull();
        QImage textureImage;
        std::string decodeMessage;
        if(includeFullTexture)textureImage=decodeImage(sourcePath,false,&decodeMessage);
        if(!cached)image=includeFullTexture?textureImage:decodeImage(sourcePath,true,&decodeMessage);
        if(includeFullTexture&&textureImage.isNull()){reportFailure(decodeMessage);return;}
        if(image.isNull()) {
            reportFailure(decodeMessage.empty()?"Invalid or incomplete image":decodeMessage);
            return;
        }
        if (image.width() > ThumbnailExtent || image.height() > ThumbnailExtent)
        {
            image = image.scaled(
                ThumbnailExtent,
                ThumbnailExtent,
                Qt::KeepAspectRatio,
                Qt::SmoothTransformation);
        }
        if (!cached)
        {
            QDir().mkpath(QString::fromStdWString(outputDirectory.wstring()));
            image = image.convertToFormat(QImage::Format_RGBA8888);
            bx::DefaultAllocator allocator;
            bx::MemoryBlock encodedBlock(&allocator);
            bx::MemoryWriter encodedWriter(&encodedBlock);
            const std::int32_t encodedSize = bimg::imageWritePng(
                &encodedWriter,
                static_cast<std::uint32_t>(image.width()),
                static_cast<std::uint32_t>(image.height()),
                static_cast<std::uint32_t>(image.bytesPerLine()),
                image.constBits(),
                bimg::TextureFormat::RGBA8,
                false);
            if (encodedSize <= 0)
                return;
            QSaveFile output(outputName);
            if (!output.open(QIODevice::WriteOnly)
                || output.write(
                       static_cast<const char*>(encodedBlock.more()), encodedSize)
                    != encodedSize
                || !output.commit())
            {
                return;
            }
        }
        {
            std::lock_guard lock(implementation->mutex);
            const auto found = implementation->generations.find(id);
            current = implementation->alive
                && implementation->epoch == requestEpoch
                && found != implementation->generations.end()
                && found->second == generation;
        }
        if (!current || context.isNull())
            return;
        QMetaObject::invokeMethod(context, [context, completion = std::move(completion),
                                      id, outputPath, image = std::move(image),
                                      textureImage = std::move(textureImage)]() mutable {
            if (!context.isNull())
            {
                completion(id, outputPath,
                    std::move(image), std::move(textureImage));
            }
        }, Qt::QueuedConnection);
    });
}

std::size_t AssetThumbnailService::pendingRequests() const
{
    return impl_->pending->load();
}

void AssetThumbnailService::cancelAll()
{
    std::lock_guard lock(impl_->mutex);
    ++impl_->epoch;
    impl_->generations.clear();
    impl_->pool.clear();
}

void AssetThumbnailService::waitIdle()
{
    impl_->pool.waitForDone();
}

void AssetThumbnailService::shutdown()
{
    impl_->stop();
}
