#include "core/archivetool.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QCoreApplication>
#include <cerrno>

#include "core/entry.h"
#include "core/fileops.h"
#include "core/fsutil.h"
#include "core/helper.h"

namespace core {

static QString tr(const char* s) { return QCoreApplication::translate("core", s); }

bool hasSevenZip() { return !findHelper("7z").isEmpty(); }
bool hasRar() { return !findHelper("rar").isEmpty(); }

namespace {

// Pieces of output as whole lines.
class Lines {
public:
    explicit Lines(std::function<void(const QByteArray&)> line) : line_(std::move(line)) {}
    void add(QByteArrayView text) {
        rest_ += text;
        qsizetype from = 0;
        for (qsizetype to; (to = rest_.indexOf('\n', from)) >= 0; from = to + 1) line_(rest_.mid(from, to - from));
        rest_.remove(0, from);
    }
    void end() {
        if (!rest_.isEmpty()) line_(std::exchange(rest_, {}));
    }

private:
    std::function<void(const QByteArray&)> line_;
    QByteArray rest_;
};

// The second line answers a second question, should there be one.
QByteArray twice(const QByteArray& password) { return password.isEmpty() ? QByteArray() : password + '\n' + password + '\n'; }

// "… 45% …": the last number of that sort, or -1.
int percentIn(QByteArrayView text) {
    const auto sign = text.lastIndexOf('%');
    auto from = sign;
    while (from > 0 && text[from - 1] >= '0' && text[from - 1] <= '9') --from;
    return sign > from ? std::min(100, text.sliced(from, sign - from).toInt()) : -1;
}

bool noRoom(QByteArrayView text) { return text.contains("No space left") || text.contains("Not enough space") || text.contains("Write error"); }

// Nothing that comes out of an archive runs as somebody else, and all of it can be deleted.
int tame(int dir, int depth = 0) {
    if (depth > 500) return ENAMETOOLONG;
    QList<QByteArray> names;
    if (const int err = listNames(dir, names)) return err;
    for (const QByteArray& name : std::as_const(names)) {
        struct stat st;
        if (const int err = statAt(dir, name, st)) return err;
        if (S_ISLNK(st.st_mode)) continue;
        const bool isDir = S_ISDIR(st.st_mode);
        const mode_t mode = (st.st_mode & 0777) | (isDir ? 0700 : 0600);
        if (mode != (st.st_mode & 07777) && fchmodat(dir, name.constData(), mode, AT_SYMLINK_NOFOLLOW) != 0) return errno;
        if (!isDir) continue;
        const Fd next = openDir(dir, name);
        if (!next.ok()) return errno;
        if (const int err = tame(next, depth + 1)) return err;
    }
    return 0;
}

}  // namespace

ArchiveList listWithTool(const QByteArray& path, const QByteArray& password, const std::function<bool()>& halted, int most) {
    ArchiveList out;
    ArchiveItem item;
    const auto flush = [&] {
        if (!item.path.isEmpty() && out.items.size() < most) out.items.append(item);
        else if (!item.path.isEmpty()) out.more = true;
        item = {};
    };
    Lines lines([&](const QByteArray& line) {
        const auto value = [&](const char* key) { return line.startsWith(key) ? line.sliced(qstrlen(key)) : QByteArray(); };
        if (line.startsWith("Path = ")) {
            flush();
            item.path = cleanArchiveName(value("Path = "));
        } else if (line.startsWith("Size = ")) item.size = value("Size = ").toLongLong();
        else if (line == "Folder = +" || line.startsWith("Attributes = D")) item.isDir = true;
    });
    const int code = runHelper({findHelper("7z"), {"l", "-slt", "-ba", "-spd", "-sccUTF-8", "-bse1", "--", path}, -1, twice(password)}, [&] { return out.locked || out.more || halted(); },
                               [&](QByteArrayView text, bool) {
                                   if (text.contains(password.isEmpty() ? "Enter password" : "Wrong password")) out.locked = true;
                                   else lines.add(text);
                               });
    lines.end();
    flush();
    if (out.locked) return {.items = {}, .more = false, .locked = true, .error = {}};
    if (code == kHalted) out.more = true;
    else if (code != 0) out.error = tr("This archive is damaged or of an unknown kind");
    return out;
}

Unpacked unpackWithTool(const QByteArray& path, int folder, const QByteArray& password, const ArchiveJob& job) {
    struct stat st;
    if (stat(path.constData(), &st) != 0 || !S_ISREG(st.st_mode)) return Unpacked::NotAnArchive;
    OpProgress& p = job.progress;
    const qint64 before = p.bytes;
    p.totalBytes += st.st_size;
    p.setCurrent(path);
    bool locked = false;
    int reported = 0;
    bool full = false;
    Lines errors([&](const QByteArray& line) {
        if (line.contains("Wrong password")) locked = true;
        if (noRoom(line)) full = true;
        if (locked || full || !line.startsWith("ERROR: ")) return;
        const auto colon = line.indexOf(" : ");
        if (colon < 0) return;
        ++reported;
        job.failed(line.sliced(colon + 3), line.contains("link") ? tr("Left out: a link that leads outside") : tr("This part of the archive is damaged"));
    });
    QByteArrayList args{"x", "-y", "-spd", "-sccUTF-8", "-bso0", "-bsp1", "-bse2", "--", path};
    // -spd makes literal names containing '*' and '?' work. Never pass a list file.
    for (const QByteArray& member : job.members) args.append(member);
    const int code = runHelper({findHelper("7z"), args, folder, twice(password)},
                               [&] { return locked || full || job.halted(); },
                               [&](QByteArrayView text, bool error) {
                                   if (error) return errors.add(text);
                                   if (const int percent = percentIn(text); percent >= 0) p.bytes = std::max<qint64>(p.bytes, before + st.st_size / 100 * percent);
                                   job.step();
                               });
    errors.end();
    if (job.halted()) return Unpacked::Stopped;
    // Asked for a password and got none.
    if (locked || (password.isEmpty() && code == 255)) return Unpacked::Locked;
    if (full) {
        job.writeFailed({}, ENOSPC);
        return Unpacked::Broken;
    }
    if (code != 0 && code != 1 && !reported) return Unpacked::NotAnArchive;
    if (const int err = tame(folder)) {
        job.writeFailed({}, err);
        return Unpacked::Broken;
    }
    p.bytes = before + st.st_size;
    return Unpacked::Done;
}

namespace {

// Looks for what the programs would stumble over, or wait for: it is left out and said.
class Survey {
public:
    Survey(bool rar, const ArchiveJob& job) : rar_(rar), job_(job) {}
    QByteArrayList out;  // names in the archive for 7-Zip, full paths for RAR
    qint64 things = 0;

