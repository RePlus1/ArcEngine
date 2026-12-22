#pragma once

#include <Arc/Core/Uuid.h>

#include <QImage>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

class QObject;

class AssetThumbnailService final
{
public:
    using Completion = std::function<void(
        Arc::Core::Uuid,
        const std::filesystem::path&,
        QImage,
        QImage)>;
    using Failure = std::function<void(Arc::Core::Uuid,std::string)>;

    explicit AssetThumbnailService(std::filesystem::path libraryRoot);
    ~AssetThumbnailService();

    AssetThumbnailService(const AssetThumbnailService&) = delete;
    AssetThumbnailService& operator=(const AssetThumbnailService&) = delete;

    void request(
        Arc::Core::Uuid id,
        std::filesystem::path sourcePath,
        std::string contentHash,
        QObject* completionContext,
        Completion completion,
        bool includeFullTexture = false,
        Failure failure = {});
    [[nodiscard]] std::size_t pendingRequests() const;
    void cancelAll();
    void waitIdle();
    void shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
