#include "archivemodel.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtConcurrentRun>

#include "core/dirreader.h"
#include "core/trash.h"

using namespace Qt::StringLiterals;

ArchiveModel::~ArchiveModel() { cancel(); }

QString ArchiveModel::title() const { return core::displayName(core::baseName(path_)); }
QString ArchiveModel::folder() const { return core::displayName(folder_); }
QString ArchiveModel::destination() const { return core::displayName(destination_); }

int ArchiveModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(rows_.size()); }
QHash<int, QByteArray> ArchiveModel::roleNames() const {
    return {{Name, "name"}, {Icon, "iconName"}, {Kind, "kind"}, {Size, "sizeText"}, {Directory, "isDir"}, {Where, "where"}, {Selected, "selected"}};
}

QVariant ArchiveModel::data(const QModelIndex& i, int role) const {
    if (!i.isValid() || i.row() >= rows_.size()) return {};
    const auto& e = *rows_[i.row()];
    switch (role) {
        case Name: return e.display;
        case Kind: return e.kind;
        case Icon: return e.iconName;
        case Directory: return e.isDir;
        case Size: return e.isDir ? QString() : core::formatSize(e.size);
        case Where: return searching_ && e.name.contains('/') ? core::displayName(core::parentPath(e.name)) : QString();
        case Selected: return selected_.contains(i.row());
    }
    return {};
}

void ArchiveModel::cancel() {
    if (stop_) *stop_ = true;
    stop_.reset();
}

void ArchiveModel::close() {
    cancel();
    path_.clear();
    folder_.clear();
    password_.clear();
    destination_.clear();
    if (chooser_) {
        chooser_->terminate();
        chooser_.clear();
    }
    loading_ = searching_ = false;
    index_ = {};
    show({});
}

void ArchiveModel::open(const QByteArray& path) {
    close();
    if (path.isEmpty()) return;
    path_ = path;
    destination_ = core::parentPath(path);
    if (!core::trashAround(destination_).isEmpty()) destination_.clear();
    load({});
}

void ArchiveModel::load(const QString& password) {
    if (!opened()) return;
    cancel();
    loading_ = true;
    index_ = {};
    folder_.clear();
    searching_ = false;
    show({});
    stop_ = std::make_shared<std::atomic_bool>(false);
    QtConcurrent::run(core::ioPool(), [path = path_, key = password.toUtf8(), stop = stop_] {
        return core::readArchiveIndex(path, key, *stop);
    }).then(this, [this, stop = stop_, key = password.toUtf8()](core::ArchiveIndex index) {
        if (*stop) return;
        loading_ = false;
        index_ = std::move(index);
        if (index_.locked) {
            emit changed();
            return emit locked(!key.isEmpty());
        }
        password_ = key;
        show(index_.folders.value({}));
        emit ready();
    });
}

void ArchiveModel::show(const core::EntryList& entries) {
    beginResetModel();
    rows_ = entries;
    anchor_ = -1;
    selected_.clear();
    endResetModel();
    emit selectionChanged();
    emit changed();
}

void ArchiveModel::search(const QString& query) {
    if (loading_ || !opened()) return;
    cancel();
    searching_ = !query.trimmed().isEmpty();
    if (!searching_) return show(index_.folders.value(folder_));
    show({});
    stop_ = std::make_shared<std::atomic_bool>(false);
    QtConcurrent::run(core::ioPool(), [all = index_.all, folder = folder_, query, stop = stop_] {
        return core::searchArchive(all, folder, query.trimmed(), *stop);
    }).then(this, [this, stop = stop_](const core::EntryList& rows) {
        if (!*stop) show(rows);
    });
}

void ArchiveModel::select(QSet<int> rows) {
    if (rows == selected_) return;
    selected_ = std::move(rows);
    if (!rows_.isEmpty()) emit dataChanged(index(0), index(rowCount() - 1), {Selected});
    emit selectionChanged();
}

void ArchiveModel::choose(int row, bool toggle, bool extend) {
    if (row < 0 || row >= rowCount()) return select({});
    QSet<int> next = toggle ? selected_ : QSet<int>();
    if (extend && anchor_ >= 0) {
        for (int i = std::min(row, anchor_); i <= std::max(row, anchor_); ++i) next.insert(i);
    } else {
        anchor_ = row;
        if (!next.remove(row)) next.insert(row);
    }
    select(std::move(next));
}

void ArchiveModel::selectAll() {
    QSet<int> all;
    for (int i = 0; i < rowCount(); ++i) all.insert(i);
    select(std::move(all));
}

void ArchiveModel::up() {
    if (folder_.isEmpty()) return;
    cancel();
    searching_ = false;
    folder_ = folder_.contains('/') ? core::parentPath(folder_) : QByteArray();
    show(index_.folders.value(folder_));
}

void ArchiveModel::activate(int row, Operations* ops) {
    if (row < 0 || row >= rowCount()) return;
    const auto entry = rows_[row];
    if (entry->isDir) {
        folder_ = entry->name;
        searching_ = false;
        show(index_.folders.value(folder_));
    } else if (ops) {
        ops->extractArchive({core::OpKind::Extract, {path_}, {}, {}, password_, {entry->name}, true}, nullptr);
    }
}

void ArchiveModel::extract(Operations* ops, Browser* origin, bool selection) {
    if (!ops || !opened() || destination_.isEmpty() || loading_ || !error().isEmpty() || index_.locked) return;
    QList<QByteArray> members;
    if (selection) {
        QSet<QByteArray> picked;
        for (int row : std::as_const(selected_)) picked.insert(rows_[row]->name);
        // Searching may select a folder and some of its children.
        for (int i = 0; i < rowCount(); ++i) {
            if (!selected_.contains(i)) continue;
            const auto& name = rows_[i]->name;
            auto slash = name.indexOf('/');
            while (slash >= 0 && !picked.contains(name.left(slash))) slash = name.indexOf('/', slash + 1);
            if (slash < 0) members.append(name);
        }
        if (members.isEmpty()) return;
    }
    ops->extractArchive({core::OpKind::Extract, {path_}, destination_, {}, password_, members}, origin);
    close();
}

// Reuse Filer's own folder chooser, including the sidebar and mounted drives.
void ArchiveModel::chooseDestination() {
    if (!opened() || choosing()) return;
    auto* p = new QProcess(this);
    chooser_ = p;
    emit changed();
    const QJsonObject request{{u"mode"_s, u"folder"_s}, {u"title"_s, tr("Extract to Folder")},
                              {u"folder"_s, QString::fromLatin1(destination_.toPercentEncoding("/"))}};
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        if (chooser_ != p) return;
        chooser_.clear();
        emit changed();
        emit problem(tr("Could not open the folder chooser"));
    });
    connect(p, &QProcess::finished, this, [this, p](int code) {
        p->deleteLater();
        if (chooser_ != p) return;
        chooser_.clear();
        if (!code) {
            const auto uri = QJsonDocument::fromJson(p->readAllStandardOutput())[u"uris"_s].toArray().at(0).toString().toUtf8();
            const auto dir = QByteArray::fromPercentEncoding(uri.mid(7));
            if (uri.startsWith("file:///") && !dir.contains('\0') && core::trashAround(dir).isEmpty()) destination_ = dir;
            else emit problem(tr("Choose a folder outside the trash"));
        }
        emit changed();
    });
    p->start(QCoreApplication::applicationFilePath(), {u"--choose"_s, QString::fromUtf8(QJsonDocument(request).toJson(QJsonDocument::Compact))});
}
