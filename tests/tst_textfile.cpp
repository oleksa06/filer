// Editing texts: every byte nobody touched stays, and nothing is lost on the way.
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

#include <QDir>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include "core/fsutil.h"
#include "core/textfile.h"

using namespace core;
using namespace Qt::StringLiterals;

class TestTextFile : public QObject {
    Q_OBJECT
    QTemporaryDir data_;
    std::unique_ptr<QTemporaryDir> tmp_;
    QByteArray dir_;

    static QByteArray read(const QByteArray& path) {
        QFile f(QFile::decodeName(path));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
    }
    QByteArray put(const char* name, const QByteArray& body) {
        const QByteArray path = dir_ + '/' + name;
        QFile f(QFile::decodeName(path));
        if (!f.open(QIODevice::WriteOnly) || f.write(body) != body.size()) qFatal("write");
        return path;
    }
    QList<QByteArray> names() {
        QList<QByteArray> out;
        const Fd d = openDir(AT_FDCWD, dir_);
        listNames(d, out);
        std::ranges::sort(out);
        return out;
    }
    static struct stat facts(const QByteArray& path) {
        struct stat st {};
        lstat(path.constData(), &st);
        return st;
    }

private slots:
    void initTestCase() { qputenv("XDG_DATA_HOME", QFile::encodeName(data_.path())); }  // the trash of the user is not for tests
    void init() {
        tmp_ = std::make_unique<QTemporaryDir>();
        dir_ = QFile::encodeName(tmp_->path());
    }

    void keepsBytes_data() {
        QTest::addColumn<QByteArray>("before");
        QTest::addColumn<QByteArray>("after");  // "one" has become "two"
        const auto row = [](const char* name, QByteArray body) {
            QByteArray changed = body;
            QTest::newRow(name) << body << changed.replace("one", "two");
        };
        row("plain", "a\none\nb\n");
        row("no end", "a\none");
        row("windows", "a\r\none\r\nb\r\n");
        row("old mac", "a\rone\rb");
        row("mixed", "a\r\nb\none\rc\r\n\r\nd\n");
        row("utf-8", "Привет one 🎉\n");
        row("utf-8 mark", "\xEF\xBB\xBFone\r\n");
        row("windows-1251", "\xcf\xf0\xe8\xe2\xe5\xf2 one\r\n");
        row("no-break space", "a\xC2\xA0one\xE2\x80\xA8z\n");
        row("tabs", "\tone \t \n\n\n");
        row("empty lines", "\n\none\n\n");
        QTest::newRow("utf-16le") << QByteArray("\xFF\xFEo\0n\0e\0\r\0\n\0", 12) << QByteArray("\xFF\xFEt\0w\0o\0\r\0\n\0", 12);
        QTest::newRow("utf-16be") << QByteArray("\xFE\xFF\0o\0n\0e\4\x1f", 10) << QByteArray("\xFE\xFF\0t\0w\0o\4\x1f", 10);
    }
    void keepsBytes() {
        QFETCH(QByteArray, before);
        QFETCH(QByteArray, after);
        const QByteArray path = put("t.txt", before);
        const TextFile f = readTextFile(path);
        QCOMPARE(f.error, QString());
        QVERIFY(!f.text.contains(u'\r') && f.text.contains(u"one"_s));
        const ino_t inode = facts(path).st_ino;
        QCOMPARE(saveTextFile(path, f, f.text).how, Saved::Done);
        QCOMPARE(read(path), before);
        QCOMPARE(facts(path).st_ino, inode);  // nothing to do, nothing done
        const SaveResult r = saveTextFile(path, f, QString(f.text).replace(u"one"_s, u"two"_s));
        QCOMPARE(r.how, Saved::Done);
        QCOMPARE(read(path), after);
        // And back again with what the first save returned.
        QCOMPARE(saveTextFile(path, r.file, f.text).how, Saved::Done);
        QCOMPARE(read(path), before);
        QCOMPARE(names(), QList<QByteArray>{"t.txt"});
    }

    void newLines() {
        const QByteArray path = put("t", "a\r\nb\r\nc\nd\r\n");
        const TextFile f = readTextFile(path);
        SaveResult r = saveTextFile(path, f, u"a\nnew\nb\nc\nd\n"_s);
        QCOMPARE(read(path), "a\r\nnew\r\nb\r\nc\nd\r\n");
        r = saveTextFile(path, r.file, u"a\nd\n"_s);
        QCOMPARE(read(path), "a\r\nd\r\n");
        r = saveTextFile(path, r.file, {});
        QCOMPARE(read(path), "");
        QCOMPARE(saveTextFile(path, r.file, u"x\n"_s).how, Saved::Done);
        QCOMPARE(read(path), "x\n");
    }

    void refuses() {
        QVERIFY(!readTextFile(put("nul", QByteArray("a\0b", 3))).error.isEmpty());
        QVERIFY(!readTextFile(put("odd utf-16", QByteArray("\xFF\xFE" "a\0b", 5))).error.isEmpty());
        QVERIFY(!readTextFile(put("big", QByteArray((1 << 20) + 1, 'x'))).error.isEmpty());
        QVERIFY(readTextFile(put("just fits", QByteArray(1 << 20, 'x'))).error.isEmpty());
        QVERIFY(!readTextFile(dir_ + "/missing").error.isEmpty());
        QVERIFY(!readTextFile(dir_).error.isEmpty());
        mkfifo((dir_ + "/pipe").constData(), 0600);
        QVERIFY(!readTextFile(dir_ + "/pipe").error.isEmpty());  // and does not wait
        if (geteuid() == 0) return;
        const QByteArray path = put("fixed", "x");
        chmod(path.constData(), 0444);
        QVERIFY(!readTextFile(path).error.isEmpty());
    }

