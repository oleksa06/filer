// Reads and sorts a folder on a worker thread. A slow folder is delivered as a
// series of growing, already sorted snapshots.
#pragma once

#include <QFuture>
#include <QHash>
#include <QStringList>
#include <QThreadPool>

#include "core/dirwatch.h"
#include "core/entry.h"
#include "core/naturalsort.h"
#include "core/showonly.h"

namespace core {

struct ViewOptions {
    SortOrder order;
    bool showHidden = false;
    QStringList words;  // show only names with all of these
    ShowOnly only = {};
    bool operator==(const ViewOptions&) const = default;
};

using FolderSizes = QHash<QByteArray, qint64>;  // by name; -1: cannot be counted

struct Snapshot {
    EntryList all;   // everything read so far, unordered
    EntryList rows;  // visible rows in order
    bool done = false;
    int error = 0;  // errno; `rows` may still hold what was read before it
};

// Threads for file system calls. A dead mount can block one forever, so the
// pool is separate from the global one and is never waited for on exit.
QThreadPool* ioPool();

QFuture<Snapshot> readDir(const QByteArray& path, ViewOptions options, const FolderSizes& sizes,
                          std::shared_ptr<const WatchFd> watch);
// Looks again only at `names`: new, changed, renamed or gone.
QFuture<Snapshot> patchDir(const QByteArray& path, const EntryList& all, const QSet<QByteArray>& names,
                           ViewOptions options, const FolderSizes& sizes);
QFuture<Snapshot> arrange(const EntryList& all, ViewOptions options, const FolderSizes& sizes);
// Looks at search results; `names` are paths below `dir`.
EntryList readEntries(const QByteArray& dir, const QList<QByteArray>& names, const QStringList& words);

}  // namespace core
