#include "placesmodel.h"

#include <QDir>
#include <QFile>
#include <QStandardPaths>

PlacesModel::PlacesModel(QObject* parent) : QAbstractListModel(parent) {
    const QByteArray home = QFile::encodeName(QDir::homePath());
    const QByteArray config =
        QFile::encodeName(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation));
    places_ = core::homePlaces(home, config + "/user-dirs.dirs");
    homeCount_ = places_.size();
    places_ += core::bookmarkPlaces(config + "/gtk-3.0/bookmarks", places_);
}

int PlacesModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(places_.size()); }

QHash<int, QByteArray> PlacesModel::roleNames() const {
    return {{TitleRole, "title"}, {GlyphRole, "glyph"}, {SectionRole, "section"}, {PathRole, "path"}};
}

QVariant PlacesModel::data(const QModelIndex& index, int role) const {
    if (index.row() < 0 || index.row() >= places_.size()) return {};
    const core::Place& p = places_[index.row()];
    switch (role) {
        case TitleRole: return p.title;
        case GlyphRole: return p.glyph;
        case SectionRole: return index.row() < homeCount_ ? tr("Favorites") : tr("Bookmarks");
        case PathRole: return p.path;
        default: return {};
    }
}

int PlacesModel::indexOf(const QByteArray& path) const {
    for (int i = 0; i < places_.size(); ++i)
        if (places_[i].path == path) return i;
    return -1;
}