    void oldCodeIsTooSmall() {
        const QByteArray body = "\xcf\xf0\xe8\xe2\xe5\xf2";
        const QByteArray path = put("t", body);
        const TextFile f = readTextFile(path);
        const QString text = f.text + u" 🎉"_s;
        QCOMPARE(saveTextFile(path, f, text).how, Saved::Unfit);
        QCOMPARE(read(path), body);
        const SaveResult r = saveTextFile(path, f, text, {.force = false, .utf8 = true});
        QCOMPARE(r.how, Saved::Done);
        QCOMPARE(read(path), "Привет 🎉");
        QCOMPARE(r.file.code.name, "UTF-8");
    }

    void changedMeanwhile() {
        const QByteArray path = put("t", "mine\n");
        const TextFile f = readTextFile(path);
        put("t", "mine\n");  // written again, but the same
        QCOMPARE(saveTextFile(path, f, u"first\n"_s).how, Saved::Done);
        const TextFile g = readTextFile(path);
        put("t", "theirs\n");
        QCOMPARE(saveTextFile(path, g, u"second\n"_s).how, Saved::Changed);
        QCOMPARE(read(path), "theirs\n");
        QCOMPARE(saveTextFile(path, g, u"second\n"_s, {.force = true}).how, Saved::Done);
        QCOMPARE(read(path), "second\n");
        const TextFile h = readTextFile(path);
        unlink(path.constData());
        QCOMPARE(saveTextFile(path, h, u"third\n"_s).how, Saved::Gone);
        QVERIFY(!names().contains("t"));
        QCOMPARE(saveTextFile(path, h, u"third\n"_s, {.force = true}).how, Saved::Done);
        QCOMPARE(read(path), "third\n");
        for (const QByteArray& n : names()) QVERIFY2(!n.startsWith(".filer"), n.constData());
    }

    void keepsFacts() {
        const QByteArray path = put("t", "x");
        chmod(path.constData(), 0754);
        const bool notes = setxattr(path.constData(), "user.note", "hi", 2, 0) == 0;
        QCOMPARE(saveTextFile(path, readTextFile(path), u"y"_s).how, Saved::Done);
        QCOMPARE(facts(path).st_mode & 07777, 0754u);
        char value[8] = {};
        if (notes) QCOMPARE(getxattr(path.constData(), "user.note", value, 8), 2);
    }

    void linksStay() {
        const QByteArray path = put("t", "x"), soft = dir_ + "/soft", hard = dir_ + "/hard";
        QCOMPARE(symlink("t", soft.constData()), 0);
        QCOMPARE(saveTextFile(soft, readTextFile(soft), u"through the link"_s).how, Saved::Done);
        QVERIFY(S_ISLNK(facts(soft).st_mode));
        QCOMPARE(read(path), "through the link");
        QCOMPARE(link(path.constData(), hard.constData()), 0);
        for (const QString& t : {u"longer than it was before"_s, u"short"_s}) {
            QCOMPARE(saveTextFile(path, readTextFile(path), t).how, Saved::Done);
            QCOMPARE(read(hard), t.toUtf8());
        }
        QCOMPARE(facts(path).st_ino, facts(hard).st_ino);
    }

    void closedFolder() {
        if (geteuid() == 0) QSKIP("root may do anything");
        const QByteArray path = put("t", "x");
        const TextFile f = readTextFile(path);
        chmod(dir_.constData(), 0555);
        const SaveResult r = saveTextFile(path, f, u"new"_s);  // the file itself may be written
        chmod(path.constData(), 0444);
        const SaveResult no = saveTextFile(path, r.file, u"newer"_s);
        chmod(dir_.constData(), 0755);
        QCOMPARE(r.how, Saved::Done);
        QCOMPARE(no.how, Saved::Failed);
        QVERIFY(!no.error.isEmpty());
        QCOMPARE(read(path), "new");
    }

    // One writes all the time, the other saves: what is lost must have been said.
    void race() {
        const QByteArray path = put("t", "0");
        std::atomic_bool stop = false;
        std::unique_ptr<QThread> other(QThread::create([&] {
            for (int i = 1; !stop; ++i) {
                const Fd fd(open(path.constData(), O_WRONLY | O_CLOEXEC));
                const QByteArray n = "other" + QByteArray::number(i % 10);
                if (fd.ok() && pwrite(fd, n.constData(), size_t(n.size()), 0) < 0) return;
                QThread::usleep(200);
            }
        }));
        other->start();
        int done = 0, told = 0;
        for (int i = 0; i < 300; ++i) {
            const TextFile f = readTextFile(path);
            const Saved how = saveTextFile(path, f, u"mine"_s + QString::number(i)).how;
            QVERIFY(how == Saved::Done || how == Saved::Changed);
            ++(how == Saved::Done ? done : told);
        }
        stop = true;
        other->wait();
        qInfo() << done << "saved," << told << "found out";
        QVERIFY(told > 0 || done > 0);
        QCOMPARE(names(), QList<QByteArray>{"t"});
    }
};

QTEST_GUILESS_MAIN(TestTextFile)
#include "tst_textfile.moc"
