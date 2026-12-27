#include "browser.h"

#include <sys/stat.h>

#include <QDir>
#include <QFile>
#include <QUrl>
#include <QtConcurrentRun>
#include <algorithm>

#include "core/archive.h"
#include "core/launcher.h"
#include "core/mounts.h"
#include "core/layout.h"
#include "prefs.h"

QByteArray Browser::startPath;
QList<QByteArray> Browser::startSelect;
bool Browser::choosing = false;
core::ShowOnly Browser::showOnly;

constexpr int kOpenMost = 50;
constexpr int kExpectMs = 3000;

static QByteArray homePath() { return QFile::encodeName(QDir::homePath()); }

// By folder, for the whole session and all tabs.
QHash<QByteArray, Browser::Place>& Browser::places() {
    static QHash<QByteArray, Place> map;
    return map;
}

Browser::Browser(QObject* parent) : QObject(parent) {
    model_.setOptions(Prefs::folderOptions);
    applyShowOnly();
    connect(&model_, &core::DirModel::rowsReplaced, this, &Browser::syncRow);
    connect(&model_, &core::DirModel::rowsReplaced, this, &Browser::settleExpected);
    connect(&model_, &core::DirModel::stateChanged, this, &Browser::countSelection);
    connect(&model_, &core::DirModel::renamed, this, [this](const QByteArray& from, const QByteArray& to) {
        if (currentName_ == from) currentName_ = to;
        if (anchor_ == from) anchor_ = to;
        if (selected_.remove(from)) selected_.insert(to);
        Place& p = place();
        if (p.top == from) p.top = to;
    });
    if (startPath.isEmpty()) start(homePath());
    else start(std::exchange(startPath, {}), std::exchange(startSelect, {}));
}

void Browser::applyShowOnly() {
    core::ViewOptions o = model_.options();
    o.only = showOnly;
    model_.setOptions(o);
}

void Browser::start(const QByteArray& path, const QList<QByteArray>& select) {
    if (std::ranges::any_of(select, [](const QByteArray& n) { return n.startsWith('.'); })) {
        core::ViewOptions o = model_.options();  // for this tab only
        o.showHidden = true;
        model_.setOptions(o);
    }
    history_ = {Visit{core::cleanPath(path), {}, {}}};
    pos_ = 0;
    go(select.value(0));
    if (select.size() > 1) expect(select, false);
}

QString Browser::title() const { return crumbs().constLast(); }

QList<QByteArray> Browser::crumbPaths() const {
    // Inside the home folder the path starts at Home, elsewhere at "/".
    const QByteArray home = homePath();
    QList<QByteArray> out;
    const QByteArray trash = core::trashAround(location());
    for (QByteArray p = location();; p = core::parentPath(p)) {
        out.prepend(p);
        if (p == trash || p == home || p == "/" || p == core::mountRoot(p)) return out;
    }
}

QStringList Browser::crumbs() const {
    QStringList out;
    const QByteArray home = homePath();
    const QByteArray trash = core::trashAround(location());
    for (const QByteArray& p : crumbPaths()) out.append(p == trash ? tr("Trash") : p == home ? tr("Home") : p == core::mountRoot(p) && core::storageOf(p) == core::Storage::Phone ? tr("iPhone") : core::displayName(core::baseName(p)));
    return out;
}

void Browser::go(const QByteArray& select) {
    const Visit& v = history_[pos_];
    expected_.clear();
    pick(select);
    last_ = v.filter.isEmpty() ? places().value(v.path).current : v.place.current;
    reveal_ = !select.isEmpty();
    firstRow_ = openSoon_ = false;
    setRow(-1);
    model_.setPath(v.path, core::queryWords(v.filter));
    emit locationChanged();
    emit filterChanged();
}

