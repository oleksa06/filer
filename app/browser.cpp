#include "browser.h"

#include <QDir>
#include <QFile>

QByteArray Browser::startPath;

static QByteArray homePath() { return QFile::encodeName(QDir::homePath()); }

Browser::Browser(QObject* parent) : QObject(parent) {
    connect(&model_, &core::DirModel::rowsReplaced, this, &Browser::syncRow);
    open(startPath.isEmpty() ? homePath() : startPath);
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

void Browser::go(const QByteArray& path, const QByteArray& select) {
    currentName_ = select;
    if (currentRow_ != -1) {
        currentRow_ = -1;
        emit currentRowChanged();
    }
    model_.setPath(path);
    emit locationChanged();
}

void Browser::open(const QByteArray& path) {
    const QByteArray p = core::cleanPath(path);
    if (pos_ >= 0 && p == location()) return;
    history_.resize(pos_ + 1);
    history_.append(p);
    ++pos_;
    go(p, {});
}

void Browser::openRow(int row) {
    const core::Entry* e = model_.entry(row);
    if (e && e->isDir) open(model_.entryPath(row));
}

void Browser::openCrumb(int index) {
    const QList<QByteArray> paths = crumbPaths();
    if (index >= 0 && index < paths.size()) open(paths[index]);
}

void Browser::back() {
    if (canGoBack()) go(history_[--pos_], {});
}

void Browser::forward() {
    if (canGoForward()) go(history_[++pos_], {});
}

void Browser::up() {
    const QByteArray from = location();
    if (from == "/") return;
    open(core::parentPath(from));
    currentName_ = core::baseName(from);
}

void Browser::setCurrentRow(int row) {
    const core::Entry* e = model_.entry(row);
    currentName_ = e ? e->name : QByteArray();
    if (!e) row = -1;
    if (row == currentRow_) return;
    currentRow_ = row;
    emit currentRowChanged();
}

void Browser::syncRow() {
    if (model_.rowsPath() != model_.path()) return;
    const int row = currentName_.isEmpty() ? -1 : model_.rowOf(currentName_);
    if (row == currentRow_) return;
    currentRow_ = row;
    emit currentRowChanged();
}

void Browser::setShowHidden(bool on) {
    core::ViewOptions o = model_.options();
    if (o.showHidden == on) return;
    o.showHidden = on;
    model_.setOptions(o);
    emit showHiddenChanged();
}

void Browser::sortBy(SortKey key) {
    core::ViewOptions o = model_.options();
    const auto k = core::SortKey(key);
    if (o.order.key == k) o.order.descending = !o.order.descending;
    // Newest and largest first is what people look for.
    else o.order = {k, k == core::SortKey::Date || k == core::SortKey::Size};
    model_.setOptions(o);
    emit sortChanged();
}
