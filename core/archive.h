// Archives through libarchive: looking inside, unpacking, packing. All of it
// blocks and belongs on a background thread. What is in an archive is not
// trusted: nothing is written outside the folder given, and no link is followed.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <atomic>
#include <functional>

namespace core {

struct OpProgress;

bool isArchive(const QString& mime);
QByteArray archiveStem(const QByteArray& name);  // "photos.tar.gz" → "photos"

struct ArchiveItem {
    QByteArray path;  // clean and relative
    qint64 size = 0;
    qint64 time = 0;  // ns
    bool isDir = false;
};

struct ArchiveList {
    QList<ArchiveItem> items;
    bool more = false;    // there was no time or room for all of it
    bool locked = false;  // even the names need a password
    QString error;
};

ArchiveList listArchive(const QByteArray& path, const std::atomic_bool& stop, int most, int mostMs);

// How the work talks to whoever ordered it.
struct ArchiveJob {
    OpProgress& progress;
    std::function<bool()> halted;
    std::function<void(const QByteArray& path, const QString& text)> failed;    // left out, the rest goes on
    std::function<void(const QByteArray& path, int err)> writeFailed;           // may make halted() true
    std::function<void()> step;
};

enum class Unpacked { Done, Stopped, Locked, Broken, NotAnArchive };

// Into an empty folder. Locked: a password is needed, or this one is wrong.
Unpacked unpackArchive(const QByteArray& path, int folder, const QByteArray& password, const ArchiveJob& job);

struct PackItem {
    QByteArray path, name;  // where it is, and what it is called in the archive
};

// A ZIP. False if it could not be completed.
bool packArchive(const QList<PackItem>& items, int file, const ArchiveJob& job);

}  // namespace core