void Browser::setFilter(const QString& text) {
    if (text == filter()) return;
    const bool was = !filter().isEmpty();
    history_[pos_].filter = text;
    history_[pos_].place = {};
    openSoon_ = false;
    firstRow_ = !text.isEmpty();
    if (text.isEmpty()) {
        // Back to the folder: stay with the file, or with the folder on the way to it.
        const auto top = [](const QByteArray& name) { return name.left(name.indexOf('/') < 0 ? name.size() : name.indexOf('/')); };
        last_ = top(last_);
        if (was) pick(top(currentName_));
        places()[location()].current = currentName_.isEmpty() ? last_ : currentName_;
        reveal_ = true;
    }
    model_.setWords(core::queryWords(text));
    emit filterChanged();
}

void Browser::leave(const QByteArray& dir) {
    if (location() == dir || location().startsWith(core::joinPath(dir, {}))) open(homePath());
}

void Browser::open(const QByteArray& path) {
    if (core::cleanPath(path) == location()) return setFilter({});
    openAt(path, {});
}

void Browser::openAt(const QByteArray& path, const QByteArray& select) {
    history_.resize(pos_ + 1);
    history_.append(Visit{core::cleanPath(path), {}, {}});
    ++pos_;
    go(select);
}

int Browser::typeRow(const QString& text) {
    if (text.isEmpty() || !text[0].isPrint()) return -1;
    if (!isTyping()) typed_.clear();
    const auto find = [&](const QString& start, int from) {
        QStringList variants{start};
        variants += core::otherLayouts(start);
        for (const QString& v : std::as_const(variants))
            for (int i = 0; i < model_.count(); ++i) {
                const int row = (from + i) % model_.count();
                if (model_.entry(row)->display.startsWith(v, Qt::CaseInsensitive)) return row;
            }
        return -1;
    };
    const QString next = typed_ + text;
    int row = find(next, 0);
    // The same letter again and again: one file after the other.
    if (row < 0 && next == QString(next.size(), next[0])) row = find(next.left(1), currentRow_ + 1);
    if (row >= 0) typed_ = next;
    typedAt_.start();
    return row;
}

void Browser::openFound() {
    if (model_.settled()) openRow(currentRow_);
    else openSoon_ = true;
}

void Browser::showInFolder(int row) {
    const QByteArray path = model_.entryPath(row);
    if (!path.isEmpty()) openAt(core::parentPath(path), core::baseName(path));
}

void Browser::openText(const QString& text) {
    QString t = text.trimmed();
    if (t.isEmpty() || t == locationText()) {  // also keeps a path that text cannot express
        emit textAccepted();
        return;
    }
    if (t.startsWith(QLatin1String("file://"))) t = QUrl(t).toLocalFile();
    else if (t == QLatin1String("~") || t.startsWith(QLatin1String("~/"))) t = QDir::homePath() + t.mid(1);
    QByteArray path = QFile::encodeName(t);
    if (!path.startsWith('/')) path = core::joinPath(location(), path);
    path = QFile::encodeName(QDir::cleanPath(QFile::decodeName(path)));

    QtConcurrent::run(core::ioPool(), [path] {
        struct stat st;
        if (stat(path.constData(), &st) != 0) return errno == EACCES ? S_IFDIR : mode_t(0);
        return mode_t(st.st_mode & S_IFMT);
    }).then(this, [this, path](mode_t type) {
        if (type == 0) {
            emit problem(tr("There is nothing at %1").arg(core::displayName(path)));
            return;
        }
        emit textAccepted();
        if (type == S_IFDIR) return open(path);
        // A file: show it where it lives.
        const QByteArray dir = core::parentPath(path), name = core::baseName(path);
        open(dir);
        pick(name);
        reveal_ = true;
        syncRow();
    });
}

void Browser::openRow(int row) { openRowWith(row, {}); }

void Browser::openRowWith(int row, const QString& appId) {
    const core::Entry* e = model_.entry(row);
    if (!e) return;
    const QByteArray path = model_.entryPath(row);
    if (e->isDir && appId.isEmpty()) return open(path);
    if (choosing && appId.isEmpty()) {
        if (!isSelected(row, 0)) setCurrentRow(row);
        return emit fileWanted();
    }
    if (appId.isEmpty() && S_ISREG(e->mode) && core::opensAsArchive(e->mime)) return emit archiveWanted(path);
    core::openFile(path, appId).then(this, [this](const core::OpenResult& r) {
        if (!r.error.isEmpty()) emit problem(r.error);
    });
}

