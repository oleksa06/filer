// Stage 1 must never change a file: walks a tree with the real window, previews
// everything in it, and compares contents, modes and times before and after.
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QCryptographicHash>
#include <QMap>
#include <QPainter>
#include <QPdfWriter>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>

#include "browser.h"
#include "palette.h"
#include "prefs.h"
#include "setup.h"

using namespace Qt::StringLiterals;

using Tree = QMap<QByteArray, QByteArray>;

static void scan(const QByteArray& dir, Tree& out) {
    DIR* d = opendir(dir.constData());
    if (!d) return;
    while (const dirent* e = readdir(d)) {
        const QByteArray name(e->d_name), path = dir + '/' + name;
        if (name == "..") continue;
        struct stat st;
        if (lstat(path.constData(), &st) != 0) continue;
        QByteArray what = QByteArray::number(st.st_mode) + ' ' + QByteArray::number(qint64(st.st_ino)) + ' ' +
                          QByteArray::number(qint64(st.st_size)) + ' ' + QByteArray::number(qint64(st.st_mtim.tv_sec)) + '.' +
                          QByteArray::number(qint64(st.st_mtim.tv_nsec)) + ' ' + QByteArray::number(qint64(st.st_ctim.tv_nsec));
        if (S_ISREG(st.st_mode)) {
            const int fd = open(path.constData(), O_RDONLY);
            QFile f;
            if (fd >= 0 && f.open(fd, QIODevice::ReadOnly, QFile::AutoCloseHandle))
                what += ' ' + QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256).toHex();
        }
        out.insert(path, what);
        if (S_ISDIR(st.st_mode) && name != ".") scan(path, out);
    }
    closedir(d);
}

class TestReadOnly : public QObject {
    Q_OBJECT
private slots:
    void nothingChanges() {
        QTemporaryDir tmp;
        const auto at = [&](const QString& n) { return tmp.filePath(u"tree/"_s + n); };
        QVERIFY(QDir(tmp.path()).mkpath(u"tree/sub/deep"_s));
        const auto put = [&](const QString& n, const QByteArray& body) {
            QFile f(at(n));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(body);
        };
        QImage i(600, 400, QImage::Format_RGB32);
        i.fill(Qt::darkGreen);
        for (const char* n : {"a.png", "b.jpg", "c.webp", "sub/d.png"}) QVERIFY(i.save(at(QString::fromLatin1(n))));
        {
            QPdfWriter w(at(u"e.pdf"_s));
            QPainter p(&w);
            p.fillRect(0, 0, 900, 900, Qt::red);
        }
        put(u"f.svg"_s, "<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'><rect width='9' height='9'/></svg>");
        put(u"g.txt"_s, "text\n");
        put(u"h.json"_s, "{}");
        put(u"i.mp4"_s, "broken video");
        put(u"j.bin"_s, QByteArray(5000, '\0'));
        put(u".hidden"_s, "x");
        const QByteArray root = QFile::encodeName(tmp.filePath(u"tree"_s));
        QCOMPARE(symlink("nowhere", (root + "/k-broken").constData()), 0);
        QCOMPARE(mkfifo((root + "/l-pipe").constData(), 0600), 0);
        const int odd = open((root + "/m\xff\n.txt").constData(), O_CREAT | O_WRONLY, 0400);
        QVERIFY(odd >= 0 && write(odd, "odd", 3) == 3);
        close(odd);

        Tree before;
        scan(root, before);
        QVERIFY(before.size() > 15);

        Prefs::setFile(tmp.filePath(u"prefs.conf"_s));
        Palette::setSource(tmp.filePath(u"palette.json"_s));
        Browser::startPath = root;
        {
            QQmlApplicationEngine engine;
            setupEngine(engine);
            engine.loadFromModule("Filer", "Main");
            auto* win = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0));
            QVERIFY(win && QTest::qWaitForWindowActive(win));
            auto* b = win->property("browser").value<Browser*>();
            QTRY_COMPARE(b->model()->state(), core::DirModel::Ready);
            QObject* overlay = win->findChild<QObject*>(u"preview"_s);
            for (const auto view : {Qt::Key_1, Qt::Key_2, Qt::Key_3}) {
                QTest::keyClick(win, view, Qt::ControlModifier);
                QTest::keyClick(win, Qt::Key_H, Qt::ControlModifier);
                QTest::qWait(150);
                QTest::keyClick(win, Qt::Key_Home);
                QTest::keyClick(win, Qt::Key_Space);
                QTRY_COMPARE(overlay->property("progress").toDouble(), 1.0);
                for (int row = 0; row < b->model()->count(); ++row) {
                    b->setCurrentRow(row);
                    QTest::qWait(120);
                }
                QTest::keyClick(win, Qt::Key_Escape);
                QTRY_COMPARE(overlay->property("progress").toDouble(), 0.0);
            }
            b->openRow(0);
            QTRY_COMPARE(b->title(), u"sub"_s);
            QTest::qWait(200);
            delete win;
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        Tree after;
        scan(root, after);
        QCOMPARE(after.keys(), before.keys());
        for (auto it = before.cbegin(); it != before.cend(); ++it) QCOMPARE(after[it.key()], it.value());
        unlink((root + "/m\xff\n.txt").constData());
    }
};

int main(int argc, char** argv) {
    QTemporaryDir session;  // the clouds of the user are not for tests
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(session.path()));
    qputenv("RCLONE_CONFIG", "/nonexistent/rclone.conf");
    QTemporaryDir cache;
    qputenv("XDG_CACHE_HOME", QFile::encodeName(cache.path()));
    qputenv("XDG_DATA_HOME", QFile::encodeName(cache.path()) + "/data");  // and neither does its trash
    QGuiApplication app(argc, argv);
    setupApplication();
    TestReadOnly t;
    return QTest::qExec(&t, argc, argv);
}
#include "tst_readonly.moc"
