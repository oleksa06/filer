#include "core/fileops.h"

#include <fcntl.h>
#include <linux/fs.h>
#include <limits.h>
#include <linux/magic.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/statvfs.h>
#include <sys/vfs.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QHash>
#include <QSet>
#include <QStandardPaths>
#include <QFile>
#include <QTemporaryDir>
#include <algorithm>
#include <cerrno>
#include <memory>
#include <optional>

#include "core/archive.h"
#include "core/archivetool.h"
#include "core/entry.h"
#include "core/fsutil.h"
#include "core/mounts.h"

namespace core {

static QString tr(const char* s) { return QCoreApplication::translate("core", s); }

void OpProgress::setCurrent(const QByteArray& path) {
    const QMutexLocker lock(&mutex_);
    current_ = path;
}

QByteArray OpProgress::current() const {
    const QMutexLocker lock(&mutex_);
    return current_;
}

QString opErrorText(int err) {
    switch (err) {
        case EACCES:
        case EPERM: return tr("You don’t have permission to do this");
        case ENOENT: return tr("It no longer exists");
        case EEXIST: return tr("This name is already taken");
        case ENOSPC:
        case EDQUOT: return tr("There is not enough space on the disk");
        case EROFS: return tr("The disk can only be read");
        case EFBIG: return tr("The file is too large for this disk");
        case ENAMETOOLONG: return tr("The name is too long for this disk");
        case EILSEQ:
        case EINVAL: return tr("This disk does not allow such a name");
        case EBUSY: return tr("It is in use, or a disk is mounted in it");
        case EIO:
        case ENODEV:
        case ENXIO: return tr("The disk is not responding or was removed");
        case ENOTSUP: return tr("This disk has no trash");
        default: return QString::fromLocal8Bit(strerror(err));
    }
}

namespace {

constexpr qint64 kChunk = 4 << 20;
constexpr qint64 kUnsized = 64 << 20;  // the most to read from a file that claims to be empty, as in /proc
constexpr int kNameTries = 100;
constexpr int kErrorsKept = 100;

struct Seen {
    qint64 size, mtime;
};

class Worker {
public:
    Worker(const OpRequest& request, const OpContext& context) : q_(request), c_(context) {}

    OpResult run() {
        switch (q_.kind) {
            case OpKind::Copy:
            case OpKind::Move: transferAll(); break;
            case OpKind::Rename: renameOne(); break;
            case OpKind::NewFolder: newFolder(); break;
            case OpKind::Trash: trashAll(); break;
            case OpKind::Delete: deleteAll(); break;
            case OpKind::PutBack: putBackAll(); break;
            case OpKind::EmptyTrash: emptyTrash(); break;
            case OpKind::Extract: extractAll(); break;
            case OpKind::Compress: compress(); break;
            case OpKind::Undo: undoAll(); break;
        }
        settleSent();
        if (c_.stop) out_.cancelled = true;
        return std::move(out_);
    }

private:
    // Everything that is not a copy takes the original away.
    bool moving() const { return q_.kind != OpKind::Copy; }
    bool halted() const { return fatal_ || c_.stop; }
    void step() {
        if (c_.step) c_.step();
    }

    void fail(const QByteArray& path, const QString& text) {
        ++out_.errorCount;
        if (out_.errors.size() < kErrorsKept) out_.errors.append({path, text});
    }
    // A problem of the disk that is written to ends everything, others only this file.
    bool fail(const QByteArray& path, int err, bool writing = false) {
        if (c_.stop) return false;
        if (writing && (err == ENOSPC || err == EDQUOT || err == EROFS || err == EIO || err == ENODEV || err == ENXIO)) fatal_ = true;
        fail(path, opErrorText(err));
        return false;
    }

    // ---- counting

    // False if another disk is mounted somewhere inside.
    bool count(int dir, const QByteArray& name, qint64& items, qint64& bytes, std::optional<dev_t> dev = {}) {
        struct stat st;
        if (halted() || statAt(dir, name, st) != 0) return true;
        if (dev && *dev != st.st_dev) return false;
        ++items;
        if (S_ISREG(st.st_mode)) bytes += std::min<qint64>(st.st_size, qint64(st.st_blocks) * 512);
        if (!S_ISDIR(st.st_mode)) return true;
        const Fd d = openDir(dir, name);
        QList<QByteArray> names;
        bool one = true;
        if (d.ok() && listNames(d, names) == 0)
            for (const QByteArray& n : std::as_const(names)) one &= count(d, n, items, bytes, st.st_dev);
        return one;
    }
    void addTotals(qint64 items, qint64 bytes) {
        c_.progress.totalItems += items;
        c_.progress.totalBytes += bytes;
    }

    // ---- deleting; never through a link