void Browser::listApps(int row) {
    const QByteArray path = model_.entryPath(row);
    if (path.isEmpty()) return;
    core::appsFor(path).then(this, [this, row, path](const QList<core::App>& apps) {
        if (model_.entryPath(row) != path) return;
        QVariantList out;
        for (const core::App& a : apps)
            out.append(QVariantMap{{QStringLiteral("id"), a.id},
                                   {QStringLiteral("name"), a.name},
                                   {QStringLiteral("icon"), a.iconName}});
        emit appsListed(row, out);
    });
}

void Browser::reload() {
    if (core::storageOf(location()) != core::Storage::Net) return model_.reload();
    QtConcurrent::run(core::ioPool(), core::forgetListing, location()).then(this, [this] { model_.reload(); });
}

void Browser::openCrumb(int index) {
    const QList<QByteArray> paths = crumbPaths();
    if (index >= 0 && index < paths.size()) open(paths[index]);
}

void Browser::back() {
    if (!canGoBack()) return;
    --pos_;
    go();
}

void Browser::forward() {
    if (!canGoForward()) return;
    ++pos_;
    go();
}

void Browser::up() {
    const QByteArray from = location();
    if (from == "/") return;
    // What is around the trash or a server is nobody's business.
    if (from == core::trashAround(from) || from == core::mountRoot(from)) return open(homePath());
    open(core::parentPath(from));
    last_ = place().current = core::baseName(from);
    reveal_ = true;
}

void Browser::setRow(int row) {
    if (row == currentRow_) return;
    currentRow_ = row;
    emit currentRowChanged();
}

void Browser::setCurrentRow(int row) {
    if (model_.rowsPath() != model_.path()) return;
    const core::Entry* e = model_.entry(row);
    expected_.clear();
    pick(e ? e->name : QByteArray());
    last_.clear();
    firstRow_ = openSoon_ = false;
    place().current = currentName_;
    setRow(e ? row : -1);
    countSelection();
}

// ---- selection

void Browser::pick(const QByteArray& name) {
    currentName_ = anchor_ = name;
    selected_.clear();
    if (!name.isEmpty()) selected_.insert(name);
    cursorShown_ = false;
}

void Browser::moveCursor(int row) {
    const core::Entry* e = model_.entry(row);
    currentName_ = e ? e->name : QByteArray();
    firstRow_ = openSoon_ = false;
    place().current = currentName_;
    setRow(e ? row : -1);
}

bool Browser::isSelected(int row, int) const {
    const core::Entry* e = model_.rowsPath() == model_.path() ? model_.entry(row) : nullptr;
    return e && selected_.contains(e->name);
}

QList<int> Browser::selectedRows() const {
    QList<int> out;
    for (int i = 0; i < model_.count(); ++i)
        if (isSelected(i, 0)) out.append(i);
    return out;
}

QList<QByteArray> Browser::selectedPaths() const {
    QList<QByteArray> out;
    for (int row : selectedRows()) out.append(model_.entryPath(row));
    return out;
}

int Browser::rowNamed(const QByteArray& path) const {
    const QByteArray inside = core::joinPath(model_.rowsPath(), {});
    return path.startsWith(inside) ? model_.rowOf(path.sliced(inside.size())) : -1;
}

void Browser::expect(const QList<QByteArray>& names, bool rename) {
    expected_ = QSet<QByteArray>(names.begin(), names.end());
    renameExpected_ = rename;
    expectedAt_.start();
    settleExpected();
}

void Browser::settleExpected() {
    if (expected_.isEmpty() || model_.rowsPath() != model_.path()) return;
    if (expectedAt_.hasExpired(kExpectMs)) return expected_.clear();
    QList<int> rows;
    for (int i = 0; i < model_.count(); ++i)
        if (expected_.contains(model_.entry(i)->name)) rows.append(i);
    if (rows.size() < expected_.size()) return;
    selected_ = std::exchange(expected_, {});
    anchor_ = model_.entry(rows[0])->name;
    cursorShown_ = false;
    moveCursor(rows[0]);
    countSelection();
    reveal_ = true;
    emit revealed();
    if (renameExpected_) emit renameWanted(rows[0]);
}

