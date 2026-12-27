// Archives: packed, looked into and unpacked again, also hostile and broken ones.
#include <archive.h>
#include <archive_entry.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QStringEncoder>
#include <QTemporaryDir>
#include <QTest>

#include "core/archive.h"
#include "core/archiveindex.h"
#include "core/archivetool.h"
#include "core/entry.h"
#include "core/fileops.h"
#include "core/filetypes.h"
#include "core/helper.h"
#include "core/fsutil.h"

using namespace core;
using namespace Qt::StringLiterals;

struct Part {
    QByteArray name, body;
    int type = AE_IFREG;
    QByteArray link = {};
    int mode = 0644;
};

class TestArchive : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> tmp_;
    QByteArray dir_;

    static QByteArray read(const QByteArray& path) {
        const Fd f(open(path.constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK));
        if (!f.ok()) return "<missing>";
        QByteArray out;
        char buffer[65536];
        for (ssize_t n; (n = ::read(f, buffer, sizeof buffer)) > 0;) out.append(buffer, n);
        return out;
    }
    static void write(const QByteArray& path, const QByteArray& body) {
        const Fd f(open(path.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644));
        QVERIFY(f.ok());
        QCOMPARE(::write(f, body.constData(), size_t(body.size())), body.size());
    }
    static QList<QByteArray> names(const QByteArray& dir) {
        QList<QByteArray> out;
        const Fd d = openDir(AT_FDCWD, dir);
        if (d.ok()) listNames(d, out);
        std::ranges::sort(out);
        return out;
    }
    static mode_t modeOf(const QByteArray& path) {
        struct stat st;
        return lstat(path.constData(), &st) == 0 ? st.st_mode : 0;
    }
    static QByteArray noise(qsizetype size) {
        QByteArray out(size, '\0');
        QRandomGenerator(3).fillRange(reinterpret_cast<quint32*>(out.data()), size / 4);
        return out;
    }

    void make(const QByteArray& path, const QList<Part>& parts, int format, int filter = ARCHIVE_FILTER_NONE, const QByteArray& password = {}) {
        archive* a = archive_write_new();
        archive_write_set_format(a, format);
        archive_write_add_filter(a, filter);
        if (!password.isEmpty()) {
            QCOMPARE(archive_write_set_options(a, "zip:encryption=aes256"), ARCHIVE_OK);
            archive_write_set_passphrase(a, password.constData());
        }
        QCOMPARE(archive_write_open_filename(a, path.constData()), ARCHIVE_OK);
        for (const Part& p : parts) {
            archive_entry* e = archive_entry_new();
            archive_entry_copy_pathname(e, p.name.constData());
            archive_entry_set_mtime(e, 1000000000, 0);
            archive_entry_set_perm(e, p.mode);
            if (p.type == 0) archive_entry_copy_hardlink(e, p.link.constData());
            else archive_entry_set_filetype(e, p.type);
            if (p.type == AE_IFLNK) archive_entry_copy_symlink(e, p.link.constData());
            archive_entry_set_size(e, p.type == AE_IFREG ? p.body.size() : 0);
            QVERIFY2(archive_write_header(a, e) >= ARCHIVE_WARN, archive_error_string(a));
            if (p.type == AE_IFREG) archive_write_data(a, p.body.constData(), size_t(p.body.size()));
            archive_entry_free(e);
        }
        QCOMPARE(archive_write_close(a), ARCHIVE_OK);
        archive_write_free(a);
    }

    std::atomic_bool stop_ = false;
    std::unique_ptr<OpProgress> progress_;
    OpResult run(const OpRequest& q, const std::function<void()>& step = {}) {
        stop_ = false;
        progress_ = std::make_unique<OpProgress>();
        return runOp(q, {stop_, *progress_, {}, step});
    }
    OpResult extract(const QByteArray& path, const QByteArray& password = {}) { return run({OpKind::Extract, {path}, {}, {}, password}); }
    ArchiveList list(const QByteArray& path) {
        const std::atomic_bool stop = false;
        return listArchive(path, stop, 1000, 5000);
    }
    static QByteArray said(const OpResult& r) { return r.errors.isEmpty() ? QByteArray() : r.errors[0].text.toUtf8(); }