    // `seen`: only files that were copied and are still the same.
    int removeTree(int dir, const QByteArray& name, const QByteArray& path, bool counted, bool stoppable,
                   const QHash<quint64, Seen>* seen = nullptr) {
        if (stoppable && halted()) return ECANCELED;
        struct stat st;
        if (const int err = statAt(dir, name, st)) return err;
        int first = 0;
        const auto failed = [&](int err) {
            if (failedPath_.isEmpty()) failedPath_ = path;
            return err;
        };
        if (S_ISDIR(st.st_mode)) {
            // Our own unfinished copy may contain folders that are read-only.
            if (!counted && !seen && (st.st_mode & 0700) != 0700 &&
                fchmodat(dir, name.constData(), 0700, AT_SYMLINK_NOFOLLOW) != 0)
                return failed(errno);
            const Fd d = openDir(dir, name);
            if (!d.ok()) return failed(errno);
            QList<QByteArray> names;
            if (const int err = listNames(d, names)) return failed(err);
            for (const QByteArray& n : std::as_const(names))
                if (const int err = removeTree(d, n, joinPath(path, n), counted, stoppable, seen); err && !first) first = err;
            if (first) return first;
        } else if (seen) {
            const auto it = seen->constFind(st.st_ino);
            if (it == seen->cend() || it->size != st.st_size || it->mtime != mtimeOf(st)) return ESTALE;
        }
        if (counted) c_.progress.setCurrent(path);
        if (unlinkat(dir, name.constData(), S_ISDIR(st.st_mode) ? AT_REMOVEDIR : 0) != 0) return failed(errno);
        if (counted) {
            ++c_.progress.items;
            step();
        }
        return 0;
    }

    void deleteAll() { deleteAll(q_.sources); }
    void deleteAll(const QList<QByteArray>& sources) {
        c_.progress.counting = true;
        QList<QByteArray> able;
        for (const QByteArray& path : sources) {
            struct stat st;
            qint64 items = 0, bytes = 0;
            if (const int err = statAt(AT_FDCWD, path, st)) fail(path, err);
            else if (!count(AT_FDCWD, path, items, bytes)) fail(path, EBUSY);
            else {
                able.append(path);
                addTotals(items, 0);
            }
        }
        c_.progress.counting = false;
        for (const QByteArray& path : std::as_const(able)) {
            if (halted()) return;
            failedPath_.clear();
            const int err = removeTree(AT_FDCWD, path, path, true, true);
            if (!err) {
                out_.changes.append({OpChange::Deleted, path, {}, {}});
                if (const QByteArray note = trashNote(path); !note.isEmpty()) unlink(note.constData());
            } else if (err != ECANCELED) fail(failedPath_.isEmpty() ? path : failedPath_, err, true);
        }
    }

    void emptyTrash() {
        const QByteArray files = trashAround(q_.target);
        const Fd dir = openDir(AT_FDCWD, files, true);
        QList<QByteArray> names, notes;
        if (files.isEmpty() || !dir.ok() || listNames(dir, names) != 0) return void(fail(q_.target, ENOENT));
        for (QByteArray& n : names) n = joinPath(files, n);
        deleteAll(names);
        // Notes about files that are long gone.
        const QByteArray infos = joinPath(parentPath(files), "info");
        const Fd info = openDir(AT_FDCWD, infos, true);
        struct stat st;
        if (halted() || !info.ok() || listNames(info, notes) != 0) return;
        for (const QByteArray& n : std::as_const(notes))
            if (n.endsWith(".trashinfo") && statAt(dir, n.chopped(10), st) == ENOENT) unlinkat(info, n.constData(), 0);
    }

    // ---- the content of one file

    int copyRange(int in, int out, qint64 from, qint64 to, bool other) {
        bool kernel = true;
        std::unique_ptr<char[]> buffer;
        for (qint64 pos = from; pos < to;) {
            if (halted()) return ECANCELED;
            const size_t want = size_t(std::min(kChunk, to - pos));
            ssize_t n = -1;
            if (kernel) {
                off_t a = pos, b = pos;
                n = copy_file_range(in, &a, out, &b, want, 0);
                if (n < 0 && errno == EINTR) continue;
                if (n < 0 && (errno == ENOSPC || errno == EDQUOT || errno == EFBIG)) return writeFailed(errno);
                // Anything else is tried by hand, which also tells reading from writing.
                if (n <= 0) {
                    kernel = false;
                    continue;
                }
            } else {
                if (!buffer) buffer = std::make_unique_for_overwrite<char[]>(size_t(kChunk));
                n = pread(in, buffer.get(), want, pos);
                if (n < 0 && errno == EINTR) continue;
                if (n < 0) return errno;
                if (n == 0) return 0;  // shorter than it was
                for (ssize_t done = 0; done < n;) {
                    const ssize_t w = pwrite(out, buffer.get() + done, size_t(n - done), pos + done);
                    if (w < 0 && errno == EINTR) continue;
                    if (w <= 0) return writeFailed(w < 0 ? errno : ENOSPC);
                    done += w;
                }
            }
            if (other) {
                // Write out as we go: otherwise the progress shows the memory filling
                // up, and then waits for minutes at a slow stick.
                if (sync_file_range(out, pos, n, SYNC_FILE_RANGE_WRITE) != 0 && (errno == EIO || errno == ENOSPC)) return writeFailed(errno);
                if (pos - from >= 2 * kChunk &&
                    sync_file_range(out, pos - 2 * kChunk, kChunk, SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER) != 0 &&
                    (errno == EIO || errno == ENOSPC))
                    return writeFailed(errno);
            }
            pos += n;
            c_.progress.bytes += n;
            step();
        }
        return 0;
    }
    int writeFailed(int err) {
        writing_ = true;
        return err;
    }

