#pragma once

#include <Arc/Core/Path.h>
#include <Arc/Renderer/Screenshot.h>
#include <QImage>
#include <QFile>
#include <QStringList>
#include <bimg/decode.h>
#include <bimg/bimg.h>
#include <bx/allocator.h>
#include <bx/error.h>
#include <memory>
#include <limits>

namespace Arc::Editor
{
// Only the current renderer session is authoritative. An alias may have no
// physical file of its own, and a file on disk may still be in flight.
class SmokeScreenshots final
{
    const std::filesystem::path directory_ = Core::pathFromUtf8(
        qgetenv("ARC_SCREENSHOT_DIR").toStdString());

public:
    [[nodiscard]] QStringList names() const
    {
        QStringList result;
        for (const auto& name : Rendering::Screenshot::names(directory_))
            result.push_back(QString::fromStdString(name));
        return result;
    }

    [[nodiscard]] QImage image(const QString& name) const
    {
        if (name.isEmpty()) return {};
        const auto path = Rendering::Screenshot::file(directory_, name.toStdString());
        if (path.empty()) return {};
        const auto filename = QString::fromStdU16String(path.u16string());
        if (path.extension() == ".bmp") return QImage(filename, "BMP");

        // The deployed Qt runtime may omit PNG support. Use the editor's
        // existing RGBA decoder and own a full-size, straight-alpha copy.
        QFile input(filename);
        if (!input.open(QIODevice::ReadOnly) || input.size() <= 0 ||
            input.size() > (std::numeric_limits<std::uint32_t>::max)()) return {};
        const auto bytes = input.readAll();
        if (bytes.size() != input.size()) return {};
        bx::DefaultAllocator allocator;
        bx::Error error;
        std::unique_ptr<bimg::ImageContainer,decltype(&bimg::imageFree)> decoded(
            bimg::imageParse(&allocator,bytes.constData(),static_cast<std::uint32_t>(bytes.size()),
                             bimg::TextureFormat::RGBA8,&error), &bimg::imageFree);
        if (!error.isOk() || !decoded || !decoded->m_data || !decoded->m_width || !decoded->m_height ||
            decoded->m_width > (std::numeric_limits<int>::max)()/4 ||
            decoded->m_height > (std::numeric_limits<int>::max)() ||
            std::uint64_t(decoded->m_width)*decoded->m_height*4 > decoded->m_size) return {};
        return QImage(static_cast<const uchar*>(decoded->m_data),int(decoded->m_width),
                      int(decoded->m_height),int(decoded->m_width*4),QImage::Format_RGBA8888).copy();
    }

    [[nodiscard]] QString transition(int view, const QStringList& before) const
    {
        const auto prefix = QStringLiteral("view-%1-projection-transition-").arg(view);
        QString found;
        for (const auto& name : names())
        {
            if (!name.startsWith(prefix) || before.contains(name)) continue;
            // Never guess which pose an ambiguous pair belongs to.
            if (!found.isEmpty()) return {};
            found = name;
        }
        return found;
    }

    [[nodiscard]] bool alias(const QString& name, const QString& source) const
    {
        return !source.isEmpty() && Rendering::Screenshot::alias(
            directory_, name.toStdString(), source.toStdString());
    }

    [[nodiscard]] bool save(const QString& name, const QImage& input) const
    {
        // Qt widgets can return premultiplied pixels. ARGB32 is straight BGRA
        // in memory on little-endian machines.
        auto pixels = input.convertToFormat(QImage::Format_ARGB32);
        if (pixels.isNull() || pixels.bytesPerLine() > (std::numeric_limits<std::uint32_t>::max)())
            return false;
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
        pixels = pixels.rgbSwapped().convertToFormat(QImage::Format_RGBA8888);
        if (pixels.isNull()) return false;
#endif
        return Rendering::Screenshot::save(directory_, name.toStdString(), pixels.width(),
            pixels.height(), static_cast<std::uint32_t>(pixels.bytesPerLine()),
            pixels.constBits(), static_cast<std::uint64_t>(pixels.sizeInBytes()));
    }
};
} // namespace Arc::Editor
