#include "core/fsutil.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/xattr.h>
#include <unistd.h>

#include <QRandomGenerator>
#include <cerrno>

namespace core {

constexpr int kNameMax = 255;

Fd::~Fd() {
    if (fd_ >= 0) ::close(fd_);
}

int Fd::close() {
    const int fd = std::exchange(fd_, -1);
    return fd < 0 || ::close(fd) == 0 || errno == EINTR ? 0 : errno;
}

Fd openDir(int dir, const QByteArray& name, bool follow) {
    return Fd(openat(dir, name.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | (follow ? 0 : O_NOFOLLOW)));
}

int listNames(int dirFd, QList<QByteArray>& out) {
    Fd own(openat(dirFd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (!own.ok()) return errno;
    DIR* d = fdopendir(dup(own));
    if (!d) return errno;
    int err = 0;
    for (;;) {
        errno = 0;
        const dirent* e = readdir(d);
        if (!e) {
            err = errno;
            break;
        }
        const QByteArray name(e->d_name);
        if (name != "." && name != "..") out.append(name);
    }
    closedir(d);
    return err;
}

int statAt(int dir, const QByteArray& name, struct stat& st) {
    return fstatat(dir, name.constData(), &st, AT_SYMLINK_NOFOLLOW) == 0 ? 0 : errno;
}

qint64 mtimeOf(const struct stat& st) { return qint64(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec; }

int renameNew(int fromDir, const QByteArray& from, int toDir, const QByteArray& to) {
    if (renameat2(fromDir, from.constData(), toDir, to.constData(), RENAME_NOREPLACE) == 0) return 0;
    if (errno != EINVAL && errno != ENOSYS && errno != EOPNOTSUPP) return errno;
    // A file system that does not know the flag. A hard link does not replace either.
    struct stat st;
    if (statAt(toDir, to, st) == 0) return EEXIST;
    if (const int err = statAt(fromDir, from, st)) return err;
    if (!S_ISDIR(st.st_mode)) {
        if (linkat(fromDir, from.constData(), toDir, to.constData(), 0) == 0)
            return unlinkat(fromDir, from.constData(), 0) == 0 ? 0 : errno;
        if (errno == EEXIST) return EEXIST;
    }
    return renameat(fromDir, from.constData(), toDir, to.constData()) == 0 ? 0 : errno;
}

QByteArray numberedName(const QByteArray& name, bool dir, int number) {
    QByteArray stem = name, end;
    if (!dir) {
        qsizetype dot = name.lastIndexOf('.');
        const qsizetype tar = name.lastIndexOf(".tar.");
        if (tar > 0 && tar + 4 == dot) dot = tar;
        if (dot > 0) stem = name.left(dot), end = name.mid(dot);
    }
    const QByteArray tail = ' ' + QByteArray::number(number) + end;
    if (stem.size() + tail.size() > kNameMax) {
        stem.truncate(std::max<qsizetype>(1, kNameMax - tail.size()));
        // Not in the middle of a character.
        while (stem.size() > 1 && (stem.back() & 0xC0) == 0x80) stem.chop(1);
        if (stem.size() > 1 && (stem.back() & 0x80)) stem.chop(1);
    }
    return stem + tail;
}

QByteArray freeName(int dirFd, const QByteArray& name, bool dir) {
    struct stat st;
    for (int n = 2;; ++n) {
        const QByteArray next = numberedName(name, dir, n);
        if (statAt(dirFd, next, st) != 0) return next;
    }
}

QByteArray tempName() { return ".filer-" + QByteArray::number(QRandomGenerator::system()->generate64(), 36) + ".part"; }

void copyAttributes(int in, int out) {
    const ssize_t size = flistxattr(in, nullptr, 0);
    if (size > 0) {
        QByteArray names(size, '\0');
        names.truncate(std::max<ssize_t>(0, flistxattr(in, names.data(), size_t(size))));
        for (const QByteArray& n : names.split('\0')) {
            if (n.isEmpty() || n.startsWith("security.") || n.startsWith("trusted.")) continue;
            const ssize_t len = fgetxattr(in, n.constData(), nullptr, 0);
            if (len < 0) continue;
            QByteArray value(len, '\0');
            if (fgetxattr(in, n.constData(), value.data(), size_t(len)) == len) fsetxattr(out, n.constData(), value.constData(), size_t(len), 0);
        }
    }
}

bool sameDisk(const QList<QByteArray>& paths, const QByteArray& folder) {
    struct stat to, st;
    if (stat(folder.constData(), &to) != 0) return false;
    for (const QByteArray& p : paths)
        if (lstat(p.constData(), &st) != 0 || st.st_dev != to.st_dev) return false;
    return true;
}

bool isInside(int dirFd, const struct stat& st) {
    Fd at(openat(dirFd, ".", O_PATH | O_DIRECTORY | O_CLOEXEC));
    struct stat here, up;
    if (!at.ok() || fstat(at, &here) != 0) return false;
    for (;;) {
        if (here.st_dev == st.st_dev && here.st_ino == st.st_ino) return true;
        Fd parent(openat(at, "..", O_PATH | O_DIRECTORY | O_CLOEXEC));
        if (!parent.ok() || fstat(parent, &up) != 0) return false;
        if (up.st_dev == here.st_dev && up.st_ino == here.st_ino) return false;  // the root
        at = std::move(parent);
        here = up;
    }
}

}  // namespace core