    int copyContent(int in, int out, const struct stat& st, bool other) {
        if (!other && ioctl(out, FICLONE, in) == 0) {  // shares the blocks where the disk can
            c_.progress.bytes += std::min<qint64>(st.st_size, qint64(st.st_blocks) * 512);
            step();
            return 0;
        }
        if (qint64(st.st_blocks) * 512 >= st.st_size) return copyRange(in, out, 0, st.st_size > 0 ? qint64(st.st_size) : kUnsized, other);
        // With holes, like the disk of a virtual machine: the holes stay holes.
        for (off_t at = 0; at < st.st_size;) {
            const off_t data = lseek(in, at, SEEK_DATA);
            if (data < 0 && errno == ENXIO) break;
            if (data < 0) return copyRange(in, out, at, st.st_size, other);
            const off_t hole = lseek(in, data, SEEK_HOLE);
            if (const int err = copyRange(in, out, data, hole < 0 ? st.st_size : hole, other)) return err;
            at = hole < 0 ? st.st_size : hole;
        }
        return ftruncate(out, st.st_size) == 0 ? 0 : writeFailed(errno);
    }

    // Not every disk can keep these, and that is no reason to fail.
    void copyFacts(int in, int out, const struct stat& st) {
        mode_t mode = st.st_mode & 0777;
        if (moving() && fchown(out, st.st_uid, st.st_gid) == 0) mode = st.st_mode & 07777;
        core::copyAttributes(in, out);
        fchmod(out, mode);
        const timespec times[] = {st.st_atim, st.st_mtim};
        futimens(out, times);
    }

    static void copyTimes(int dir, const QByteArray& name, const struct stat& st) {
        const timespec times[] = {st.st_atim, st.st_mtim};
        utimensat(dir, name.constData(), times, AT_SYMLINK_NOFOLLOW);
    }

    // ---- copying one thing and all in it to a name that is free

