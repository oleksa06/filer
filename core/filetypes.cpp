#include "core/filetypes.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QMimeType>
#include <algorithm>

#include "core/entry.h"

namespace core {

static QString tr(const char* s) { return QCoreApplication::translate("core", s); }

QString sniffMime(const QByteArray& path) {
    struct stat st;
    if (stat(path.constData(), &st) != 0) return QStringLiteral("application/octet-stream");
    if (S_ISDIR(st.st_mode)) return QStringLiteral("inode/directory");
    QByteArray head;
    // Never opens a pipe or a device: that could block or have side effects.
    if (S_ISREG(st.st_mode)) {
        const int fd = open(path.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (fd >= 0) {
            head.resize(16384);
            head.resize(std::max<ssize_t>(0, read(fd, head.data(), size_t(head.size()))));
            close(fd);
        }
    }
    return QMimeDatabase().mimeTypeForFileNameAndData(displayName(baseName(path)), head).name();
}

TypeInfo FileTypes::lookup(const QString& name, mode_t mode, bool brokenLink) {
    if (brokenLink)
        return {QStringLiteral("inode/symlink"), tr("Broken link"),
                QStringLiteral("inode-symlink,emblem-symbolic-link,text-x-generic")};
    switch (mode & S_IFMT) {
        case S_IFDIR: return {QStringLiteral("inode/directory"), tr("Folder"), QStringLiteral("folder")};
        case S_IFIFO: return {QStringLiteral("inode/fifo"), tr("Pipe"), QStringLiteral("inode-fifo,text-x-generic")};
        case S_IFSOCK:
            return {QStringLiteral("inode/socket"), tr("Socket"), QStringLiteral("inode-socket,text-x-generic")};
        case S_IFCHR:
        case S_IFBLK:
            return {QStringLiteral("inode/blockdevice"), tr("Device"),
                    QStringLiteral("inode-blockdevice,text-x-generic")};
        default: return byName(name);
    }
}

TypeInfo FileTypes::byName(const QString& name) {
    // Names like "Makefile" or "a.tar.gz" have rules of their own, so only
    // names with exactly one dot share a cache slot.
    const auto dot = name.lastIndexOf(u'.');
    const bool cacheable = dot > 0 && name.indexOf(u'.') == dot;
    const QString key = cacheable ? name.mid(dot) : name;
    if (const auto it = bySuffix_.constFind(key); it != bySuffix_.cend()) return *it;

    const QMimeType t = db_.mimeTypeForFile(name, QMimeDatabase::MatchExtension);
    const TypeInfo info = describe(t);
    bySuffix_.insert(key, info);
    return info;
}

TypeInfo FileTypes::describe(const QMimeType& t) {
    TypeInfo info;
    info.mime = t.name();
    info.kind = t.isDefault() ? tr("File") : t.comment();
    if (!info.kind.isEmpty()) info.kind[0] = info.kind[0].toUpper();
    info.iconName = t.iconName() + u',' + t.genericIconName() + QStringLiteral(",text-x-generic");
    return info;
}

}  // namespace core
