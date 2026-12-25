#include "placesmodel.h"

#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QtConcurrentRun>

#include "core/dirreader.h"
#include "core/trash.h"

QString PlacesModel::busName;

PlacesModel::PlacesModel(QObject* parent)
    : QAbstractListModel(parent), drives_(busName.isEmpty() ? QDBusConnection::systemBus() : QDBusConnection(busName)) {
    const QByteArray home = QFile::encodeName(QDir::homePath());
    const QByteArray config =
        QFile::encodeName(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation));
    places_ = core::homePlaces(home, config + "/user-dirs.dirs");
    places_.append({tr("Trash"), core::homeTrash(), QStringLiteral("trash")});
    homeCount_ = places_.size();
    places_ += core::bookmarkPlaces(config + "/gtk-3.0/bookmarks", places_);

    connect(&drives_, &core::Drives::changed, this, [this] {
        const QList<core::Drive>& next = drives_.list();
        const int first = int(places_.size());
        if (next.size() == shown_.size()) {
            shown_ = next;
            if (!next.isEmpty()) emit dataChanged(index(first), index(rowCount() - 1));
            return;
        }
        if (!shown_.isEmpty()) {
            beginRemoveRows({}, first, rowCount() - 1);
            shown_.clear();
            endRemoveRows();
        }
        if (next.isEmpty()) return;
        beginInsertRows({}, first, first + int(next.size()) - 1);
        shown_ = next;
        endInsertRows();
    });
    connect(&drives_, &core::Drives::mounted, this, &PlacesModel::ready);
    connect(&drives_, &core::Drives::passwordWanted, this, [this](const QString& id, const QString& title) {
        asked_ = id;
        emit passwordWanted(title);
    });
    connect(&drives_, &core::Drives::passwordRefused, this, [this](const QString&, const QString& text) { emit passwordRefused(text); });
    connect(&drives_, &core::Drives::leaving, this, &PlacesModel::leaving);
    connect(&drives_, &core::Drives::problem, this, &PlacesModel::notice);
    connect(&drives_, &core::Drives::ejected, this,
            [this](const QString& title) { emit notice(tr("“%1” can be removed safely").arg(title)); });
}

int PlacesModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : int(places_.size() + shown_.size());
}

QHash<int, QByteArray> PlacesModel::roleNames() const {
    return {{TitleRole, "title"},         {GlyphRole, "glyph"}, {SectionRole, "section"}, {PathRole, "path"},
            {EjectableRole, "ejectable"}, {BusyRole, "busy"},   {DimRole, "dim"}};
}

const core::Drive* PlacesModel::drive(int row) const {
    const qsizetype i = row - places_.size();
    return i >= 0 && i < shown_.size() ? &shown_[i] : nullptr;
}

QVariant PlacesModel::data(const QModelIndex& index, int role) const {
    if (index.row() < 0 || index.row() >= rowCount()) return {};
    if (const core::Drive* d = drive(index.row())) {
        switch (role) {
            case TitleRole: return d->title;
            case GlyphRole: return d->locked ? QStringLiteral("lock") : d->external ? QStringLiteral("usb") : QStringLiteral("drive");
            case SectionRole: return tr("Disks");
            case PathRole: return d->mountPoint;
            case EjectableRole: return d->ejectable;
            case BusyRole: return d->busy;
            case DimRole: return d->mountPoint.isEmpty();
            default: return {};
        }
    }
    const core::Place& p = places_[index.row()];
    switch (role) {
        case TitleRole: return p.title;
        case GlyphRole: return p.glyph;
        case SectionRole: return index.row() < homeCount_ ? tr("Favorites") : tr("Bookmarks");
        case PathRole: return p.path;
        case EjectableRole:
        case BusyRole:
        case DimRole: return false;
        default: return {};
    }
}

int PlacesModel::indexOf(const QByteArray& path) const {
    for (int i = 0; i < rowCount(); ++i)
        if ((i < places_.size() ? places_[i].path : shown_[i - places_.size()].mountPoint) == path) return i;
    return -1;
}

void PlacesModel::open(int row) {
    if (const core::Drive* d = drive(row)) drives_.mount(d->id);
    else if (row >= 0 && row < places_.size() && places_[row].path == core::homeTrash()) {
        // Nothing was ever thrown away here: show that it is empty, not that it is missing.
        QtConcurrent::run(core::ioPool(), core::makeHomeTrash).then(this, [this](bool) { emit ready(core::homeTrash()); });
    } else if (row >= 0 && row < places_.size()) emit ready(places_[row].path);
}

void PlacesModel::eject(int row) {
    if (const core::Drive* d = drive(row)) drives_.eject(QString(d->id));
}

int PlacesModel::diskOf(const QByteArray& path) const {
    for (qsizetype i = 0; i < shown_.size(); ++i) {
        const core::Drive& d = shown_[i];
        if (d.ejectable && !d.mountPoint.isEmpty() && (path + '/').startsWith(d.mountPoint + '/')) return int(places_.size() + i);
    }
    return -1;
}

void PlacesModel::unlock(const QString& password) { drives_.unlock(asked_, password); }
