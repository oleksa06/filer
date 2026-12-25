// Text files that are edited: read so that they can be written back byte for byte,
// and written so that neither a full disk nor another program costs anybody's work.
#pragma once

#include <QByteArray>
#include <QString>
#include <optional>

namespace core {

constexpr qint64 kTextLimit = 1 << 20;

// How the characters of a file are written down.
struct TextCode {
    QByteArray name = "UTF-8";
    QByteArray mark;  // the bytes in front that tell, if there are any
};

// Nothing if this is no text. `cut`: the end is missing, maybe in the middle of a character.
std::optional<QString> decodeText(const QByteArray& bytes, bool cut, TextCode& code);

struct TextFile {
    QString text;      // lines end with '\n' here, whatever they do in the file
    QByteArray bytes;  // as they were read
    TextCode code;
    QByteArray ends;   // of every line but the last: 'n' "\n", 'w' "\r\n", 'm' "\r"
    QString error;     // why it cannot be edited
};

TextFile readTextFile(const QByteArray& path);

enum class Saved {
    Done,
    Changed,  // by somebody else since it was read; nothing was written
    Gone,
    Unfit,    // there are characters its code does not know; nothing was written
    Failed,
};
struct SaveOptions {
    bool force = false;  // also if it changed: the other version goes to the trash
    bool utf8 = false;   // instead of its own code
};
struct SaveResult {
    Saved how = Saved::Failed;
    QString error;
    TextFile file;  // Done: as it is now
};

// Lines nobody touched keep their ends, also where these are mixed.
SaveResult saveTextFile(const QByteArray& path, const TextFile& was, const QString& text, SaveOptions options = {});

}  // namespace core
