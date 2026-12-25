#include "core/dirmodel.h"

#include <algorithm>

namespace core {

// Above this many separate ranges a reset is cheaper than replaying them.
constexpr int kMaxRanges = 64;
// How long rows of the old folder may stay when the new one is slow to open.
constexpr int kStaleMs = 150;
// Let scrolling settle before counting folders, and gather counts before re-sorting.
constexpr int kSizeDelayMs = 120;
constexpr int kResortMs = 400;
// Gathers bursts of changes; a file being written changes all the time.
constexpr int kPatchMs = 100;
// Typing goes on; and one letter would find half of the disk.
constexpr int kSearchDelayMs = 100;
constexpr int kSearchLetters = 2;

// Last known sizes by folder, shared by all models of the GUI thread. They are
// shown at once on return to a folder and then counted again.
static QHash<QByteArray, FolderSizes>& knownSizes() {
    static QHash<QByteArray, FolderSizes> cache;
    return cache;
}

DirModel::DirModel(QObject* parent) : QAbstractListModel(parent) {
    connect(&watcher_, &QFutureWatcherBase::resultReadyAt, this, [this](int i) { apply(watcher_.resultAt(i)); });
    clearTimer_.setSingleShot(true);
    clearTimer_.setInterval(kStaleMs);
    connect(&clearTimer_, &QTimer::timeout, this, [this] {
        all_.clear();
        here_.clear();
        rowsPath_ = path_;
        setRows({}, true);
    });
    patchTimer_.setSingleShot(true);
    patchTimer_.setInterval(kPatchMs);
    connect(&patchTimer_, &QTimer::timeout, this, &DirModel::patch);
    connect(&watcher_, &QFutureWatcherBase::finished, this, [this] {
        if (!touched_.isEmpty()) patchTimer_.start();
    });
    connect(&watch_, &DirWatch::renamed, this, &DirModel::renamed);
    connect(&watch_, &DirWatch::lost, this, &DirModel::reload);
    connect(&watch_, &DirWatch::touched, this, [this](const QSet<QByteArray>& names) {
        touched_ += names;
        if (!patchTimer_.isActive()) patchTimer_.start();
    });
    sizeTimer_.setSingleShot(true);
    sizeTimer_.setInterval(kSizeDelayMs);
    connect(&sizeTimer_, &QTimer::timeout, this, &DirModel::requestSizes);
    connect(this, &DirModel::rowsReplaced, &sizeTimer_, qOverload<>(&QTimer::start));
    resortTimer_.setSingleShot(true);
    resortTimer_.setInterval(kResortMs);
    connect(&resortTimer_, &QTimer::timeout, this, &DirModel::rearrange);
    connect(&sizer_, &FolderSizer::counted, this, &DirModel::onCounted);
    searchTimer_.setSingleShot(true);
    searchTimer_.setInterval(kSearchDelayMs);
    connect(&searchTimer_, &QTimer::timeout, this, [this] {
        search_.start(path_, options_.words, options_.showHidden);
        emit searchChanged();
    });
    connect(&search_, &NameSearch::found, this, &DirModel::onFound);
    connect(&search_, &NameSearch::finished, this, &DirModel::searchChanged);
}

DirModel::~DirModel() { watcher_.cancel(); }

int DirModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QHash<int, QByteArray> DirModel::roleNames() const {
    return {{NameRole, "name"}, {IconRole, "iconName"}, {KindRole, "kind"},     {SizeRole, "sizeText"},
            {DateRole, "date"}, {IsDirRole, "isDir"},   {IsLinkRole, "isLink"}, {DimRole, "dim"},
            {ThumbRole, "thumb"}, {WhereRole, "where"}};
}

QVariant DirModel::data(const QModelIndex& index, int role) const {
    const Entry* e = entry(index.row());
    if (!e) return {};
    switch (role) {
        case Qt::DisplayRole:
        case NameRole: return e->display;
        case IconRole: return e->iconName;
        case KindRole: return e->kind;
        case SizeRole: return sizeText(*e);
        case DateRole: return formatTime(e->mtimeNs);
        case IsDirRole: return e->isDir;
        case IsLinkRole: return e->isLink;
        case DimRole: return e->hidden || e->brokenLink;
        case WhereRole: return e->where;
        case ThumbRole: {
            // Address inside image://thumb/; the time in it makes a changed file a new picture.
            const bool visual = e->mime.startsWith(QLatin1String("image/")) ||
                                e->mime.startsWith(QLatin1String("video/")) || e->mime == QLatin1String("application/pdf");
            if (!visual || e->isDir || e->size == 0) return QString();
            return QString(QString::number(e->mtimeNs) + u'/' + QString::fromLatin1(entryPath(index.row()).toHex()));
        }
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

void DirModel::setPath(const QByteArray& path, const QStringList& words) {
    path_ = path;
    options_.words = words;
    found_.clear();
    foundNames_.clear();
    sizer_.want({});
    resortTimer_.stop();
    sizes_ = knownSizes().value(path);
    fresh_.clear();
    reload();
}

void DirModel::reload() {
    setState(Loading);
    fresh_.clear();
    touched_.clear();
    patching_.clear();
    if (rowsPath_ != path_) clearTimer_.start();
    start(readDir(path_, options_, sizes_, watch_.restart()));
    restartSearch();
}

static bool searchesDeeper(const QStringList& words) {
    const QString all = words.join(QString());
    return all.size() >= kSearchLetters && !all.contains(u'/');
}

void DirModel::restartSearch() {
    search_.stop();
    searchTimer_.stop();
    if (searchesDeeper(options_.words)) searchTimer_.start();
    emit searchChanged();
}

void DirModel::setWords(const QStringList& words) {
    if (words == options_.words) return;
    ViewOptions next = options_;
    next.words = words;
    // What was found and still fits stays, so that rows do not blink while one types.
    EntryList kept;
    if (searchesDeeper(words))
        for (const EntryPtr& e : std::as_const(found_)) {
            if (!matches(e->display, words)) continue;
            auto copy = std::make_shared<Entry>(*e);
            copy->rank = matchRank(e->display, words);
            kept.append(std::move(copy));
        }
    sortEntries(kept, options_.order);
    found_ = kept;
    foundNames_.clear();
    for (const EntryPtr& e : std::as_const(found_)) foundNames_.insert(e->name);
    setOptions(next);
    restartSearch();
}

int DirModel::hiddenCount() const {
    if (!options_.words.isEmpty() || options_.showHidden) return 0;
    return int(std::ranges::count_if(all_, [](const EntryPtr& e) { return e->hidden; }));
}

void DirModel::onFound(const EntryList& entries) {
    OnlyMatcher only(options_.only);
    for (const EntryPtr& e : entries) {
        if (foundNames_.contains(e->name)) continue;
        foundNames_.insert(e->name);
        if (only.passes(*e)) found_.append(e);
    }
    sortEntries(found_, options_.order);
    // Otherwise the rows of the folder are on their way and bring these along.
    if (settled()) setRows(here_ + found_, false);
}

void DirModel::setOptions(ViewOptions options) {
    if (options == options_) return;
    if (options.showHidden != options_.showHidden || !(options.only == options_.only)) {
        found_.clear();
        foundNames_.clear();
        options_ = options;
        restartSearch();
    }
    options_ = options;
    sortEntries(found_, options_.order);
    if (state_ == Loading) start(readDir(path_, options_, sizes_, watch_.restart()));
    else if (state_ != Idle) start(arrange(all_, options_, sizes_));
}

void DirModel::patch() {
    // One job at a time; its end brings us back here.
    if (state_ != Ready || watcher_.isRunning()) return;
    const QSet<QByteArray> names = std::exchange(touched_, {});
    if (names.isEmpty()) return;
    fresh_ -= names;
    start(patchDir(path_, all_, names, options_, sizes_));
    patching_ = names;
}

void DirModel::rearrange() {
    if (state_ == Ready) start(arrange(all_, options_, sizes_));
    else if (state_ == Loading) resortTimer_.start();
}

QVariant DirModel::sizeText(const Entry& e) const {
    if (e.brokenLink) return QStringLiteral("—");
    if (!e.isDir) return formatSize(e.size);
    // The rows may still belong to the previous folder.
    const FolderSizes& sizes = rowsPath_ == path_ ? sizes_ : knownSizes()[rowsPath_];
    const auto it = sizes.constFind(e.name);
    if (it == sizes.cend()) return QStringLiteral("…");
    return *it < 0 ? QStringLiteral("—") : formatSize(*it);
}

void DirModel::setSizeWindow(int first, int last) {
    if (first == sizeFirst_ && last == sizeLast_) return;
    sizeFirst_ = first;
    sizeLast_ = last;
    sizeTimer_.start();
}

void DirModel::requestSizes() {
    if (rowsPath_ != path_) return;
    QList<QByteArray> paths;
    const auto add = [&](int row) {
        const Entry& e = *rows_[row];
        if (e.isDir && !fresh_.contains(e.name)) paths.append(joinPath(rowsPath_, e.name));
    };
    const int first = std::max(0, sizeFirst_), last = std::min(count() - 1, sizeLast_);
    for (int i = first; i <= last; ++i) add(i);
    if (options_.order.key == SortKey::Size)
        for (int i = 0; i < here_.size(); ++i)  // not the search results: folders in folders again and again
            if (i < first || i > last) add(i);
    sizer_.want(paths);
}

void DirModel::onCounted(const QByteArray& path, qint64 bytes) {
    const QByteArray inside = joinPath(path_, {});
    if (!path.startsWith(inside)) return;
    const QByteArray name = path.sliced(inside.size());
    fresh_.insert(name);
    const auto it = sizes_.constFind(name);
    if (it != sizes_.cend() && *it == bytes) return;
    sizes_.insert(name, bytes);
    if (!name.contains('/')) knownSizes()[path_].insert(name, bytes);
    if (rowsPath_ != path_) return;
    if (const int row = rowOf(name); row >= 0) emit dataChanged(index(row), index(row), {SizeRole});
    if (options_.order.key == SortKey::Size && !resortTimer_.isActive()) resortTimer_.start();
}

void DirModel::start(QFuture<Snapshot> job) {
    // An interrupted patch has to be done again.
    touched_ += std::exchange(patching_, {});
    watcher_.cancel();
    watcher_.setFuture(job);  // drops queued results of the previous job
}

void DirModel::apply(const Snapshot& snap) {
    clearTimer_.stop();
    patching_.clear();
    const bool otherFolder = rowsPath_ != path_;
    const bool otherOrder = !(rowsOptions_.order == options_.order);
    all_ = snap.all;
    rowsPath_ = path_;
    rowsOptions_ = options_;
    // A partial re-read of the same folder would make rows blink out.
    if (snap.done || otherFolder || snap.rows.size() > here_.size()) {
        here_ = snap.rows;
        setRows(here_ + found_, otherFolder || otherOrder);
    }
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
    emit rowsAboutToBeReplaced();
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
