// Starts fake applications from a private XDG_DATA_HOME. GIO reads the
// environment once, so it is set before main().
#include <sys/stat.h>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include "core/launcher.h"

using namespace core;
using namespace Qt::StringLiterals;

static QTemporaryDir* box;

static void put(const QString& name, const QByteArray& body, bool exec = false) {
    QFile f(box->filePath(name));
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(body);
    f.close();
    if (exec) f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

static QByteArray get(const QString& name) {
    QFile f(box->filePath(name));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

class TestLauncher : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QVERIFY(QDir(box->path()).mkpath(u"data/applications"_s));
        QVERIFY(QDir(box->path()).mkpath(u"config"_s));
        const QByteArray root = QFile::encodeName(box->path());
        put(u"app.sh"_s, "#!/bin/sh\nprintf '%s|' \"$@\" > \"" + root + "/$1.tmp\"; mv \"" + root + "/$1.tmp\" \"" + root + "/$1\"\n", true);
        // Stands in for a terminal: runs what follows -e.
        put(u"term.sh"_s, "#!/bin/sh\nshift\nexec \"$@\" terminal\n", true);
        const QByteArray head = "[Desktop Entry]\nType=Application\nMimeType=text/x-filer-test;\n";
        put(u"data/applications/plain.desktop"_s, head + "Name=Plain\nExec=" + root + "/app.sh plain.out %f\n");
        put(u"data/applications/term.desktop"_s, head + "Name=Term\nTerminal=true\nExec=" + root + "/app.sh term.out %f\n");
        put(u"data/applications/many.desktop"_s, "[Desktop Entry]\nType=Application\nName=Many\nExec=" + QFile::encodeName(box->path()) + "/app.sh many.out %F\n");
        QVERIFY(QDir(box->path()).mkpath(u"data/mime/packages"_s));
        put(u"config/mimeapps.list"_s, "[Default Applications]\ntext/plain=plain.desktop\n[Added Associations]\ntext/plain=plain.desktop;term.desktop;\n");
        put(u"it's a \"file\".txt"_s, "hello");
    }
    void opensWithDefault() {
        const QByteArray file = QFile::encodeName(box->filePath(u"it's a \"file\".txt"_s));
        const OpenResult r = openFile(file).result();
        QCOMPARE(r.error, QString());
        QTRY_COMPARE(get(u"plain.out"_s), "plain.out|" + file + "|");
    }
    void opensSeveral() {
        put(u"second.txt"_s, "world");
        const QByteArray a = QFile::encodeName(box->filePath(u"it's a \"file\".txt"_s)), b = QFile::encodeName(box->filePath(u"second.txt"_s));
        // One start with both files; a missing one is reported and does not hold up the others.
        const OpenResult r = openFiles({a, "/no/such/file", b}, u"many.desktop"_s).result();
        QCOMPARE(r.error, u"The file no longer exists"_s);
        QTRY_COMPARE(get(u"many.out"_s), "many.out|" + a + "|" + b + "|");
    }
    void opensInTerminal() {
        const QByteArray file = QFile::encodeName(box->filePath(u"it's a \"file\".txt"_s));
        QCOMPARE(openFile(file, u"term.desktop"_s).result().error, QString());
        QTRY_COMPARE(get(u"term.out"_s), "term.out|" + file + "|terminal|");
    }
    void listsApps() {
        const auto apps = appsFor(QFile::encodeName(box->filePath(u"it's a \"file\".txt"_s))).result();
        QVERIFY(apps.size() >= 2);
        QCOMPARE(apps[0].id, u"plain.desktop"_s);
        QVERIFY(apps[0].isDefault);
        QVERIFY(std::any_of(apps.begin(), apps.end(), [](const App& a) { return a.id == u"term.desktop"; }));
    }
    void refusesWhatCannotBeOpened() {
        const QByteArray pipe = QFile::encodeName(box->filePath(u"pipe"_s));
        QCOMPARE(mkfifo(pipe.constData(), 0600), 0);
        QVERIFY(!openFile(pipe).result().error.isEmpty());
        QVERIFY(appsFor(pipe).isValid());  // must not block either
        appsFor(pipe).waitForFinished();
        QVERIFY(!openFile("/no/such/file").result().error.isEmpty());
    }
    void exec() {
        QCOMPARE(expandExec("app --x=%u '%c' 100%% %i", "/a b", "N"),
                 (QList<QByteArray>{"app", "--x=file:///a%20b", "N", "100%"}));
        QCOMPARE(expandExec("app", "/a", {}), (QList<QByteArray>{"app", "/a"}));
    }
};

int main(int argc, char** argv) {
    QTemporaryDir dir;
    box = &dir;
    qputenv("XDG_DATA_HOME", QFile::encodeName(dir.filePath(u"data"_s)));
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(dir.filePath(u"config"_s)));
    qputenv("TERMINAL", QFile::encodeName(dir.filePath(u"term.sh"_s)));
    QCoreApplication app(argc, argv);
    TestLauncher t;
    return QTest::qExec(&t, argc, argv);
}
#include "tst_launcher.moc"
