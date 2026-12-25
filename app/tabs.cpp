#include "tabs.h"

QList<Tabs::Start> Tabs::startMore;

Tabs::Tabs(QObject* parent) : QAbstractListModel(parent) {
    insert(0, {});
    for (const Start& s : std::exchange(startMore, {})) insert(count(), s.path, s.select);
}

void Tabs::applyShowOnly() {
    for (Browser* b : std::as_const(tabs_)) b->applyShowOnly();
}

int Tabs::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QHash<int, QByteArray> Tabs::roleNames() const { return {{BrowserRole, "browser"}}; }

QVariant Tabs::data(const QModelIndex& index, int role) const {
    if (role != BrowserRole || index.row() < 0 || index.row() >= tabs_.size()) return {};
    return QVariant::fromValue(tabs_[index.row()]);
}

void Tabs::insert(int at, const QByteArray& path, const QList<QByteArray>& select) {
    auto* b = new Browser(this);
    if (!path.isEmpty()) b->start(path, select);
    beginInsertRows({}, at, at);
    tabs_.insert(at, b);
    endInsertRows();
    emit countChanged();
}

void Tabs::setCurrentIndex(int index) {
    if (index < 0 || index >= count() || index == current_) return;
    current_ = index;
    emit currentChanged();
}

void Tabs::add() {
    insert(current_ + 1, current()->location());
    ++current_;
    emit currentChanged();
}

void Tabs::addRow(Browser* from, int row) {
    const core::Entry* e = from->model()->entry(row);
    if (e && e->isDir) insert(current_ + 1, from->model()->entryPath(row));
}

void Tabs::close(int index) {
    if (count() < 2 || index < 0 || index >= count()) return;
    beginRemoveRows({}, index, index);
    Browser* gone = tabs_.takeAt(index);
    if (current_ > index || current_ == count()) --current_;
    endRemoveRows();
    emit countChanged();
    emit currentChanged();
    gone->deleteLater();  // its view may still be going away
}

void Tabs::next(int step) { setCurrentIndex((current_ + step + count()) % count()); }

void Tabs::leave(const QByteArray& dir) {
    for (Browser* b : std::as_const(tabs_)) b->leave(dir);
}
