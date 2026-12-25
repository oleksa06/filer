#include "core/trash.h"

#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QDateTime>
#include <QStandardPaths>
#include <QFile>
#include <cerrno>

#include "core/entry.h"
#include "core/fsutil.h"
#include "core/mounts.h"

namespace core {

namespace {

constexpr int kSuffix = 40;  // room for a number and ".trashinfo"

struct Disk {
    quint64 mount = 0;
    unsigned major = 0, minor = 0;
    bool operator==(const Disk&) const = default;
};

// A file can only be renamed within one file system and one mount of it.
bool diskOf(const QByteArray& path, Disk& out) {
    struct statx st;
    if (statx(AT_FDCWD, path.constData(), AT_SYMLINK_NOFOLLOW, STATX_TYPE | STATX_MNT_ID, &st) != 0) return false;
    out = {st.stx_mask & STATX_MNT_ID ? st.stx_mnt_id : 0, st.stx_dev_major, st.stx_dev_minor};
    return true;
}

bool makeDirs(const QByteArray& path) {
    if (mkdir(path.constData(), 0700) == 0 || errno == EEXIST) return true;
    if (errno != ENOENT || path == "/") return false;
    return makeDirs(parentPath(path)) && (mkdir(path.constData(), 0700) == 0 || errno == EEXIST);
}

// A folder of ours and not a link: others may write to the top of a shared disk.
bool isOwnDir(const QByteArray& path) {
    struct stat st;
    return lstat(path.constData(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == geteuid();
}

QByteArray trashOf(const QByteArray& top) {
    const QByteArray uid = QByteArray::number(geteuid());
    // One shared folder, prepared by the administrator.
    const QByteArray shared = joinPath(top, ".Trash");
    struct stat st;
    if (lstat(shared.constData(), &st) == 0 && S_ISDIR(st.st_mode) && (st.st_mode & S_ISVTX)) {
        const QByteArray own = joinPath(shared, uid);
        mkdir(own.constData(), 0700);
        if (isOwnDir(own)) return own;
    }
    const QByteArray own = joinPath(top, ".Trash-" + uid);
    if (mkdir(own.constData(), 0700) != 0 && errno != EEXIST) return {};
    return isOwnDir(own) ? own : QByteArray();
}

}  // namespace

static QByteArray homeTrashDir() {
    return QFile::encodeName(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)) + "/Trash";
}

QByteArray homeTrash() { return homeTrashDir() + "/files"; }

bool makeHomeTrash() { return makeDirs(homeTrash()) && makeDirs(homeTrashDir() + "/info"); }

QByteArray trashAround(const QByteArray& path) {
    const QByteArray slashed = path + '/', home = homeTrash();
    if (slashed.startsWith(home + '/')) return home;
    const QByteArray uid = QByteArray::number(geteuid());
    for (const QByteArray& dir : {"/.Trash-" + uid + "/files", "/.Trash/" + uid + "/files"})
        if (const auto at = slashed.indexOf(dir + '/'); at >= 0) return path.left(at + dir.size());
    return {};
}

QByteArray trashNote(const QByteArray& file) {
    const QByteArray dir = parentPath(file);
    if (dir != trashAround(file)) return {};
    return joinPath(parentPath(dir), "info/" + baseName(file) + ".trashinfo");
}

QByteArray trashOrigin(const QByteArray& file) {
    const Fd fd(open(trashNote(file).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
    char text[4 * PATH_MAX];
    const ssize_t n = fd.ok() ? read(fd, text, sizeof text) : 0;
    if (n <= 0) return {};
    for (const QByteArray& line : QByteArray(text, n).split('\n')) {
        if (!line.startsWith("Path=")) continue;
        const QByteArray path = QByteArray::fromPercentEncoding(line.mid(5));
        if (path.isEmpty() || path.contains('\0') || ('/' + path + '/').contains("/../")) return {};
        if (path.startsWith('/')) return cleanPath(path);
        // Relative to the top of its disk: above ".Trash-1000", or above ".Trash/1000".
        const QByteArray trash = parentPath(parentPath(file)), top = parentPath(trash);
        return cleanPath(joinPath(baseName(top) == ".Trash" ? parentPath(top) : top, path));
    }
    return {};
}

int moveToTrash(const QByteArray& path, Trashed& out) {
    char real[PATH_MAX];
    if (!realpath(parentPath(path).constData(), real)) return errno;
    const QByteArray full = joinPath(real, baseName(path));
    if (storageOf(full) != Storage::Disk) return ENOTSUP;  // a server or a phone: nobody would find it there
    Disk disk, other;
    if (!diskOf(full, disk)) return errno;

    QByteArray trash = homeTrashDir();
    QByteArray noted = full;
    if (!makeDirs(trash + "/files") || !diskOf(trash + "/files", other) || !(other == disk)) {
        QByteArray top = real;
        if (!diskOf(top, other) || !(other == disk)) return EBUSY;  // a disk is mounted right here
        for (QByteArray up = parentPath(top); top != "/" && diskOf(up, other) && other == disk; up = parentPath(top)) top = up;
        trash = trashOf(top);
        if (trash.isEmpty()) return ENOTSUP;
        noted = full.sliced(joinPath(top, {}).size());
    }
    const Fd files = (makeDirs(trash + "/files"), openDir(AT_FDCWD, trash + "/files", true));
    const Fd infos = (makeDirs(trash + "/info"), openDir(AT_FDCWD, trash + "/info", true));
    if (!files.ok() || !infos.ok()) return ENOTSUP;

    struct stat st;
    const bool dir = lstat(full.constData(), &st) == 0 && S_ISDIR(st.st_mode);
    const QByteArray note = "[Trash Info]\nPath=" + noted.toPercentEncoding("/") + "\nDeletionDate=" +
                            QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss")).toLatin1() + '\n';
    QByteArray base = baseName(full);
    if (base.size() > NAME_MAX - kSuffix) base.truncate(NAME_MAX - kSuffix);
    for (int n = 1;; ++n) {
        // The note reserves the name, so two programs cannot pick the same one.
        const QByteArray name = n == 1 ? base : numberedName(base, dir, n), info = name + ".trashinfo";
        Fd f(openat(infos, info.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
        if (!f.ok()) {
            if (errno == EEXIST) continue;
            return errno;
        }
        int err = write(f, note.constData(), size_t(note.size())) == note.size() ? 0 : errno ? errno : ENOSPC;
        if (!err) err = f.close();
        if (!err) err = renameNew(AT_FDCWD, full, files, name);
        if (!err) {
            out = {full, trash + "/files/" + name, trash + "/info/" + info};
            return 0;
        }
        unlinkat(infos, info.constData(), 0);
        if (err != EEXIST) return err;
    }
}

}  // namespace core
