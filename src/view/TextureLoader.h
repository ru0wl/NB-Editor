#pragma once

#include <QImage>
#include <QString>

namespace nbeditor {

// Loads formats supported by Qt's image plugins and falls back to a small
// DDS decoder for common BC1/DXT1, BC2/DXT3 and BC3/DXT5 game textures.
QImage loadTextureImage(const QString &path);

// Thread-safe, process-wide cache on top of loadTextureImage(). Worker threads
// call this right after a mesh is imported so the expensive decode happens off
// the GUI thread; the GUI thread then gets the finished image from the cache.
// Failed decodes are cached too (as null images) so a broken file is not
// retried every frame.
QImage loadTextureImageCached(const QString &path);
void clearTextureImageCache();

// True when the image has any texel with alpha below 250. Cached together with
// the image, so calling it from a worker thread right after import keeps the
// scan off the GUI thread.
bool textureImageHasTransparency(const QString &path);

} // namespace nbeditor
