#include "core/entry.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <cerrno>
#include <cstring>

namespace core {

QString displayName(const QByteArray& name) {
    QString s = QString::fromUtf8(name);
    for (QChar& c : s) {
        const char16_t u = c.unicode();
        if (u < 0x20) c = QChar(char16_t(0x2400 + u));
        else if (u == 0x7f) c = QChar(u'\u2421');
        // Direction overrides can disguise an extension ("exe.txt").
        else if ((u >= 0x202a && u <= 0x202e) || (u >= 0x2066 && u <= 0x2069)) c = QChar(u'\ufffd');
        else if (u == 0x2028 || u == 0x2029 || u == 0x85) c = QChar(u'\u2424');
    }
    return s;
}

QByteArray joinPath(const QByteArray& dir, const QByteArray& name) {
    return dir.endsWith('/') ? dir + name : dir + '/' + name;
}

QByteArray parentPath(const QByteArray& path) {
    const auto i = path.lastIndexOf('/');
    return i <= 0 ? QByteArray("/") : path.left(i);
}

QByteArray baseName(const QByteArray& path) {
    if (path == "/") return path;
    return path.mid(path.lastIndexOf('/') + 1);
}

QByteArray cleanPath(const QByteArray& path) {
    QByteArray out;
    for (const QByteArray& part : path.split('/')) {
        if (part.isEmpty() || part == ".") continue;
        out += '/' + part;
    }
    return out.isEmpty() ? QByteArray("/") : out;
}

QString formatSize(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, bytes < 1000 * 1000 ? 0 : 1, QLocale::DataSizeSIFormat);
}

QString formatTime(qint64 mtimeNs) {
    const QDateTime t = QDateTime::fromMSecsSinceEpoch(mtimeNs / 1000000);
    const QDate today = QDate::currentDate();
    const QLocale loc;
    const QString clock = loc.toString(t.time(), QStringLiteral("HH:mm"));
    if (t.date() == today) return QCoreApplication::translate("core", "Today, %1").arg(clock);
    if (t.date() == today.addDays(-1)) return QCoreApplication::translate("core", "Yesterday, %1").arg(clock);
    return loc.toString(t.date(), QStringLiteral("d MMM yyyy")) + QStringLiteral(", ") + clock;
}

QString errnoText(int err) {
    switch (err) {
        case EACCES:
        case EPERM: return QCoreApplication::translate("core", "You don’t have permission to open this folder");
        case ENOENT: return QCoreApplication::translate("core", "This folder no longer exists");
        case ENOTDIR: return QCoreApplication::translate("core", "This is not a folder");
        case ELOOP: return QCoreApplication::translate("core", "This link points to itself");
        case EIO:
        case ENODEV:
        case ENXIO: return QCoreApplication::translate("core", "The disk is not responding or was removed");
        default: return QString::fromLocal8Bit(strerror(err));
    }
}

}  // namespace core
