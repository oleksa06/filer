#include "archiverows.h"

#include <sys/stat.h>

#include <algorithm>
#include <map>
#include <memory>

#include "core/archive.h"
#include "core/entry.h"
#include "core/filetypes.h"
#include "core/naturalsort.h"

constexpr int kDeepest = 64;     // further folders are shown as one name
constexpr int kOpenedAtOnce = 200;

namespace {
struct Branch {
    std::map<QByteArray, std::unique_ptr<Branch>> inside;
    qint64 size = 0;
    bool isDir = false;
};
}

static void flatten(const Branch& from, int depth, const QCollator& order, core::FileTypes& types, QList<ArchiveRows::Node>& out) {
    struct Item {
        QString name;
        const Branch* branch;
    };
    QList<Item> items;
    for (const auto& [name, b] : from.inside) items.append({core::displayName(name), b.get()});
    std::ranges::stable_sort(items, [&](const Item& a, const Item& b) {
        return a.branch->isDir != b.branch->isDir ? a.branch->isDir : order.compare(a.name, b.name) < 0;
    });
    for (const Item& i : std::as_const(items)) {
        const auto at = out.size();
        const bool dir = i.branch->isDir;
        out.append({i.name, types.lookup(i.name, dir ? S_IFDIR : S_IFREG, false).iconName, dir ? QString() : core::formatSize(i.branch->size), depth, 0, dir, false});
        flatten(*i.branch, depth + 1, order, types, out);
        out[at].end = int(out.size());
    }
}

QList<ArchiveRows::Node> ArchiveRows::build(const core::ArchiveList& list) {
    Branch root;
    for (const core::ArchiveItem& item : list.items) {
        Branch* at = &root;
        QByteArray rest = item.path;
        for (int depth = 0;; ++depth) {
            const auto slash = depth < kDeepest ? rest.indexOf('/') : -1;
            auto& next = at->inside[slash < 0 ? rest : rest.left(slash)];
            if (!next) next = std::make_unique<Branch>();
            at = next.get();
            if (slash < 0) break;
            at->isDir = true;  // often the folders themselves are not listed
            rest.remove(0, slash + 1);
        }
        at->isDir = at->isDir || item.isDir;
        at->size = item.size;
    }
    QList<Node> out;
    core::FileTypes types;
    flatten(root, 0, core::makeCollator(), types, out);
    if (out.size() <= kOpenedAtOnce) {
        for (Node& n : out) n.open = n.isDir;
    } else {
        // Only as far as there is nothing to choose from.
        for (int i = 0; i < out.size() && out[i].isDir && out[i].end == (i ? out[i - 1].end : int(out.size())); ++i) out[i].open = true;
    }
    return out;
}

QList<int> ArchiveRows::visibleIn(int from, int to) const {
    QList<int> out;
    for (int i = from; i < to;) {
        out.append(i);
        i = nodes_[i].isDir && !nodes_[i].open ? nodes_[i].end : i + 1;
    }
    return out;
}

void ArchiveRows::setNodes(const QList<Node>& nodes) {
    if (nodes.isEmpty() && nodes_.isEmpty()) return;
    beginResetModel();
    nodes_ = nodes;
    shown_ = visibleIn(0, int(nodes_.size()));
    endResetModel();
}

void ArchiveRows::toggle(int row) {
    if (row < 0 || row >= shown_.size()) return;
    const int at = shown_[row];
    Node& n = nodes_[at];
    if (!n.isDir) return;
    if (n.open) {
        const auto count = visibleIn(at + 1, n.end).size();
        if (count) beginRemoveRows({}, row + 1, row + int(count));
        n.open = false;
        shown_.remove(row + 1, count);
        if (count) endRemoveRows();
    } else {
        const QList<int> more = visibleIn(at + 1, n.end);
        if (!more.isEmpty()) beginInsertRows({}, row + 1, row + int(more.size()));
        n.open = true;
        shown_ = shown_.first(row + 1) + more + shown_.sliced(row + 1);
        if (!more.isEmpty()) endInsertRows();
    }
    emit dataChanged(index(row), index(row), {OpenRole});
}

int ArchiveRows::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(shown_.size()); }

QHash<int, QByteArray> ArchiveRows::roleNames() const {
    return {{NameRole, "name"}, {IconRole, "iconName"}, {SizeRole, "sizeText"}, {DepthRole, "depth"}, {IsDirRole, "isDir"}, {OpenRole, "open"}};
}

QVariant ArchiveRows::data(const QModelIndex& index, int role) const {
    if (index.row() < 0 || index.row() >= shown_.size()) return {};
    const Node& n = nodes_[shown_[index.row()]];
    switch (role) {
        case NameRole: return n.name;
        case IconRole: return n.icon;
        case SizeRole: return n.sizeText;
        case DepthRole: return n.depth;
        case IsDirRole: return n.isDir;
        case OpenRole: return n.open;
        default: return {};
    }
}