// What is not on screen must not stay selected: nobody would expect it to be deleted.
void Browser::countSelection() {
    const QList<int> rows = selected_.isEmpty() ? QList<int>() : selectedRows();
    selectedCount_ = int(rows.size());
    if (model_.settled() && model_.state() == core::DirModel::Ready && selected_.size() != rows.size()) {
        selected_.clear();
        for (int row : rows) selected_.insert(model_.entry(row)->name);
    }
    ++selectionSerial_;
    emit selectionChanged();
}

QString Browser::selectedSize() const {
    qint64 sum = 0;
    for (int row : selectedRows()) {
        const core::Entry* e = model_.entry(row);
        if (e->isDir) return {};
        sum += e->size;
    }
    return core::formatSize(sum);
}

bool Browser::onlyArchives() const {
    const QList<int> rows = selectedRows();
    return !rows.isEmpty() && std::ranges::all_of(rows, [&](int r) { return !model_.entry(r)->isDir && core::isArchive(model_.entry(r)->mime); });
}

bool Browser::sameKind() const {
    const QList<int> rows = selectedRows();
    return !rows.isEmpty() && std::ranges::all_of(rows, [&](int r) { return !model_.entry(r)->isDir && model_.entry(r)->mime == model_.entry(rows[0])->mime; });
}

void Browser::choose(int row, Choice how) {
    if (model_.rowsPath() != model_.path() || !model_.entry(row)) return;
    const QByteArray name = model_.entry(row)->name;
    expected_.clear();
    if (how == Walk) {
        cursorShown_ = true;
        moveCursor(row);
    } else if (how == Toggle) {
        anchor_ = name;
        if (!selected_.remove(name)) {
            selected_.insert(name);
            moveCursor(row);
        } else if (!cursorShown_) {
            // The mouse leaves no ring behind: the nearest selected file becomes the current one.
            int near = -1;
            for (int r : selectedRows())
                if (near < 0 || std::abs(r - row) < std::abs(near - row)) near = r;
            moveCursor(near);
        }
    } else {
        int from = anchor_.isEmpty() ? -1 : model_.rowOf(anchor_);
        if (from < 0) from = row, anchor_ = name;
        if (how == Extend) selected_.clear();
        for (int i = std::min(from, row); i <= std::max(from, row); ++i) selected_.insert(model_.entry(i)->name);
        cursorShown_ = false;
        moveCursor(row);
    }
    countSelection();
}

void Browser::selectAll() {
    if (model_.rowsPath() != model_.path() || !model_.count()) return;
    for (int i = 0; i < model_.count(); ++i) selected_.insert(model_.entry(i)->name);
    cursorShown_ = false;
    if (currentRow_ < 0) {
        anchor_ = model_.entry(0)->name;
        moveCursor(0);
    }
    firstRow_ = openSoon_ = false;
    countSelection();
}

void Browser::turn(int step) {
    const QList<int> rows = selectedRows();
    const auto next = step > 0 ? std::ranges::upper_bound(rows, currentRow_) : std::ranges::lower_bound(rows, currentRow_);
    if (step > 0 && next != rows.end()) moveCursor(*next);
    else if (step < 0 && next != rows.begin()) moveCursor(*std::prev(next));
}

void Browser::beginBlock(bool keep, bool flip) {
    block_ = keep || flip ? selected_ : QSet<QByteArray>();
    blockFlips_ = flip;
}

