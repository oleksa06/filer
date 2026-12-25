// Moving pictures without sound: GIF and WebP. Frames are decoded one by one on
// worker threads, each only when the one before it is on screen.
#pragma once

#include <QImage>
#include <QImageReader>
#include <memory>

#include "stopfile.h"

namespace preview {

class Movie {
public:
    struct Frame {
        QImage image;  // null: stopped or damaged
        int delay = 0;  // ms it stays
    };
    // Null when the file holds only one picture.
    static std::shared_ptr<Movie> open(const QByteArray& path, const QString& mime, const StopFlag& stop);
    Frame next();  // starts over after the last one; never from two threads at once

private:
    Movie(const QByteArray& path, const StopFlag& stop) : file_(path, stop) {}
    bool rewind();

    StopFile file_;
    std::unique_ptr<QImageReader> reader_;
};

}  // namespace preview
