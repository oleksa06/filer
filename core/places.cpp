#include "core/places.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QUrl>

#include "core/entry.h"

namespace core {

QList<Place> homePlaces(const QByteArray& home, const QByteArray& userDirsFile) {
    static const struct {
        const char* key;
        const char* glyph;
    } kKinds[] = {
        {"DESKTOP", "desktop"}, {"DOCUMENTS", "document"}, {"DOWNLOAD", "download"},
        {"PICTURES", "image"},  {"MUSIC", "music"},        {"VIDEOS", "video"},
    };
    QList<Place> out{{QCoreApplication::translate("core", "Home"), home, QStringLiteral("home")}};
    QFile f(QFile::decodeName(userDirsFile));
    if (!f.open(QIODevice::ReadOnly)) return out;
    const QList<QByteArray> lines = f.readAll().split('\n');
    for (const auto& kind : kKinds) {
        const QByteArray prefix = QByteArray("XDG_") + kind.key + "_DIR=\"";
        for (const QByteArray& line : lines) {
            if (!line.startsWith(prefix)) continue;
            QByteArray path = line.mid(prefix.size());
            path.truncate(path.lastIndexOf('"'));
            path.replace("$HOME", home);
            path = cleanPath(path);
            // xdg-user-dirs points a disabled folder at $HOME itself.
            if (path != home) out.append({displayName(baseName(path)), path, QString::fromLatin1(kind.glyph)});
        }
    }
    return out;
}

const QHash<QByteArray, QString>& specialFolderIcons() {
    static const QHash<QByteArray, QString> map = [] {
        const QHash<QString, QString> names{
            {QStringLiteral("home"), QStringLiteral("user-home")},       {QStringLiteral("desktop"), QStringLiteral("user-desktop")},
            {QStringLiteral("document"), QStringLiteral("folder-documents")}, {QStringLiteral("download"), QStringLiteral("folder-download")},
            {QStringLiteral("image"), QStringLiteral("folder-pictures")}, {QStringLiteral("music"), QStringLiteral("folder-music")},
            {QStringLiteral("video"), QStringLiteral("folder-videos")}};
        const QByteArray home = QFile::encodeName(QDir::homePath());
        const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
        QHash<QByteArray, QString> out;
        for (const Place& p : homePlaces(home, QFile::encodeName(config) + "/user-dirs.dirs"))
            out.insert(p.path, names.value(p.glyph) + QStringLiteral(",folder"));
        return out;
    }();
    return map;
}

QList<Place> bookmarkPlaces(const QByteArray& bookmarksFile, const QList<Place>& known) {
    QList<Place> out;
    QFile f(QFile::decodeName(bookmarksFile));
    if (!f.open(QIODevice::ReadOnly)) return out;
    for (const QByteArray& line : f.readAll().split('\n')) {
        if (!line.startsWith("file://")) continue;  // network folders are out of scope
        const auto space = line.indexOf(' ');
        const QByteArray path =
            cleanPath(QByteArray::fromPercentEncoding(line.mid(7, space < 0 ? -1 : space - 7).trimmed()));
        const auto same = [&](const Place& p) { return p.path == path; };
        if (std::any_of(known.begin(), known.end(), same) || std::any_of(out.begin(), out.end(), same)) continue;
        const QByteArray label = space < 0 ? QByteArray() : line.mid(space + 1).trimmed();
        out.append({displayName(label.isEmpty() ? baseName(path) : label), path, QStringLiteral("folder")});
    }
    return out;
}

}  // namespace core