    bool copyTree(int sdir, const QByteArray& sname, const QByteArray& path, int ddir, const QByteArray& dname, bool other,
                  QHash<quint64, Seen>* seen) {
        if (halted()) return false;
        struct stat st;
        if (const int err = statAt(sdir, sname, st)) return fail(path, err);
        c_.progress.setCurrent(path);
        const auto keepNote = [&](const struct stat& s) {
            if (seen) seen->insert(s.st_ino, {s.st_size, mtimeOf(s)});
        };
        bool whole = true;
        if (S_ISDIR(st.st_mode)) {
            const Fd in = openDir(sdir, sname);
            if (!in.ok()) return fail(path, errno);
            QList<QByteArray> names;
            if (const int err = listNames(in, names)) return fail(path, err);
            if (mkdirat(ddir, dname.constData(), 0700) != 0) return fail(path, errno, true);
            const Fd out = openDir(ddir, dname);
            if (!out.ok()) return fail(path, errno, true);
            for (const QByteArray& n : std::as_const(names)) {
                whole &= copyTree(in, n, joinPath(path, n), out, n, other, seen);
                if (halted()) return false;
            }
            copyFacts(in, out, st);
        } else if (S_ISREG(st.st_mode)) {
            // Not blocking, in case it was changed for a pipe just now.
            const Fd in(openat(sdir, sname.constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
            if (!in.ok()) return fail(path, errno);
            if (fstat(in, &st) != 0 || !S_ISREG(st.st_mode)) return fail(path, EINVAL);
            Fd out(openat(ddir, dname.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
            if (!out.ok()) return fail(path, errno, true);
            writing_ = false;
            int err = copyContent(in, out, st, other);
            if (!err) {
                copyFacts(in, out, st);
                if (other && slowSync_ && fsync(out) != 0) err = writeFailed(errno);
                if (const int e = out.close(); !err && e) err = writeFailed(e);
            }
            if (err == ECANCELED) return false;
            if (err) return fail(path, err, writing_);
            struct stat now;
            if (seen && (fstat(in, &now) != 0 || now.st_size != st.st_size || mtimeOf(now) != mtimeOf(st))) {
                fail(path, tr("It changed while it was being moved, so it stays where it was"));
                return false;
            }
            keepNote(st);
            ++copiedFiles_;
        } else if (S_ISLNK(st.st_mode)) {
            QByteArray to(PATH_MAX, '\0');
            const ssize_t n = readlinkat(sdir, sname.constData(), to.data(), size_t(to.size()));
            if (n < 0) return fail(path, errno);
            to.truncate(n);
            if (symlinkat(to.constData(), ddir, dname.constData()) != 0) {
                if (errno != EPERM && errno != EOPNOTSUPP) return fail(path, errno, true);
                fail(path, tr("This disk cannot store links"));
                return false;
            }
            copyTimes(ddir, dname, st);
            keepNote(st);
        } else if (S_ISFIFO(st.st_mode)) {
            if (mkfifoat(ddir, dname.constData(), st.st_mode & 0777) != 0) return fail(path, errno, true);
            copyTimes(ddir, dname, st);
            keepNote(st);
        } else {
            fail(path, tr("Sockets and devices cannot be copied"));
            return false;
        }
        ++c_.progress.items;
        step();
        return whole;
    }

    // ---- copying and moving

    Answer ask(const QByteArray& source, const struct stat& s, const QByteArray& target, const struct stat& t) {
        const bool folders = S_ISDIR(s.st_mode) && S_ISDIR(t.st_mode);
        std::optional<Answer>& kept = kept_[folders];
        if (kept) return *kept;
        if (!c_.ask) return {Answer::Skip, false};
        Answer a = c_.ask({source, target, bool(S_ISDIR(s.st_mode)), bool(S_ISDIR(t.st_mode)), s.st_size, t.st_size, mtimeOf(s), mtimeOf(t)});
        if (a.choice == Answer::Merge && !folders) a.choice = Answer::Skip;
        if (a.forAll && a.choice != Answer::Cancel) kept = a;
        return a;
    }

    void transferAll() {
        const Fd target = openDir(AT_FDCWD, q_.target, true);
        struct stat t, s;
        if (!target.ok() || fstat(target, &t) != 0) {
            fail(q_.target, errno);
            return;
        }
        struct statfs fs;
        slowSync_ = fstatfs(target, &fs) == 0 && fs.f_type == FUSE_SUPER_MAGIC;  // syncfs() does nothing there
        c_.progress.counting = true;
        qint64 needed = 0;
        for (const QByteArray& path : q_.sources) {
            if (statAt(AT_FDCWD, path, s) != 0) continue;
            qint64 items = 0, bytes = 0;
            if (q_.kind == OpKind::Copy || s.st_dev != t.st_dev) count(AT_FDCWD, path, items, bytes);
            else items = 1;  // a rename
            if (s.st_dev != t.st_dev) needed += bytes;
            addTotals(items, bytes);
        }
        c_.progress.counting = false;
        struct statvfs v;
        if (needed > 0 && fstatvfs(target, &v) == 0 && v.f_blocks > 0) {
            const qint64 room = qint64(v.f_bavail) * qint64(v.f_frsize);
            if (needed > room) {
                fail(q_.target, tr("Not enough space: %1 needed, %2 free").arg(formatSize(needed), formatSize(room)));
                return;
            }
        }
        for (const QByteArray& path : q_.sources) {
            if (halted()) break;
            const bool moved = transfer(path, target, q_.target) && q_.kind == OpKind::Move;
            if (const QByteArray note = moved && !(unproven_.size() && unproven_.last().path == path) ? trashNote(path) : QByteArray(); !note.isEmpty()) unlink(note.constData());
        }
        // Without this "done" would only mean that the memory has it.
        if (q_.kind == OpKind::Copy && needed > 0 && !out_.changes.isEmpty() && unproven_.isEmpty()) flush(target, q_.target);
    }

    bool flush(int dir, const QByteArray& path) {
        c_.progress.finishing = true;
        const int err = syncfs(dir) == 0 ? 0 : errno;
        c_.progress.finishing = false;
        return err == 0 || err == ENOSYS || fail(path, err, true);
    }

    // ---- to a server
    // What is copied there first only lies with rclone. So originals, and what was
    // replaced, stay until the server has everything, and that is waited for once.

    struct Unproven {
        QByteArray path, folder, name;  // from, and to where
        QByteArray aside;               // what it replaces, under a hidden name
        QHash<quint64, Seen> seen;      // of a move
        int files;
        bool moving;
    };

    void settleSent() {
        if (unproven_.isEmpty()) return;
        QList<Sent> what;
        for (const Unproven& u : std::as_const(unproven_)) what.append({joinPath(u.folder, u.name), u.files});
        QString error;
        c_.progress.finishing = true;
        const bool sent = waitSent(what, [this] { return bool(c_.stop); }, error);
        c_.progress.finishing = false;
        if (!error.isEmpty()) fail(unproven_[0].path, error);
        for (const Unproven& u : std::as_const(unproven_)) {
            const Fd dir = openDir(AT_FDCWD, u.folder, true);
            const QByteArray to = joinPath(u.folder, u.name);
            if (!sent) {
                // As if nothing had happened.
                removeTree(dir, u.name, to, false, false);
                if (!u.aside.isEmpty()) renameNew(dir, u.aside, dir, u.name);
                continue;
            }
            if (!u.aside.isEmpty()) removeTree(dir, u.aside, u.aside, false, false);
            if (u.moving) removeOriginal(u.path, to, u.seen);
            else out_.changes.append({OpChange::Copied, u.path, to, {}});
        }
        if (sent)
            for (const QByteArray& folder : std::as_const(emptied_)) rmdir(folder.constData());  // stays if something is in it
    }

    bool removeOriginal(const QByteArray& path, const QByteArray& to, const QHash<quint64, Seen>& seen) {
        const QByteArray note = trashNote(path);
        const int left = removeTree(AT_FDCWD, path, path, false, false, &seen);
        out_.changes.append({left ? OpChange::Copied : OpChange::Moved, path, to, {}});
        if (left == ESTALE || left == ENOTEMPTY)
            fail(path, tr("Something in it changed while it was being moved. The changed files stay where they were"));
        else if (left) fail(path, tr("It was copied, but the original could not be removed: %1").arg(opErrorText(left)));
        else if (!note.isEmpty()) unlink(note.constData());
        return !left;
    }
    static QByteArray whereIs(int dir) {
        char path[PATH_MAX];
        const ssize_t n = readlink(("/proc/self/fd/" + QByteArray::number(dir)).constData(), path, sizeof path);
        return n > 0 ? QByteArray(path, n) : QByteArray();
    }
    static bool onNet(int dir) { return storageOf(whereIs(dir)) == Storage::Net; }

    // True if nothing is left to do about this one at its old place.
    bool transfer(const QByteArray& path, int ddir, const QByteArray& dpath, const QByteArray& as = {}) {
        const bool moving = this->moving();
        struct stat s, d, t;
        if (const int err = statAt(AT_FDCWD, path, s)) return fail(path, err);
        if (fstat(ddir, &d) != 0) return fail(path, errno);
        const bool dir = S_ISDIR(s.st_mode);
        if (dir && isInside(ddir, s)) {
            fail(path, tr("A folder cannot be put into itself"));
            return false;
        }
        QByteArray name = as.isEmpty() ? baseName(path) : as;
        const Fd parent = openDir(AT_FDCWD, parentPath(path), true);
        struct stat p;
        if (parent.ok() && fstat(parent, &p) == 0 && p.st_dev == d.st_dev && p.st_ino == d.st_ino && name == baseName(path)) {
            if (moving) return true;  // it is there already
            name = freeName(ddir, name, dir);
        }

        bool replace = false;
        if (statAt(ddir, name, t) == 0) {
            const Answer a = ask(path, s, joinPath(dpath, name), t);
            if (c_.stop) return false;
            switch (a.choice) {
                case Answer::Cancel: c_.stop = true; return false;
                case Answer::Skip: {
                    qint64 items = 0, bytes = 0;
                    if (moving && s.st_dev == d.st_dev) items = 1;
                    else count(AT_FDCWD, path, items, bytes);
                    addTotals(-items, -bytes);
                    return false;
                }
                case Answer::Merge: return merge(path, ddir, name, joinPath(dpath, name));
                case Answer::KeepBoth: name = freeName(ddir, name, dir); break;
                case Answer::Replace:
                    if (S_ISDIR(t.st_mode) && parent.ok() && isInside(parent, t)) {
                        fail(path, tr("It is inside the folder it would replace"));
                        return false;
                    }
                    replace = true;
                    break;
            }
        }

        // Ready under a temporary name first.
        const QByteArray temp = tempName();
        QHash<quint64, Seen> seen;
        bool copied = !moving;
        if (moving) {
            c_.progress.setCurrent(path);
            // One step where that is possible: no moment at which it has neither name.
            int err = renameNew(AT_FDCWD, path, ddir, replace ? temp : name);
            for (int i = 0; !replace && err == EEXIST && i < kNameTries; ++i) {
                name = freeName(ddir, name, dir);
                err = renameNew(AT_FDCWD, path, ddir, name);
            }
            if (!err && !replace) return moved(path, joinPath(dpath, name));
            if (err == EXDEV) {
                copied = true;
                qint64 items = 0, bytes = 0;
                if (!count(AT_FDCWD, path, items, bytes)) return fail(path, EBUSY);
                if (s.st_dev == d.st_dev || q_.kind != OpKind::Move) addTotals(items - 1, bytes);  // not foreseen
            } else if (err) return fail(path, err, err == EROFS);
        }
        const auto undo = [&] {
            if (copied) removeTree(ddir, temp, temp, false, false);
            else renameNew(ddir, temp, AT_FDCWD, path);
        };
        if (copied) {
            copiedFiles_ = 0;
            const bool whole = copyTree(AT_FDCWD, path, path, ddir, temp, s.st_dev != d.st_dev, moving ? &seen : nullptr);
            // A folder with an unreadable file in it is copied without that file, but not moved.
            if (halted() || (!whole && (moving || !dir)) || statAt(ddir, temp, t) != 0 || (moving && !onNet(ddir) && !flush(ddir, path))) {
                undo();
                return false;
            }
        }
        core::Trashed old;
        QByteArray aside;  // the one to be replaced, where there is no trash
        if (replace) {
            const QByteArray existing = joinPath(dpath, name);
            int err = moveToTrash(existing, old);
            if (err == ENOTSUP && storageOf(whereIs(ddir)) != Storage::Disk) {
                aside = tempName();
                err = renameNew(ddir, name, ddir, aside);
                if (err) aside.clear();
            } else if (!err) out_.changes.append({OpChange::Trashed, existing, old.file, old.info});
            if (err && err != ENOENT) {
                undo();
                return fail(existing, err);
            }
        }
        int err = renameNew(ddir, temp, ddir, name);
        // Somebody took the name a moment ago: nobody loses anything.
        for (int i = 0; err == EEXIST && i < kNameTries; ++i) {
            name = freeName(ddir, name, dir);
            err = renameNew(ddir, temp, ddir, name);
        }
        const QByteArray to = joinPath(dpath, name);
        if (err) {
            undo();
            if (!old.file.isEmpty() && renameNew(AT_FDCWD, old.file, ddir, name) == 0) {
                unlink(old.info.constData());
                out_.changes.removeLast();
            }
            if (!aside.isEmpty()) renameNew(ddir, aside, ddir, name);
            return fail(to, err, true);
        }
        if (copied && onNet(ddir)) {
            unproven_.append({path, whereIs(ddir), name, aside, seen, dir ? copiedFiles_ : -1, moving});
            return true;
        }
        if (!aside.isEmpty()) removeTree(ddir, aside, aside, false, false);
        if (!copied) return moved(path, to);
        if (!moving) {
            out_.changes.append({OpChange::Copied, path, to, {}});
            return true;
        }
        fsync(ddir);
        if (c_.step) c_.step();
        return removeOriginal(path, to, seen);
    }

    bool moved(const QByteArray& from, const QByteArray& to) {
        ++c_.progress.items;
        out_.changes.append({OpChange::Moved, from, to, {}});
        step();
        return true;
    }

    bool merge(const QByteArray& path, int ddir, const QByteArray& name, const QByteArray& to) {
        const Fd from = openDir(AT_FDCWD, path), into = openDir(ddir, name);
        if (!from.ok()) return fail(path, errno);
        if (!into.ok()) return fail(to, errno);
        QList<QByteArray> names;
        if (const int err = listNames(from, names)) return fail(path, err);
        bool all = true;
        for (const QByteArray& n : std::as_const(names)) {
            if (halted()) return false;
            all &= transfer(joinPath(path, n), into, to);
        }
        ++c_.progress.items;
        if (moving() && all && !halted()) {
            if (onNet(into)) emptied_.append(path);
            else rmdir(path.constData());  // stays if something new is in it
        }
        return all;
    }

    // ---- the quick ones

    void renameOne() {
        const QByteArray path = q_.sources.value(0), name = q_.target;
        if (name.isEmpty() || name == "." || name == ".." || name.contains('/') || name.contains('\0')) {
            fail(path, tr("A name cannot be empty or contain “/”"));
            return;
        }
        if (name == baseName(path)) return;
        const Fd dir = openDir(AT_FDCWD, parentPath(path), true);
        if (!dir.ok()) {
            fail(path, errno);
            return;
        }
        const QByteArray old = baseName(path);
        int err = renameNew(dir, old, dir, name);
        struct stat a, b;
        if (err == EEXIST && QString::fromUtf8(old).compare(QString::fromUtf8(name), Qt::CaseInsensitive) == 0 && statAt(dir, old, a) == 0 &&
            statAt(dir, name, b) == 0 && a.st_ino == b.st_ino && a.st_dev == b.st_dev) {
            // Only the case differs on a disk that does not tell the two apart.
            const QByteArray temp = tempName();
            err = renameNew(dir, old, dir, temp);
            if (!err && (err = renameNew(dir, temp, dir, name))) renameNew(dir, temp, dir, old);
        }
        if (err) fail(path, err);
        else out_.changes.append({OpChange::Moved, path, joinPath(parentPath(path), name), {}});
    }

    void newFolder() {
        QByteArray path = q_.target;
        for (int n = 2; mkdir(path.constData(), 0777) != 0; ++n) {
            if (errno != EEXIST) return void(fail(path, errno));
            path = joinPath(parentPath(q_.target), numberedName(baseName(q_.target), true, n));
        }
        out_.changes.append({OpChange::Created, {}, path, {}});
    }

    void trashAll() {
        addTotals(q_.sources.size(), 0);
        for (const QByteArray& path : q_.sources) {
            if (halted()) return;
            c_.progress.setCurrent(path);
            Trashed t;
            if (const int err = moveToTrash(path, t)) {
                if (err == EINVAL) fail(path, tr("The trash is inside this folder"));
                else fail(path, err);
            } else out_.changes.append({OpChange::Trashed, path, t.file, t.info});
            ++c_.progress.items;
            step();
        }
    }

    // ---- archives

    ArchiveJob archiveJob(const QByteArray& whole) {
        const auto of = [whole](const QByteArray& path) { return path.isEmpty() ? whole : path; };
        return {c_.progress, [this] { return halted(); },
                [this, of](const QByteArray& path, const QString& text) { fail(of(path), text); },
                [this, of](const QByteArray& path, int err) { fail(of(path), err, true); }, [this] { step(); },
                QSet<QByteArray>(q_.members.begin(), q_.members.end())};
    }

    // Gives the finished thing its name, with a number if that is taken.
    int settle(int dir, int fromDir, const QByteArray& from, const QByteArray& name, bool isDir, QByteArray& taken) {
        taken = name;
        for (int n = 2;; ++n) {
            const int err = renameNew(fromDir, from, dir, taken);
            if (err != EEXIST || n > kNameTries) return err;
            taken = numberedName(name, isDir, n);
        }
    }

    // Only the requested roots leave the staging directory. In particular a link
    // cannot redirect a lookup of a nested member outside that directory.
    void publishMembers(int dir, int inside, const QByteArray& folder) {
        for (const QByteArray& path : q_.members) {
            if (halted()) return;
            Fd parent = openDir(inside, ".");
            const QByteArray name = baseName(path);
            if (path.contains('/')) {
                for (const auto& part : parentPath(path).split('/')) {
                    if (!parent.ok()) break;
                    parent = openDir(parent, part);
                }
            }
            struct stat st;
            if (!parent.ok() || statAt(parent, name, st) != 0) {
                fail(path, tr("This item could not be extracted"));
                continue;
            }
            if (q_.temporary) {
                if (!S_ISREG(st.st_mode) || st.st_nlink != 1) {
                    fail(path, tr("Only regular files can be opened from an archive"));
                    continue;
                }
                if (fchmodat(parent, name.constData(), 0400, AT_SYMLINK_NOFOLLOW) != 0) {
                    fail(path, errno);
                    continue;
                }
            }
            QByteArray taken;
            if (const int err = settle(dir, parent, name, name, S_ISDIR(st.st_mode), taken)) fail(path, err, true);
            else out_.changes.append({OpChange::Created, {}, joinPath(folder, taken), {}});
        }
    }

    void extractAll() {
        for (const QByteArray& member : q_.members)
            if (member.isEmpty() || member.contains('\0') || cleanArchiveName(member) != member)
                return fail(member, tr("Invalid path in archive"));
        if (q_.temporary && (q_.target.isEmpty() || q_.members.size() != 1 || q_.sources.size() != 1))
            return fail({}, tr("Choose one file to open"));
        QSet<QByteArray> done;  // several parts of one archive
        for (const QByteArray& source : q_.sources) {
            if (halted()) return;
            const QByteArray path = firstVolume(source);
            if (done.contains(path)) continue;
            done.insert(path);
            const QByteArray folder = q_.target.isEmpty() ? parentPath(path) : q_.target, temp = tempName();
            const Fd dir = openDir(AT_FDCWD, folder, true);
            if (!dir.ok() || mkdirat(dir, temp.constData(), q_.members.isEmpty() ? 0777 : 0700) != 0) {
                fail(path, errno, true);
                continue;
            }
            const auto tidy = [&] { removeTree(dir, temp, joinPath(folder, temp), false, false); };
            const Fd inside = openDir(dir, temp);
            const Unpacked how = inside.ok() ? unpackArchive(path, inside, q_.password, archiveJob(path)) : Unpacked::Broken;
            QList<QByteArray> names;
            if (!inside.ok()) fail(path, errno, true);
            if (how == Unpacked::Done && !q_.members.isEmpty()) {
                publishMembers(dir, inside, folder);
                tidy();
                continue;
            }
            if (how == Unpacked::Done)
                if (const int err = listNames(inside, names)) fail(path, err);
            if (how == Unpacked::Locked) out_.locked.append(path);
            else if (how == Unpacked::NotAnArchive) fail(path, tr("This archive is damaged or of an unknown kind"));
            else if (how == Unpacked::Done && names.isEmpty() && out_.errorCount == 0) fail(path, tr("There is nothing in this archive"));
            if (names.isEmpty()) {
                tidy();
                continue;
            }
            // One thing comes out as itself, several in a folder called like the archive.
            const bool one = names.size() == 1;
            struct stat st;
            const bool isDir = !one || (statAt(inside, names[0], st) == 0 && S_ISDIR(st.st_mode));
            QByteArray name;
            const int err = settle(dir, one ? int(inside) : int(dir), one ? names[0] : temp, one ? names[0] : archiveStem(baseName(path)), isDir, name);
            if (err) fail(path, err, true);
            else out_.changes.append({OpChange::Created, {}, joinPath(folder, name), {}});
            if (err || one) tidy();
        }
    }

    void compress() {
        // What lies inside something that is packed anyway comes along with it.
        QList<PackItem> items;
        QSet<QByteArray> names;
        c_.progress.counting = true;
        for (const QByteArray& path : q_.sources) {
            if (std::ranges::any_of(q_.sources, [&](const QByteArray& other) { return path.startsWith(other + '/'); })) continue;
            QByteArray name = baseName(path);
            for (int n = 2; names.contains(name); ++n) name = numberedName(baseName(path), false, n);
            names.insert(name);
            items.append({path, name});
            qint64 things = 0, bytes = 0;
            count(AT_FDCWD, path, things, bytes);
            addTotals(things, bytes);
        }
        c_.progress.counting = false;
        const QByteArray folder = parentPath(q_.target), temp = tempName();
        const Fd dir = openDir(AT_FDCWD, folder, true);
        const QByteArray wanted = baseName(q_.target);
        if (needsTool(wanted)) {
            // These write files of their own beside it, so they get a folder.
            if (!dir.ok() || mkdirat(dir, temp.constData(), 0777) != 0) return void(fail(q_.target, errno, true));
            const Fd inside = openDir(dir, temp);
            const QByteArray made = wanted.endsWith(".rar") ? "a.rar" : "a.7z";
            QByteArray name;
            if (inside.ok() && packWithTool(items, inside, made, q_.password, archiveJob(q_.target))) {
                if (const int err = settle(dir, inside, made, wanted, false, name)) fail(q_.target, err, true);
                else out_.changes.append({OpChange::Created, {}, joinPath(folder, name), {}});
            }
            removeTree(dir, temp, joinPath(folder, temp), false, false);
            return;
        }
        Fd out(dir.ok() ? openat(dir, temp.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666) : -1);
        if (!out.ok()) return void(fail(q_.target, errno, true));
        const bool whole = packArchive(items, out, wanted, q_.password, archiveJob(q_.target));
        int err = out.close();
        if (whole) c_.progress.bytes = c_.progress.totalBytes.load();  // also what was left out
        QByteArray name;
        // With nothing in it there is no point.
        if (whole && !err && c_.progress.items > 0) err = settle(dir, dir, temp, wanted, false, name);
        if (err) fail(q_.target, err, true);
        if (name.isEmpty() || err) unlinkat(dir, temp.constData(), 0);
        else out_.changes.append({OpChange::Created, {}, joinPath(folder, name), {}});
    }

    void putBackAll() {
        addTotals(q_.sources.size(), 0);
        for (const QByteArray& path : q_.sources) {
            if (halted()) return;
            const QByteArray origin = trashOrigin(path);
            if (origin.isEmpty()) fail(path, tr("It is not known where this was"));
            else putBack(path, origin, trashNote(path));
        }
    }

    // From the last change to the first: what was replaced finds its place free again.
    void undoAll() {
        addTotals(q_.changes.size(), 0);
        for (auto c = q_.changes.crbegin(); c != q_.changes.crend() && !halted(); ++c) {
            if (c->what == OpChange::Deleted) continue;
            if (c->what == OpChange::Moved || c->what == OpChange::Trashed) {
                putBack(c->to, c->from, c->info);
                continue;
            }
            Trashed t;
            c_.progress.setCurrent(c->to);
            const int err = moveToTrash(c->to, t);
            if (!err) out_.changes.append({OpChange::Trashed, c->to, t.file, t.info});
            else if (err != ENOENT) fail(c->to, err);
            ++c_.progress.items;
            step();
        }
    }

    void putBack(const QByteArray& file, const QByteArray& original, const QByteArray& note) {
        const QByteArray dpath = parentPath(original);
        for (QList<QByteArray> missing{dpath}; !missing.isEmpty();) {
            if (mkdir(missing.last().constData(), 0777) == 0 || errno == EEXIST) missing.removeLast();
            else if (errno == ENOENT && missing.last() != "/") missing.append(parentPath(missing.last()));
            else return void(fail(original, errno));
        }
        const Fd dir = openDir(AT_FDCWD, dpath, true);
        if (!dir.ok()) return void(fail(original, errno));
        if (transfer(file, dir, dpath, baseName(original)) && !note.isEmpty()) unlink(note.constData());
    }

    const OpRequest& q_;
    const OpContext& c_;
    OpResult out_;
    std::optional<Answer> kept_[2];
    QByteArray failedPath_;  // the first that removeTree() could not remove
    bool fatal_ = false;
    bool writing_ = false;  // the last error came from the target
    bool slowSync_ = false;
    int copiedFiles_ = 0;
    QList<Unproven> unproven_;
    QList<QByteArray> emptied_;  // folders whose files all go to a server
};

}  // namespace

OpResult runOp(const OpRequest& request, const OpContext& context) {
    if (request.kind != OpKind::Extract || !request.temporary) return Worker(request, context).run();

    // A private, short-lived copy, never written beside the archive or put in the undo history.
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    auto dir = runtime.isEmpty() ? nullptr : std::make_shared<QTemporaryDir>(runtime + QStringLiteral("/filer-open-XXXXXX"));
    OpResult result;
    if (!dir || !dir->isValid()) {
        result.errorCount = 1;
        result.errors.append({request.sources.value(0), tr("Could not make a temporary folder")});
        return result;
    }
    OpRequest local = request;
    local.target = QFile::encodeName(dir->path());
    result = Worker(local, context).run();
    if (!result.cancelled && !result.errorCount && !result.changes.isEmpty()) result.temporary = std::move(dir);
    else result.changes.clear();
    return result;
}

}  // namespace core
