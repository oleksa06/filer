// Any still picture as a QImage no larger than asked. Runs on worker threads.
#pragma once

#include <QImage>
#include <QSize>

#include "stopfile.h"

namespace preview {

struct Decoded {
    QImage image;   // null when it failed or was stopped
    QSize fullSize;  // of the picture itself, after rotation
};

bool canDecode(const QString& mime);
Decoded decodeImage(const QByteArray& path, const QString& mime, QSize bound, const StopFlag& stop);

}  // namespace preview
