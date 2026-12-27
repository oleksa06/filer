#include "core/archive.h"

#include <archive.h>
#include <archive_entry.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QStringDecoder>
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstring>
#include <memory>

#include "core/archivetool.h"
#include "core/entry.h"
#include "core/filetypes.h"
#include "core/fileops.h"
#include "core/fsutil.h"

using namespace Qt::StringLiterals;

namespace core {

static QString tr(const char* s) { return QCoreApplication::translate("core", s); }

constexpr size_t kBlock = 256 << 10;
constexpr int kDeepest = 200;

bool opensAsArchive(const QString& mime) {
    // By name, not by what they inherit: documents of offices are ZIP files as well.
    static const QSet<QString> types{
        u"application/x-7z-compressed-tar"_s, u"application/x-lzip"_s, u"application/x-lzip-compressed-tar"_s,
        u"application/zip"_s, u"application/x-7z-compressed"_s, u"application/vnd.rar"_s, u"application/x-tar"_s,
        u"application/x-compressed-tar"_s, u"application/x-bzip-compressed-tar"_s, u"application/x-bzip2-compressed-tar"_s,
        u"application/x-xz-compressed-tar"_s, u"application/x-lzma-compressed-tar"_s, u"application/x-zstd-compressed-tar"_s,
        u"application/x-lz4-compressed-tar"_s, u"application/x-tarz"_s, u"application/gzip"_s, u"application/x-bzip"_s,
        u"application/x-bzip2"_s, u"application/x-xz"_s, u"application/x-lzma"_s, u"application/zstd"_s, u"application/x-lz4"_s,
        u"application/x-compress"_s, u"application/x-cpio"_s, u"application/x-cpio-compressed"_s, u"application/x-archive"_s,
        u"application/vnd.ms-cab-compressed"_s, u"application/x-lha"_s, u"application/x-xar"_s,
        u"application/x-arj"_s, u"application/x-ms-wim"_s, u"application/x-apple-diskimage"_s,
    };
    return types.contains(mime);
}

// Packages, disk images and books may have a dedicated application of their own.
bool isArchive(const QString& mime) {
    static const QSet<QString> other{
        u"application/vnd.debian.binary-package"_s, u"application/x-rpm"_s,
        u"application/x-cd-image"_s, u"application/vnd.efi.iso"_s,
        u"application/java-archive"_s, u"application/x-java-archive"_s, u"application/vnd.android.package-archive"_s,
        u"application/vnd.comicbook+zip"_s, u"application/vnd.comicbook-rar"_s, u"application/x-alpm-package"_s,
    };
    return opensAsArchive(mime) || other.contains(mime);
}

QByteArray cleanArchiveName(const QByteArray& raw) {
    QByteArray out;
    for (const QByteArray& part : raw.split('/')) {
        if (part.isEmpty() || part == ".") continue;
        if (part == "..") return {};
        if (!out.isEmpty()) out += '/';
        out += part;
    }
    return out;
}

bool isUtf8(const QByteArray& s) {
    QStringDecoder d(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    [[maybe_unused]] const QString text = d(s);
    return !d.hasError();
}

// "photos.part2.rar": where the number begins, and its length. 0: not one of many.
static std::pair<qsizetype, qsizetype> volumeNumber(const QByteArray& name) {
    const QByteArray low = name.toLower();
    if (!low.endsWith(".rar")) return {0, 0};
    const auto part = low.lastIndexOf(".part"), from = part + 5, size = low.size() - 4 - from;
    if (part <= 0 || size <= 0) return {0, 0};
    for (auto i = from; i < from + size; ++i)
        if (low[i] < '0' || low[i] > '9') return {0, 0};
    return {from, size};
}

QByteArray firstVolume(const QByteArray& path) {
    const auto [from, size] = volumeNumber(path);
    if (!size) return path;
    QByteArray first = path;
    first.replace(from, size, QByteArray::number(1).rightJustified(size, '0'));
    return access(first.constData(), F_OK) == 0 ? first : path;
}

bool needsTool(const QByteArray& name) { return name.endsWith(".rar") || (name.endsWith(".7z") && hasSevenZip()); }

QByteArray archiveStem(const QByteArray& name) {
    if (const auto from = volumeNumber(name).first) return name.left(from - 5);
    const auto dot = name.lastIndexOf('.');
    if (dot <= 0) return name;
    const QByteArray stem = name.left(dot);
    return stem.size() > 4 && stem.toLower().endsWith(".tar") ? stem.chopped(4) : stem;
}

namespace {

// What macOS adds for itself.
bool isJunk(const QByteArray& name) { return name == "__MACOSX" || name.startsWith("__MACOSX/"); }

class Reader {
public:
    Reader(const QByteArray& path, std::function<bool()> halted)
        : fd_(open(path.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY)), halted_(std::move(halted)) {
        struct stat st;
        if (!fd_.ok()) error_ = errno;
        else if (fstat(fd_, &st) != 0 || !S_ISREG(st.st_mode)) error_ = EINVAL;
        else size_ = st.st_size;
        stem_ = archiveStem(baseName(path));
    }
    ~Reader() { close(); }
    Reader(const Reader&) = delete;

    int error() const { return error_; }  // errno of the file itself
    qint64 size() const { return size_; }

    // From the start. `charset`: for names that do not say what they are written in.
    bool start(const QByteArray& charset, const QByteArray& password) {
        close();
        index_ = -1;
        if (error_ || lseek(fd_, 0, SEEK_SET) != 0) return false;
        a_ = archive_read_new();
        // Named one by one: "all" would also start other programs for rare filters.
        archive_read_support_filter_gzip(a_);
        archive_read_support_filter_bzip2(a_);
        archive_read_support_filter_xz(a_);
        archive_read_support_filter_lzma(a_);
        archive_read_support_filter_lzip(a_);
        archive_read_support_filter_zstd(a_);
        archive_read_support_filter_lz4(a_);
        archive_read_support_filter_compress(a_);
        archive_read_support_filter_rpm(a_);
        archive_read_support_format_zip(a_);
        archive_read_support_format_7zip(a_);
        archive_read_support_format_rar(a_);
        archive_read_support_format_rar5(a_);
        archive_read_support_format_tar(a_);
        archive_read_support_format_cpio(a_);
        archive_read_support_format_ar(a_);
        archive_read_support_format_cab(a_);
        archive_read_support_format_iso9660(a_);
        archive_read_support_format_lha(a_);
        archive_read_support_format_xar(a_);
        archive_read_support_format_raw(a_);  // a single file, only packed
        if (!charset.isEmpty())
            for (const char* format : {"zip", "rar", "lha"}) archive_read_set_format_option(a_, format, "hdrcharset", charset.constData());
        if (!password.isEmpty()) archive_read_add_passphrase(a_, password.constData());
        archive_read_set_callback_data(a_, this);
        archive_read_set_read_callback(a_, &Reader::read);
        archive_read_set_skip_callback(a_, &Reader::skip);
        archive_read_set_seek_callback(a_, &Reader::seek);
        return archive_read_open1(a_) >= ARCHIVE_WARN;
    }

    // ARCHIVE_OK, ARCHIVE_EOF or an error that ends it.
    int next(archive_entry*& entry) {
        ++index_;
        int r;
        do r = archive_read_next_header(a_, &entry);
        while (r == ARCHIVE_RETRY && !halted_());
        if (r == ARCHIVE_WARN) r = ARCHIVE_OK;
        if (r == ARCHIVE_FAILED) r = ARCHIVE_FATAL;
        return r;
    }
    bool raw() const { return archive_format(a_) == ARCHIVE_FORMAT_RAW; }
    // Anything at all passes for "raw": without packing it is just some file.
    bool nothing() const { return raw() && archive_filter_code(a_, 0) == ARCHIVE_FILTER_NONE; }
    bool zip() const { return (archive_format(a_) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_ZIP; }
    // Whether it lists its content without reading all of it.
    bool indexed() const { return zip() || (archive_format(a_) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_7ZIP; }
    // libarchive crashes when asked before it knows the format.
    bool encrypted() const { return a_ && archive_format(a_) != 0 && archive_read_has_encrypted_entries(a_) > 0; }
    qint64 consumed() const { return archive_filter_bytes(a_, -1); }
    archive* handle() const { return a_; }

    QByteArray nameOf(archive_entry* e) const {
        if (raw()) return stem_;
        const char* s = archive_entry_pathname(e);
        if (!s) s = archive_entry_pathname_utf8(e);
        // Some claim to be UTF-8 and are not: then the bytes as they were.
        return s ? QByteArray(s) : odd_.value(index_);
    }
    // Names that are not UTF-8, from a first look without a charset.
    void keepOdd(const QByteArray& name) {
        if (!isUtf8(name)) odd_.insert(index_, name);
    }
    bool hasOdd() const { return !odd_.isEmpty(); }

    // Old archives keep names in the code page of a Windows long ago. Russian words
    // have letters outside ASCII in a row, western ones have them alone.
    QByteArray guessCharset() const {
        for (const QByteArray& n : odd_) {
            int run = 0;
            for (const char c : n) {
                run = c & 0x80 ? run + 1 : 0;
                if (run > 1) return "CP866";
            }
        }
        return "CP437";
    }

private:
    void close() {
        if (a_) archive_read_free(a_);
        a_ = nullptr;
    }
    static la_ssize_t read(archive* a, void* self, const void** buffer) {
        auto* r = static_cast<Reader*>(self);
        *buffer = r->buffer_.get();
        for (;;) {
            if (r->halted_()) {
                archive_set_error(a, ECANCELED, "stopped");
                return -1;
            }
            const ssize_t n = ::read(r->fd_, r->buffer_.get(), kBlock);
            if (n >= 0) return n;
            if (errno == EINTR) continue;
            r->error_ = errno;
            archive_set_error(a, errno, "read");
            return -1;
        }
    }
    static la_int64_t skip(archive*, void* self, la_int64_t by) {
        auto* r = static_cast<Reader*>(self);
        const off_t at = lseek(r->fd_, 0, SEEK_CUR);
        const off_t to = std::min<off_t>(at + by, r->size_);  // beyond the end it is damaged: reading will tell
        return at >= 0 && to > at && lseek(r->fd_, to, SEEK_SET) == to ? to - at : 0;
    }
    static la_int64_t seek(archive*, void* self, la_int64_t to, int whence) {
        const off_t at = lseek(static_cast<Reader*>(self)->fd_, to, whence);
        return at < 0 ? ARCHIVE_FATAL : at;
    }

    Fd fd_;
    std::function<bool()> halted_;
    std::unique_ptr<char[]> buffer_ = std::make_unique_for_overwrite<char[]>(kBlock);
    archive* a_ = nullptr;
    qint64 size_ = 0;
    int error_ = 0;
    QByteArray stem_;
    QHash<int, QByteArray> odd_;  // by number of the entry
    int index_ = -1;
};

qint64 timeOf(archive_entry* e) {
    return archive_entry_mtime_is_set(e) ? qint64(archive_entry_mtime(e)) * 1000000000 + archive_entry_mtime_nsec(e) : 0;
}

// Those 7-Zip reads better, or alone when there is a password.
bool forSevenZip(const QByteArray& path) {
    const Fd f(open(path.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY));
    char start[6] = {};
    struct stat st;
    if (!f.ok() || fstat(f, &st) != 0 || !S_ISREG(st.st_mode) || pread(f, start, sizeof start, 0) != sizeof start) return false;
    const QByteArrayView magic(start, sizeof start);
    return (magic == QByteArrayView("7z\xBC\xAF\x27\x1C", 6) || magic == QByteArrayView("Rar!\x1A\x07", 6)) && hasSevenZip();
}

QString needsSevenZip() { return tr("It is protected by a password. Unlocking it needs the program “7z”, which is not installed"); }

QString damaged() { return tr("This archive is damaged or of an unknown kind"); }

}  // namespace

static ArchiveList listWithLibrary(const QByteArray& path, const std::atomic_bool& stop, int most, int mostMs) {
    QElapsedTimer clock;
    clock.start();
    const auto late = [&] { return clock.elapsed() > mostMs; };
    Reader in(path, [&] { return stop || late(); });
    ArchiveList out;
    QByteArray charset;
    for (;;) {
        out = {};
        int r = in.start(charset, {}) ? ARCHIVE_OK : ARCHIVE_FATAL;
        archive_entry* e = nullptr;
        while (r == ARCHIVE_OK && (r = in.next(e)) == ARCHIVE_OK) {
            if (in.nothing()) {
                r = ARCHIVE_FATAL;
                break;
            }
            const QByteArray raw = in.nameOf(e), name = cleanArchiveName(raw);
            if ((name.isEmpty() && !raw.isEmpty()) || isJunk(name)) continue;
            if (charset.isEmpty()) in.keepOdd(raw);
            const bool dir = archive_entry_filetype(e) == AE_IFDIR;
            out.items.append({raw.isEmpty() ? QByteArray("?") : name, dir || !archive_entry_size_is_set(e) ? 0 : qint64(archive_entry_size(e)), dir});
            if (out.items.size() >= most || late()) {
                out.more = true;
                break;
            }
        }
        if (stop) return {};
        if (r != ARCHIVE_OK && r != ARCHIVE_EOF) {
            if (late()) out.more = true;
            else if (in.error()) out.error = opErrorText(in.error());
            else if (in.encrypted()) out.locked = true;
            else out.error = damaged();
        }
        if (!in.hasOdd() || !charset.isEmpty()) return out;
        charset = in.guessCharset();
    }
}

ArchiveList listArchive(const QByteArray& file, const std::atomic_bool& stop, int most, int mostMs, const QByteArray& password) {
    const QByteArray path = firstVolume(file);
    QElapsedTimer clock;
    clock.start();
    const auto halted = [&] { return stop || clock.elapsed() > mostMs; };
    if (forSevenZip(path)) return listWithTool(path, password, halted, most);
    ArchiveList out = listWithLibrary(path, stop, most, mostMs);
    if (out.error.isEmpty() || !out.items.isEmpty() || stop || !hasSevenZip()) return out;
    struct stat st;
    if (stat(path.constData(), &st) != 0 || !S_ISREG(st.st_mode)) return out;
    ArchiveList other = listWithTool(path, password, halted, most);  // it knows more kinds
    return other.error.isEmpty() && (other.locked || !other.items.isEmpty()) ? other : out;
}

bool ArchiveJob::wants(const QByteArray& name) const {
    if (members.isEmpty() || members.contains(name)) return true;
    for (auto i = name.indexOf('/'); i >= 0; i = name.indexOf('/', i + 1))
        if (members.contains(name.left(i))) return true;
    return false;
}

// ---- unpacking

namespace {

class Unpacker {
public:
    Unpacker(int folder, const ArchiveJob& job) : root_(folder), job_(job) {}

    // Every folder on the way is opened without following links, so a link that
    // came out of the archive cannot lead anywhere.
    int dirOf(const QByteArray& path, int& err) {
        const auto slash = path.lastIndexOf('/');
        if (slash < 0) return root_;
        const QByteArray dir = path.left(slash);
        if (open_.ok() && dir == openPath_) return open_;
        int at = root_;
        Fd held;
        for (const QByteArray& part : dir.split('/')) {
            if (mkdirat(at, part.constData(), 0777) != 0 && errno != EEXIST) {
                err = errno;
                return -1;
            }
            Fd next(openat(at, part.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
            if (!next.ok()) {
                err = errno;
                return -1;
            }
            held = std::move(next);
            at = held;
        }
        open_ = std::move(held);
        openPath_ = dir;
        return open_;
    }

    // 0, or errno of the disk; -1: the archive is at fault, see `data`.
    int put(archive* a, archive_entry* e, const QByteArray& path, const std::function<void(qint64)>& wrote, int& data) {
        int err = 0;
        const int dir = dirOf(path, err);
        if (dir < 0) return err;
        const QByteArray name = path.mid(path.lastIndexOf('/') + 1);
        const auto type = archive_entry_filetype(e);
        const mode_t mode = archive_entry_perm(e) & 0777;
        const qint64 time = timeOf(e);
        const timespec times[] = {{0, UTIME_OMIT}, {time_t(time / 1000000000), time ? long(time % 1000000000) : UTIME_OMIT}};
        if (type == AE_IFDIR) {
            // Ours to write in, whatever it says: things go inside.
            if (mkdirat(dir, name.constData(), mode ? mode | 0700 : 0777) != 0) {
                struct stat st;
                if (errno != EEXIST) return errno;
                if (statAt(dir, name, st) != 0 || !S_ISDIR(st.st_mode)) return EEXIST;
            }
            if (time) dirs_.append({path, time});
            return 0;
        }
        // The same name twice: the later one counts, as everywhere.
        if (unlinkat(dir, name.constData(), 0) != 0 && errno != ENOENT) return errno;
        if (const char* to = archive_entry_hardlink(e)) {
            const QByteArray target = cleanArchiveName(to);
            if (target.isEmpty()) return EINVAL;
            const auto slash = target.lastIndexOf('/');
            Fd from(openat(root_, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
            if (slash > 0)
                for (const QByteArray& part : target.left(slash).split('/')) {
                    from = Fd(openat(from, part.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
                    if (!from.ok()) return errno;
                }
            return linkat(from, target.mid(slash + 1).constData(), dir, name.constData(), 0) == 0 ? 0 : errno;
        }
        if (type == AE_IFLNK) {
            const char* to = archive_entry_symlink(e);
            if (!to || symlinkat(to, dir, name.constData()) != 0) return to ? errno : EINVAL;
            utimensat(dir, name.constData(), times, AT_SYMLINK_NOFOLLOW);
            return 0;
        }
        Fd out(openat(dir, name.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode ? mode | 0600 : 0666));
        if (!out.ok()) return errno;
        qint64 end = 0;
        for (;;) {
            const void* block;
            size_t size;
            la_int64_t at;
            data = archive_read_data_block(a, &block, &size, &at);
            if (data == ARCHIVE_EOF) break;
            if (data == ARCHIVE_RETRY) continue;
            if (data < ARCHIVE_WARN || job_.halted()) {
                out.close();
                unlinkat(dir, name.constData(), 0);
                return -1;
            }
            for (size_t done = 0; done < size;) {
                const ssize_t n = pwrite(out, static_cast<const char*>(block) + done, size - done, at + off_t(done));
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) {
                    err = n < 0 ? errno : ENOSPC;
                    unlinkat(dir, name.constData(), 0);
                    return err;
                }
                done += size_t(n);
            }
            end = std::max(end, qint64(at) + qint64(size));
            wrote(qint64(size));
        }
        if (archive_entry_size_is_set(e)) end = std::max(end, qint64(archive_entry_size(e)));  // ends in a hole
        struct stat st;
        if (fstat(out, &st) == 0 && st.st_size < end && ftruncate(out, end) != 0) return errno;
        futimens(out, times);
        return out.close();
    }

    // Folders last: putting things in changed their times.
    void finish() {
        for (auto d = dirs_.crbegin(); d != dirs_.crend(); ++d) {
            int err = 0;
            const int dir = dirOf(d->first, err);
            const timespec times[] = {{0, UTIME_OMIT}, {time_t(d->second / 1000000000), long(d->second % 1000000000)}};
            if (dir >= 0) utimensat(dir, d->first.mid(d->first.lastIndexOf('/') + 1).constData(), times, AT_SYMLINK_NOFOLLOW);
        }
    }

private:
    int root_;
    const ArchiveJob& job_;
    Fd open_;
    QByteArray openPath_;
    QList<std::pair<QByteArray, qint64>> dirs_;
};

}  // namespace

static Unpacked unpackWithLibrary(const QByteArray& path, int folder, const QByteArray& password, const ArchiveJob& job) {
    Reader in(path, job.halted);
    if (in.error()) {
        job.failed(path, opErrorText(in.error()));
        return Unpacked::Broken;
    }
    OpProgress& p = job.progress;
    const auto end = [&](int r) {
        if (r == ARCHIVE_EOF) return Unpacked::Done;
        if (job.halted()) return Unpacked::Stopped;
        if (in.error()) job.failed(path, opErrorText(in.error()));
        else if (in.encrypted() && !in.zip()) job.failed(path, needsSevenZip());
        else return Unpacked::NotAnArchive;
        return Unpacked::Broken;
    };

    // Where there is a list of contents, it tells the size and how names are written.
    QByteArray charset;
    archive_entry* e = nullptr;
    if (!in.start({}, {})) return end(ARCHIVE_FATAL);
    int r = in.next(e);
    if (r == ARCHIVE_OK && in.nothing()) return Unpacked::NotAnArchive;
    const bool indexed = r == ARCHIVE_OK && in.indexed();
    qint64 total = 0;
    for (; r == ARCHIVE_OK && indexed; r = in.next(e)) {
        if (job.halted()) return Unpacked::Stopped;
        if (job.members.isEmpty() && in.zip() && archive_entry_is_encrypted(e) && password.isEmpty()) return Unpacked::Locked;
        if (archive_entry_size_is_set(e) && job.wants(cleanArchiveName(in.nameOf(e))))
            total += std::clamp<qint64>(archive_entry_size(e), 0, LLONG_MAX - total);
        in.keepOdd(in.nameOf(e));
    }
    if (r != ARCHIVE_OK && r != ARCHIVE_EOF) return end(r);
    if (in.hasOdd()) charset = in.guessCharset();
    p.totalBytes += indexed ? total : in.size();

    if (!in.start(charset, password)) return end(ARCHIVE_FATAL);
    Unpacker out(folder, job);
    bool opened = password.isEmpty();  // the password has proved right
    const qint64 before = p.bytes;
    while ((r = in.next(e)) == ARCHIVE_OK) {
        if (job.halted()) return Unpacked::Stopped;
        const QByteArray raw = in.nameOf(e), name = cleanArchiveName(raw);
        const auto type = archive_entry_filetype(e);
        if (isJunk(name) || !job.wants(name)) continue;
        if (in.zip() && archive_entry_is_encrypted(e) && password.isEmpty()) return Unpacked::Locked;
        if (name.isEmpty()) {
            if (raw.contains("..")) job.failed(raw, tr("Left out: it would land outside the folder"));
            else if (raw.isEmpty()) job.failed(path, tr("A file without a name was left out"));
            continue;
        }
        // Nobody could open or delete folders this deep.
        if (name.size() >= PATH_MAX || name.count('/') > kDeepest) {
            job.failed(name.left(NAME_MAX), opErrorText(ENAMETOOLONG));
            continue;
        }
        p.setCurrent(name);
        if (type && type != AE_IFREG && type != AE_IFDIR && type != AE_IFLNK) {
            job.failed(name, tr("Left out: not a file or a folder"));
            continue;
        }
        int data = ARCHIVE_OK;
        const int err = out.put(in.handle(), e, name, [&](qint64 n) {
            if (indexed) p.bytes += n;
            else p.bytes = before + in.consumed();
            job.step();
        }, data);
        if (job.halted()) return Unpacked::Stopped;
        if (err < 0) {
            const bool locked = in.zip() && archive_entry_is_encrypted(e);
            if (locked && !opened) return Unpacked::Locked;
            if (in.error() || data == ARCHIVE_FATAL) return end(ARCHIVE_FATAL);
            job.failed(name, !in.zip() && in.encrypted() ? needsSevenZip() : tr("This part of the archive is damaged"));
        } else if (err > 0) {
            job.writeFailed(name, err);
            if (job.halted()) return Unpacked::Stopped;
        } else if (archive_entry_is_encrypted(e) && type == AE_IFREG) opened = true;
        job.step();
    }
    if (r != ARCHIVE_EOF) return end(r);
    out.finish();
    p.bytes = before + (indexed ? total : in.size());
    return Unpacked::Done;
}

Unpacked unpackArchive(const QByteArray& path, int folder, const QByteArray& password, const ArchiveJob& job) {
    if (forSevenZip(path)) return unpackWithTool(path, folder, password, job);
    const qint64 total = job.progress.totalBytes;
    const Unpacked how = unpackWithLibrary(path, folder, password, job);
    QList<QByteArray> names;
    if (how != Unpacked::NotAnArchive || !hasSevenZip() || listNames(folder, names) != 0 || !names.isEmpty()) return how;
    job.progress.totalBytes = total;
    return unpackWithTool(path, folder, password, job);  // it knows more kinds
}

// ---- packing

namespace {

// Raw bytes are fine in a TAR.
bool isTar(const QByteArray& name) { return name.endsWith(".tar") || name.contains(".tar."); }

// A ZIP says its names are UTF-8, and other bytes would make the file nameless.
QByteArray zipName(const QByteArray& name) {
    if (isUtf8(name)) return name;
    QByteArray out;
    for (const char c : name) out += c & 0x80 ? '%' + QByteArray(1, c).toHex().toUpper() : QByteArray(1, c);
    return out;
}

class Packer {
public:
    Packer(int file, const QByteArray& name, const QByteArray& password, const ArchiveJob& job)
        : tar_(isTar(name)), zip_(!tar_ && !name.endsWith(".7z")), file_(file), job_(job), a_(archive_write_new()), e_(archive_entry_new()) {
        if (tar_) archive_write_set_format_gnutar(a_);
        else if (zip_) archive_write_set_format_zip(a_);
        else archive_write_set_format_7zip(a_);
        int r = ARCHIVE_OK;
        if (name.endsWith(".gz")) r = archive_write_add_filter_gzip(a_);
        else if (name.endsWith(".bz2")) r = archive_write_add_filter_bzip2(a_);
        else if (name.endsWith(".xz")) r = archive_write_add_filter_xz(a_), archive_write_set_filter_option(a_, "xz", "threads", "0");
        else if (name.endsWith(".zst")) r = archive_write_add_filter_zstd(a_), archive_write_set_filter_option(a_, "zstd", "threads", "0");
        // Better none than one that is not locked although it should be.
        if (!password.isEmpty() && (!zip_ || archive_write_set_format_option(a_, "zip", "encryption", "aes256") != ARCHIVE_OK ||
                                    archive_write_set_passphrase(a_, password.constData()) != ARCHIVE_OK)) {
            job_.failed({}, tr("This kind of archive cannot have a password"));
            return;
        }
        if (r < ARCHIVE_WARN) {
            job_.failed({}, QString::fromLocal8Bit(archive_error_string(a_)));
            return;
        }
        archive_write_set_bytes_per_block(a_, 0);
        ok_ = archive_write_open2(a_, this, nullptr, &Packer::write, nullptr, nullptr) == ARCHIVE_OK;
    }
    ~Packer() {
        archive_entry_free(e_);
        archive_write_free(a_);
    }
    Packer(const Packer&) = delete;

    bool ok() const { return ok_ && !job_.halted(); }
    bool finish() { return ok() && archive_write_close(a_) == ARCHIVE_OK && !failed_; }

    void add(int dir, const QByteArray& from, const QByteArray& path, const QByteArray& name) {
        if (!ok()) return;
        struct stat st;
        if (const int err = statAt(dir, from, st)) return job_.failed(path, opErrorText(err));
        job_.progress.setCurrent(path);
        archive_entry_clear(e_);
        archive_entry_set_perm(e_, st.st_mode & 0777);
        archive_entry_set_mtime(e_, st.st_mtim.tv_sec, st.st_mtim.tv_nsec);
        if (S_ISDIR(st.st_mode)) {
            const Fd d = openDir(dir, from);
            QList<QByteArray> names;
            int err = d.ok() ? 0 : errno;
            if (!err) err = listNames(d, names);
            if (err) return job_.failed(path, opErrorText(err));
            archive_entry_set_filetype(e_, AE_IFDIR);
            archive_entry_copy_pathname(e_, (name + '/').constData());
            if (!header(path)) return;
            count();
            std::ranges::sort(names);
            for (const QByteArray& n : std::as_const(names)) add(d, n, joinPath(path, n), name + '/' + stored(n));
            return;
        }
        archive_entry_copy_pathname(e_, name.constData());
        if (S_ISLNK(st.st_mode)) {
            char to[PATH_MAX];
            const ssize_t n = readlinkat(dir, from.constData(), to, sizeof to);
            if (n < 0) return job_.failed(path, opErrorText(errno));
            archive_entry_set_filetype(e_, AE_IFLNK);
            archive_entry_copy_symlink(e_, QByteArray(to, n).constData());
            if (header(path)) count();
            return;
        }
        if (!S_ISREG(st.st_mode)) return job_.failed(path, tr("Left out: not a file or a folder"));
        const Fd in(openat(dir, from.constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
        if (!in.ok() || fstat(in, &st) != 0 || !S_ISREG(st.st_mode)) return job_.failed(path, opErrorText(in.ok() ? EINVAL : errno));
        archive_entry_set_filetype(e_, AE_IFREG);
        archive_entry_set_size(e_, st.st_size);
        if (!zip_) {}
        else if (isPacked(name)) archive_write_zip_set_compression_store(a_);
        else archive_write_zip_set_compression_deflate(a_);
        if (!header(path)) return;
        qint64 left = st.st_size;
        while (left > 0 && ok()) {
            const ssize_t n = read(in, buffer_.get(), size_t(std::min<qint64>(left, kBlock)));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) {
                // The size is written already, so the archive cannot leave it out any more.
                job_.failed(path, n < 0 ? opErrorText(errno) : tr("It changed while it was being read"));
                memset(buffer_.get(), 0, kBlock);
                while (left > 0 && ok() && put(std::min<qint64>(left, kBlock))) left -= std::min<qint64>(left, kBlock);
                break;
            }
            if (!put(n)) return;
            left -= n;
            job_.progress.bytes += n;
            job_.step();
        }
        count();
    }

    QByteArray stored(const QByteArray& name) const { return tar_ ? name : zipName(name); }

private:
    // Photos, films and archives do not get smaller, only slower.
    bool isPacked(const QByteArray& name) {
        const QString mime = types_.lookup(displayName(baseName(name)), S_IFREG, false).mime;
        if (mime.startsWith("video/"_L1) || isArchive(mime)) return true;
        if (mime.startsWith("audio/"_L1)) return !mime.contains("wav"_L1) && !mime.contains("aiff"_L1);
        static const QSet<QString> packed{u"image/jpeg"_s, u"image/png"_s, u"image/webp"_s, u"image/heif"_s, u"image/avif"_s, u"image/gif"_s, u"application/epub+zip"_s};
        return packed.contains(mime);
    }
    bool header(const QByteArray& path) {
        if (archive_write_header(a_, e_) >= ARCHIVE_WARN) return true;
        if (!failed_) job_.failed(path, QString::fromLocal8Bit(archive_error_string(a_)));
        if (archive_errno(a_) == ENOMEM || failed_) ok_ = false;
        return false;
    }
    bool put(qint64 n) {
        for (qint64 done = 0; done < n;) {
            const la_ssize_t w = archive_write_data(a_, buffer_.get() + done, size_t(n - done));
            if (w <= 0) {
                ok_ = false;
                if (!failed_ && !job_.halted()) job_.failed({}, QString::fromLocal8Bit(archive_error_string(a_)));
                return false;
            }
            done += w;
        }
        return true;
    }
    void count() {
        ++job_.progress.items;
        job_.step();
    }
    static la_ssize_t write(archive* a, void* self, const void* data, size_t size) {
        auto* p = static_cast<Packer*>(self);
        for (;;) {
            if (p->failed_) return -1;
            const ssize_t n = ::write(p->file_, data, size);
            if (n > 0) return n;
            if (n < 0 && errno == EINTR) continue;
            p->failed_ = true;
            const int err = n < 0 ? errno : ENOSPC;
            archive_set_error(a, err, "write");
            p->job_.writeFailed({}, err);
            return -1;
        }
    }

    const bool tar_, zip_;
    int file_;
    const ArchiveJob& job_;
    archive* a_;
    archive_entry* e_;
    FileTypes types_;
    std::unique_ptr<char[]> buffer_ = std::make_unique_for_overwrite<char[]>(kBlock);
    bool ok_ = false, failed_ = false;
};

}  // namespace

bool packArchive(const QList<PackItem>& items, int file, const QByteArray& name, const QByteArray& password, const ArchiveJob& job) {
    Packer out(file, name, password, job);
    for (const PackItem& i : items) out.add(AT_FDCWD, i.path, i.path, out.stored(i.name));
    return out.finish();
}

}  // namespace core