void Browser::selectBlock(int firstLine, int lastLine, int firstPlace, int lastPlace, int perLine) {
    if (model_.rowsPath() != model_.path() || perLine < 1) return;
    QSet<QByteArray> next = block_;
    int first = -1;
    firstPlace = std::max(0, firstPlace);
    lastPlace = std::min(perLine - 1, lastPlace);
    lastLine = std::min(lastLine, model_.count() / perLine);
    for (int line = std::max(0, firstLine); line <= lastLine; ++line)
        for (int p = firstPlace; p <= lastPlace; ++p) {
            const core::Entry* e = model_.entry(line * perLine + p);
            if (!e) break;
            if (blockFlips_ && block_.contains(e->name)) {
                next.remove(e->name);
                continue;
            }
            next.insert(e->name);
            if (first < 0) first = line * perLine + p;
        }
    if (next == selected_) return;
    selected_ = std::move(next);
    cursorShown_ = false;
    if (first < 0 && !selected_.isEmpty()) {
        const QList<int> rows = selectedRows();
        if (!rows.isEmpty()) first = rows[0];
    }
    moveCursor(first);
    anchor_ = currentName_;
    countSelection();
}

void Browser::openSelected(const QString& appId) {
    if (choosing && appId.isEmpty()) return emit fileWanted();
    QList<QByteArray> files;
    for (int row : selectedRows())
        if (!model_.entry(row)->isDir) files.append(model_.entryPath(row));
    if (files.size() > kOpenMost) return emit problem(tr("These are too many files to open at once"));
    if (files.isEmpty()) return;
    core::openFiles(files, appId).then(this, [this](const core::OpenResult& r) {
        if (!r.error.isEmpty()) emit problem(r.error);
    });
}


void Browser::syncRow() {
    countSelection();
    if (firstRow_ && model_.settled()) {
        const core::Entry* first = model_.entry(0);
        pick(first ? first->name : QByteArray());
        place().current = currentName_;
        setRow(first ? 0 : -1);
        countSelection();
        if (std::exchange(openSoon_, false)) openRow(0);
        return;
    }
    if (model_.rowsPath() != model_.path() || currentName_.isEmpty()) return setRow(-1);
    const int row = model_.rowOf(currentName_);
    // The current file went away: its neighbour takes over, so the keyboard keeps its place.
    if (row < 0 && currentRow_ >= 0 && selectedCount_ > 0) {
        const int last = currentRow_;
        const QList<int> rows = selectedRows();
        const auto after = std::ranges::lower_bound(rows, last);
        return moveCursor(after == rows.end() ? rows.last() : *after);
    }
    if (row < 0 && currentRow_ >= 0 && model_.count() > 0) return setCurrentRow(std::min(currentRow_, model_.count() - 1));
    setRow(row);
}

void Browser::rememberPlace(int row, double offset) {
    if (model_.rowsPath() != model_.path()) return;
    Place& p = place();
    const core::Entry* e = row == 0 && offset <= 0 ? nullptr : model_.entry(row);
    p.top = e ? e->name : QByteArray();
    p.offset = e ? offset : 0;
}

int Browser::placeRow() const {
    if (model_.rowsPath() != model_.path()) return -1;
    const QByteArray top = knownPlace().top;
    return top.isEmpty() ? 0 : model_.rowOf(top);
}

double Browser::placeOffset() const { return knownPlace().offset; }

int Browser::takeReveal() {
    const int row = currentRow_ >= 0 ? currentRow_ : lastRow();
    return row >= 0 && std::exchange(reveal_, false) ? row : -1;
}

int Browser::lastRow() const { return currentRow_ >= 0 || last_.isEmpty() || model_.rowsPath() != model_.path() ? -1 : model_.rowOf(last_); }

void Browser::setShowHidden(bool on) {
    core::ViewOptions o = model_.options();
    if (o.showHidden == on) return;
    o.showHidden = on;
    Prefs::folderOptions.showHidden = on;
    model_.setOptions(o);
    emit showHiddenChanged();
}

void Browser::sortBy(SortKey key) {
    core::ViewOptions o = model_.options();
    const auto k = core::SortKey(key);
    if (o.order.key == k) o.order.descending = !o.order.descending;
    // Newest and largest first is what people look for.
    else o.order = {k, k == core::SortKey::Date || k == core::SortKey::Size};
    Prefs::folderOptions.order = o.order;
    model_.setOptions(o);
    emit sortChanged();
}
