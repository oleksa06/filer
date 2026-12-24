// File type by name and mode, without opening the file.
#pragma once

#include <sys/types.h>

#include <QHash>
#include <QMimeDatabase>
#include <QString>

namespace core {

struct TypeInfo {
    QString mime, kind, iconName;
};

// Caches by suffix; make one per job.
// By name, and by the first bytes when the name says little. Opens regular files only.
QString sniffMime(const QByteArray& path);

class FileTypes {
public:
    static TypeInfo describe(const QMimeType& type);
    TypeInfo lookup(const QString& name, mode_t mode, bool brokenLink);

private:
    TypeInfo byName(const QString& name);

    QMimeDatabase db_;
    QHash<QString, TypeInfo> bySuffix_;
};

}  // namespace core