    void look(int dir, const QByteArray& from, const QByteArray& path, const QByteArray& name) {
        if (job_.halted()) return;
        struct stat st;
        const auto leave = [&](const QString& why) {
            job_.failed(path, why);
            out.append(rar_ ? path : name);
        };
        if (const int err = statAt(dir, from, st)) return leave(opErrorText(err));
        if (rar_ && (!isUtf8(from) || from.contains('\n'))) return leave(tr("RAR cannot keep this name"));
        ++things;
        if (S_ISLNK(st.st_mode)) return;
        if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) return leave(tr("Left out: not a file or a folder"));
        if (S_ISREG(st.st_mode)) {
            if (faccessat(dir, from.constData(), R_OK, AT_EACCESS) != 0) leave(opErrorText(errno));
            return;
        }
        const Fd d = openDir(dir, from);
        QList<QByteArray> names;
        int err = d.ok() ? 0 : errno;
        if (!err) err = listNames(d, names);
        if (err) return leave(opErrorText(err));
        for (const QByteArray& n : std::as_const(names)) look(d, n, joinPath(path, n), name + '/' + n);
    }

private:
    bool rar_;
    const ArchiveJob& job_;
};

}  // namespace

bool packWithTool(const QList<PackItem>& items, int folder, const QByteArray& name, const QByteArray& password, const ArchiveJob& job) {
    const bool rar = name.endsWith(".rar");
    const QByteArray program = findHelper(rar ? "rar" : "7z");
    if (program.isEmpty()) {
        job.failed({}, tr("This needs the program “%1”, which is not installed").arg(rar ? QStringLiteral("rar") : QStringLiteral("7z")));
        return false;
    }
    Survey survey(rar, job);
    QByteArrayList paths;
    for (const PackItem& i : items) {
        // Both programs call things as they are called on disk.
        if (i.name != baseName(i.path)) job.failed(i.path, tr("Another one of this name is in the archive already"));
        else if (rar && (i.path.contains('*') || i.path.contains('?'))) job.failed(i.path, tr("RAR cannot keep this name"));
        else {
            const auto before = survey.out.size();
            survey.look(AT_FDCWD, i.path, i.path, i.name);
            if (survey.out.size() == before || !survey.out.contains(rar ? i.path : i.name)) paths.append(i.path);
        }
    }
    if (paths.isEmpty() || job.halted()) return false;

    QByteArrayList args;
    if (rar) args = {"a", "-cfg-", "-ep1", "-ol", "-y", "-idc"};
    else args = {"a", "-t7z", "-spd", "-snl", "-y", "-sccUTF-8", "-bso0", "-bsp1", "-bse2"};
    if (!password.isEmpty()) args += rar ? QByteArrayList{"-hp"} : QByteArrayList{"-p", "-mhe=on"};
    for (const QByteArray& x : std::as_const(survey.out)) args.append((rar ? "-x" : "-x!") + x);
    args += {"--", name};
    args += paths;

    OpProgress& p = job.progress;
    QByteArray words;
    const int code = runHelper({program, args, folder, twice(password)}, job.halted,
                               [&](QByteArrayView text, bool error) {
                                   if (error && words.size() < 4096) words += text;
                                   if (const int percent = percentIn(text); percent >= 0) p.bytes = std::max<qint64>(p.bytes, p.totalBytes / 100 * percent);
                                   job.step();
                               });
    if (job.halted()) return false;
    // Files that changed or vanished meanwhile: the archive is complete without them.
    const bool made = code == 0 || code == 1 || (rar && (code == 6 || code == 10));
    if (!made) {
        if (noRoom(words)) job.writeFailed({}, ENOSPC);
        else job.failed({}, code == kNotStarted ? tr("“%1” could not be started").arg(displayName(program)) : tr("“%1” failed: %2").arg(displayName(baseName(program)), displayName(words.simplified().left(200))));
        return false;
    }
    if (code != 0 && survey.out.isEmpty()) job.failed({}, tr("Some files changed or could not be read, and were left out"));
    p.items = survey.things;
    p.bytes = p.totalBytes.load();
    return true;
}

}  // namespace core
