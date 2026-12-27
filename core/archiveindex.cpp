#include "core/archiveindex.h"

#include <sys/stat.h>
#include <limits.h>

#include "core/filetypes.h"
#include "core/naturalsort.h"

namespace core {

constexpr int kMaxItems = 250000;
constexpr int kReadMs = 120000;

ArchiveIndex readArchiveIndex(const QByteArray& path, const QByteArray& password, const std::atomic_bool& stop) {
    auto list = listArchive(path, stop, kMaxItems, kReadMs, password);
    ArchiveIndex out;
    out.error = list.error;
    out.locked = list.locked;
    out.more = list.more;
    if (out.locked || !out.error.isEmpty() || stop) return out;
    QHash<QByteArray, ArchiveItem> items;
    for (const ArchiveItem& item : std::as_const(list.items)) {
        if (stop) return {};
        if (item.path.isEmpty() || item.path.size() >= PATH_MAX || item.path.count('/') > 200) {
            out.more = true;
            continue;
        }
        if (items.size() >= kMaxItems) {
            out.more = true;
            break;
        }
        if (!items.value(item.path).isDir) items.insert(item.path, item);
        for (auto at = item.path.lastIndexOf('/'); at > 0; at = item.path.lastIndexOf('/', at - 1)) {
            const QByteArray dir = item.path.left(at);
            if (items.value(dir).isDir) break;
            items.insert(dir, {dir, 0, true});
        }
    }
    const auto collator = makeCollator();
    FileTypes types;
    for (const ArchiveItem& item : std::as_const(items)) {
        if (stop) return {};
        const auto display = displayName(baseName(item.path));
        const auto info = types.lookup(display, item.isDir ? S_IFDIR : S_IFREG, false);
        out.all.append(std::make_shared<Entry>(Entry{
            .name = item.path, .display = display, .sortKey = collator.sortKey(display), .mime = info.mime,
            .kind = info.kind, .iconName = info.iconName, .size = item.size, .isDir = item.isDir, .where = {}}));
    }
    sortEntries(out.all, {});
    for (const auto& e : std::as_const(out.all)) {
        const auto slash = e->name.lastIndexOf('/');
        out.folders[slash < 0 ? QByteArray() : e->name.left(slash)].append(e);
    }
    return out;
}

EntryList searchArchive(const EntryList& all, const QByteArray& folder, const QString& query, const std::atomic_bool& stop) {
    const auto prefix = folder.isEmpty() ? QByteArray() : folder + '/';
    EntryList rows;
    for (const auto& e : all) {
        if (stop) return {};
        if (e->name.startsWith(prefix) && e->display.contains(query, Qt::CaseInsensitive)) rows.append(e);
    }
    return rows;
}

}  // namespace core
