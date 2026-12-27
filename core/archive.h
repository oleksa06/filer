// Archives, through libarchive or the programs of archivetool.h: looking inside, unpacking, packing. All of it
// blocks and belongs on a background thread. What is in an archive is not
// trusted: nothing is written outside the folder given, and no link is followed.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QSet>
#include <atomic>
#include <functional>

namespace core {

struct OpProgress;

bool isArchive(const QString& mime);
bool opensAsArchive(const QString& mime);
QByteArray archiveStem(const QByteArray& name);  // "photos.tar.gz" → "photos"

struct ArchiveItem {
    QByteArray path;  // clean and relative
    qint64 size = 0;
    bool isDir = false;
};

struct ArchiveList {
    QList<ArchiveItem> items;
    bool more = false;    // there was no time or room for all of it
    bool locked = false;  // even the names need a password, or another one
    QString error;
};

ArchiveList listArchive(const QByteArray& path, const std::atomic_bool& stop, int most, int mostMs, const QByteArray& password = {});

// How the work talks to whoever ordered it.
struct ArchiveJob {
    OpProgress& progress;
    std::function<bool()> halted;
    std::function<void(const QByteArray& path, const QString& text)> failed;    // left out, the rest goes on
    std::function<void(const QByteArray& path, int err)> writeFailed;           // may make halted() true
    std::function<void()> step;
    QSet<QByteArray> members = {};  // includes subtrees, empty means everything
    bool wants(const QByteArray& name) const;
};

enum class Unpacked { Done, Stopped, Locked, Broken, NotAnArchive };

// Into an empty folder. Locked: a password is needed, or this one is wrong.
Unpacked unpackArchive(const QByteArray& path, int folder, const QByteArray& password, const ArchiveJob& job);

struct PackItem {
    QByteArray path, name;  // where it is, and what it is called in the archive
};

// How it is packed follows from the name: .zip, .7z, .tar, .tar.gz, .tar.xz, .tar.zst
// or .tar.bz2. Only a ZIP takes a password here. False if it could not be completed.
bool packArchive(const QList<PackItem>& items, int file, const QByteArray& name, const QByteArray& password, const ArchiveJob& job);

bool needsTool(const QByteArray& name);  // to be made: a .rar, or a .7z

// Of an archive in several files, the one to begin with.
QByteArray firstVolume(const QByteArray& path);

// Relative, without "." and empty parts. Empty if it leads out or is no name at all.
QByteArray cleanArchiveName(const QByteArray& raw);
bool isUtf8(const QByteArray& s);

}  // namespace core
