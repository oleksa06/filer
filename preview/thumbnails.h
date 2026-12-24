// The shared thumbnail cache of the desktop (freedesktop.org specification):
// thumbnails made by other programs are used, ours are there for them.
#pragma once

#include <QImage>
#include <QString>

#include "stopfile.h"

namespace preview {

// file:// address spelled as GLib does: its MD5 names the cache file.
QByteArray thumbUri(const QByteArray& path);

// Finds or makes a thumbnail of at least `size` pixels (128 to 1024). Null if there cannot be one.
QImage thumbnail(const QByteArray& path, int size, const StopFlag& stop);

}  // namespace preview
