#include "stopfile.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>

namespace preview {

StopFile::StopFile(const QByteArray& path, StopFlag stop) : stop_(std::move(stop)) {
    // O_NONBLOCK: opening a pipe without a writer would wait forever.
    const int fd = ::open(path.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) {
        error_ = errno;
        return;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        error_ = EINVAL;
        ::close(fd);
        return;
    }
    if (!open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) ::close(fd);
}

qint64 StopFile::readData(char* data, qint64 len) {
    if (stop_ && stop_->load(std::memory_order_relaxed)) return -1;
    return QFile::readData(data, len);
}

}  // namespace preview
