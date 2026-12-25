#include "browser.h"

#include <sys/stat.h>

#include <QDir>
#include <QFile>
#include <QUrl>
#include <QtConcurrentRun>

#include "core/launcher.h"
#include "core/layout.h"
#include "prefs.h"

QByteArray Browser::startPath;
QByteArray Browser::startSelect;

static QByteArray homePath() { return QFile::encodeName(QDir::homePath()); }

// By folder, for the whole session and all tabs.
QHash<QByteArray, Browser::Place>& Browser::places() {
    static QHash<QByteArray, Place> map;
    return map;
}

Browser::Browser(QObject* parent) : QObject(parent) {
    model_.setOptions(Prefs::folderOptions);
    connect(&model_, &core::DirModel::rowsReplaced, this, &Browser::syncRow);
    connect(&model_, &core::DirModel::renamed, this, [this](const QByteArray& from, const QByteArray& to) {
        if (currentName_ == from) currentName_ = to;
        Place& p = place();
        if (p.top == from) p.top = to;
    });
    if (startPath.isEmpty()) start(homePath());
    else start(std::exchange(startPath, {}));
}

void Browser::start(const QByteArray& path) {
    history_ = {Visit{core::cleanPath(path), {}, {}}};
    pos_ = 0;
    go(std::exchange(startSelect, {}));
}

QString Browser::title() const { return crumbs().constLast(); }

QList<QByteArray> Browser::crumbPaths() const {
    // Inside the home folder the path starts at Home, elsewhere at "/".
    const QByteArray home = homePath();
    QList<QByteArray> out;
    for (QByteArray p = location();; p = core::parentPath(p)) {
        out.prepend(p);
        if (p == home || p == "/") return out;
    }
}

QStringList Browser::crumbs() const {
    QStringList out;
    const QByteArray home = homePath();
    for (const QByteArray& p : crumbPaths()) out.append(p == home ? tr("Home") : core::displayName(core::baseName(p)));
    return out;
}

void Browser::go(const QByteArray& select) {
    const Visit& v = history_[pos_];
    currentName_ = !select.isEmpty() ? select : v.filter.isEmpty() ? places().value(v.path).current : v.place.current;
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
        if (was) currentName_ = currentName_.left(currentName_.indexOf('/') < 0 ? currentName_.size() : currentName_.indexOf('/'));
        places()[location()].current = currentName_;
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
        currentName_ = name;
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
    open(core::parentPath(from));
    currentName_ = core::baseName(from);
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
    currentName_ = e ? e->name : QByteArray();
    firstRow_ = openSoon_ = false;
    place().current = currentName_;
    setRow(e ? row : -1);
}

void Browser::syncRow() {
    if (firstRow_ && model_.settled()) {
        const core::Entry* first = model_.entry(0);
        currentName_ = first ? first->name : QByteArray();
        place().current = currentName_;
        setRow(first ? 0 : -1);
        if (std::exchange(openSoon_, false)) openRow(0);
        return;
    }
    if (model_.rowsPath() != model_.path() || currentName_.isEmpty()) return setRow(-1);
    const int row = model_.rowOf(currentName_);
    // The current file went away: its neighbour takes over, so the keyboard keeps its place.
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

bool Browser::takeReveal() { return currentRow_ >= 0 && std::exchange(reveal_, false); }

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
