// File operations on real files, and on small disks of our own: the test puts
// itself into a private mount namespace, where it may mount without being root.
#include <fcntl.h>
#include <linux/capability.h>
#include <sched.h>
#include <sys/mount.h>
#include <sys/syscall.h>
#include <sys/xattr.h>
#include <unistd.h>

#include <QDir>
#include <QFile>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "core/entry.h"
#include "core/fsutil.h"
#include "core/textfile.h"
#include "core/opqueue.h"

using namespace core;
using namespace Qt::StringLiterals;
using Paths = QList<QByteArray>;

static bool ownDisks = false;
static QTemporaryDir* box;

class TestFileOps : public QObject {
    Q_OBJECT
    QByteArray a_, b_, stick_, tiny_;  // a_ and b_ on one disk, the others are disks of their own

    static void write(const QByteArray& path, const QByteArray& body) {
        const Fd f(open(path.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644));
        QVERIFY2(f.ok(), path.constData());
        QCOMPARE(::write(f, body.constData(), size_t(body.size())), body.size());
    }
    static QByteArray read(const QByteArray& path) {
        QFile f;
        const int fd = open(path.constData(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
        if (fd < 0 || !f.open(fd, QIODevice::ReadOnly, QFile::AutoCloseHandle)) return "<missing>";
        return f.readAll();
    }
    static bool there(const QByteArray& path) {
        struct stat st;
        return lstat(path.constData(), &st) == 0;
    }
    static void wipe(const QByteArray& path) {  // also names that are not text, and read-only folders
        struct stat st;
        if (lstat(path.constData(), &st) != 0) return;
        if (S_ISDIR(st.st_mode)) {
            chmod(path.constData(), 0755);
            for (const QByteArray& n : names(path)) wipe(joinPath(path, n));
        }
        remove(path.constData());
    }
    static Paths names(const QByteArray& dir) {
        Paths out;
        const Fd d = openDir(AT_FDCWD, dir, true);
        if (d.ok()) listNames(d, out);
        std::ranges::sort(out);
        return out;
    }
    // Everything about a tree except what copying cannot keep.
    static QByteArray describe(const QByteArray& path, const QByteArray& name = "/") {
        struct stat st;
        if (lstat(path.constData(), &st) != 0) return "missing";
        QByteArray out = name + ' ' + QByteArray::number(st.st_mode, 8) + ' ' + QByteArray::number(mtimeOf(st));
        if (S_ISLNK(st.st_mode)) {
            char to[PATH_MAX];
            const ssize_t n = readlink(path.constData(), to, sizeof to);
            out += " -> " + QByteArray(to, std::max<ssize_t>(0, n));
        }
        if (S_ISREG(st.st_mode)) {
            out += ' ' + QByteArray::number(qHash(read(path))) + ' ' + QByteArray::number(st.st_size);
            char value[64];
            const ssize_t n = getxattr(path.constData(), "user.note", value, sizeof value);
            if (n > 0) out += ' ' + QByteArray(value, n);
        }
        out += '\n';
        if (S_ISDIR(st.st_mode))
            for (const QByteArray& n : names(path))
                if (!n.startsWith(".Trash")) out += describe(joinPath(path, n), joinPath(name, n));
        return out;
    }
    static QByteArray difference(const QByteArray& a, const QByteArray& b) {
        const auto x = a.split('\n'), y = b.split('\n');
        QByteArray out;
        for (const QByteArray& l : x) if (!y.contains(l)) out += "\n- " + l;
        for (const QByteArray& l : y) if (!x.contains(l)) out += "\n+ " + l;
        return out;
    }
    // A folder with one of everything; returns its description.
    static QByteArray fill(const QByteArray& dir) {
        mkdir(dir.constData(), 0755);
        write(dir + "/plain", "hello");
        write(dir + "/empty", {});
        write(dir + "/bad \xff\n name", "bytes");
        write(dir + "/run", "#!/bin/sh");
        chmod((dir + "/run").constData(), 0750);
        write(dir + "/noted", "x");
        setxattr((dir + "/noted").constData(), "user.note", "remember", 8, 0);
        QByteArray big(9 << 20, '\0');
        QRandomGenerator(7).fillRange(reinterpret_cast<quint32*>(big.data()), big.size() / 4);
        write(dir + "/big", big);
        {
            const Fd f(open((dir + "/holes").constData(), O_WRONLY | O_CREAT, 0644));
            if (ftruncate(f, 64 << 20) != 0 || pwrite(f, "middle", 6, 30 << 20) != 6) qFatal("holes");
        }
        symlink("plain", (dir + "/link").constData());
        symlink("/no/such/file", (dir + "/broken").constData());
        mkfifo((dir + "/pipe").constData(), 0600);
        mkdir((dir + "/sub").constData(), 0755);
        write(dir + "/sub/deep", "down");
        mkdir((dir + "/closed").constData(), 0755);
        write(dir + "/closed/in", "in");
        chmod((dir + "/closed").constData(), 0555);
        const timespec old[] = {{1000000000, 5}, {1000000000, 123456789}};
        for (const char* n : {"/plain", "/link", "/closed", "/sub", ""}) utimensat(AT_FDCWD, (dir + n).constData(), old, AT_SYMLINK_NOFOLLOW);
        return describe(dir);
    }

    struct Run {
        std::atomic_bool stop = false;
        OpProgress progress;
        QList<Conflict> asked;
        OpResult result;
    };
    static std::unique_ptr<Run> run(const OpRequest& request, const QList<Answer>& answers = {}, const std::function<void(Run&)>& step = {}) {
        auto r = std::make_unique<Run>();
        const OpContext context{r->stop, r->progress,
                                [&](const Conflict& c) {
                                    r->asked.append(c);
                                    return answers.value(r->asked.size() - 1, {Answer::Cancel, false});
                                },
                                step ? std::function<void()>([&] { step(*r); }) : std::function<void()>()};
        r->result = runOp(request, context);
        return r;
    }
    static QString said(const Run& r) { return r.result.errors.isEmpty() ? QString() : r.result.errors[0].text; }
    static OpRequest copy(const Paths& from, const QByteArray& to) { return {OpKind::Copy, from, to, {}}; }
    static OpRequest move(const Paths& from, const QByteArray& to) { return {OpKind::Move, from, to, {}}; }
    static OpRequest trash(const Paths& what) { return {OpKind::Trash, what, {}, {}}; }

#define SAME(a, b) QVERIFY2((a) == (b), difference(a, b).toPercentEncoding("\n /-+>").constData())
#define CLEAN(r) do { \
        const auto& ran = (r); \
        QVERIFY2(ran->result.errorCount == 0 && !ran->result.cancelled, qPrintable(said(*ran))); \
    } while (false)
#define NEED_DISKS if (!ownDisks) QSKIP("private mounts are not allowed here")

private slots:
    void init() {
        const QByteArray root = QFile::encodeName(box->path());
        a_ = root + "/a", b_ = root + "/b", stick_ = root + "/stick", tiny_ = root + "/tiny";
        for (const QByteArray& d : {a_, b_, stick_, tiny_}) QVERIFY(mkdir(d.constData(), 0755) == 0);
        if (!ownDisks) return;
        QCOMPARE(mount("stick", stick_.constData(), "tmpfs", 0, "size=200m,mode=755"), 0);
        QCOMPARE(mount("tiny", tiny_.constData(), "tmpfs", 0, "size=1m,mode=755"), 0);
    }
    void cleanup() {
        if (ownDisks) {
            umount2(stick_.constData(), MNT_DETACH);
            umount2(tiny_.constData(), MNT_DETACH);
        }
        for (const QByteArray& d : {a_, b_, stick_, tiny_, QFile::encodeName(box->path()) + "/data"}) {
            wipe(d);
            QVERIFY(!there(d));
        }
    }

    void names_data() {
        QTest::addColumn<QByteArray>("name");
        QTest::addColumn<bool>("dir");
        QTest::addColumn<QByteArray>("next");
        QTest::newRow("file") << QByteArray("photo.jpg") << false << QByteArray("photo 2.jpg");
        QTest::newRow("archive") << QByteArray("a.tar.gz") << false << QByteArray("a 2.tar.gz");
        QTest::newRow("hidden") << QByteArray(".bashrc") << false << QByteArray(".bashrc 2");
        QTest::newRow("folder") << QByteArray("v1.2") << true << QByteArray("v1.2 2");
        QTest::newRow("long") << QByteArray(251, 'x') + ".txt" << false << QByteArray(249, 'x') + " 2.txt";
        QTest::newRow("long, two bytes a letter") << QByteArray("я").repeated(127) << false << QByteArray("я").repeated(126) + " 2";
    }
    void names() {
        QFETCH(QByteArray, name);
        QFETCH(bool, dir);
        QTEST(numberedName(name, dir, 2), "next");
    }

    void copies_data() {
        QTest::addColumn<bool>("away");
        QTest::newRow("same disk") << false;
        QTest::newRow("other disk") << true;
    }
    void copies() {
        QFETCH(bool, away);
        if (away) NEED_DISKS;
        const QByteArray to = away ? stick_ : b_;
        const QByteArray before = fill(a_ + "/tree");
        const auto r = run(copy({a_ + "/tree"}, to));
        CLEAN(r);
        SAME(describe(to + "/tree"), before);
        SAME(describe(a_ + "/tree"), before);  // the original is as it was
        QCOMPARE(names(to), Paths{"tree"});        // and nothing temporary is left
        struct stat st;
        QCOMPARE(stat((to + "/tree/holes").constData(), &st), 0);
        QVERIFY(st.st_blocks * 512 < 1 << 20);
        QCOMPARE(r->result.changes.size(), 1);
        QCOMPARE(r->result.changes[0].to, to + "/tree");
        QCOMPARE(r->progress.items, r->progress.totalItems);
        QCOMPARE(r->progress.bytes, r->progress.totalBytes);
        QVERIFY(r->progress.totalBytes > 9 << 20);
    }
    void moves_data() { copies_data(); }
    void moves() {
        QFETCH(bool, away);
        if (away) NEED_DISKS;
        const QByteArray to = away ? stick_ : b_;
        fill(a_ + "/tree");
        chmod((a_ + "/tree/closed").constData(), 0755);  // not even mv can empty a read-only folder
        const QByteArray before = describe(a_ + "/tree");
        const auto r = run(move({a_ + "/tree"}, to));
        CLEAN(r);
        SAME(describe(to + "/tree"), before);
        QCOMPARE(names(a_), Paths());
        QCOMPARE(names(to), Paths{"tree"});
        QCOMPARE(r->result.changes[0].what, OpChange::Moved);
        QCOMPARE(r->progress.items, r->progress.totalItems);
    }

    void duplicates() {
        write(a_ + "/x.txt", "1");
        CLEAN(run(copy({a_ + "/x.txt"}, a_)));
        CLEAN(run(copy({a_ + "/x.txt"}, a_)));
        QVERIFY2(names(a_) == (Paths{"x 2.txt", "x 3.txt", "x.txt"}), names(a_).join('|').constData());
        const auto r = run(move({a_ + "/x.txt"}, a_));  // it is there already
        CLEAN(r);
        QCOMPARE(r->result.changes.size(), 0);
        QCOMPARE(names(a_).size(), 3);
    }

    void conflicts_data() {
        QTest::addColumn<bool>("moving");
        QTest::addColumn<bool>("away");
        for (const bool m : {false, true})
            for (const bool w : {false, true}) QTest::addRow("%s, %s disk", m ? "move" : "copy", w ? "other" : "same") << m << w;
    }
    void conflicts() {
        QFETCH(bool, moving);
        QFETCH(bool, away);
        if (away) NEED_DISKS;
        const QByteArray to = away ? stick_ : b_;
        const auto request = [&](const Paths& p) { return moving ? move(p, to) : copy(p, to); };
        Paths all;
        for (const char* n : {"/1", "/2", "/3", "/4", "/5"}) {
            write(a_ + n, "new");
            write(to + n, "old");
            all << a_ + n;
        }
        // Skip, keep both, replace; then replace for all the rest.
        const auto r = run(request(all), {{Answer::Skip, false}, {Answer::KeepBoth, false}, {Answer::Replace, false}, {Answer::Replace, true}});
        CLEAN(r);
        QCOMPARE(r->asked.size(), 4);
        QCOMPARE(r->asked[0].source, a_ + "/1");
        QCOMPARE(r->asked[0].target, to + "/1");
        QCOMPARE(r->asked[0].targetSize, 3);
        QCOMPARE(read(to + "/1"), "old");
        QCOMPARE(read(a_ + "/1"), "new");
        QCOMPARE(read(to + "/2"), "old");
        QCOMPARE(read(to + "/2 2"), "new");
        for (const char* n : {"/3", "/4", "/5"}) {
            QCOMPARE(read(to + n), "new");
            QCOMPARE(there(a_ + n), !moving);
        }
        // What was replaced can be had back.
        int found = 0;
        for (const OpChange& c : r->result.changes) {
            if (c.what != OpChange::Trashed) continue;
            ++found;
            QCOMPARE(read(c.to), "old");
            QVERIFY(there(c.info));
        }
        QCOMPARE(found, 3);
    }
    void conflictsOfFolders() {
        fill(a_ + "/d");
        chmod((a_ + "/d/closed").constData(), 0755);
        mkdir((b_ + "/d").constData(), 0755);
        write(b_ + "/d/plain", "old");
        write(b_ + "/d/mine", "mine");
        const auto before = describe(b_);
        const auto stopped = run(copy({a_ + "/d"}, b_), {{Answer::Cancel, false}});
        QVERIFY(stopped->result.cancelled);
        SAME(describe(b_), before);
        // Merged: only files that meet are asked about, and that answer is not for folders.
        const auto r = run(move({a_ + "/d"}, b_), {{Answer::Merge, false}, {Answer::Replace, true}});
        CLEAN(r);
        QCOMPARE(r->asked.size(), 2);
        QVERIFY(r->asked[0].sourceIsDir && r->asked[0].targetIsDir);
        QCOMPARE(read(b_ + "/d/plain"), "hello");
        QCOMPARE(read(b_ + "/d/mine"), "mine");
        QCOMPARE(read(b_ + "/d/sub/deep"), "down");
        QCOMPARE(names(a_), Paths());
    }
    void replacesFolder() {
        mkdir((a_ + "/d").constData(), 0755);
        write(a_ + "/d/new", "new");
        mkdir((b_ + "/d").constData(), 0755);
        write(b_ + "/d/old", "old");
        const auto r = run(copy({a_ + "/d"}, b_), {{Answer::Replace, false}});
        CLEAN(r);
        QCOMPARE(names(b_ + "/d"), Paths{"new"});
        QCOMPARE(read(r->result.changes[0].to + "/old"), "old");
        // A folder that would replace the one it is in.
        mkdir((a_ + "/d/d").constData(), 0755);
        write(a_ + "/d/d/keep", "keep");
        const auto inner = run(move({a_ + "/d/d"}, a_), {{Answer::Replace, false}});
        QCOMPARE(inner->result.errorCount, 1);
        QCOMPARE(read(a_ + "/d/d/keep"), "keep");
    }
    void intoItself() {
        fill(a_ + "/d");
        const QByteArray before = describe(a_);
        for (const auto& q : {copy({a_ + "/d"}, a_ + "/d"), copy({a_ + "/d"}, a_ + "/d/sub"), move({a_ + "/d"}, a_ + "/d/sub")}) {
            QCOMPARE(run(q)->result.errorCount, 1);
            SAME(describe(a_), before);
        }
    }

    void cancelLeavesNothing_data() { conflicts_data(); }
    void cancelLeavesNothing() {
        QFETCH(bool, moving);
        QFETCH(bool, away);
        if (away) NEED_DISKS;
        if (moving && !away) return;  // a single rename
        const QByteArray to = away ? stick_ : b_;
        const QByteArray before = fill(a_ + "/tree");
        const auto r = run(moving ? move({a_ + "/tree"}, to) : copy({a_ + "/tree"}, to), {}, [](Run& run) {
            if (run.progress.bytes >= 4 << 20) run.stop = true;  // in the middle of the large file
        });
        QVERIFY(r->result.cancelled);
        QCOMPARE(r->result.changes.size(), 0);
        QCOMPARE(names(to), Paths());
        SAME(describe(a_ + "/tree"), before);
    }
    void cancelAnywhere() {
        NEED_DISKS;
        // At every single step of a move: all is here, or all is there.
        mkdir((a_ + "/t").constData(), 0755);
        for (int i = 0; i < 6; ++i) write(a_ + "/t/" + QByteArray::number(i), QByteArray(1000 + i, 'q'));
        const QByteArray before = describe(a_ + "/t");
        bool done = false;
        for (int at = 1; !done && at < 100; ++at) {
            int n = 0;
            const auto r = run(move({a_ + "/t"}, stick_), {}, [&](Run& run) { if (++n == at) run.stop = true; });
            done = n < at;
            const bool moved = there(stick_ + "/t");
            SAME(describe((moved ? stick_ : a_) + "/t"), before);
            QCOMPARE(names(moved ? a_ : stick_), Paths());
            if (moved) CLEAN(run(move({stick_ + "/t"}, a_)));
        }
        QVERIFY(done);
    }

    // Saving a text where there is no room: what was there stays, by either way of writing.
    void textOnFullDisk() {
        NEED_DISKS;
        const QByteArray path = tiny_ + "/note", old(200 << 10, 'o');
        write(path, old);
        write(tiny_ + "/hog", QByteArray(780 << 10, 'h'));
        const TextFile f = readTextFile(path);
        QCOMPARE(f.error, QString());
        for (const bool linked : {false, true}) {
            if (linked) QCOMPARE(link(path.constData(), (tiny_ + "/other name").constData()), 0);
            const SaveResult r = saveTextFile(path, f, QString(600 << 10, u'n'));
            QCOMPARE(r.how, Saved::Failed);
            QVERIFY(!r.error.isEmpty());
            QVERIFY(read(path) == old);
            QCOMPARE(names(tiny_).size(), linked ? 3 : 2);
        }
        for (const char* n : {"/hog", "/note", "/other name"}) unlink((tiny_ + n).constData());
    }

    void fullDisk() {
        NEED_DISKS;
        write(a_ + "/large", QByteArray(3 << 20, 'x'));
        const auto known = run(copy({a_ + "/large"}, tiny_));  // seen before a byte is written
        QVERIFY(said(*known).contains(u"Not enough space"));
        QCOMPARE(known->progress.bytes, 0);
        // It fills up on the way.
        write(a_ + "/fits", QByteArray(700 << 10, 'x'));
        write(a_ + "/next", "small");
        for (const bool moving : {false, true}) {
            const Paths both{a_ + "/fits", a_ + "/next"};
            const QByteArray hog = tiny_ + "/hog";
            const auto r = run(moving ? move(both, tiny_) : copy(both, tiny_), {}, [&](Run& run) {
                if (!run.progress.counting && !there(hog)) write(hog, QByteArray(256 << 10, 'h'));
            });
            // The first piece was in already, so it may just fit; fill the disk for certain instead.
            QCOMPARE(there(a_ + "/fits"), !moving || r->result.errorCount > 0);
            for (const QByteArray& n : names(tiny_)) QVERIFY2(!n.startsWith(".filer-"), n.constData());
            for (const char* n : {"/hog", "/fits", "/next"}) unlink((tiny_ + n).constData());
            write(a_ + "/fits", QByteArray(700 << 10, 'x'));
            write(a_ + "/next", "small");
        }
        // A folder whose second file no longer fits: the original stays whole.
        mkdir((a_ + "/two").constData(), 0755);
        for (const char* n : {"/two/1", "/two/2", "/two/3"}) write(a_ + n, QByteArray(300 << 10, 'y'));
        const QByteArray before = describe(a_ + "/two");
        const auto r = run(move({a_ + "/two"}, tiny_), {}, [&](Run&) {
            if (!there(tiny_ + "/hog")) write(tiny_ + "/hog", QByteArray(400 << 10, 'h'));
        });
        QCOMPARE(r->result.errorCount, 1);  // said once, not for every file
        QVERIFY(said(*r).contains(u"space"));
        SAME(describe(a_ + "/two"), before);
        QCOMPARE(names(tiny_), Paths{"hog"});
    }
    void diskGoesReadOnly() {
        NEED_DISKS;
        const QByteArray before = fill(a_ + "/tree");
        const auto r = run(move({a_ + "/tree"}, stick_), {}, [&](Run& run) {
            if (run.progress.items == 3) mount(nullptr, stick_.constData(), nullptr, MS_REMOUNT | MS_RDONLY, "size=200m,mode=755");
        });
        QCOMPARE(r->result.errorCount, 1);
        SAME(describe(a_ + "/tree"), before);
        QVERIFY(!there(stick_ + "/tree"));
    }
    void diskGoesAway() {
        NEED_DISKS;
        // The source is pulled out while it is copied from.
        fill(stick_ + "/tree");
        const auto r = run(move({stick_ + "/tree"}, b_), {}, [&](Run& run) {
            if (run.progress.items == 2) umount2(stick_.constData(), MNT_FORCE | MNT_DETACH);
        });
        // Open folders survive a lazy unmount, so this may even finish; nothing half done is shown either way.
        for (const QByteArray& n : names(b_)) QCOMPARE(n, "tree");
        if (there(b_ + "/tree")) QCOMPARE(read(b_ + "/tree/sub/deep"), "down");
        else QVERIFY(r->result.errorCount > 0);
    }

    void changedWhileMoving() {
        NEED_DISKS;
        mkdir((a_ + "/d").constData(), 0755);
        write(a_ + "/d/1", "one");
        write(a_ + "/d/2", "two");
        // A new file, and new content, after the copy and before the original goes.
        bool once = false;
        const auto r = run(move({a_ + "/d"}, stick_), {}, [&](Run&) {
            if (once || !there(stick_ + "/d")) return;
            once = true;
            write(a_ + "/d/late", "late");
            write(a_ + "/d/2", "two, but longer");
        });
        QVERIFY(once);
        QCOMPARE(r->result.errorCount, 1);
        QCOMPARE(read(a_ + "/d/late"), "late");
        QCOMPARE(read(a_ + "/d/2"), "two, but longer");
        QCOMPARE(read(stick_ + "/d/1"), "one");
        // Changed while it is read.
        write(a_ + "/log", QByteArray(9 << 20, 'l'));
        const auto s = run(move({a_ + "/log"}, stick_), {}, [&](Run& run) {
            if (run.progress.bytes == 4 << 20) write(a_ + "/log", "short");
        });
        QCOMPARE(s->result.errorCount, 1);
        QCOMPARE(read(a_ + "/log"), "short");
        QVERIFY(!there(stick_ + "/log"));
    }
    void nameTakenMeanwhile() {
        write(a_ + "/f", QByteArray(9 << 20, 'n'));
        const auto r = run(copy({a_ + "/f"}, b_), {}, [&](Run&) {
            if (!there(b_ + "/f")) write(b_ + "/f", "somebody else");
        });
        CLEAN(r);
        QCOMPARE(read(b_ + "/f"), "somebody else");
        QCOMPARE(read(b_ + "/f 2").size(), 9 << 20);
    }

    void unreadable() {
        if (geteuid() == 0 && !ownDisks) QSKIP("root reads everything");
        fill(a_ + "/d");
        write(a_ + "/d/secret", "s");
        QCOMPARE(chmod((a_ + "/d/secret").constData(), 0), 0);
        if (open((a_ + "/d/secret").constData(), O_RDONLY) >= 0) QSKIP("this user reads everything");
        const auto r = run(copy({a_ + "/d"}, b_));
        QCOMPARE(r->result.errorCount, 1);
        QCOMPARE(r->result.errors[0].path, a_ + "/d/secret");
        QCOMPARE(read(b_ + "/d/sub/deep"), "down");  // the rest is there
        QVERIFY(!there(b_ + "/d/secret"));
        NEED_DISKS;
        const QByteArray before = describe(a_ + "/d");
        const auto m = run(move({a_ + "/d"}, stick_));  // but a move is all or nothing
        QCOMPARE(m->result.errorCount, 1);
        SAME(describe(a_ + "/d"), before);
        QCOMPARE(names(stick_), Paths());
    }

    void trashAndBack() {
        const QByteArray before = fill(a_ + "/tree");
        write(a_ + "/имя % \xfe.txt", "x");
        const auto r = run(trash({a_ + "/tree", a_ + "/имя % \xfe.txt"}));
        CLEAN(r);
        QCOMPARE(names(a_), Paths());
        const QByteArray home = QFile::encodeName(box->path()) + "/data/Trash";
        QCOMPARE(r->result.changes[0].to, home + "/files/tree");
        SAME(describe(home + "/files/tree"), before);
        const QByteArray note = read(r->result.changes[1].info);
        QVERIFY(note.startsWith("[Trash Info]\nPath=/"));
        QVERIFY(note.contains("/%D0%B8%D0%BC%D1%8F%20%25%20%FE.txt\nDeletionDate=20"));
        // The same name again does not disturb the first one.
        write(a_ + "/tree", "a file this time");
        const auto again = run(trash({a_ + "/tree"}));
        CLEAN(again);
        QCOMPARE(read(again->result.changes[0].to), "a file this time");
        QVERIFY(again->result.changes[0].to != home + "/files/tree");

        const OpRequest back{OpKind::Undo, {}, {}, r->result.changes};
        rmdir(a_.constData());  // the folder is made again
        CLEAN(run(back));
        SAME(describe(a_ + "/tree"), before);
        QCOMPARE(names(home + "/info").size(), 1);
        // Its place is taken.
        const OpChange c = again->result.changes[0];
        QCOMPARE(trashOrigin(c.to), a_ + "/tree");
        const auto taken = run({OpKind::PutBack, {c.to}, {}, {}}, {{Answer::KeepBoth, false}});
        CLEAN(taken);
        QCOMPARE(taken->asked.size(), 1);
        QCOMPARE(read(a_ + "/tree 2"), "a file this time");
        QCOMPARE(names(home + "/files"), Paths());
        QCOMPARE(names(home + "/info"), Paths());
    }
    void trashOfOtherDisks() {
        NEED_DISKS;
        mkdir((stick_ + "/d").constData(), 0755);
        write(stick_ + "/d/f", "f");
        const auto r = run(trash({stick_ + "/d/f"}));
        CLEAN(r);
        const QByteArray own = stick_ + "/.Trash-" + QByteArray::number(geteuid());
        QCOMPARE(r->result.changes[0].to, own + "/files/f");
        QVERIFY(read(own + "/info/f.trashinfo").contains("\nPath=d/f\n"));
        struct stat st;
        QCOMPARE(stat(own.constData(), &st), 0);
        QCOMPARE(int(st.st_mode & 0777), 0700);
        // The shared folder of the administrator comes first, but only with the sticky bit.
        mkdir((stick_ + "/.Trash").constData(), 0777);
        write(stick_ + "/g", "g");
        CLEAN(run(trash({stick_ + "/g"})));
        QCOMPARE(read(own + "/files/g"), "g");
        chmod((stick_ + "/.Trash").constData(), 01777);
        write(stick_ + "/h", "h");
        CLEAN(run(trash({stick_ + "/h"})));
        QCOMPARE(read(stick_ + "/.Trash/" + QByteArray::number(geteuid()) + "/files/h"), "h");
        // A link in its place is not trusted.
        write(tiny_ + "/f", "f");
        symlink(b_.constData(), (tiny_ + "/.Trash-" + QByteArray::number(geteuid())).constData());
        const auto bad = run(trash({tiny_ + "/f"}));
        QCOMPARE(bad->result.errorCount, 1);
        QVERIFY(said(*bad).contains(u"no trash"));
        QCOMPARE(read(tiny_ + "/f"), "f");
        QCOMPARE(names(b_), Paths());
        // The disk itself, and the folder the trash is in.
        QCOMPARE(run(trash({stick_}))->result.errorCount, 1);
        const auto self = run(trash({QFile::encodeName(box->path()) + "/data"}));
        QCOMPARE(self->result.errorCount, 1);
        QVERIFY(there(QFile::encodeName(box->path()) + "/data/Trash"));
    }

    void deletes() {
        write(b_ + "/outside", "stays");
        fill(a_ + "/tree");
        chmod((a_ + "/tree/closed").constData(), 0755);
        symlink(b_.constData(), (a_ + "/tree/door").constData());
        symlink(b_.constData(), (a_ + "/door").constData());
        const auto r = run({OpKind::Delete, {a_ + "/tree", a_ + "/door"}, {}, {}});
        CLEAN(r);
        QCOMPARE(names(a_), Paths());
        QCOMPARE(read(b_ + "/outside"), "stays");  // links are removed, not followed
        QCOMPARE(r->progress.items, r->progress.totalItems);
        QCOMPARE(run({OpKind::Delete, {a_ + "/gone"}, {}, {}})->result.errorCount, 1);
        NEED_DISKS;
        // A disk mounted inside is not emptied by accident.
        mkdir((a_ + "/m").constData(), 0755);
        write(a_ + "/m/1", "1");
        mkdir((a_ + "/m/disk").constData(), 0755);
        QCOMPARE(mount("inner", (a_ + "/m/disk").constData(), "tmpfs", 0, "size=1m"), 0);
        write(a_ + "/m/disk/precious", "p");
        for (const auto& q : {OpRequest{OpKind::Delete, {a_ + "/m"}, {}, {}}, move({a_ + "/m"}, stick_)}) {
            QCOMPARE(run(q)->result.errorCount, 1);
            QCOMPARE(read(a_ + "/m/disk/precious"), "p");
            QCOMPARE(read(a_ + "/m/1"), "1");
            QVERIFY(!there(stick_ + "/m"));
        }
        umount2((a_ + "/m/disk").constData(), MNT_DETACH);
    }

    void renamesAndNewFolders() {
        write(a_ + "/old", "1");
        write(a_ + "/taken", "2");
        const auto rename = [&](const QByteArray& to) { return run({OpKind::Rename, {a_ + "/old"}, to, {}}); };
        for (const QByteArray& bad : {QByteArray(), QByteArray("."), QByteArray(".."), QByteArray("x/y"), QByteArray("taken"), QByteArray(300, 'x')}) {
            QCOMPARE(rename(bad)->result.errorCount, 1);
            QCOMPARE(names(a_), (Paths{"old", "taken"}));
        }
        QCOMPARE(read(a_ + "/taken"), "2");
        const auto r = rename("new \xff name");
        CLEAN(r);
        QCOMPARE(r->result.changes[0].to, a_ + "/new \xff name");
        // Two links to one file that differ by case only are still two names.
        link((a_ + "/taken").constData(), (a_ + "/Taken").constData());
        QCOMPARE(run({OpKind::Rename, {a_ + "/taken"}, "Taken", {}})->result.errorCount, 1);
        QCOMPARE(names(a_), (Paths{"Taken", "new \xff name", "taken"}));
        CLEAN(run({OpKind::NewFolder, {}, a_ + "/folder", {}}));
        QCOMPARE(run({OpKind::NewFolder, {}, a_ + "/folder", {}})->result.changes[0].to, a_ + "/folder 2");
        QVERIFY(QFileInfo(QFile::decodeName(a_ + "/folder")).isDir());
    }

    // Whatever was done can be taken back, and the tree is what it was.
    void undoes_data() { conflicts_data(); }
    void undoes() {
        QFETCH(bool, moving);
        QFETCH(bool, away);
        if (away) NEED_DISKS;
        const QByteArray to = away ? stick_ : b_;
        fill(a_ + "/d");
        chmod((a_ + "/d/closed").constData(), 0755);
        write(a_ + "/1", "new 1");
        write(a_ + "/2", "new 2");
        mkdir((to + "/d").constData(), 0755);
        write(to + "/d/plain", "old plain");
        write(to + "/d/mine", "mine");
        write(to + "/1", "old 1");
        write(to + "/2", "old 2");
        const auto all = [&] {  // without times: folders get new ones when something moves in them
            QByteArray out;
            for (const QByteArray& l : (describe(a_) + describe(to)).split('\n'))
                if (!l.contains(" 40755 ")) out += l + '\n';
            return out;
        };
        const QByteArray before = all();
        const Paths what{a_ + "/d", a_ + "/1", a_ + "/2"};
        const auto r = run(moving ? move(what, to) : copy(what, to),
                           {{Answer::Merge, false}, {Answer::Replace, false}, {Answer::Replace, false}, {Answer::KeepBoth, false}});
        CLEAN(r);
        QVERIFY(all() != before);
        QCOMPARE(read(to + "/2 2"), "new 2");
        CLEAN(run({OpKind::Undo, {}, {}, r->result.changes}));
        QVERIFY2(all() == before, difference(all(), before).toPercentEncoding("\n /-+>").constData());
    }
    void undoesSmallThings() {
        write(a_ + "/old", "1");
        const auto renamed = run({OpKind::Rename, {a_ + "/old"}, "new", {}});
        CLEAN(run({OpKind::Undo, {}, {}, renamed->result.changes}));
        QCOMPARE(names(a_), Paths{"old"});
        const auto made = run({OpKind::NewFolder, {}, a_ + "/n", {}});
        write(a_ + "/n/work", "not lost");
        const auto undone = run({OpKind::Undo, {}, {}, made->result.changes});
        CLEAN(undone);
        QCOMPARE(names(a_), Paths{"old"});
        QCOMPARE(read(undone->result.changes[0].to + "/work"), "not lost");
    }
    void insideTheTrash() {
        NEED_DISKS;
        const QByteArray own = stick_ + "/.Trash-" + QByteArray::number(geteuid()) + "/files";
        write(stick_ + "/1", "1");
        mkdir((stick_ + "/sub").constData(), 0755);
        write(stick_ + "/sub/2", "2");
        write(stick_ + "/3", "3");
        CLEAN(run(trash({stick_ + "/1", stick_ + "/sub/2", stick_ + "/3"})));
        QCOMPARE(trashAround(own + "/1"), own);
        QCOMPARE(trashAround(own), own);
        QCOMPARE(trashAround(stick_ + "/1"), QByteArray());
        QCOMPARE(trashOrigin(own + "/2"), stick_ + "/sub/2");
        CLEAN(run({OpKind::PutBack, {own + "/2"}, {}, {}}));
        QCOMPARE(read(stick_ + "/sub/2"), "2");
        CLEAN(run({OpKind::Delete, {own + "/1"}, {}, {}}));
        QCOMPARE(names(own + "/../info"), Paths{"3.trashinfo"});
        write(own + "/../info/gone.trashinfo", "[Trash Info]\nPath=gone\n");
        write(own + "/stray", "no note");
        QCOMPARE(run({OpKind::PutBack, {own + "/stray"}, {}, {}})->result.errorCount, 1);
        // A note that leads out of the disk is not believed.
        write(own + "/evil", "x");
        write(own + "/../info/evil.trashinfo", "[Trash Info]\nPath=../../b/evil\n");
        QCOMPARE(run({OpKind::PutBack, {own + "/evil"}, {}, {}})->result.errorCount, 1);
        CLEAN(run({OpKind::EmptyTrash, {}, own, {}}));
        QCOMPARE(names(own), Paths());
        QCOMPARE(names(own + "/../info"), Paths());
        QCOMPARE(run({OpKind::EmptyTrash, {}, a_, {}})->result.errorCount, 1);  // only ever a trash
        QCOMPARE(read(stick_ + "/sub/2"), "2");
    }

    // FILER_SPEED=folder: copies that folder next to itself, for comparing with cp.
    void speed() {
        const QByteArray from = qgetenv("FILER_SPEED");
        if (from.isEmpty()) QSKIP("only on request");
        const QByteArray to = from + ".copy";
        QCOMPARE(mkdir(to.constData(), 0755), 0);
        QElapsedTimer t;
        t.start();
        const auto r = run(copy({from}, to));
        qInfo("copied %lld things, %lld MB in %lld ms", qint64(r->progress.items), qint64(r->progress.bytes) >> 20, t.elapsed());
        CLEAN(r);
        t.start();
        CLEAN(run({OpKind::Delete, {to}, {}, {}}));
        qInfo("deleted in %lld ms", t.elapsed());
    }

    // ---- the queue

    void queue() {
        OpQueue q;
        QSignalSpy question(&q, &OpQueue::question), done(&q, &OpQueue::finished);
        write(a_ + "/f", "new");
        write(b_ + "/f", "old");
        const int copying = q.add(copy({a_ + "/f"}, b_));
        QTRY_COMPARE(question.size(), 1);
        QCOMPARE(question[0][0].toInt(), copying);
        QCOMPARE(q.jobs()[0].state, OpQueue::Asking);
        // The same disk waits, a rename does not.
        write(a_ + "/g", "g");
        const int waiting = q.add(copy({a_ + "/g"}, b_));
        const int quick = q.add({OpKind::NewFolder, {}, a_ + "/quick", {}});
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done[0][0].toInt(), quick);
        QCOMPARE(q.jobs().size(), 2);
        QCOMPARE(q.jobs()[1].state, OpQueue::Waiting);
        if (ownDisks) {  // and neither do other disks
            write(stick_ + "/s", "s");
            q.add(copy({stick_ + "/s"}, stick_));
            QTRY_COMPARE(done.size(), 2);
            QCOMPARE(read(stick_ + "/s 2"), "s");
            done.removeLast();
        }
        q.answer(copying, {Answer::Replace, false});
        QTRY_COMPARE(done.size(), 3);
        QCOMPARE(done[1][0].toInt(), copying);
        QCOMPARE(done[2][0].toInt(), waiting);
        QCOMPARE(read(b_ + "/f"), "new");
        QCOMPARE(read(b_ + "/g"), "g");
        QVERIFY(!q.busy());
    }
    void queueCancels() {
        write(a_ + "/f", "new");
        write(b_ + "/f", "old");
        {
            OpQueue q;
            QSignalSpy question(&q, &OpQueue::question), done(&q, &OpQueue::finished);
            const int first = q.add(copy({a_ + "/f"}, b_));
            const int second = q.add(copy({a_ + "/f"}, a_));
            QTRY_COMPARE(question.size(), 1);
            q.cancel(second);
            QCOMPARE(done.size(), 1);
            q.cancel(first);  // while it waits for an answer
            QTRY_COMPARE(done.size(), 2);
            QVERIFY(done[1][2].value<OpResult>().cancelled);
            q.add(copy({a_ + "/f"}, b_));
            QTRY_COMPARE(question.size(), 2);
        }  // the program ends in the middle of a question
        QCOMPARE(names(b_), Paths{"f"});
        QCOMPARE(names(a_), Paths{"f"});
        QCOMPARE(read(b_ + "/f"), "old");
    }
};

