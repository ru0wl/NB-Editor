#include "../src/view/TextureLoader.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QColor>
#include <QDebug>
#include <QTemporaryFile>

#include <cstdlib>

namespace {

void putU32(QByteArray &bytes, int offset, quint32 value)
{
    bytes[offset + 0] = static_cast<char>(value & 0xffU);
    bytes[offset + 1] = static_cast<char>((value >> 8U) & 0xffU);
    bytes[offset + 2] = static_cast<char>((value >> 16U) & 0xffU);
    bytes[offset + 3] = static_cast<char>((value >> 24U) & 0xffU);
}

void require(bool condition, const QString &message)
{
    if (!condition) {
        qCritical().noquote() << "FAIL:" << message;
        std::exit(EXIT_FAILURE);
    }
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QByteArray dds(136, '\0');
    dds.replace(0, 4, QByteArrayLiteral("DDS "));
    putU32(dds, 4, 124);
    putU32(dds, 8, 0x00081007);
    putU32(dds, 12, 4);
    putU32(dds, 16, 4);
    putU32(dds, 20, 8);
    putU32(dds, 76, 32);
    putU32(dds, 80, 0x4);
    dds.replace(84, 4, QByteArrayLiteral("DXT1"));
    putU32(dds, 108, 0x1000);
    // DXT1 colour block: all 16 pixels select red (RGB565 = 0xF800).
    dds[128] = static_cast<char>(0x00);
    dds[129] = static_cast<char>(0xf8);
    dds[130] = static_cast<char>(0xe0);
    dds[131] = static_cast<char>(0x07);
    putU32(dds, 132, 0);

    QTemporaryFile file;
    require(file.open(), QStringLiteral("temporary DDS fixture can be opened"));
    require(file.write(dds) == dds.size(), QStringLiteral("DDS fixture is written"));
    file.flush();

    const QImage image = nbeditor::loadTextureImage(file.fileName());
    require(!image.isNull(), QStringLiteral("BC1/DXT1 DDS texture is decoded"));
    require(image.width() == 4 && image.height() == 4, QStringLiteral("DDS dimensions are preserved"));
    const QColor pixel = image.pixelColor(0, 0);
    require(pixel.red() > 240 && pixel.green() < 20 && pixel.blue() < 20,
            QStringLiteral("DXT1 colour blocks decode correctly"));

    {
        // DXT1 punch-through: texel (0,0) is blue, every other texel is transparent
        // black. After loading, transparent texels must carry the colour of their
        // visible neighbours so filtering does not darken the edge.
        QByteArray punch = dds;
        punch[128] = static_cast<char>(0x1f); // colour0 = 0x001F (blue)
        punch[129] = static_cast<char>(0x00);
        punch[130] = static_cast<char>(0x00); // colour1 = 0xF800 (red); colour0 <= colour1 selects 3-colour + alpha mode
        punch[131] = static_cast<char>(0xf8);
        punch[132] = static_cast<char>(0xfc); // row 0: texel 0 = colour0, texels 1..3 = transparent
        punch[133] = static_cast<char>(0xff);
        punch[134] = static_cast<char>(0xff);
        punch[135] = static_cast<char>(0xff);
        QTemporaryFile punchFile;
        require(punchFile.open(), QStringLiteral("punch-through DDS fixture can be opened"));
        require(punchFile.write(punch) == punch.size(), QStringLiteral("punch-through fixture is written"));
        punchFile.flush();
        require(nbeditor::textureImageHasTransparency(punchFile.fileName()),
                QStringLiteral("a texture with transparent texels is reported as transparent"));
        const QImage punched = nbeditor::loadTextureImageCached(punchFile.fileName());
        require(!punched.isNull() && punched.pixelColor(1, 0).alpha() == 0,
                QStringLiteral("transparent texels keep alpha 0"));
        require(punched.pixelColor(1, 0).blue() > 200 && punched.pixelColor(1, 0).red() < 60,
                QStringLiteral("transparent texels inherit the neighbouring colour instead of black"));
        require(!nbeditor::textureImageHasTransparency(file.fileName()),
                QStringLiteral("an opaque texture is not reported as transparent"));
    }

    qInfo().noquote() << "All NB Editor texture loader tests passed.";
    return EXIT_SUCCESS;
}
