// One file in a folder. File names are bytes, not text: `name` is what the
// kernel gave us and is used for every system call, `display` is for people.
#pragma once

#include <sys/types.h>

#include <QByteArray>
#include <QCollatorSortKey>
#include <QList>
#include <QString>
#include <memory>

namespace core {

struct Entry {
    QByteArray name;  // for a search result found deeper: the path below the open folder
    QString display;
    QCollatorSortKey sortKey;
    QString mime;      // "image/png"
    QString kind;      // "PNG image"
    QString iconName;  // icon theme names, best first, separated by commas
    qint64 size = 0;
    qint64 dirSize = -1;  // of everything inside a folder, once counted
    qint64 mtimeNs = 0;
    mode_t mode = 0;  // of the target for links that resolve
    bool isDir = false;
    bool isLink = false;
    bool brokenLink = false;
    bool hidden = false;
    QString where;     // folder of such a result, empty for everything else
    int rank = 0;      // how well it matches the search

    bool sameContent(const Entry& o) const {
        return size == o.size && dirSize == o.dirSize && mtimeNs == o.mtimeNs && mode == o.mode && isDir == o.isDir && isLink == o.isLink &&
               brokenLink == o.brokenLink && mime == o.mime;
    }
};

using EntryPtr = std::shared_ptr<const Entry>;
using EntryList = QList<EntryPtr>;

// Text that is safe to show: invalid UTF-8 becomes U+FFFD, control characters
// (a newline is legal in a name) become visible symbols.
QString displayName(const QByteArray& name);

QByteArray joinPath(const QByteArray& dir, const QByteArray& name);
QByteArray parentPath(const QByteArray& path);  // "/" for "/"
QByteArray baseName(const QByteArray& path);    // "/" for "/"
QByteArray cleanPath(const QByteArray& path);   // no "//", "." or trailing "/"; ".." is kept for the kernel

QString formatSize(qint64 bytes);
QString formatTime(qint64 mtimeNs);
QString errnoText(int err);

}  // namespace core
