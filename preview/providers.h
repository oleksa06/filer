// Image providers used by FileIcon.
#pragma once

class QQmlEngine;

namespace preview {

// image://icon/<name>,<fallback>,...  from the system icon theme
// image://thumb/<mtime>/<path in hex> from the thumbnail cache
void addImageProviders(QQmlEngine& engine);

}  // namespace preview
