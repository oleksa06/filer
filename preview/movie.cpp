#include "movie.h"

using namespace Qt::StringLiterals;

namespace preview {

bool Movie::rewind() {
    if (!file_.isOpen() || !file_.seek(0)) return false;
    reader_ = std::make_unique<QImageReader>(&file_);
    reader_->setDecideFormatFromContent(true);
    return true;
}

std::shared_ptr<Movie> Movie::open(const QByteArray& path, const QString& mime, const StopFlag& stop) {
    if (mime != "image/gif"_L1 && mime != "image/webp"_L1) return nullptr;
    std::shared_ptr<Movie> m(new Movie(path, stop));
    if (!m->rewind() || !m->reader_->supportsAnimation()) return nullptr;
    // Only reading on tells whether there is a second frame.
    if (m->reader_->read().isNull() || m->reader_->read().isNull()) return nullptr;
    return m->rewind() ? m : nullptr;
}

Movie::Frame Movie::next() {
    QImage image = reader_->read();
    if (image.isNull() && rewind()) image = reader_->read();
    // Browsers do the same: a file that asks for no delay wants an ordinary one.
    const int delay = reader_->nextImageDelay();
    return {image, delay <= 10 ? 100 : delay};
}

}  // namespace preview
