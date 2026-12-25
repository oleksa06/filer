#include "core/foldersizer.h"

#include <fcntl.h>
#include <fts.h>
#include <linux/magic.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

#include <QFutureWatcher>
#include <QSet>
#include <QThreadPool>
#include <QtConcurrentRun>

#include "core/mounts.h"

namespace core {

constexpr int kJobs = 2;

// Separate from ioPool(): a long count must not delay opening a folder.
static QThreadPool* sizePool() {
    static QThreadPool* pool = [] {
        auto* p = new QThreadPool;
        p->setMaxThreadCount(kJobs);
        return p;
    }();
    return pool;
}

std::optional<FolderTotals> folderTotals(const QByteArray& path, const std::atomic_bool& stop) {
    if (storageOf(path) == Storage::Net) return {};  // every folder would be a question to the server
    struct statfs fs;
    if (statfs(path.constData(), &fs) != 0) return {};
    if (fs.f_type == PROC_SUPER_MAGIC || fs.f_type == SYSFS_MAGIC) return {};

    QByteArray root = path;
    char* const roots[] = {root.data(), nullptr};
    FTS* tree = fts_open(roots, FTS_PHYSICAL | FTS_COMFOLLOW | FTS_XDEV | FTS_NOCHDIR, nullptr);
    if (!tree) return {};
    FolderTotals total;
    bool ok = true;
    QSet<quint64> linked;  // one file system, so the inode number is enough
    while (const FTSENT* e = fts_read(tree)) {
        if (stop.load(std::memory_order_relaxed)) {
            ok = false;
            break;
        }
        if (e->fts_info == FTS_DNR && e->fts_level == 0) ok = false;
        if (e->fts_level > 0 && e->fts_info != FTS_DP) ++total.items;
        if (e->fts_info != FTS_F) continue;
        const struct stat& st = *e->fts_statp;
        if (st.st_nlink > 1) {
            if (linked.contains(st.st_ino)) continue;
            linked.insert(st.st_ino);
        }
        total.bytes += st.st_size;
    }
    fts_close(tree);
    return ok ? std::optional(total) : std::nullopt;
}

std::optional<qint64> folderSize(const QByteArray& path, const std::atomic_bool& stop) {
    const auto t = folderTotals(path, stop);
    return t ? std::optional(t->bytes) : std::nullopt;
}

FolderSizer::~FolderSizer() {
    for (const auto& stop : std::as_const(running_)) *stop = true;
}

void FolderSizer::want(const QList<QByteArray>& paths) {
    for (auto it = running_.cbegin(); it != running_.cend(); ++it)
        if (!paths.contains(it.key())) **it = true;
    queue_.clear();
    for (const QByteArray& p : paths) {
        const auto it = running_.constFind(p);
        if (it == running_.cend() || **it) queue_.append(p);
    }
    next();
}

void FolderSizer::next() {
    for (qsizetype i = 0; i < queue_.size() && running_.size() < kJobs;) {
        if (running_.contains(queue_[i])) {  // being stopped; starts again when that is over
            ++i;
            continue;
        }
        const QByteArray path = queue_.takeAt(i);
        const auto stop = std::make_shared<std::atomic_bool>(false);
        running_.insert(path, stop);
        auto* watcher = new QFutureWatcher<std::optional<qint64>>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, path, stop] {
            watcher->deleteLater();
            running_.remove(path);
            if (!*stop) emit counted(path, watcher->result().value_or(-1));
            next();
        });
        watcher->setFuture(QtConcurrent::run(sizePool(), [path, stop] {
            setpriority(PRIO_PROCESS, id_t(gettid()), 10);  // this thread only
            return folderSize(path, *stop);
        }));
    }
}

}  // namespace core
