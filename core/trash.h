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

QByteArray homeTrash();                             // its folder "files"
bool makeHomeTrash();
// For a path inside any trash the folder "files" of it, otherwise empty. Looks at the text only.
QByteArray trashAround(const QByteArray& path);
// The note about something that lies directly in a trash; empty for anything else.
QByteArray trashNote(const QByteArray& file);
// Reads that note: where the file was. Empty if it cannot be told.
QByteArray trashOrigin(const QByteArray& file);

int moveToTrash(const QByteArray& path, Trashed& out);  // 0 or errno; ENOTSUP: this disk has no trash

}  // namespace core
