#include "core/dirmodel.h"

namespace core {

// Above this many separate ranges a reset is cheaper than replaying them.
constexpr int kMaxRanges = 64;
// How long rows of the old folder may stay when the new one is slow to open.
constexpr int kStaleMs = 150;

DirModel::DirModel(QObject* parent) : QAbstractListModel(parent) {
    connect(&watcher_, &QFutureWatcherBase::resultReadyAt, this, [this](int i) { apply(watcher_.resultAt(i)); });
    clearTimer_.setSingleShot(true);
    clearTimer_.setInterval(kStaleMs);
    connect(&clearTimer_, &QTimer::timeout, this, [this] {
        all_.clear();
        rowsPath_ = path_;
        setRows({}, true);
    });
}

DirModel::~DirModel() { watcher_.cancel(); }

int DirModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QHash<int, QByteArray> DirModel::roleNames() const {
    return {{NameRole, "name"}, {IconRole, "iconName"}, {KindRole, "kind"},     {SizeRole, "sizeText"},
            {DateRole, "date"}, {IsDirRole, "isDir"},   {IsLinkRole, "isLink"}, {DimRole, "dim"}};
}

QVariant DirModel::data(const QModelIndex& index, int role) const {
    const Entry* e = entry(index.row());
    if (!e) return {};
    switch (role) {
        case Qt::DisplayRole:
        case NameRole: return e->display;
        case IconRole: return e->iconName;
        case KindRole: return e->kind;
        case SizeRole: return e->isDir || e->brokenLink ? QStringLiteral("—") : formatSize(e->size);
        case DateRole: return formatTime(e->mtimeNs);
        case IsDirRole: return e->isDir;
        case IsLinkRole: return e->isLink;
        case DimRole: return e->hidden || e->brokenLink;
        default: return {};
    }
}

const Entry* DirModel::entry(int row) const {
    return row >= 0 && row < rows_.size() ? rows_[row].get() : nullptr;
}

QByteArray DirModel::entryPath(int row) const {
    const Entry* e = entry(row);
    return e ? joinPath(rowsPath_, e->name) : QByteArray();
}

int DirModel::rowOf(const QByteArray& name) const {
    for (int i = 0; i < rows_.size(); ++i)
        if (rows_[i]->name == name) return i;
    return -1;
}

void DirModel::setPath(const QByteArray& path) {
    path_ = path;
    reload();
}

void DirModel::reload() {
    setState(Loading);
    if (rowsPath_ != path_) clearTimer_.start();
    start(readDir(path_, options_));
}

void DirModel::setOptions(ViewOptions options) {
    if (options == options_) return;
    options_ = options;
    if (state_ == Loading) start(readDir(path_, options_));
    else if (state_ != Idle) start(arrange(all_, options_));
}

void DirModel::start(QFuture<Snapshot> job) {
    watcher_.cancel();
    watcher_.setFuture(job);  // drops queued results of the previous job
}

void DirModel::apply(const Snapshot& snap) {
    clearTimer_.stop();
    const bool otherFolder = rowsPath_ != path_;
    const bool otherOrder = !(rowsOptions_.order == options_.order);
    all_ = snap.all;
    rowsPath_ = path_;
    rowsOptions_ = options_;
    // A partial re-read of the same folder would make rows blink out.
    if (snap.done || otherFolder || snap.rows.size() > rows_.size()) setRows(snap.rows, otherFolder || otherOrder);
    if (snap.error) setState(Failed, snap.error);
    else if (snap.done && error_ == 0) setState(Ready);
}

void DirModel::setRows(const EntryList& next, bool forceReset) {
    // Both lists have the same total order, so one merge pass finds the difference.
    struct Range {
        int first, count;
    };
    QList<Range> removed, inserted;
    QList<int> changed;
    const auto extend = [](QList<Range>& ranges, int i) {
        if (!ranges.isEmpty() && ranges.last().first + ranges.last().count == i) ++ranges.last().count;
        else ranges.append({i, 1});
    };
    if (!forceReset) {
        int i = 0, j = 0;
        while ((i < rows_.size() || j < next.size()) && removed.size() + inserted.size() <= kMaxRanges) {
            if (j == next.size()) extend(removed, i++);
            else if (i == rows_.size()) extend(inserted, j++);
            else if (rows_[i] == next[j]) ++i, ++j;
            else if (lessThan(*rows_[i], *next[j], options_.order)) extend(removed, i++);
            else if (lessThan(*next[j], *rows_[i], options_.order)) extend(inserted, j++);
            else {
                if (!rows_[i]->sameContent(*next[j])) changed.append(j);
                ++i, ++j;
            }
        }
    }
    const bool sizeChanged = rows_.size() != next.size();
    if (forceReset || removed.size() + inserted.size() > kMaxRanges) {
        beginResetModel();
        rows_ = next;
        endResetModel();
    } else {
        for (auto r = removed.crbegin(); r != removed.crend(); ++r) {
            beginRemoveRows({}, r->first, r->first + r->count - 1);
            rows_.remove(r->first, r->count);
            endRemoveRows();
        }
        for (const Range& r : std::as_const(inserted)) {
            beginInsertRows({}, r.first, r.first + r.count - 1);
            rows_.insert(r.first, r.count, EntryPtr());
            std::copy_n(next.cbegin() + r.first, r.count, rows_.begin() + r.first);
            endInsertRows();
        }
        rows_ = next;
        for (int row : std::as_const(changed)) emit dataChanged(index(row), index(row));
    }
    if (sizeChanged || forceReset) emit countChanged();
    emit rowsReplaced();
}

void DirModel::setState(State s, int error) {
    if (s == state_ && error == error_) return;
    state_ = s;
    error_ = error;
    emit stateChanged();
}

}  // namespace core
