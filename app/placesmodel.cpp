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

    connect(&drives_, &core::Drives::changed, this, &PlacesModel::rebuild);
    connect(&drives_, &core::Drives::mounted, this, &PlacesModel::ready);
    connect(&drives_, &core::Drives::passwordWanted, this, [this](const QString& id, const QString& title) {
        asked_ = id;
        askedServer_ = false;
        emit passwordWanted(title, false);
    });
    connect(&drives_, &core::Drives::passwordRefused, this, [this](const QString&, const QString& text) { emit passwordRefused(text, {}); });
    connect(&drives_, &core::Drives::leaving, this, &PlacesModel::leaving);
    connect(&drives_, &core::Drives::problem, this, &PlacesModel::notice);
    const auto removable = [this](const QString& title) { emit notice(tr("“%1” can be removed safely").arg(title)); };
    connect(&drives_, &core::Drives::ejected, this, removable);

    connect(&phones_, &core::Phones::changed, this, &PlacesModel::rebuild);
    connect(&phones_, &core::Phones::mounted, this, &PlacesModel::ready);
    connect(&phones_, &core::Phones::leaving, this, &PlacesModel::leaving);
    connect(&phones_, &core::Phones::problem, this, &PlacesModel::notice);
    connect(&phones_, &core::Phones::ejected, this, removable);

    connect(&remotes_, &core::Remotes::changed, this, &PlacesModel::rebuild);
    connect(&remotes_, &core::Remotes::connected, this, &PlacesModel::ready);
    connect(&remotes_, &core::Remotes::passwordWanted, this, [this](const QString& name) {
        asked_ = name;
        askedServer_ = true;
        emit passwordWanted(name, true);
    });
    connect(&remotes_, &core::Remotes::passwordRefused, this, [this](const QString& name, const QString& text) {
        asked_ = name;
        askedServer_ = true;
        emit passwordRefused(text, name);
    });
    connect(&remotes_, &core::Remotes::hostUnknown, this, [this](const QString& name, const QString& print) {
        host_ = name;
        emit hostUnknown(name, print);
    });
    connect(&remotes_, &core::Remotes::leaving, this, &PlacesModel::leaving);
    connect(&remotes_, &core::Remotes::problem, this, &PlacesModel::notice);
    connect(&remotes_, &core::Remotes::notice, this, &PlacesModel::notice);
    connect(&remotes_, &core::Remotes::disconnected, this, [this](const QString& name) { emit notice(tr("“%1” is disconnected").arg(name)); });
    connect(&remotes_, &core::Remotes::added, this, &PlacesModel::added);
    connect(&remotes_, &core::Remotes::addFailed, this, &PlacesModel::addFailed);
    rebuild();
}

void PlacesModel::rebuild() {
    QList<Shown> next;
    for (const core::Drive& d : drives_.list())
        next.append({Disk, d.id, d.title, d.locked ? QStringLiteral("lock") : d.external ? QStringLiteral("usb") : QStringLiteral("drive"),
                     d.mountPoint, d.ejectable, d.busy});
    for (const core::Phone& p : phones_.list()) next.append({Phone, p.id, p.name, QStringLiteral("phone"), p.folder, !p.folder.isEmpty(), p.busy});
    for (const core::Remote& r : remotes_.list()) {
        const bool server = r.type == QLatin1String("sftp") || r.type == QLatin1String("smb") || r.type == QLatin1String("ftp") || r.type == QLatin1String("webdav");
        next.append({Net, r.name, r.name, server ? QStringLiteral("server") : QStringLiteral("cloud"), r.folder, !r.folder.isEmpty(), r.busy});
    }
    if (remotes_.installed()) next.append({NewNet, {}, tr("Connect…"), QStringLiteral("plus"), {}});
    if (next == shown_) return;
    const int first = int(places_.size());
    if (next.size() == shown_.size()) {
        shown_ = next;
        emit dataChanged(index(first), index(rowCount() - 1));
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
}

int PlacesModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : int(places_.size() + shown_.size());
}

QHash<int, QByteArray> PlacesModel::roleNames() const {
    return {{TitleRole, "title"},         {GlyphRole, "glyph"}, {SectionRole, "section"}, {PathRole, "path"},
            {EjectableRole, "ejectable"}, {BusyRole, "busy"},   {DimRole, "dim"},         {RemovableRole, "removable"}};
}

const PlacesModel::Shown* PlacesModel::shown(int row) const {
    const qsizetype i = row - places_.size();
    return i >= 0 && i < shown_.size() ? &shown_[i] : nullptr;
}

bool PlacesModel::isRemovable(int row) const {
    const Shown* s = shown(row);
    return s && s->kind == Net;
}

QVariant PlacesModel::data(const QModelIndex& index, int role) const {
    if (index.row() < 0 || index.row() >= rowCount()) return {};
    if (const Shown* s = shown(index.row())) {
        switch (role) {
            case TitleRole: return s->title;
            case GlyphRole: return s->glyph;
            case SectionRole: return s->kind == Net || s->kind == NewNet ? tr("Network") : tr("Disks");
            case PathRole: return s->path;
            case EjectableRole: return s->ejectable;
            case BusyRole: return s->busy;
            case DimRole: return s->path.isEmpty();
            case RemovableRole: return s->kind == Net;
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
        case RemovableRole:
        case DimRole: return false;
        default: return {};
    }
}

int PlacesModel::indexOf(const QByteArray& path) const {
    for (int i = 0; i < rowCount(); ++i)
        if ((i < places_.size() ? places_[i].path : shown_[i - places_.size()].path) == path) return i;
    return -1;
}

void PlacesModel::open(int row) {
    if (const Shown* s = shown(row)) {
        const QString id = s->id;
        switch (s->kind) {
            case Disk: return drives_.mount(id);
            case Phone: return phones_.mount(id);
            case Net: return remotes_.connectTo(id);
            case NewNet: return emit connectWanted();
        }
    } else if (row >= 0 && row < places_.size() && places_[row].path == core::homeTrash()) {
        // Nothing was ever thrown away here: show that it is empty, not that it is missing.
        QtConcurrent::run(core::ioPool(), core::makeHomeTrash).then(this, [this](bool) { emit ready(core::homeTrash()); });
    } else if (row >= 0 && row < places_.size()) emit ready(places_[row].path);
}

void PlacesModel::eject(int row) {
    const Shown* s = shown(row);
    if (!s) return;
    const QString id = s->id;
    if (s->kind == Disk) drives_.eject(id);
    else if (s->kind == Phone) phones_.eject(id);
    else if (s->kind == Net) remotes_.disconnectFrom(id);
}

int PlacesModel::diskOf(const QByteArray& path) const {
    for (qsizetype i = 0; i < shown_.size(); ++i) {
        const Shown& s = shown_[i];
        if (s.ejectable && !s.path.isEmpty() && (path + '/').startsWith(s.path + '/')) return int(places_.size() + i);
    }
    return -1;
}

void PlacesModel::unlock(const QString& password) {
    if (askedServer_) remotes_.connectTo(asked_, password);
    else drives_.unlock(asked_, password);
}
