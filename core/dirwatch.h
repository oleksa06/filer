// inotify for one folder. QFileSystemWatcher only says "something changed";
// this one names the files, so a change costs one stat, not a full re-read.
#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QSet>
#include <QSocketNotifier>
#include <memory>

namespace core {

// The descriptor is shared with the reading thread, which adds the watch just
// before it lists the folder: nothing can slip in between, and a dead mount
// blocks that thread instead of the interface.
class WatchFd {
public:
    WatchFd();
    ~WatchFd();
    WatchFd(const WatchFd&) = delete;
    WatchFd& operator=(const WatchFd&) = delete;
    int fd() const { return fd_; }
    void watch(const QByteArray& path) const;

private:
    int fd_;
};

class DirWatch : public QObject {
    Q_OBJECT
public:
    explicit DirWatch(QObject* parent = nullptr) : QObject(parent) {}

    std::shared_ptr<const WatchFd> restart();  // forgets the old folder and its events

signals:
    void touched(const QSet<QByteArray>& names);
    void renamed(const QByteArray& from, const QByteArray& to);
    void lost();  // the folder itself went away, or events were dropped: read again

private:
    void drain();

    std::shared_ptr<const WatchFd> fd_;
    std::unique_ptr<QSocketNotifier> notifier_;
};

}  // namespace core
