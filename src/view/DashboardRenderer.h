#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

namespace nbeditor {

// RoR draws the MyGUI layout named by "texturedashboard" (guisettings) into the render
// texture RTTTexture1, which the dashboard meshes use as their texture. This draws the same
// layout once in its resting state (needles at their minimum, lamps off), so those meshes
// show their gauges instead of an empty surface. searchRoots are the folders that hold
// the images of the layout. Returns a null image when the layout cannot be read.
QImage renderDashboardLayout(const QString &layoutPath, const QStringList &searchRoots, QString *summary = nullptr);

} // namespace nbeditor
