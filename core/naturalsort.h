// Ordering of folder rows: folders first, then the chosen key, names compared
// the way people read them ("2" before "10").
#pragma once

#include <QCollator>

#include "core/entry.h"

namespace core {

enum class SortKey { Name, Date, Size, Kind };

struct SortOrder {
    SortKey key = SortKey::Name;
    bool descending = false;
    bool operator==(const SortOrder&) const = default;
};

// One per thread: QCollator is not safe to share.
QCollator makeCollator();

// Total order: two different names never compare equal.
bool lessThan(const Entry& a, const Entry& b, SortOrder order);

void sortEntries(EntryList& list, SortOrder order);

}  // namespace core
