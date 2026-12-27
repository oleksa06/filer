// Changes to files, one request at a time on the calling thread; opqueue.h runs
// them in the background. The rules that keep files safe:
// - nothing is ever replaced silently: names are taken with RENAME_NOREPLACE;
// - a copy has a hidden temporary name until it is complete;
// - what is replaced goes to the trash, after its replacement is complete;
// - a move to another disk deletes the original only after the copy is written
//   out, and only what was copied and did not change meanwhile.
#pragma once

#include <QByteArray>
#include <QList>
#include <QMutex>
#include <QString>
#include <atomic>
#include <functional>
#include <memory>

class QTemporaryDir;

#include "core/trash.h"

namespace core {

enum class OpKind {
    Copy,
    Move,
    Rename,
    NewFolder,   // with a number if the name is taken
    Trash,
    Delete,      // for good; in the trash together with the note
    PutBack,     // from the trash to where it was
    EmptyTrash,
    Extract,     // into target or beside the archive; one item as itself, several together in a folder
    Compress,    // to a new archive, of the kind its name says
    Undo,
};

struct OpChange {
    enum What { Copied, Moved, Created, Trashed, Deleted };
    What what;
    QByteArray from, to;
    QByteArray info;  // Trashed: the note
};

struct OpRequest {
    OpKind kind = OpKind::Copy;
    QList<QByteArray> sources;  // full paths
    QByteArray target;          // Copy, Move, EmptyTrash: the folder. Rename: the new name. NewFolder, Compress: the full path
    QList<OpChange> changes;    // Undo: what an operation did; what it copied or created goes to the trash
    QByteArray password = {};   // Extract, Compress
    QList<QByteArray> members = {};  // Extract: relative paths to take out into target, empty means the whole archive
    bool temporary = false;  // Extract one regular file for opening, into a private directory
};

struct Conflict {
    QByteArray source, target;
    bool sourceIsDir = false, targetIsDir = false;
    qint64 sourceSize = 0, targetSize = 0;
    qint64 sourceTime = 0, targetTime = 0;  // ns
};

struct Answer {
    enum Choice { Skip, Replace, KeepBoth, Merge, Cancel };  // Merge: only two folders
    Choice choice = Skip;
    bool forAll = false;  // of the same sort: folders that meet folders are asked about apart
};

// Written by the working thread, read by anyone.
struct OpProgress {
    std::atomic<qint64> bytes = 0, totalBytes = 0;
    std::atomic<qint64> items = 0, totalItems = 0;
    std::atomic_bool counting = false, finishing = false;  // finishing: waiting for the disk to write
    void setCurrent(const QByteArray& path);
    QByteArray current() const;

private:
    mutable QMutex mutex_;
    QByteArray current_;
};

struct OpContext {
    std::atomic_bool& stop;
    OpProgress& progress;
    std::function<Answer(const Conflict&)> ask;  // blocks; without it conflicts are skipped
    std::function<void()> step;                  // after every piece of work, for tests
};

struct OpError {
    QByteArray path;
    QString text;
};

struct OpResult {
    QList<OpChange> changes;  // in order: enough to undo them
    QList<OpError> errors;    // the first ones
    qsizetype errorCount = 0;
    bool cancelled = false;
    std::shared_ptr<QTemporaryDir> temporary = {};
    QList<QByteArray> locked = {};  // Extract: archives that need a password, or another one
};

OpResult runOp(const OpRequest& request, const OpContext& context);

QString opErrorText(int err);

}  // namespace core
