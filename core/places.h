// Sidebar places: home folders from xdg-user-dirs and GTK bookmarks (read only).
#pragma once

#include <QByteArray>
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

}  // namespace core
