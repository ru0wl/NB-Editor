#include "GameTextures.h"

#include <QFile>
#include <QSet>

namespace nbeditor {
namespace {

const QSet<QString> &standardWheelTextures()
{
    static const QSet<QString> names = {
        QStringLiteral("wheelface"), QStringLiteral("wheelfaceb"), QStringLiteral("dirwheel"),
        QStringLiteral("wheelband1"), QStringLiteral("wheelband2"),
        QStringLiteral("daffwheelface"), QStringLiteral("dafrwheelface"), QStringLiteral("dafwheelband"),
        QStringLiteral("dodgewheelface"), QStringLiteral("dodgewheelband"),
        QStringLiteral("tatrawheelface"), QStringLiteral("tatrawheelband"),
        QStringLiteral("ttwinwheelface"), QStringLiteral("ttwinwheelband"),
        QStringLiteral("an12wheelface"), QStringLiteral("an12wheelband")
    };
    return names;
}

QString baseName(const QString &materialName)
{
    QString name = materialName.trimmed().toLower();
    const QString prefix = QStringLiteral("tracks/");
    if (name.startsWith(prefix)) name = name.mid(prefix.size());
    return name;
}

} // namespace

bool isStandardWheelMaterial(const QString &materialName)
{
    return standardWheelTextures().contains(baseName(materialName));
}

QString gameTexturePathForMaterial(const QString &materialName)
{
    const QString name = baseName(materialName);
    if (!standardWheelTextures().contains(name)) return {};
    const QString path = QStringLiteral(":/gametextures/gametextures/") + name + QStringLiteral(".dds");
    return QFile::exists(path) ? path : QString();
}

} // namespace nbeditor
