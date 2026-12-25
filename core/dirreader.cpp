#include "core/dirreader.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QElapsedTimer>
#include <QPromise>
#include <QtConcurrentRun>
#include <cerrno>
#include <cstring>

#include "core/filetypes.h"
#include "core/namesearch.h"
#include "core/places.h"

namespace core {

QThreadPool* ioPool() {
    static QThreadPool* pool = [] {
        auto* p = new QThreadPool;
        p->setMaxThreadCount(8);
        return p;
    }();
    return pool;
}

static EntryList visibleRows(const EntryList& all, ViewOptions options) {
    EntryList rows;
    rows.reserve(all.size());
    OnlyMatcher only(options.only);
    for (const EntryPtr& e : all)
        if ((options.showHidden || !e->hidden) && matches(e->display, options.words) && only.passes(*e)) rows.append(e);
    sortEntries(rows, options.order);
    return rows;
}

// Null if the file vanished between readdir() and stat().
static std::shared_ptr<Entry> makeEntry(int dirFd, const QByteArray& dir, const char* name, const QCollator& collator, FileTypes& types,
                          const FolderSizes& sizes) {
    struct stat st;
    if (fstatat(dirFd, name, &st, AT_SYMLINK_NOFOLLOW) != 0) return nullptr;
    bool isLink = false, broken = false;
    if (S_ISLNK(st.st_mode)) {
        isLink = true;
        struct stat target;
        if (fstatat(dirFd, name, &target, 0) == 0) st = target;
        else broken = true;
    }
    const QByteArray raw(name);
    const QString display = displayName(baseName(raw));
    TypeInfo type = types.lookup(display, st.st_mode, broken);
    if (S_ISDIR(st.st_mode)) {
        const auto& special = specialFolderIcons();
        if (const auto it = special.constFind(joinPath(dir, raw)); it != special.cend()) type.iconName = *it;
    }
    return std::make_shared<Entry>(Entry{
        .name = raw,
        .display = display,
        .sortKey = collator.sortKey(display),
        .mime = std::move(type.mime),
        .kind = std::move(type.kind),
        .iconName = std::move(type.iconName),
        .size = st.st_size,
        .dirSize = S_ISDIR(st.st_mode) ? sizes.value(raw, -1) : -1,
        .mtimeNs = qint64(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec,
        .mode = st.st_mode,
        .isDir = S_ISDIR(st.st_mode),
        .isLink = isLink,
        .brokenLink = broken,
        .hidden = name[0] == '.' || raw.contains("/."),
        .where = raw.contains('/') ? displayName(parentPath(raw)) : QString(),
        .rank = 0,
    });
}

static void readJob(QPromise<Snapshot>& promise, const QByteArray& path, ViewOptions options,
                    const FolderSizes& sizes, const WatchFd* watch) {
    Snapshot snap;
    const auto fail = [&](int err) {
        snap.error = err;
        snap.done = true;
        snap.rows = visibleRows(snap.all, options);
        promise.addResult(snap);
    };
    if (watch) watch->watch(path);
    const int fd = open(path.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return fail(errno);
    DIR* dir = fdopendir(fd);
    if (!dir) {
        const int err = errno;
        close(fd);
        return fail(err);
    }

    const QCollator collator = makeCollator();
    FileTypes types;
    QElapsedTimer timer;
    timer.start();
    qint64 nextSnapshot = 40;  // ms; later ones get rarer, each costs a sort
    int err = 0;
    for (int n = 1; !promise.isCanceled(); ++n) {
        errno = 0;
        const dirent* d = readdir(dir);
        if (!d) {
            err = errno;
            break;
        }
        if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0) continue;
        if (auto e = makeEntry(fd, path, d->d_name, collator, types, sizes)) snap.all.append(std::move(e));
        if (n % 32 == 0 && timer.elapsed() >= nextSnapshot) {
            snap.rows = visibleRows(snap.all, options);
            promise.addResult(snap);
            nextSnapshot = timer.elapsed() * 3;
        }
    }
    closedir(dir);
    if (promise.isCanceled()) return;
    if (err) return fail(err);
    snap.done = true;
    snap.rows = visibleRows(snap.all, options);
    promise.addResult(snap);
}

QFuture<Snapshot> readDir(const QByteArray& path, ViewOptions options, const FolderSizes& sizes,
                          std::shared_ptr<const WatchFd> watch) {
    return QtConcurrent::run(ioPool(), [path, options, sizes, watch](QPromise<Snapshot>& p) {
        readJob(p, path, options, sizes, watch.get());
    });
}

QFuture<Snapshot> patchDir(const QByteArray& path, const EntryList& entries, const QSet<QByteArray>& names,
                           ViewOptions options, const FolderSizes& sizes) {
    return QtConcurrent::run(ioPool(), [path, entries, names, options, sizes] {
        Snapshot snap{.all = entries, .rows = {}, .done = true, .error = 0};
        const int fd = open(path.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0) {
            snap.error = errno;
            snap.all.clear();
            return snap;
        }
        snap.all.removeIf([&](const EntryPtr& e) { return names.contains(e->name); });
        const QCollator collator = makeCollator();
        FileTypes types;
        for (const QByteArray& name : names)
            if (auto e = makeEntry(fd, path, name.constData(), collator, types, sizes)) snap.all.append(std::move(e));
        close(fd);
        snap.rows = visibleRows(snap.all, options);
        return snap;
    });
}

EntryList readEntries(const QByteArray& dir, const QList<QByteArray>& names, const QStringList& words) {
    EntryList out;
    const int fd = open(dir.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return out;
    const QCollator collator = makeCollator();
    FileTypes types;
    out.reserve(names.size());
    for (const QByteArray& name : names) {
        const auto e = makeEntry(fd, dir, name.constData(), collator, types, {});
        if (!e) continue;
        e->rank = matchRank(e->display, words);
        out.append(e);
    }
    close(fd);
    return out;
}

QFuture<Snapshot> arrange(const EntryList& entries, ViewOptions options, const FolderSizes& sizes) {
    return QtConcurrent::run(ioPool(), [entries, options, sizes] {
        EntryList all = entries;
        for (EntryPtr& e : all) {
            if (!e->isDir || e->dirSize == sizes.value(e->name, -1)) continue;
            auto copy = std::make_shared<Entry>(*e);
            copy->dirSize = sizes.value(e->name, -1);
            e = std::move(copy);
        }
        return Snapshot{.all = all, .rows = visibleRows(all, options), .done = true, .error = 0};
    });
}

}  // namespace core
