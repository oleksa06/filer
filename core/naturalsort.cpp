#include "core/naturalsort.h"

#include <QLocale>
#include <algorithm>

namespace core {

QCollator makeCollator() {
    QLocale loc = QLocale::system().collation();
    // The C locale compares bytes and ignores numeric mode.
    if (loc.language() == QLocale::C) loc = QLocale(QLocale::English);
    QCollator c(loc);
    c.setNumericMode(true);
    c.setCaseSensitivity(Qt::CaseInsensitive);
    return c;
}

bool lessThan(const Entry& a, const Entry& b, SortOrder order) {
    // Search results: this folder first, then the better matches.
    if (a.where.isEmpty() != b.where.isEmpty()) return a.where.isEmpty();
    if (order.key == SortKey::Name && a.rank != b.rank) return a.rank < b.rank;
    if (a.isDir != b.isDir) return a.isDir;
    int c = 0;
    switch (order.key) {
        case SortKey::Name: break;
        case SortKey::Date: c = a.mtimeNs < b.mtimeNs ? -1 : a.mtimeNs > b.mtimeNs; break;
        case SortKey::Size: {
            // The size of a folder's inode means nothing to people.
            const qint64 x = a.isDir ? a.dirSize : a.size, y = b.isDir ? b.dirSize : b.size;
            c = x < y ? -1 : x > y;
            break;
        }
        case SortKey::Kind: c = a.kind.compare(b.kind, Qt::CaseInsensitive); break;
    }
    if (c != 0) return order.descending ? c > 0 : c < 0;
    c = a.sortKey.compare(b.sortKey);
    if (c == 0) c = a.name.compare(b.name);
    // Ties inside another key always read A to Z.
    return order.key == SortKey::Name && order.descending ? c > 0 : c < 0;
}

void sortEntries(EntryList& list, SortOrder order) {
    std::sort(list.begin(), list.end(),
              [order](const EntryPtr& a, const EntryPtr& b) { return lessThan(*a, *b, order); });
}

}  // namespace core
