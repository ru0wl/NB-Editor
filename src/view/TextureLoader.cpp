#include "TextureLoader.h"

#include <QFile>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QFileInfo>
#include <QImageReader>
#include <QDebug>
#include <QSet>

#include <algorithm>
#include <array>
#include <vector>
#include <cstdint>

namespace nbeditor {
namespace {

quint16 readU16(const uchar *p)
{
    return static_cast<quint16>(p[0])
        | (static_cast<quint16>(p[1]) << 8U);
}

quint32 readU32(const uchar *p)
{
    return static_cast<quint32>(p[0])
        | (static_cast<quint32>(p[1]) << 8U)
        | (static_cast<quint32>(p[2]) << 16U)
        | (static_cast<quint32>(p[3]) << 24U);
}

quint64 readU48(const uchar *p)
{
    quint64 value = 0;
    for (int i = 0; i < 6; ++i) value |= static_cast<quint64>(p[i]) << (8U * i);
    return value;
}

quint64 readU64(const uchar *p)
{
    quint64 value = 0;
    for (int i = 0; i < 8; ++i) value |= static_cast<quint64>(p[i]) << (8U * i);
    return value;
}

struct Rgba {
    uchar r = 0;
    uchar g = 0;
    uchar b = 0;
    uchar a = 255;
};

Rgba from565(quint16 value)
{
    const int r = (value >> 11U) & 0x1fU;
    const int g = (value >> 5U) & 0x3fU;
    const int b = value & 0x1fU;
    return {static_cast<uchar>((r * 255 + 15) / 31),
            static_cast<uchar>((g * 255 + 31) / 63),
            static_cast<uchar>((b * 255 + 15) / 31), 255};
}

Rgba mix(const Rgba &a, const Rgba &b, int wa, int wb, int divisor)
{
    return {static_cast<uchar>((a.r * wa + b.r * wb) / divisor),
            static_cast<uchar>((a.g * wa + b.g * wb) / divisor),
            static_cast<uchar>((a.b * wa + b.b * wb) / divisor), 255};
}

void writePixel(QImage &image, int x, int y, const Rgba &rgba)
{
    if (x < 0 || y < 0 || x >= image.width() || y >= image.height()) return;
    uchar *pixel = image.scanLine(y) + x * 4;
    pixel[0] = rgba.r;
    pixel[1] = rgba.g;
    pixel[2] = rgba.b;
    pixel[3] = rgba.a;
}

void decodeColorBlock(const uchar *block, bool allowTransparency, std::array<Rgba, 4> *colors,
                      quint32 *selectors)
{
    const quint16 c0 = readU16(block);
    const quint16 c1 = readU16(block + 2);
    (*colors)[0] = from565(c0);
    (*colors)[1] = from565(c1);
    if (c0 > c1 || !allowTransparency) {
        (*colors)[2] = mix((*colors)[0], (*colors)[1], 2, 1, 3);
        (*colors)[3] = mix((*colors)[0], (*colors)[1], 1, 2, 3);
    } else {
        (*colors)[2] = mix((*colors)[0], (*colors)[1], 1, 1, 2);
        (*colors)[3] = {0, 0, 0, 0};
    }
    *selectors = readU32(block + 4);
}

QImage decodeDxt(const QByteArray &bytes, int width, int height, int dataOffset, const QByteArray &fourCc)
{
    const bool dxt1 = fourCc == QByteArrayLiteral("DXT1")
        || fourCc == QByteArrayLiteral("BC1U") || fourCc == QByteArrayLiteral("BC1S");
    const bool dxt3 = fourCc == QByteArrayLiteral("DXT3")
        || fourCc == QByteArrayLiteral("BC2U") || fourCc == QByteArrayLiteral("BC2S");
    const bool dxt5 = fourCc == QByteArrayLiteral("DXT5")
        || fourCc == QByteArrayLiteral("BC3U") || fourCc == QByteArrayLiteral("BC3S");
    if (!dxt1 && !dxt3 && !dxt5) return {};

    const int blockBytes = dxt1 ? 8 : 16;
    const int blocksX = (width + 3) / 4;
    const int blocksY = (height + 3) / 4;
    const qint64 required = static_cast<qint64>(dataOffset)
        + static_cast<qint64>(blocksX) * blocksY * blockBytes;
    if (required > bytes.size()) return {};

    QImage image(width, height, QImage::Format_RGBA8888);
    if (image.isNull()) return {};
    image.fill(Qt::transparent);
    const auto *data = reinterpret_cast<const uchar *>(bytes.constData());
    qsizetype offset = dataOffset;

    for (int by = 0; by < blocksY; ++by) {
        for (int bx = 0; bx < blocksX; ++bx) {
            const uchar *block = data + offset;
            const uchar *colorBlock = dxt1 ? block : block + 8;
            std::array<Rgba, 4> colors{};
            quint32 colorSelectors = 0;
            decodeColorBlock(colorBlock, dxt1, &colors, &colorSelectors);
            std::array<uchar, 16> alpha{};
            alpha.fill(255);

            if (dxt3) {
                const quint64 alphaBits = readU64(block);
                for (int i = 0; i < 16; ++i) {
                    alpha[static_cast<size_t>(i)] = static_cast<uchar>(((alphaBits >> (i * 4)) & 0x0fU) * 17U);
                }
            } else if (dxt5) {
                const uchar a0 = block[0];
                const uchar a1 = block[1];
                std::array<int, 8> palette{};
                palette[0] = a0;
                palette[1] = a1;
                if (a0 > a1) {
                    for (int i = 1; i <= 6; ++i) {
                        palette[static_cast<size_t>(i + 1)] = ((7 - i) * a0 + i * a1) / 7;
                    }
                } else {
                    for (int i = 1; i <= 4; ++i) {
                        palette[static_cast<size_t>(i + 1)] = ((5 - i) * a0 + i * a1) / 5;
                    }
                    palette[6] = 0;
                    palette[7] = 255;
                }
                const quint64 alphaSelectors = readU48(block + 2);
                for (int i = 0; i < 16; ++i) {
                    const int selector = static_cast<int>((alphaSelectors >> (i * 3)) & 0x07U);
                    alpha[static_cast<size_t>(i)] = static_cast<uchar>(palette[static_cast<size_t>(selector)]);
                }
            }

            for (int py = 0; py < 4; ++py) {
                for (int px = 0; px < 4; ++px) {
                    const int pixelIndex = py * 4 + px;
                    const int selector = static_cast<int>((colorSelectors >> (pixelIndex * 2)) & 0x03U);
                    Rgba color = colors[static_cast<size_t>(selector)];
                    if (!dxt1) color.a = alpha[static_cast<size_t>(pixelIndex)];
                    writePixel(image, bx * 4 + px, by * 4 + py, color);
                }
            }
            offset += blockBytes;
        }
    }
    return image;
}

int channelFromMask(quint32 value, quint32 mask, int fallback)
{
    if (mask == 0) return fallback;
    int shift = 0;
    while (shift < 32 && ((mask >> shift) & 1U) == 0U) ++shift;
    const quint32 shiftedMask = mask >> shift;
    const quint32 channel = (value & mask) >> shift;
    if (shiftedMask == 0) return fallback;
    return static_cast<int>((static_cast<quint64>(channel) * 255U) / shiftedMask);
}

QImage decodeUncompressedDds(const QByteArray &bytes, int width, int height, int dataOffset,
                             quint32 bitCount, quint32 rMask, quint32 gMask,
                             quint32 bMask, quint32 aMask, quint32 pitch)
{
    if (bitCount != 16 && bitCount != 24 && bitCount != 32) return {};
    const int bytesPerPixel = static_cast<int>(bitCount / 8U);
    const qint64 rowBytes = std::max<qint64>(static_cast<qint64>(width) * bytesPerPixel,
                                              pitch > 0 ? pitch : 0);
    const qint64 required = static_cast<qint64>(dataOffset) + rowBytes * height;
    if (required > bytes.size()) return {};
    QImage image(width, height, QImage::Format_RGBA8888);
    if (image.isNull()) return {};
    const auto *data = reinterpret_cast<const uchar *>(bytes.constData());
    for (int y = 0; y < height; ++y) {
        const uchar *src = data + dataOffset + static_cast<qint64>(y) * rowBytes;
        for (int x = 0; x < width; ++x) {
            quint32 packed = 0;
            for (int byte = 0; byte < bytesPerPixel; ++byte) {
                packed |= static_cast<quint32>(src[x * bytesPerPixel + byte]) << (8U * byte);
            }
            writePixel(image, x, y, {
                static_cast<uchar>(channelFromMask(packed, rMask, 0)),
                static_cast<uchar>(channelFromMask(packed, gMask, 0)),
                static_cast<uchar>(channelFromMask(packed, bMask, 0)),
                static_cast<uchar>(channelFromMask(packed, aMask, 255))
            });
        }
    }
    return image;
}

QImage decodeDds(const QByteArray &bytes)
{
    if (bytes.size() < 128 || bytes.left(4) != QByteArrayLiteral("DDS ")) return {};
    const auto *data = reinterpret_cast<const uchar *>(bytes.constData());
    if (readU32(data + 4) != 124U || readU32(data + 76) != 32U) return {};

    const quint32 heightValue = readU32(data + 12);
    const quint32 widthValue = readU32(data + 16);
    if (widthValue == 0 || heightValue == 0 || widthValue > 16384 || heightValue > 16384) return {};
    const int width = static_cast<int>(widthValue);
    const int height = static_cast<int>(heightValue);
    const quint32 pitch = readU32(data + 20);
    quint32 pixelFlags = readU32(data + 80);
    const QByteArray fourCc(reinterpret_cast<const char *>(data + 84), 4);
    quint32 bitCount = readU32(data + 88);
    quint32 rMask = readU32(data + 92);
    quint32 gMask = readU32(data + 96);
    quint32 bMask = readU32(data + 100);
    quint32 aMask = readU32(data + 104);
    int dataOffset = 128;

    QByteArray format = fourCc;
    if (fourCc == QByteArrayLiteral("DX10")) {
        if (bytes.size() < 148) return {};
        const quint32 dxgiFormat = readU32(data + 128);
        dataOffset = 148;
        switch (dxgiFormat) {
        case 71: case 72: format = QByteArrayLiteral("DXT1"); break; // BC1 UNORM/SRGB
        case 74: case 75: format = QByteArrayLiteral("DXT3"); break; // BC2 UNORM/SRGB
        case 77: case 78: format = QByteArrayLiteral("DXT5"); break; // BC3 UNORM/SRGB
        case 28: case 29: // R8G8B8A8 UNORM/SRGB
            bitCount = 32; rMask = 0x000000ffU; gMask = 0x0000ff00U;
            bMask = 0x00ff0000U; aMask = 0xff000000U;
            pixelFlags = 0x40U; format.clear(); break;
        default: return {};
        }
    }
    if (format == QByteArrayLiteral("DXT1") || format == QByteArrayLiteral("DXT3")
        || format == QByteArrayLiteral("DXT5") || format == QByteArrayLiteral("BC1U")
        || format == QByteArrayLiteral("BC1S") || format == QByteArrayLiteral("BC2U")
        || format == QByteArrayLiteral("BC2S") || format == QByteArrayLiteral("BC3U")
        || format == QByteArrayLiteral("BC3S")) {
        return decodeDxt(bytes, width, height, dataOffset, format);
    }
    if ((pixelFlags & 0x40U) != 0U) {
        return decodeUncompressedDds(bytes, width, height, dataOffset, bitCount,
                                     rMask, gMask, bMask, aMask, pitch);
    }
    return {};
}

QMutex &textureCacheMutex()
{
    static QMutex mutex;
    return mutex;
}

struct CachedTexture {
    QImage image;
    qint64 modified = 0;
    qint64 size = 0;
    int transparency = -1; // -1 unknown, 0 opaque, 1 has alpha below 250
};

QHash<QString, CachedTexture> &textureImageCache()
{
    static QHash<QString, CachedTexture> cache;
    return cache;
}

// DXT1 "punch-through" alpha (and some editors) leave transparent texels with
// black RGB. Bilinear filtering and mip generation then drag the surrounding
// colour towards black and half transparent, which shows up as dark, see-through
// fringes (or whole dark patches on small decals and lamp lenses). Copy the
// colour of the nearest visible texels into fully transparent ones; their alpha
// stays 0, so nothing changes at full resolution.
void bleedTransparentTexels(QImage *image)
{
    if (!image || image->isNull()) return;
    if (image->format() != QImage::Format_RGBA8888) *image = image->convertToFormat(QImage::Format_RGBA8888);
    const int width = image->width();
    const int height = image->height();
    std::vector<unsigned char> filled(static_cast<std::size_t>(width) * height, 0);
    std::size_t visible = 0;
    for (int y = 0; y < height; ++y) {
        const uchar *row = image->constScanLine(y);
        for (int x = 0; x < width; ++x) {
            if (row[x * 4 + 3] != 0) {
                filled[static_cast<std::size_t>(y) * width + x] = 1;
                ++visible;
            }
        }
    }
    const std::size_t total = filled.size();
    if (visible == 0 || visible == total) return;

    for (int pass = 0; pass < 6; ++pass) {
        std::vector<unsigned char> next = filled;
        bool changed = false;
        for (int y = 0; y < height; ++y) {
            uchar *row = image->scanLine(y);
            for (int x = 0; x < width; ++x) {
                const std::size_t index = static_cast<std::size_t>(y) * width + x;
                if (filled[index]) continue;
                int sumR = 0, sumG = 0, sumB = 0, count = 0;
                const auto take = [&](int nx, int ny) {
                    if (nx < 0 || ny < 0 || nx >= width || ny >= height) return;
                    if (!filled[static_cast<std::size_t>(ny) * width + nx]) return;
                    const uchar *p = image->constScanLine(ny) + nx * 4;
                    sumR += p[0]; sumG += p[1]; sumB += p[2];
                    ++count;
                };
                take(x - 1, y); take(x + 1, y); take(x, y - 1); take(x, y + 1);
                if (count == 0) continue;
                row[x * 4] = static_cast<uchar>(sumR / count);
                row[x * 4 + 1] = static_cast<uchar>(sumG / count);
                row[x * 4 + 2] = static_cast<uchar>(sumB / count);
                next[index] = 1;
                changed = true;
            }
        }
        filled.swap(next);
        if (!changed) break;
    }
}

} // namespace

QImage loadTextureImage(const QString &path)
{
    if (path.isEmpty()) return {};

    // May run on worker threads, so the "already logged" set needs a lock.
    bool shouldLog = false;
    {
        static QMutex logMutex;
        static QSet<QString> loggedPaths;
        QMutexLocker locker(&logMutex);
        shouldLog = !loggedPaths.contains(path);
        loggedPaths.insert(path);
    }

    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (!image.isNull()) {
        if (shouldLog) {
            qDebug().noquote() << QStringLiteral("[NB Editor][texture] OK path=\"%1\" size=%2x%3 decoder=Qt format=%4")
                .arg(path).arg(image.width()).arg(image.height())
                .arg(QString::fromLatin1(reader.format()));
        }
        QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
        bleedTransparentTexels(&rgba);
        return rgba;
    }
    const QString qtError = reader.errorString();

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (shouldLog) {
            qWarning().noquote() << QStringLiteral("[NB Editor][texture] FAIL path=\"%1\" reason=cannot open file: %2; exists=%3 readable=%4")
                .arg(path, file.errorString())
                .arg(QFileInfo::exists(path) ? QStringLiteral("yes") : QStringLiteral("no"))
                .arg(QFileInfo(path).isReadable() ? QStringLiteral("yes") : QStringLiteral("no"));
        }
        return {};
    }
    const QByteArray bytes = file.readAll();
    image = decodeDds(bytes);
    if (!image.isNull()) {
        if (shouldLog) {
            qDebug().noquote() << QStringLiteral("[NB Editor][texture] OK path=\"%1\" size=%2x%3 decoder=NB Editor-DDS bytes=%4")
                .arg(path).arg(image.width()).arg(image.height()).arg(bytes.size());
        }
        bleedTransparentTexels(&image);
        return image;
    }

