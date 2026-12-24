#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QAbstractItemModelTester>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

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
    void cleanup() { delete tmp_; }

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
