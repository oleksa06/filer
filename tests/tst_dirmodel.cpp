#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QAbstractItemModelTester>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <filesystem>

#include "core/dirmodel.h"

using namespace core;

class TestDirModel : public QObject {
    Q_OBJECT
    QTemporaryDir* tmp_ = nullptr;
    QByteArray root_;

    void touch(const QByteArray& name, const QByteArray& body = {}) {
        const int fd = open(joinPath(root_, name).constData(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
        QVERIFY(fd >= 0);
        QCOMPARE(write(fd, body.constData(), size_t(body.size())), body.size());
        close(fd);
    }
    static QByteArrayList names(const DirModel& m) {
        QByteArrayList out;
        for (int i = 0; i < m.count(); ++i) out << m.entry(i)->name;
        return out;
    }

private slots:
    void init() {
        tmp_ = new QTemporaryDir;
        root_ = QFile::encodeName(tmp_->path());
    }
    // QTemporaryDir cannot delete names that are not UTF-8.
    void cleanup() {
        std::filesystem::remove_all(root_.constData());
        delete tmp_;
    }

    void oddFiles() {
        touch("bad\xff");
        touch("new\nline");
        touch(".hidden");
        QCOMPARE(mkfifo(joinPath(root_, "pipe").constData(), 0600), 0);
        QCOMPARE(symlink("nowhere", joinPath(root_, "broken").constData()), 0);
        QCOMPARE(symlink("loop", joinPath(root_, "loop").constData()), 0);
        QCOMPARE(symlink(".", joinPath(root_, "self").constData()), 0);
        DirModel m;
        QAbstractItemModelTester tester(&m);
        m.setPath(root_);
        QTRY_COMPARE(m.state(), DirModel::Ready);
        QCOMPARE(m.count(), 6);
        QCOMPARE(m.hiddenCount(), 1);
        QCOMPARE(m.entry(0)->name, QByteArray("self"));  // a link to a folder sorts as one
        QVERIFY(m.entry(m.rowOf("broken"))->brokenLink);
        QVERIFY(m.entry(m.rowOf("loop"))->brokenLink);
        QCOMPARE(m.entryPath(m.rowOf("bad\xff")), root_ + "/bad\xff");
        ViewOptions o;
        o.showHidden = true;
        m.setOptions(o);
        QTRY_COMPARE(m.count(), 7);
    }

    void errors() {
        DirModel m;
        m.setPath(root_ + "/missing");
        QTRY_COMPARE(m.state(), DirModel::Failed);
        QCOMPARE(m.error(), ENOENT);
        QVERIFY(!m.errorText().isEmpty());
        if (geteuid() == 0) return;
        QCOMPARE(mkdir(joinPath(root_, "closed").constData(), 0), 0);
        m.setPath(root_ + "/closed");
        QTRY_COMPARE(m.error(), EACCES);
        m.setPath(root_);  // recovers
        QTRY_COMPARE(m.state(), DirModel::Ready);
        QCOMPARE(m.count(), 1);
        rmdir(joinPath(root_, "closed").constData());
    }

    void rereadChangesOnlyWhatChanged() {
        for (int i = 0; i < 20; ++i) touch("f" + QByteArray::number(i));
        DirModel m;
        QAbstractItemModelTester tester(&m);
        m.setPath(root_);
        QTRY_COMPARE(m.state(), DirModel::Ready);
        QSignalSpy reset(&m, &QAbstractItemModel::modelReset), removed(&m, &QAbstractItemModel::rowsRemoved),
            inserted(&m, &QAbstractItemModel::rowsInserted), changed(&m, &QAbstractItemModel::dataChanged);
        unlink(joinPath(root_, "f3").constData());
        unlink(joinPath(root_, "f4").constData());
        touch("f5", "longer");
        touch("f7b");
        m.reload();
        QTRY_COMPARE(m.state(), DirModel::Ready);
        QCOMPARE(reset.size(), 0);
        QCOMPARE(removed.size(), 1);
        QCOMPARE(inserted.size(), 1);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(m.count(), 19);
        const QByteArrayList n = names(m);
        QCOMPARE(n.mid(2, 4), (QByteArrayList{"f2", "f5", "f6", "f7"}));
    }

    void bigFolder() {
        for (int i = 0; i < 10000; ++i) touch("file " + QByteArray::number(i) + ".txt");
        DirModel m;
        QElapsedTimer t;
        t.start();
        m.setPath(root_);
        QTRY_VERIFY_WITH_TIMEOUT(m.count() > 0, 5000);
        qInfo("10000 files: first rows after %lld ms", t.elapsed());
        QTRY_COMPARE(m.state(), DirModel::Ready);
        qInfo("10000 files: all rows after %lld ms", t.elapsed());
        QCOMPARE(m.count(), 10000);
        QCOMPARE(m.entry(10)->name, QByteArray("file 10.txt"));
        ViewOptions o;
        o.order = {SortKey::Name, true};
        m.setOptions(o);
        QTRY_COMPARE(m.entry(0)->name, QByteArray("file 9999.txt"));
    }

    void folderSizes() {
        const auto mk = [&](const QByteArray& n) { QCOMPARE(mkdir(joinPath(root_, n).constData(), 0755), 0); };
        mk("a"), mk("b"), mk("b/deep"), mk("c");
        touch("a/x", QByteArray(100, 'x'));
        touch("b/deep/y", QByteArray(5000, 'y'));
        QCOMPARE(link(joinPath(root_, "b/deep/y").constData(), joinPath(root_, "b/again").constData()), 0);
        QCOMPARE(symlink("/usr", joinPath(root_, "a/out").constData()), 0);
        const std::atomic_bool go = false, stop = true;
        QCOMPARE(folderSize(root_ + "/b", go), std::optional<qint64>(5000));
        QCOMPARE(folderSize(root_ + "/b", stop), std::nullopt);
        QCOMPARE(symlink("b", joinPath(root_, "to-b").constData()), 0);
        QCOMPARE(folderSize(root_ + "/to-b", go), std::optional<qint64>(5000));
        unlink(joinPath(root_, "to-b").constData());
        QCOMPARE(folderSize("/proc", go), std::nullopt);

        DirModel m;
        QAbstractItemModelTester tester(&m);
        m.setPath(root_);
        QTRY_COMPARE(m.state(), DirModel::Ready);
        const auto text = [&](int row) { return m.data(m.index(row), DirModel::SizeRole).toString(); };
        QTest::qWait(200);
        QCOMPARE(text(0), QStringLiteral("…"));  // nobody asked yet
        m.setSizeWindow(0, 10);
        QTRY_COMPARE(text(0), formatSize(100));
        QTRY_COMPARE(text(2), formatSize(0));
        ViewOptions o;
        o.order = {SortKey::Size, true};
        m.setOptions(o);
        QTRY_COMPARE(names(m), (QByteArrayList{"b", "a", "c"}));
        touch("c/z", QByteArray(9000, 'z'));  // grows deep inside: found by a re-read
        m.reload();
        QTRY_COMPARE(names(m), (QByteArrayList{"c", "b", "a"}));
    }

    void followsTheDisk() {
        for (int i = 0; i < 9; ++i) touch("f" + QByteArray::number(i));
        DirModel m;
        QAbstractItemModelTester tester(&m);
        QSignalSpy reset(&m, &QAbstractItemModel::modelReset), renamed(&m, &DirModel::renamed);
        m.setPath(root_);
        QTRY_COMPARE(m.state(), DirModel::Ready);
        reset.clear();
        touch("f10");
        unlink(joinPath(root_, "f0").constData());
        QCOMPARE(rename(joinPath(root_, "f3").constData(), joinPath(root_, "a\xff").constData()), 0);
        QTRY_COMPARE(m.rowOf("a\xff"), 0);
        QTRY_COMPARE(m.count(), 9);
        QCOMPARE(m.rowOf("f0"), -1);
        QCOMPARE(m.rowOf("f10"), 8);
        QCOMPARE(renamed.size(), 1);
        touch("f1", "1234");
        QTRY_COMPARE(m.entry(m.rowOf("f1"))->size, 4);
        QCOMPARE(reset.size(), 0);
        // Changes that arrive while the options change are not lost.
        touch("f11");
        ViewOptions o;
        o.order.descending = true;
        m.setOptions(o);
        QTRY_COMPARE(m.rowOf("f11"), 0);
        std::filesystem::remove_all(root_.constData());
        QTRY_COMPARE(m.error(), ENOENT);
        QCOMPARE(m.count(), 0);
    }

    void switchingFoldersDropsTheOldJob() {
        for (int i = 0; i < 3000; ++i) touch(QByteArray::number(i));
        QCOMPARE(mkdir(joinPath(root_, "sub").constData(), 0755), 0);
        DirModel m;
        m.setPath(root_);
        m.setPath(root_ + "/sub");
        QTRY_COMPARE(m.state(), DirModel::Ready);
        QTest::qWait(50);
        QCOMPARE(m.count(), 0);
    }
};

QTEST_GUILESS_MAIN(TestDirModel)
#include "tst_dirmodel.moc"