    if (shouldLog) {
        QString ddsInfo = QStringLiteral("not a DDS file");
        if (bytes.size() >= 128 && bytes.left(4) == QByteArrayLiteral("DDS ")) {
            const auto *data = reinterpret_cast<const uchar *>(bytes.constData());
            const quint32 width = readU32(data + 16);
            const quint32 height = readU32(data + 12);
            const QByteArray fourCc(reinterpret_cast<const char *>(data + 84), 4);
            ddsInfo = QStringLiteral("DDS %1x%2 FOURCC=\"%3\"")
                .arg(width).arg(height).arg(QString::fromLatin1(fourCc));
            if (fourCc == QByteArrayLiteral("DX10") && bytes.size() >= 148) {
                ddsInfo += QStringLiteral(" DXGI-format=%1").arg(readU32(data + 128));
            }
            if (fourCc == QByteArrayLiteral("DXT1") || fourCc == QByteArrayLiteral("DXT3")
                || fourCc == QByteArrayLiteral("DXT5") || fourCc == QByteArrayLiteral("DX10")
                || fourCc == QByteArrayLiteral("BC4U") || fourCc == QByteArrayLiteral("BC5U")
                || fourCc == QByteArrayLiteral("ATI1") || fourCc == QByteArrayLiteral("ATI2")) {
                ddsInfo += QStringLiteral("; custom decoder supports DXT1/3/5 and DX10 BC1/2/3/RGBA8 only");
            }
        } else if (bytes.size() < 128 && QFileInfo(path).suffix().compare(QStringLiteral("dds"), Qt::CaseInsensitive) == 0) {
            ddsInfo = QStringLiteral("DDS header is truncated (%1 bytes)").arg(bytes.size());
        }
        qWarning().noquote() << QStringLiteral("[NB Editor][texture] FAIL path=\"%1\" bytes=%2 qtError=\"%3\" details=%4")
            .arg(path).arg(bytes.size()).arg(qtError, ddsInfo);
    }
    return {};
}

