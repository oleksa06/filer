#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <filesystem>

#include "core/dirmodel.h"
#include "core/namesearch.h"

using namespace core;
using namespace Qt::StringLiterals;

class TestSearch : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> tmp_;
    QByteArray root_;

    void touch(const QByteArray& name) {
        const int fd = open((root_ + '/' + name).constData(), O_CREAT | O_WRONLY, 0644);
        QVERIFY(fd >= 0);
        close(fd);
    }
    static QList<QByteArray> names(const DirModel& m) {
        QList<QByteArray> out;
        for (int i = 0; i < m.count(); ++i) out << m.entry(i)->name;
        return out;
    }
    static void ask(DirModel& m, const char* query) {
        m.setWords(queryWords(QString::fromUtf8(query)));
        QTRY_VERIFY(m.settled() && !m.searching());
    }

private slots:
    void init() {
        tmp_ = std::make_unique<QTemporaryDir>();
        root_ = QFile::encodeName(tmp_->path());
        QVERIFY(QDir(tmp_->path()).mkpath(u"sub/Deep"_s));
        NameSearch::program = u"fd"_s;
    }
    void cleanup() { std::filesystem::remove_all(root_.toStdString()); }

    void words() {
        QVERIFY(matches(u"Отчёт за Май.pdf"_s, queryWords(u" май  ОТЧ "_s)));
        QVERIFY(!matches(u"Отчёт.pdf"_s, queryWords(u"отч май"_s)));
        QVERIFY(matches(u"x"_s, {}));
        QCOMPARE(matchRank(u"report.txt"_s, {u"rep"_s}), 0);
        QCOMPARE(matchRank(u"my report.txt"_s, {u"rep"_s}), 1);
        QCOMPARE(matchRank(u"prereport rep"_s, {u"rep"_s}), 1);
        QCOMPARE(matchRank(u"prereport"_s, {u"rep"_s}), 2);
    }

    void folderFirstThenDeeper() {
        for (const char* n : {"photo 10.jpg", "photo 2.jpg", "other", "sub/old photo.jpg", "sub/Deep/PHOTO.jpg", "sub/telephoto", ".photo", "sub/.photo"}) touch(n);
        DirModel m;
        m.setPath(root_);
        QTRY_COMPARE(m.state(), DirModel::Ready);
        QCOMPARE(m.count(), 4);
        ask(m, "photo");
        // Better matches first, and no hidden ones.
        QCOMPARE(names(m), (QList<QByteArray>{"photo 2.jpg", "photo 10.jpg", "sub/Deep/PHOTO.jpg", "sub/old photo.jpg", "sub/telephoto"}));
        QCOMPARE(m.entry(2)->display, u"PHOTO.jpg"_s);
        QCOMPARE(m.data(m.index(2), DirModel::WhereRole).toString(), u"sub/Deep"_s);
        QCOMPARE(m.entryPath(2), root_ + "/sub/Deep/PHOTO.jpg");
        ask(m, "photo old");
        QCOMPARE(names(m), QList<QByteArray>{"sub/old photo.jpg"});
        ask(m, "deep");
        QCOMPARE(names(m), QList<QByteArray>{"sub/Deep"});
        QCOMPARE(m.entry(0)->display, u"Deep"_s);
        QVERIFY(m.entry(0)->isDir);
        ask(m, "p");  // one letter: only this folder
        QCOMPARE(names(m), (QList<QByteArray>{"photo 2.jpg", "photo 10.jpg"}));
        ask(m, "PHOTO");
        ViewOptions o = m.options();
        o.showHidden = true;
        m.setOptions(o);
        QTRY_VERIFY(m.settled() && !m.searching());
        QCOMPARE(m.count(), 7);
        o.order = {SortKey::Name, true};
        m.setOptions(o);
        QTRY_VERIFY(m.settled());
        QCOMPARE(names(m).last(), QByteArray("sub/telephoto"));
        ask(m, "");
        QCOMPARE(m.count(), 5);
        // New files in the folder obey the search as well.
        ask(m, "photo");
        touch("photo 3.jpg");
        touch("unrelated");
        QTRY_COMPARE(m.count(), 8);
    }

    void oddQueries() {
        for (const char* n : {"sub/-x", "sub/a.b", "sub/a+b(1)", "sub/*", "sub/bad\xff name", "sub/new\nline", "sub/$(touch pwned)"}) touch(n);
        DirModel m;
        m.setPath(root_);
        const auto only = [&](const char* q, const QByteArray& name) {
            ask(m, q);
            QCOMPARE(names(m), QList<QByteArray>{name});
        };
        only("-x", "sub/-x");
        only("a.b", "sub/a.b");
        only("a+b(1)", "sub/a+b(1)");
        only("bad name", "sub/bad\xff name");
        ask(m, "name -- bad");  // no such word, and no option either
        QCOMPARE(m.count(), 0);
    }

    // The folder itself may have a name that is no text.
    void oddFolder() {
        const QByteArray odd = root_ + "/od\xfe\xff";
        QVERIFY(mkdir(odd.constData(), 0755) == 0 && mkdir((odd + "/in").constData(), 0755) == 0);
        touch("od\xfe\xff/in/needle");
        DirModel m;
        m.setPath(odd);
        ask(m, "needle");
        QCOMPARE(names(m), QList<QByteArray>{"in/needle"});
        QCOMPARE(m.entryPath(0), odd + "/in/needle");
    }

    void withoutFd() {
        NameSearch::program = u"no-such-program"_s;
        touch("alpha");
        DirModel m;
        m.setPath(root_);
        ask(m, "alpha");
        QCOMPARE(m.count(), 1);
        QVERIFY(m.searchError().contains(u"no-such-program"_s));
        ask(m, "");
        QVERIFY(m.searchError().isEmpty());
    }

    // Typing on, leaving the folder and closing never wait for a search.
    void stopping() {
        NameSearch::program = root_.isEmpty() ? QString() : QFile::decodeName(root_ + "/slow");
        QFile f(NameSearch::program);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#!/bin/sh\nexec sleep 30\n");
        f.close();
        QVERIFY(f.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
        QElapsedTimer t;
        t.start();
        {
            DirModel m;
            m.setPath(root_);
            m.setWords({u"zz"_s});
            QTest::qWait(250);
            QVERIFY(m.searching());
            m.setWords({u"zzz"_s});
            QTest::qWait(250);
            m.setPath("/usr");
            QVERIFY(!m.searching());
            m.setWords({u"zz"_s});
            QTest::qWait(250);
        }
        QVERIFY(t.elapsed() < 2000);
        QTest::qWait(100);  // the killed ones say goodbye
    }

    void many() {
        for (int d = 0; d < 11; ++d) {
            QVERIFY(QDir(tmp_->path()).mkpath(u"many/%1"_s.arg(d)));
            for (int i = 0; i < 1000; ++i) touch("many/" + QByteArray::number(d) + "/file " + QByteArray::number(i));
        }
        DirModel m;
        m.setPath(root_);
        QTRY_COMPARE(m.state(), DirModel::Ready);
        QElapsedTimer t;
        t.start();
        m.setWords({u"file"_s});
        while (m.count() == 0 || m.entry(0)->where.isEmpty()) {
            QVERIFY(t.elapsed() < 5000);
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
        }
        const qint64 first = t.elapsed();
        while (m.searching() && t.elapsed() < 5000) QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
        qInfo("%d results: first after %lld ms, all after %lld ms", m.count(), first, t.elapsed());
        QVERIFY(m.truncated());
        QCOMPARE(m.count(), NameSearch::kMost);
    }
};

QTEST_GUILESS_MAIN(TestSearch)
#include "tst_search.moc"
