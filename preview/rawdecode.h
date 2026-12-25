// Photos as the camera recorded them. Nearly every one carries a finished JPEG,
// which is shown; only without a usable one the photo is developed here.
#pragma once

#include "imagedecode.h"

namespace preview {

bool isRaw(const QString& mime);
Decoded decodeRaw(const QByteArray& path, QSize bound, const StopFlag& stop);

}  // namespace preview
