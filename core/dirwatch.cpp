#include "core/dirwatch.h"

#include <sys/inotify.h>
#include <unistd.h>

#include <QHash>

namespace core {

WatchFd::WatchFd() : fd_(inotify_init1(IN_NONBLOCK | IN_CLOEXEC)) {}

WatchFd::~WatchFd() {
    if (fd_ >= 0) close(fd_);
}

void WatchFd::watch(const QByteArray& path) const {
    if (fd_ < 0) return;
    inotify_add_watch(fd_, path.constData(),
                      IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_MODIFY | IN_ATTRIB | IN_DELETE_SELF |
                          IN_MOVE_SELF | IN_ONLYDIR | IN_EXCL_UNLINK);
}

std::shared_ptr<const WatchFd> DirWatch::restart() {
    notifier_.reset();
    fd_ = std::make_shared<const WatchFd>();
    if (fd_->fd() >= 0) {
        notifier_ = std::make_unique<QSocketNotifier>(fd_->fd(), QSocketNotifier::Read);
        connect(notifier_.get(), &QSocketNotifier::activated, this, &DirWatch::drain);
    }
    return fd_;
}

void DirWatch::drain() {
    alignas(inotify_event) char buf[16384];
    QSet<QByteArray> names;
    QHash<uint32_t, QByteArray> movedFrom;
    QList<std::pair<QByteArray, QByteArray>> moves;
    bool isLost = false;
    for (ssize_t n; (n = read(fd_->fd(), buf, sizeof buf)) > 0;) {
        for (const char* p = buf; p < buf + n;) {
            const auto* e = reinterpret_cast<const inotify_event*>(p);
            p += sizeof(inotify_event) + e->len;
            if (e->mask & (IN_Q_OVERFLOW | IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT)) isLost = true;
            if (e->len == 0) {
                // Permissions of the folder itself; its deletion also starts with this event.
                if (e->mask & IN_ATTRIB) isLost = true;
                continue;
            }
            const QByteArray name(e->name);
            names.insert(name);
            if (e->mask & IN_MOVED_FROM) movedFrom.insert(e->cookie, name);
            if ((e->mask & IN_MOVED_TO) && movedFrom.contains(e->cookie))
                moves.append({movedFrom.take(e->cookie), name});
        }
    }
    for (const auto& [from, to] : std::as_const(moves)) emit renamed(from, to);
    if (isLost) emit lost();
    else if (!names.isEmpty()) emit touched(names);
}

}  // namespace core
