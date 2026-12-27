// Built once on an I/O thread. Names are relative to the root, including for
// implicit folders (many ZIPs contain files without their directory entries).
#pragma once

#include <QHash>

#include "core/archive.h"
#include "core/entry.h"

namespace core {

struct ArchiveIndex {
    QHash<QByteArray, EntryList> folders;
    EntryList all;
    QString error;
    bool locked = false;
    bool more = false;
};

ArchiveIndex readArchiveIndex(const QByteArray& path, const QByteArray& password, const std::atomic_bool& stop);
EntryList searchArchive(const EntryList& all, const QByteArray& folder, const QString& query, const std::atomic_bool& stop);

}  // namespace core