QImage loadTextureImageCached(const QString &path)
{
    if (path.isEmpty()) return {};
    // Re-decode when the file changed on disk since it was cached.
    const QFileInfo info(path);
    const qint64 modified = info.lastModified().toMSecsSinceEpoch();
    const qint64 size = info.size();
    {
        QMutexLocker locker(&textureCacheMutex());
        const auto it = textureImageCache().constFind(path);
        if (it != textureImageCache().cend() && it->modified == modified && it->size == size) return it->image;
    }
    // Decode outside the lock. Two threads may occasionally decode the same
    // file at once; the result is identical and the second insert is harmless.
    const QImage image = loadTextureImage(path);
    QMutexLocker locker(&textureCacheMutex());
    CachedTexture entry;
    entry.image = image;
    entry.modified = modified;
    entry.size = size;
    textureImageCache().insert(path, entry);
    return image;
}

bool textureImageHasTransparency(const QString &path)
{
    if (path.isEmpty()) return false;
    const QImage image = loadTextureImageCached(path);
    {
        QMutexLocker locker(&textureCacheMutex());
        const auto it = textureImageCache().constFind(path);
        if (it != textureImageCache().cend() && it->transparency >= 0) return it->transparency != 0;
    }
    bool transparent = false;
    if (!image.isNull() && image.hasAlphaChannel()) {
        for (int y = 0; y < image.height() && !transparent; ++y) {
            const uchar *row = image.constScanLine(y);
            for (int x = 0; x < image.width(); ++x) {
                if (row[x * 4 + 3] < 250) {
                    transparent = true;
                    break;
                }
            }
        }
    }
    {
        QMutexLocker locker(&textureCacheMutex());
        const auto it = textureImageCache().find(path);
        if (it != textureImageCache().end()) it->transparency = transparent ? 1 : 0;
    }
    if (transparent) {
        qDebug().noquote() << QStringLiteral("[NB Editor][material] ALPHA_TEXTURE path=\"%1\"").arg(path);
    }
    return transparent;
}

void clearTextureImageCache()
{
    QMutexLocker locker(&textureCacheMutex());
    textureImageCache().clear();
}

} // namespace nbeditor