private slots:
    void cleanup() { chmod((dir_ + "/Trip").constData(), 0755); }
    void init() {
        tmp_ = std::make_unique<QTemporaryDir>();
        dir_ = QFile::encodeName(tmp_->path()) + "/w";
        mkdir(dir_.constData(), 0755);
    }

    void stems() {
        QCOMPARE(archiveStem("a.zip"), "a");
        QCOMPARE(archiveStem("a.b.TAR.gz"), "a.b");
        QCOMPARE(archiveStem(".tar.gz"), ".tar");
        QCOMPARE(archiveStem("none"), "none");
        FileTypes types;
        for (const char* n : {"a.zip", "a.7z", "a.rar", "a.tar", "a.tar.gz", "a.tgz", "a.tar.xz", "a.tar.zst", "a.tar.bz2", "a.gz", "a.xz", "a.zst", "a.iso", "a.deb", "a.rpm", "a.jar", "a.cab"})
            QVERIFY2(isArchive(types.lookup(QString::fromLatin1(n), S_IFREG, false).mime), n);
        QVERIFY(opensAsArchive(u"application/zip"_s));
        QVERIFY(!opensAsArchive(u"application/java-archive"_s));
        QVERIFY(!opensAsArchive(u"application/vnd.comicbook+zip"_s));
        for (const char* n : {"a.docx", "a.odt", "a.epub", "a.txt", "a.svgz"}) QVERIFY2(!isArchive(types.lookup(QString::fromLatin1(n), S_IFREG, false).mime), n);
    }

    void formats_data() {
        QTest::addColumn<QByteArray>("name");
        QTest::addColumn<int>("format");
        QTest::addColumn<int>("filter");
        QTest::newRow("zip") << QByteArray("x.zip") << ARCHIVE_FORMAT_ZIP << ARCHIVE_FILTER_NONE;
        QTest::newRow("7z") << QByteArray("x.7z") << ARCHIVE_FORMAT_7ZIP << ARCHIVE_FILTER_NONE;
        QTest::newRow("tar") << QByteArray("x.tar") << ARCHIVE_FORMAT_TAR << ARCHIVE_FILTER_NONE;
        QTest::newRow("tar.gz") << QByteArray("x.tar.gz") << ARCHIVE_FORMAT_TAR << ARCHIVE_FILTER_GZIP;
        QTest::newRow("tar.xz") << QByteArray("x.tar.xz") << ARCHIVE_FORMAT_TAR << ARCHIVE_FILTER_XZ;
        QTest::newRow("tar.zst") << QByteArray("x.tar.zst") << ARCHIVE_FORMAT_TAR << ARCHIVE_FILTER_ZSTD;
        QTest::newRow("tar.bz2") << QByteArray("x.tar.bz2") << ARCHIVE_FORMAT_TAR << ARCHIVE_FILTER_BZIP2;
        QTest::newRow("iso") << QByteArray("x.iso") << ARCHIVE_FORMAT_ISO9660 << ARCHIVE_FILTER_NONE;
    }
    void formats() {
        QFETCH(QByteArray, name);
        QFETCH(int, format);
        QFETCH(int, filter);
        const QByteArray big = noise(3 << 20);
        make(dir_ + '/' + name, {{"d/", {}, AE_IFDIR, {}, 0755}, {"d/Привет.txt", "hello"}, {"d/run", "#!", AE_IFREG, {}, 0755}, {"d/big", big}, {"top", "t"}}, format, filter);
        const ArchiveList l = list(dir_ + '/' + name);
        QCOMPARE(l.error, QString());
        QVERIFY(!l.more && !l.locked);
        const auto it = std::ranges::find_if(l.items, [](const ArchiveItem& i) { return i.path == "d/Привет.txt"; });
        QVERIFY(it != l.items.end());
        QCOMPARE(it->size, 5);
        const OpResult r = extract(dir_ + '/' + name);
        QVERIFY2(r.errorCount == 0, said(r));
        // Two things at the top: a folder called like the archive.
        QCOMPARE(names(dir_), (QList<QByteArray>{"x", name}));
        QCOMPARE(r.changes.size(), 1);
        QCOMPARE(r.changes[0].to, dir_ + "/x");
        QCOMPARE(names(dir_ + "/x"), (QList<QByteArray>{"d", "top"}));
        QCOMPARE(read(dir_ + "/x/d/Привет.txt"), "hello");
        QVERIFY(read(dir_ + "/x/d/big") == big);
        struct stat st;
        QCOMPARE(stat((dir_ + "/x/d/big").constData(), &st), 0);
        QCOMPARE(st.st_mtime, 1000000000);
        if (format != ARCHIVE_FORMAT_ISO9660) QCOMPARE(modeOf(dir_ + "/x/d/run") & 0777, 0755u);
        QVERIFY(progress_->bytes > 0);
        QCOMPARE(progress_->bytes.load(), progress_->totalBytes.load());
        // Again: beside the first one.
        QCOMPARE(extract(dir_ + '/' + name).changes.value(0).to, dir_ + "/x 2");
    }

    void browseAndSelect_data() { formats_data(); }
    void browseAndSelect() {
        QFETCH(QByteArray, name);
        QFETCH(int, format);
        QFETCH(int, filter);
        const QByteArray archive = dir_ + '/' + name, dest = dir_ + "/out";
        make(archive, {{"d/a10.txt", "ten"}, {"d/a2.txt", "two"}, {"d/sub/one", "1"}, {"d/sub2/other", "2"}, {"z", "z"}}, format, filter);
        const auto index = readArchiveIndex(archive, {}, stop_);
        QCOMPARE(index.error, QString());
        QVERIFY(!index.more && !index.locked);
        const auto rows = index.folders.value("d");
        QCOMPARE(rows.size(), 4);
        QCOMPARE(rows.first()->name, "d/sub");
        QCOMPARE(rows.at(2)->name, "d/a2.txt");
        QCOMPARE(searchArchive(index.all, "d/sub", u"ONE"_s, stop_).size(), 1);
        QCOMPARE(searchArchive(index.all, "d/sub", u"other"_s, stop_).size(), 0);
        QCOMPARE(names(dir_), (QList<QByteArray>{name}));
        QCOMPARE(mkdir(dest.constData(), 0700), 0);
        write(dest + "/a2.txt", "keep");
        const auto r = run({OpKind::Extract, {archive}, dest, {}, {}, {"d/a2.txt", "d/sub"}});
        QVERIFY2(!r.errorCount, said(r));
        QCOMPARE(r.changes.size(), 2);
        QCOMPARE(names(dest), (QList<QByteArray>{"a2 2.txt", "a2.txt", "sub"}));
        QCOMPARE(read(dest + "/a2.txt"), "keep");
        QCOMPARE(read(dest + "/a2 2.txt"), "two");
        QCOMPARE(read(dest + "/sub/one"), "1");
        QCOMPARE(names(dir_).size(), 2);
        QCOMPARE(run({OpKind::Extract, {archive}, dest, {}}).changes.value(0).to, dest + "/x");
        QCOMPARE(read(dest + "/x/d/sub2/other"), "2");
    }

    void openMember() {
        const auto file = dir_ + "/trip.tar";
        make(file, {{"d/go", "test", AE_IFREG, {}, 0755}, {"link", {}, AE_IFLNK, "/etc/hosts"}}, ARCHIVE_FORMAT_TAR);
        const auto take = [&](const QByteArray& name) { return run({OpKind::Extract, {file}, {}, {}, {}, {name}, true}); };
        for (const auto& member : {"link", "missing", "../outside", "/absolute", "d/../../x", "d/./go", "d", ""}) {
            const auto result = take(member);
            QVERIFY2(result.errorCount > 0 && result.changes.isEmpty() && !result.temporary, member);
        }
        QByteArray path;
        {
            const auto r = take("d/go");
            QVERIFY2(r.temporary && !r.errorCount, said(r));
            path = r.changes.at(0).to;
            QCOMPARE(read(path), "test");
            QCOMPARE(modeOf(path) & 0777, 0400u);
        }
        QCOMPARE(modeOf(path), 0u);
        QCOMPARE(names(dir_), (QList<QByteArray>{"trip.tar"}));
    }

    void encryptedSelection() {
        const auto file = dir_ + "/trip.zip";
        make(file, {{"d/a", "a"}, {"d/b", "b"}}, ARCHIVE_FORMAT_ZIP, ARCHIVE_FILTER_NONE, "secret");
        for (const auto& password : {"", "wrong"}) {
            const auto r = run({OpKind::Extract, {file}, dir_, {}, password, {"d/b"}});
            QCOMPARE(r.locked, (QList<QByteArray>{file}));
            QCOMPARE(names(dir_), (QList<QByteArray>{"trip.zip"}));
        }
        const auto r = run({OpKind::Extract, {file}, dir_, {}, "secret", {"d/b"}});
        QVERIFY2(!r.errorCount, said(r));
        QCOMPARE(read(dir_ + "/b"), "b");
        QCOMPARE(names(dir_), (QList<QByteArray>{"b", "trip.zip"}));
    }

    void oneThing() {
        make(dir_ + "/photos.zip", {{"Trip/", {}, AE_IFDIR, {}, 0555}, {"Trip/a", "1"}, {"__MACOSX/Trip/._a", "junk"}}, ARCHIVE_FORMAT_ZIP);
        QCOMPARE(extract(dir_ + "/photos.zip").changes.value(0).to, dir_ + "/Trip");
        QCOMPARE(names(dir_), (QList<QByteArray>{"Trip", "photos.zip"}));
        QCOMPARE(read(dir_ + "/Trip/a"), "1");
        make(dir_ + "/n.zip", {{"note.txt", "n"}}, ARCHIVE_FORMAT_ZIP);
        QCOMPARE(extract(dir_ + "/n.zip").changes.value(0).to, dir_ + "/note.txt");
        QCOMPARE(extract(dir_ + "/n.zip").changes.value(0).to, dir_ + "/note 2.txt");
    }

    void singlePackedFile() {
        make(dir_ + "/log.txt.gz", {{"log.txt", "line\n"}}, ARCHIVE_FORMAT_RAW, ARCHIVE_FILTER_GZIP);
        QCOMPARE(list(dir_ + "/log.txt.gz").items.value(0).path, "log.txt");
        const OpResult r = extract(dir_ + "/log.txt.gz");
        QVERIFY2(r.errorCount == 0, said(r));
        QCOMPARE(read(dir_ + "/log.txt"), "line\n");
    }

    // Nothing gets out of the folder: not by "..", not by "/", not through links.
    void hostile() {
        const QByteArray out = QFile::encodeName(tmp_->path()) + "/victim";
        mkdir(out.constData(), 0755);
        write(out + "/precious", "mine");
        make(dir_ + "/evil.tar", {
            {"ok", "fine"},
            {"../victim/up", "x"},
            {"a/../../victim/up2", "x"},
            {out + "/absolute", "x"},
            {"door", {}, AE_IFLNK, out},
            {"door/through", "x"},
            {"door/precious", "overwritten"},
            {"deep/door", {}, AE_IFLNK, "../../../victim"},
            {"deep/door/more/x", "x"},
            {"file", {}, AE_IFLNK, out + "/precious"},
            {"file", "replaces the link"},
            {"steal", {}, 0, "door/precious"},
            {"steal2", {}, 0, "../victim/precious"},
            {"pipe", {}, AE_IFIFO},
            {"dev", {}, AE_IFCHR},
        }, ARCHIVE_FORMAT_TAR_PAX_RESTRICTED);
        const OpResult r = extract(dir_ + "/evil.tar");
        QCOMPARE(names(out), QList<QByteArray>{"precious"});
        QCOMPARE(read(out + "/precious"), "mine");
        struct stat st;
        QCOMPARE(stat((out + "/precious").constData(), &st), 0);
        QCOMPARE(st.st_nlink, 1u);
        QVERIFY(r.errorCount >= 8);
        QCOMPARE(read(dir_ + "/evil/ok"), "fine");
        QCOMPARE(read(dir_ + "/evil/file"), "replaces the link");
        QVERIFY(S_ISLNK(modeOf(dir_ + "/evil/door")));
        QCOMPARE(modeOf(dir_ + "/evil/pipe"), 0u);
        // An absolute name lands inside, like everything else.
        QCOMPARE(read(dir_ + "/evil" + out + "/absolute"), "x");
    }

    void deep() {
        make(dir_ + "/deep.tar", {{"ok", "1"}, {QByteArray("d/").repeated(1500) + "x", "deep"}}, ARCHIVE_FORMAT_TAR_PAX_RESTRICTED);
        QCOMPARE(list(dir_ + "/deep.tar").items.size(), 2);
        QCOMPARE(extract(dir_ + "/deep.tar").errorCount, 1);
        QCOMPARE(read(dir_ + "/ok"), "1");
    }

    void links() {
        make(dir_ + "/l.tar", {{"d/a", "body"}, {"d/hard", {}, 0, "d/a"}, {"d/soft", {}, AE_IFLNK, "a"}}, ARCHIVE_FORMAT_TAR_PAX_RESTRICTED);
        const OpResult r = extract(dir_ + "/l.tar");
        QVERIFY2(r.errorCount == 0, said(r));
        QCOMPARE(read(dir_ + "/d/hard"), "body");
        struct stat st;
        QCOMPARE(stat((dir_ + "/d/hard").constData(), &st), 0);
        QCOMPARE(st.st_nlink, 2u);
        QVERIFY(S_ISLNK(modeOf(dir_ + "/d/soft")));
    }

    void password() {
        make(dir_ + "/s.zip", {{"secret.txt", "treasure"}, {"b", "2"}}, ARCHIVE_FORMAT_ZIP, ARCHIVE_FILTER_NONE, "right");
        QCOMPARE(list(dir_ + "/s.zip").items.size(), 2);
        for (const char* wrong : {"", "wrong"}) {
            const OpResult r = extract(dir_ + "/s.zip", wrong);
            QCOMPARE(r.locked, QList<QByteArray>{dir_ + "/s.zip"});
            QCOMPARE(r.errorCount, 0);
            QCOMPARE(names(dir_), QList<QByteArray>{"s.zip"});
        }
        const OpResult r = extract(dir_ + "/s.zip", "right");
        QVERIFY(r.locked.isEmpty() && r.errorCount == 0);
        QCOMPARE(read(dir_ + "/s/secret.txt"), "treasure");
    }

    void oldRussianNames() {
        // As WinRAR and Explorer of old wrote them: CP866 and not a word about it.
        const auto le = [](quint32 v, int n) {
            QByteArray out;
            for (int i = 0; i < n; ++i) out += char(v >> (8 * i));
            return out;
        };
        const QByteArray name = QByteArray::fromHex("8fe0a8a2a5e2") + ".txt", body = "hi";  // Привет
        const QByteArray common = le(20, 2) + le(0, 2) + le(0, 2) + le(0, 2) + le(0x21, 2) + le(0xd8932aac, 4) + le(2, 4) + le(2, 4) + le(quint32(name.size()), 2) + le(0, 2);
        const QByteArray local = "PK\x03\x04" + common + name + body;
        const QByteArray central = "PK\x01\x02" + le(20, 2) + common + le(0, 2) + le(0, 2) + le(0, 2) + le(0, 4) + le(0, 4) + name;
        write(dir_ + "/old.zip", local + central + "PK\x05\x06" + le(0, 4) + le(1, 2) + le(1, 2) + le(quint32(central.size()), 4) + le(quint32(local.size()), 4) + le(0, 2));
        QCOMPARE(list(dir_ + "/old.zip").items.value(0).path, "Привет.txt");
        const OpResult r = extract(dir_ + "/old.zip");
        QVERIFY2(r.errorCount == 0, said(r));
        QCOMPARE(read(dir_ + "/Привет.txt"), "hi");
    }

    // Cut short or full of rubbish: an answer, no crash, nothing left lying around.
    void broken() {
        write(dir_ + "/text.zip", "this is no archive at all");
        write(dir_ + "/empty.zip", {});
        for (const char* n : {"/text.zip", "/empty.zip", "/missing.zip"}) {
            QVERIFY2(!list(dir_ + n).error.isEmpty() || list(dir_ + n).items.isEmpty(), n);
            QCOMPARE(extract(dir_ + n).errorCount, 1);
        }
        mkfifo((dir_ + "/pipe.zip").constData(), 0600);
        QCOMPARE(extract(dir_ + "/pipe.zip").errorCount, 1);  // and does not wait for a writer
        const QByteArray big = noise(200000);
        const std::pair<const char*, int> kinds[] = {{"/c.zip", ARCHIVE_FORMAT_ZIP}, {"/c.tar.gz", ARCHIVE_FORMAT_TAR}, {"/c.7z", ARCHIVE_FORMAT_7ZIP}};
        for (const auto& [name, format] : kinds) {
            make(dir_ + name, {{"a", "1"}, {"b", big}, {"c", "3"}}, format, format == ARCHIVE_FORMAT_TAR ? ARCHIVE_FILTER_GZIP : ARCHIVE_FILTER_NONE);
            const QByteArray whole = read(dir_ + name);
            QRandomGenerator random(5);
            for (int i = 0; i < 40; ++i) {
                QByteArray bad = whole;
                if (i % 2) bad.truncate(random.bounded(int(whole.size())));
                else for (int k = 0; k < 20; ++k) bad[random.bounded(int(bad.size()))] = char(random.bounded(256));
                write(dir_ + name, bad);
                list(dir_ + name);
                const OpResult r = extract(dir_ + name);
                QVERIFY2(i % 2 == 0 || r.errorCount > 0 || !r.changes.isEmpty(), name);
                for (const QByteArray& n : names(dir_)) QVERIFY2(!n.startsWith(".filer"), n.constData());
            }
        }
    }

    void stopping() {
        make(dir_ + "/big.tar.gz", {{"a", noise(8 << 20)}, {"b", noise(8 << 20)}}, ARCHIVE_FORMAT_TAR, ARCHIVE_FILTER_GZIP);
        const OpResult r = run({OpKind::Extract, {dir_ + "/big.tar.gz"}, {}, {}}, [&] { if (progress_->bytes > 9 << 20) stop_ = true; });
        QVERIFY(r.cancelled);
        QCOMPARE(names(dir_), QList<QByteArray>{"big.tar.gz"});
        const OpResult c = run({OpKind::Compress, {dir_ + "/big.tar.gz"}, dir_ + "/x.zip", {}}, [&] { stop_ = true; });
        QVERIFY(c.cancelled && c.errorCount == 0);
        QCOMPARE(names(dir_), QList<QByteArray>{"big.tar.gz"});
    }

    void speed() {
        const QByteArray dir = qgetenv("FILER_SPEED");
        if (dir.isEmpty()) QSKIP("only on request");
        for (const QByteArray& n : names(dir)) {
            QElapsedTimer t;
            t.start();
            const OpResult r = n.contains('.') ? extract(dir + '/' + n) : run({OpKind::Compress, {dir + '/' + n}, dir + '/' + n + ".new.zip", {}});
            qInfo() << n << t.elapsed() << "ms, errors" << r.errorCount;
        }
    }

    // The program is fenced in, sees no signals of ours and can always be stopped.
    void helper() {
        const QByteArray in = dir_ + "/in", outside = dir_ + "/outside";
        mkdir(in.constData(), 0755);
        write(outside, "mine");
        const Fd folder = openDir(AT_FDCWD, in);
        QByteArray said;
        const auto sh = [&](const QByteArray& script, const std::function<bool()>& halted = [] { return false; }) {
            said.clear();
            return runHelper({"/bin/sh", {"-c", script}, folder, "secret\n"}, halted, [&](QByteArrayView t, bool) { said += t; });
        };
        QCOMPARE(sh("read x; echo $x; echo hi > inside; mkdir d; mv inside d/; exit 3"), 3);
        QCOMPARE(said, "secret\n");
        QCOMPARE(read(in + "/d/inside"), "hi\n");
        QVERIFY(sh("echo bad > ../outside") != 0);
        QVERIFY(sh("rm -f ../outside") != 0);
        QVERIFY(sh("ln -s .. up; echo bad > up/outside") != 0);
        QVERIFY(sh("mkfifo p") != 0);
        QVERIFY(sh("ln ../outside hard") != 0);
        QCOMPARE(read(outside), "mine");
        QElapsedTimer t;
        t.start();
        QCOMPARE(sh("sleep 30 & sleep 30", [&] { return t.elapsed() > 100; }), kHalted);
        QVERIFY(t.elapsed() < 2000);
        QCOMPARE(runHelper({"/nowhere", {}, -1, {}}, [] { return false; }, [](QByteArrayView, bool) {}), kNotStarted);
    }

    void kinds_data() {
        QTest::addColumn<QByteArray>("end");
        QTest::addColumn<QByteArray>("password");
        for (const char* end : {".zip", ".7z", ".rar", ".tar", ".tar.gz", ".tar.xz", ".tar.zst", ".tar.bz2"}) {
            QTest::newRow(end) << QByteArray(end) << QByteArray();
            if (!QByteArray(end).startsWith(".tar")) QTest::newRow(QByteArray(end) + " locked") << QByteArray(end) << QByteArray("ключ -1 \"$x");
        }
    }
    void kinds() {
        QFETCH(QByteArray, end);
        QFETCH(QByteArray, password);
        if (end == ".7z" && !hasSevenZip()) QSKIP("no 7z");
        if (end == ".rar" && !hasRar()) QSKIP("no rar");
        const QByteArray src = dir_ + "/Фото [1]";
        mkdir(src.constData(), 0755);
        mkdir((src + "/empty").constData(), 0755);
        mkdir((src + "/sub").constData(), 0755);
        const QByteArray big = noise(3 << 20), text = QByteArray("text ").repeated(100000);
        write(src + "/big", big);
        write(src + "/sub/-Привет.txt", text);
        write(src + "/sub/same", "inner");
        write(dir_ + "/same", "outer");
        write(dir_ + "/other", "not asked for");
        chmod((src + "/big").constData(), 0750);
        symlink("big", (src + "/link").constData());
        mkfifo((src + "/pipe").constData(), 0600);  // nobody may wait for it
        write(src + "/closed", "x");
        chmod((src + "/closed").constData(), 0);
        const timespec old[] = {{1000000000, 0}, {1000000000, 0}};
        utimensat(AT_FDCWD, (src + "/big").constData(), old, 0);
        const QByteArray target = dir_ + "/packed" + end;
        const OpResult r = run({OpKind::Compress, {src, dir_ + "/same"}, target, {}, password});
        QCOMPARE(r.changes.value(0).to, target);
        QVERIFY2(r.errorCount == (geteuid() == 0 ? 1 : 2), QByteArray::number(r.errorCount) + said(r));
        QCOMPARE(names(dir_), (QList<QByteArray>{"other", "packed" + end, "same", "Фото [1]"}));
        QCOMPARE(progress_->bytes.load(), progress_->totalBytes.load());
        const ArchiveList l = list(target);
        QCOMPARE(l.locked, !password.isEmpty() && end != ".zip");
        if (!l.locked) {
            QVERIFY2(l.error.isEmpty(), l.error.toUtf8());
            QStringList paths;
            for (const auto& i : l.items) paths << QString::fromUtf8(i.path) + QStringLiteral(" %1").arg(i.size);
            QVERIFY2(l.items.size() == 8, paths.join(u'|').toUtf8());
            QVERIFY(paths.contains(u"Фото [1]/sub/-Привет.txt 500000"_s));
        }
        if (!password.isEmpty())
            for (const char* wrong : {"", "wrong"}) {
                const OpResult no = extract(target, wrong);
                QCOMPARE(no.locked, QList<QByteArray>{target});
                QVERIFY2(no.errorCount == 0, said(no));
                QCOMPARE(names(dir_).size(), 4);
            }
        const OpResult back = extract(target, password);
        QVERIFY2(back.errorCount == 0 && back.locked.isEmpty(), said(back));
        const QByteArray to = back.changes.value(0).to;
        QCOMPARE(to, dir_ + "/packed");
        QCOMPARE(names(to), (QList<QByteArray>{"same", "Фото [1]"}));
        QCOMPARE(read(to + "/same"), "outer");
        const QByteArray in = to + "/Фото [1]";
        QCOMPARE(names(in), (QList<QByteArray>{"big", "empty", "link", "sub"}));
        QCOMPARE(names(in + "/sub"), (QList<QByteArray>{"-Привет.txt", "same"}));
        QVERIFY(read(in + "/big") == big);
        QVERIFY(read(in + "/sub/-Привет.txt") == text);
        QCOMPARE(read(in + "/sub/same"), "inner");
        QVERIFY(S_ISLNK(modeOf(in + "/link")));
        QCOMPARE(modeOf(in + "/big") & 07777, 0750u);
        struct stat st;
        QCOMPARE(stat((in + "/big").constData(), &st), 0);
        QCOMPARE(st.st_mtime, 1000000000);
        // The same again gets a number, and a lone file comes out as itself.
        QCOMPARE(run({OpKind::Compress, {dir_ + "/other"}, target, {}, password}).changes.value(0).to, dir_ + "/packed 2" + end);
        QCOMPARE(extract(dir_ + "/packed 2" + end, password).changes.value(0).to, dir_ + "/other 2");
        QCOMPARE(read(dir_ + "/other 2"), "not asked for");
    }

    // Stopped half way, and with nowhere to write: nothing is left over.
    void toolsStop() {
        write(dir_ + "/big", noise(24 << 20));
        for (const char* end : {".7z", ".rar", ".tar.xz"}) {
            if (QByteArray(end) == ".rar" && !hasRar()) continue;
            const OpResult r = run({OpKind::Compress, {dir_ + "/big"}, dir_ + "/x" + end, {}, {}}, [&] { stop_ = true; });
            QVERIFY(r.cancelled && r.changes.isEmpty() && r.errorCount == 0);
            QCOMPARE(names(dir_), QList<QByteArray>{"big"});
        }
        QCOMPARE(run({OpKind::Compress, {dir_ + "/big"}, dir_ + "/x.7z", {}, {}}).errorCount, 0);
        unlink((dir_ + "/big").constData());
        const OpResult r = run({OpKind::Extract, {dir_ + "/x.7z"}, {}, {}, {}}, [&] { stop_ = true; });
        QVERIFY(r.cancelled && r.changes.isEmpty());
        QCOMPARE(names(dir_), QList<QByteArray>{"x.7z"});
        // A password where there can be none must not be dropped silently.
        write(dir_ + "/a", "1");
        QCOMPARE(run({OpKind::Compress, {dir_ + "/a"}, dir_ + "/a.tar.gz", {}, "key"}).errorCount, 1);
        QCOMPARE(names(dir_), (QList<QByteArray>{"a", "x.7z"}));
    }

    void volumes() {
        QCOMPARE(archiveStem("film.part01.rar"), "film");
        QCOMPARE(archiveStem("counterpart.rar"), "counterpart");
        if (!hasRar()) QSKIP("no rar");
        const QByteArray big = noise(400000);
        write(dir_ + "/film", big);
        const Fd folder = openDir(AT_FDCWD, dir_);
        QCOMPARE(runHelper({findHelper("rar"), {"a", "-cfg-", "-idq", "-ep1", "-v100k", "film.rar", "film"}, folder, {}}, [] { return false; }, [](QByteArrayView, bool) {}), 0);
        unlink((dir_ + "/film").constData());
        const QList<QByteArray> parts = names(dir_);
        QVERIFY(parts.size() >= 4);
        QList<QByteArray> paths;
        for (const QByteArray& p : parts) paths.append(dir_ + '/' + p);
        std::ranges::reverse(paths);
        const OpResult r = run({OpKind::Extract, paths, {}, {}, {}});  // all selected: still one archive
        QVERIFY2(r.errorCount == 0, said(r));
        QCOMPARE(r.changes.size(), 1);
        QVERIFY(read(dir_ + "/film") == big);
        QCOMPARE(list(paths[0]).items.size(), 1);
    }

    void compress() {
        mkdir((dir_ + "/src").constData(), 0755);
        mkdir((dir_ + "/src/empty").constData(), 0755);
        const QByteArray big = noise(5 << 20), text = QByteArray("text ").repeated(100000);
        write(dir_ + "/src/Фото.jpg", big);
        write(dir_ + "/src/text.txt", text);
        write(dir_ + "/src/bad \xff name", "bytes");
        chmod((dir_ + "/src/text.txt").constData(), 0750);
        symlink("text.txt", (dir_ + "/src/link").constData());
        const timespec old[] = {{1000000000, 0}, {1000000000, 0}};
        utimensat(AT_FDCWD, (dir_ + "/src/text.txt").constData(), old, 0);
        const OpResult r = run({OpKind::Compress, {dir_ + "/src", dir_ + "/src/text.txt"}, dir_ + "/src.zip", {}});
        QVERIFY2(r.errorCount == 0, said(r));
        QCOMPARE(r.changes.size(), 1);
        QCOMPARE(names(dir_), (QList<QByteArray>{"src", "src.zip"}));
        QCOMPARE(progress_->items.load(), progress_->totalItems.load());
        QCOMPARE(progress_->bytes.load(), progress_->totalBytes.load());
        struct stat st;
        QCOMPARE(stat((dir_ + "/src.zip").constData(), &st), 0);
        QVERIFY(st.st_size < big.size() + 20000);
        QCOMPARE(list(dir_ + "/src.zip").items.size(), 6);
        const OpResult back = extract(dir_ + "/src.zip");
        QVERIFY2(back.errorCount == 0, said(back));
        const QByteArray to = back.changes.value(0).to;
        QCOMPARE(to, dir_ + "/src 2");
        // The one name a ZIP cannot keep is spelled out.
        QList<QByteArray> kept = names(dir_ + "/src");
        kept.replace(kept.indexOf("bad \xff name"), "bad %FF name");
        QCOMPARE(names(to), kept);
        QVERIFY(read(to + "/Фото.jpg") == big);
        QVERIFY(read(to + "/text.txt") == text);
        QCOMPARE(modeOf(to + "/text.txt") & 0777, 0750u);
        QVERIFY(S_ISLNK(modeOf(to + "/link")));
        QVERIFY(S_ISDIR(modeOf(to + "/empty")));
        QCOMPARE(stat((to + "/text.txt").constData(), &st), 0);
        QCOMPARE(st.st_mtime, 1000000000);
        // Others can read it too, if there is anybody to ask.
        if (QFile::exists(u"/usr/bin/7z"_s)) QCOMPARE(system(("/usr/bin/7z t '" + dir_ + "/src.zip' >/dev/null 2>&1").constData()), 0);
        // A taken name gets a number; what cannot be read is left out and said.
        write(dir_ + "/src/closed", "x");
        chmod((dir_ + "/src/closed").constData(), 0);
        mkfifo((dir_ + "/src/pipe").constData(), 0600);
        const OpResult second = run({OpKind::Compress, {dir_ + "/src"}, dir_ + "/src.zip", {}});
        QCOMPARE(second.changes.value(0).to, dir_ + "/src 2.zip");
        QCOMPARE(second.errorCount, geteuid() == 0 ? 1 : 2);
    }

    void fullDisk() {
        if (access("/dev/full", W_OK) != 0) QSKIP("no /dev/full");
        const Fd full(open("/dev/full", O_WRONLY));
        write(dir_ + "/a", noise(1 << 20));
        OpProgress p;
        int err = 0;
        const ArchiveJob job{p, [&] { return err != 0; }, [](const QByteArray&, const QString&) {}, [&](const QByteArray&, int e) { err = e; }, [] {}};
        QVERIFY(!packArchive({{dir_ + "/a", "a"}}, full, "a.zip", {}, job));
        QCOMPARE(err, ENOSPC);
    }

    void listingStops() {
        QList<Part> many;
        for (int i = 0; i < 3000; ++i) many.append({QByteArray::number(i), "x"});
        make(dir_ + "/many.tar.gz", many, ARCHIVE_FORMAT_TAR, ARCHIVE_FILTER_GZIP);
        const ArchiveList l = list(dir_ + "/many.tar.gz");
        QCOMPARE(l.items.size(), 1000);
        QVERIFY(l.more);
        make(dir_ + "/huge.tar.gz", {{"a", QByteArray(400 << 20, '\0')}, {"b", "x"}}, ARCHIVE_FORMAT_TAR, ARCHIVE_FILTER_GZIP);
        std::atomic_bool stop = false;
        QElapsedTimer t;
        t.start();
        const ArchiveList h = listArchive(dir_ + "/huge.tar.gz", stop, 1000, 20);
        QVERIFY2(t.elapsed() < 1000, QByteArray::number(t.elapsed()));
        QCOMPARE(h.error, QString());
        QVERIFY(h.more || h.items.size() == 2);
    }
};

QTEST_GUILESS_MAIN(TestArchive)
#include "tst_archive.moc"
