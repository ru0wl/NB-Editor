#pragma once

#include <QString>

namespace nbeditor {

// True for the wheel materials every Rigs of Rods install provides
// (tracks/wheelface, tracks/wheelband1, tracks/daffwheelface, ...).
bool isStandardWheelMaterial(const QString &materialName);

// Path of the bundled game texture for a standard wheel material, or an empty
// string for any other material. The textures are compiled into the program
// (resources/gametextures), so no game installation is needed to show them.
QString gameTexturePathForMaterial(const QString &materialName);

} // namespace nbeditor
