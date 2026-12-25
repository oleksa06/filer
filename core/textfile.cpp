#include "core/textfile.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QStringDecoder>
#include <QStringEncoder>
#include <algorithm>
#include <cerrno>
#include <memory>

#include "core/entry.h"
#include "core/fileops.h"
#include "core/fsutil.h"
#include "core/trash.h"

namespace core {

static QString tr(const char* s) { return QCoreApplication::translate("core", s); }

namespace {

QByteArray encode(const QString& text, const TextCode& code) {
    QStringEncoder to(code.name.constData(), QStringConverter::Flag::Stateless);
    return to.isValid() ? code.mark + QByteArray(to(text)) : QByteArray();
}

// Without what stands for bytes that mean nothing.
QString decode(QByteArrayView bytes, const QByteArray& name, bool* bad = nullptr) {
    QStringDecoder from(name.constData(), QStringConverter::Flag::Stateless | QStringConverter::Flag::ConvertInitialBom);
    const QString text = from.isValid() ? QString(from(bytes)) : QString();
    if (bad) *bad = !from.isValid() || from.hasError();
    return text;
}

// Takes the ends of lines apart from the lines.
QString splitEnds(const QString& raw, QByteArray& ends) {
    QString out;
    out.reserve(raw.size());
    for (qsizetype i = 0; i < raw.size(); ++i) {
        const QChar c = raw[i];
        if (c == u'\r') {
            const bool both = i + 1 < raw.size() && raw[i + 1] == u'\n';
            ends += both ? 'w' : 'm';
            i += both;
            out += u'\n';
        } else {
            if (c == u'\n') ends += 'n';
            out += c;
        }
    }
    return out;
}

QString joinEnds(const QString& text, const QByteArray& ends) {
    QString out;
    out.reserve(text.size() + ends.size());
    qsizetype line = 0;
    for (const QChar c : text) {
        if (c != u'\n') {
            out += c;
            continue;
        }
        const char e = line < ends.size() ? ends[line] : 'n';
        ++line;
        if (e != 'n') out += u'\r';
        if (e != 'm') out += u'\n';
    }
    return out;
}

// The ends for the text as it is now: lines before and after the changed ones
// keep theirs, new ones get what most have.
QByteArray endsFor(const TextFile& was, const QString& text) {
    const char kinds[] = {'n', 'w', 'm'};
    const char usual = *std::ranges::max_element(kinds, {}, [&](char k) { return was.ends.count(k); });
    const auto count = text.count(u'\n');
    if (was.ends.count(usual) == was.ends.size()) return QByteArray(count, usual);
    const auto before = std::ranges::mismatch(was.text, text).in1 - was.text.begin();
    const auto room = std::min(was.text.size(), text.size()) - before;
    qsizetype after = 0;
    while (after < room && was.text[was.text.size() - 1 - after] == text[text.size() - 1 - after]) ++after;
    const auto head = QStringView(text).first(before).count(u'\n'), tail = QStringView(text).last(after).count(u'\n');
    const auto middle = count - head - tail;
    const QByteArray old = was.ends.sliced(head, was.ends.size() - head - tail);
    return was.ends.first(head) + (old.size() == middle ? old : QByteArray(middle, usual)) + was.ends.last(tail);
}

int readAll(int fd, QByteArray& out) {
    out.clear();
    struct stat st;
    if (fstat(fd, &st) != 0) return errno;
    if (!S_ISREG(st.st_mode)) return EINVAL;
    QByteArray buffer(64 << 10, Qt::Uninitialized);
    for (off_t at = 0;;) {
        const ssize_t n = pread(fd, buffer.data(), size_t(buffer.size()), at);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return errno;
        if (n == 0) return 0;
        out.append(buffer.constData(), n);
        at += n;
        if (out.size() > 64 * kTextLimit) return EFBIG;  // it has become something else
    }
}

int writeAll(int fd, const QByteArray& bytes) {
    for (qsizetype done = 0; done < bytes.size();) {
        const ssize_t n = pwrite(fd, bytes.constData() + done, size_t(bytes.size() - done), done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return n < 0 ? errno : ENOSPC;
        done += n;
    }
    return 0;
}

Fd openFile(int dir, const QByteArray& name, int how) { return Fd(openat(dir, name.constData(), how | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC)); }

// Where a new file cannot take the place of the old one: other names of it, or
// somebody else's file. Room is made first, and what was there is put back on failure.
int overwrite(int fd, const QByteArray& bytes, const QByteArray& before) {
    int err = 0;
    if (bytes.size() > before.size()) {
        err = posix_fallocate(fd, before.size(), bytes.size() - before.size());
        if (err == EOPNOTSUPP || err == EINVAL) err = 0;
    }
    if (!err) err = writeAll(fd, bytes);
    if (!err && ftruncate(fd, bytes.size()) != 0) err = errno;
    if (!err && fsync(fd) != 0) err = errno;
    if (err) {
        writeAll(fd, before);
        if (ftruncate(fd, before.size()) == 0) fsync(fd);
    }
    return err;
}

}  // namespace

std::optional<QString> decodeText(const QByteArray& bytes, bool cut, TextCode& code) {
    code = {};
    if (const auto found = QStringConverter::encodingForData(bytes)) {
        code.name = QStringConverter::nameForEncoding(*found);
        code.mark = QByteArray(QStringEncoder(*found, QStringConverter::Flag::WriteBom)(QStringView()));
        if (code.mark.isEmpty() || !bytes.startsWith(code.mark)) {
            const QByteArray first = QByteArray(QStringEncoder(*found)(QString(QChar(0xFEFF))));
            code.mark = bytes.startsWith(first) ? first : QByteArray();
        }
        return decode(QByteArrayView(bytes).sliced(code.mark.size()), code.name);
    }
    if (bytes.left(8192).contains('\0')) return std::nullopt;
    QByteArrayView whole(bytes);
    if (cut) {
        // Do not end in the middle of a character.
        while (!whole.isEmpty() && (whole.back() & 0xC0) == 0x80) whole.chop(1);
        if (!whole.isEmpty() && (whole.back() & 0x80)) whole.chop(1);
    }
    bool bad = false;
    QString text = decode(whole, code.name, &bad);
    if (!bad) return text;
    // Old Russian text files; Latin-1 can represent any bytes.
    code.name = "windows-1251";
    if (!QStringDecoder(code.name.constData()).isValid()) code.name = "ISO-8859-1";
    return decode(whole, code.name);
}

TextFile readTextFile(const QByteArray& path) {
    TextFile out;
    const Fd fd(open(path.constData(), O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC));
    if (const int err = fd.ok() ? readAll(fd, out.bytes) : errno) {
        out.error = opErrorText(err);
        return out;
    }
    if (faccessat(AT_FDCWD, path.constData(), W_OK, AT_EACCESS) != 0) out.error = opErrorText(errno);
    else if (out.bytes.size() > kTextLimit) out.error = tr("This file is too large to be edited here");
    else if (const auto raw = decodeText(out.bytes, false, out.code)) {
        out.text = splitEnds(*raw, out.ends);
        // What cannot be put together again must not be taken apart.
        if (encode(*raw, out.code) != out.bytes) out.error = tr("This file is not pure text, and saving would damage it");
    } else out.error = tr("This file is not pure text, and saving would damage it");
    return out;
}

SaveResult saveTextFile(const QByteArray& path, const TextFile& was, const QString& text, SaveOptions options) {
    SaveResult out;
    const auto failed = [&](int err) {
        out.how = Saved::Failed;
        out.error = opErrorText(err);
        return out;
    };
    TextFile& now = out.file;
    now.text = text;
    now.ends = endsFor(was, text);
    now.code = options.utf8 ? TextCode() : was.code;
    const QString raw = joinEnds(text, now.ends);
    now.bytes = encode(raw, now.code);
    if (decode(QByteArrayView(now.bytes).sliced(std::min(now.code.mark.size(), now.bytes.size())), now.code.name) != raw) {
        out.how = Saved::Unfit;
        return out;
    }

    // The file a link points to, not the link.
    const std::unique_ptr<char, decltype(&free)> real(realpath(path.constData(), nullptr), &free);
    if (!real && errno != ENOENT) return failed(errno);
    const QByteArray target = real ? QByteArray(real.get()) : path, name = baseName(target);
    const Fd dir = openDir(AT_FDCWD, parentPath(target), true);
    if (!dir.ok()) return failed(errno);
    QByteArray there;
    struct stat st {};
    Fd old;
    if (real) {
        old = openFile(dir, name, O_RDONLY);
        if (!old.ok() || fstat(old, &st) != 0) return failed(errno);
        if (const int err = readAll(old, there)) return failed(err);
        if (faccessat(dir, name.constData(), W_OK, AT_EACCESS) != 0) return failed(errno);
    }
    const bool changed = !real || there != was.bytes;
    if (changed && !options.force) {
        out.how = real ? Saved::Changed : Saved::Gone;
        return out;
    }
    out.how = Saved::Done;
    if (real && there == now.bytes) return out;

    const auto inPlace = [&] {
        const Fd fd = openFile(dir, name, O_RDWR);
        QByteArray last;
        if (!fd.ok()) return failed(errno);
        if (const int err = readAll(fd, last)) return failed(err);
        if (last != there) {
            out.how = Saved::Changed;
            return out;
        }
        const int err = overwrite(fd, now.bytes, there);
        return err ? failed(err) : out;
    };
    if (real && (st.st_nlink > 1 || st.st_uid != geteuid())) return inPlace();

    const QByteArray temp = tempName();
    Fd fresh(openat(dir, temp.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, real ? 0600 : 0666));
    if (!fresh.ok()) return real && (errno == EACCES || errno == EPERM || errno == EROFS) ? inPlace() : failed(errno);
    const auto drop = [&] { unlinkat(dir, temp.constData(), 0); };
    if (real) {
        if (fchown(fresh, uid_t(-1), st.st_gid) != 0 && st.st_gid != getegid()) {
            drop();
            return inPlace();
        }
        copyAttributes(old, fresh);
        fchmod(fresh, st.st_mode & 07777);
    }
    int err = writeAll(fresh, now.bytes);
    if (!err && fsync(fresh) != 0) err = errno;
    if (const int e = fresh.close(); !err) err = e;
    if (err) {
        drop();
        return failed(err);
    }
    if (changed && real) {
        // Two versions, and only one can stay here.
        Trashed trashed;
        err = moveToTrash(target, trashed);
        if (err && err != ENOTSUP) {
            drop();
            return failed(err);
        }
        if (err && renameat(dir, temp.constData(), dir, name.constData()) == 0) return out;
    }
    if (changed) {
        err = renameNew(dir, temp, dir, name);
        if (err) drop();
        if (err == EEXIST) out.how = Saved::Changed;
        else if (err) return failed(err);
    } else if (renameat2(dir, temp.constData(), dir, name.constData(), RENAME_EXCHANGE) == 0) {
        // Whoever wrote to it in this very moment is found out now.
        QByteArray last;
        if (const Fd before = openFile(dir, temp, O_RDONLY); !before.ok() || readAll(before, last) != 0 || last != there) {
            renameat2(dir, temp.constData(), dir, name.constData(), RENAME_EXCHANGE);
            out.how = Saved::Changed;
        }
        drop();
    } else if (renameat(dir, temp.constData(), dir, name.constData()) != 0) {  // not every disk can exchange
        err = errno;
        drop();
        return failed(err);
    }
    fsync(dir);
    return out;
}

}  // namespace core
