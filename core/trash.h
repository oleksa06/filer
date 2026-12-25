// The trash of the freedesktop specification, shared with other programs: in the
// home folder, and one on every other disk. Files are renamed into it, never copied.
#pragma once

#include <QByteArray>

namespace core {

struct Trashed {
    QByteArray original;  // where it was
    QByteArray file;      // where it is now
    QByteArray info;      // the note about it
};

int moveToTrash(const QByteArray& path, Trashed& out);  // 0 or errno; ENOTSUP: this disk has no trash

}  // namespace core
