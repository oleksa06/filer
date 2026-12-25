// Small pieces under the file operations. Everything returns errno values and
// never follows a link in the last part of a path.
#pragma once

#include <sys/stat.h>

#include <QByteArray>
#include <QList>
#include <utility>

namespace core {

class Fd {
public:
    explicit Fd(int fd = -1) : fd_(fd) {}
    Fd(Fd&& o) noexcept : fd_(std::exchange(o.fd_, -1)) {}
    Fd& operator=(Fd&& o) noexcept {
        std::swap(fd_, o.fd_);
        return *this;
    }
    ~Fd();
    operator int() const { return fd_; }
    bool ok() const { return fd_ >= 0; }
    int close();  // 0 or errno: network disks report failed writes here

private:
    int fd_;
};

Fd openDir(int dir, const QByteArray& name, bool follow = false);
int listNames(int dirFd, QList<QByteArray>& out);  // without "." and ".."
int statAt(int dir, const QByteArray& name, struct stat& st);
qint64 mtimeOf(const struct stat& st);

// A rename that never replaces anything: EEXIST instead.
int renameNew(int fromDir, const QByteArray& from, int toDir, const QByteArray& to);

// "photo 2.jpg", "folder 2": what a file is called when its name is taken.
QByteArray numberedName(const QByteArray& name, bool dir, int number);
QByteArray freeName(int dirFd, const QByteArray& name, bool dir);
QByteArray tempName();  // hidden, for what is not complete yet

void copyAttributes(int in, int out);  // the extended ones, as far as the disk keeps them

// Whether all of these can be moved into the folder without copying. Asks the disk.
bool sameDisk(const QList<QByteArray>& paths, const QByteArray& folder);
// True if `dirFd` is the folder `st` or lies somewhere inside it.
bool isInside(int dirFd, const struct stat& st);

}  // namespace core