// In a namespace of its own a process may read everything; ordinary users may not.
static bool dropPowers() {
    __user_cap_header_struct head{_LINUX_CAPABILITY_VERSION_3, 0};
    __user_cap_data_struct data[2];
    if (syscall(SYS_capget, &head, data) != 0) return false;
    const quint32 off = 1u << CAP_DAC_OVERRIDE | 1u << CAP_DAC_READ_SEARCH | 1u << CAP_FOWNER | 1u << CAP_CHOWN | 1u << CAP_FSETID;
    data[0].effective &= ~off;
    data[0].permitted &= ~off;
    data[0].inheritable = 0;
    return syscall(SYS_capset, &head, data) == 0;
}

// Before any thread exists: afterwards the kernel does not allow it.
static bool enterNamespace() {
    const uid_t uid = geteuid();
    const gid_t gid = getegid();
    if (unshare(CLONE_NEWUSER | CLONE_NEWNS) != 0) return false;
    const auto put = [](const char* path, const QByteArray& text) {
        const Fd f(open(path, O_WRONLY));
        return f.ok() && write(f, text.constData(), size_t(text.size())) == text.size();
    };
    const QByteArray u = QByteArray::number(uid), g = QByteArray::number(gid);
    return put("/proc/self/uid_map", u + ' ' + u + " 1") && put("/proc/self/setgroups", "deny") && put("/proc/self/gid_map", g + ' ' + g + " 1") &&
           mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) == 0 && dropPowers();
}

int main(int argc, char** argv) {
    ownDisks = enterNamespace();
    QTemporaryDir dir;
    box = &dir;
    qputenv("XDG_DATA_HOME", QFile::encodeName(dir.filePath(u"data"_s)));  // not the trash of the user
    QCoreApplication app(argc, argv);
    TestFileOps t;
    return QTest::qExec(&t, argc, argv);
}
#include "tst_fileops.moc"
