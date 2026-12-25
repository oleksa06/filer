// Sidebar places: home folders from xdg-user-dirs and GTK bookmarks (read only).
#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>

namespace core {

struct Place {
    QString title;
    QByteArray path;
    QString glyph;  // name of a line icon
    bool operator==(const Place&) const = default;
};

QList<Place> homePlaces(const QByteArray& home, const QByteArray& userDirsFile);
QList<Place> bookmarkPlaces(const QByteArray& bookmarksFile, const QList<Place>& known);
// Icon theme names for the folders of xdg-user-dirs, by path. Read once.
const QHash<QByteArray, QString>& specialFolderIcons();

}  // namespace core
