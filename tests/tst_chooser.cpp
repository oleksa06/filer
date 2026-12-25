// Filer as the window in which other programs open and save files, and its
// answer to "show in folder".
#include <sys/stat.h>
#include <unistd.h>

#include <QCollator>
#include <QDBusInterface>
#include <QDBusReply>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include "browser.h"
#include "chooser.h"
#include "core/entry.h"
#include "filemanagerbus.h"
#include "palette.h"
#include "prefs.h"
#include "setup.h"
#include "tabs.h"

using namespace Qt::StringLiterals;

class TestChooser : public QObject {
    Q_OBJECT
    QTemporaryDir tmp_;
    std::unique_ptr<QQmlApplicationEngine> engine_;
    QQuickWindow* win_ = nullptr;
    Browser* browser_ = nullptr;
    QStringList warnings_;

    QString at(const QString& name) const { return tmp_.filePath(u"files/"_s + name); }
    void put(const QString& name, const QByteArray& body = "x") {
        QFile f(at(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(body);
    }
    static QQuickItem* named(const QQuickItem* in, QLatin1String n) {
        for (QQuickItem* i : in->childItems()) {
            if (i->objectName() == n) return i;
            if (QQuickItem* found = named(i, n)) return found;
        }
        return nullptr;
    }
    QQuickItem* item(const char* name) const { return named(win_->contentItem(), QLatin1String(name)); }
    void click(QQuickItem* i) { QTest::mouseClick(win_, Qt::LeftButton, {}, i->mapToScene(QPointF(i->width() / 2, i->height() / 2)).toPoint()); }
    int row(const char* name) const { return browser_->model()->rowOf(name); }

    void open(const QByteArray& json) {
        Chooser::Request request;
        QVERIFY(Chooser::parse(json, request));
        Chooser::begin(request);
        Browser::startPath = QFile::encodeName(tmp_.filePath(u"files"_s));
        engine_ = std::make_unique<QQmlApplicationEngine>();
        setupEngine(*engine_);
        connect(engine_.get(), &QQmlEngine::warnings, this, [this](const QList<QQmlError>& list) {
            for (const auto& e : list) warnings_ << e.toString();
        });
        engine_->loadFromModule("Filer", "Main");
        QCOMPARE(warnings_, QStringList());
        win_ = qobject_cast<QQuickWindow*>(engine_->rootObjects().value(0));
        browser_ = win_->property("browser").value<Browser*>();
        QVERIFY(QTest::qWaitForWindowActive(win_));
        QTRY_COMPARE(browser_->model()->state(), core::DirModel::Ready);
        QTest::qWait(50);
    }
    static QStringList answered() {
        QStringList out;
        for (const QJsonValue& v : QJsonDocument::fromJson(Chooser::answer)[u"uris"_s].toArray()) out << v.toString();
        return out;
    }
    QString uri(const QString& name) const { return u"file://"_s + QString::fromLatin1(QFile::encodeName(at(name)).toPercentEncoding("/")); }

private slots:
    void initTestCase() {
        setupApplication();
        QVERIFY(QDir(tmp_.path()).mkpath(u"files/folder/inner"_s));
        for (const char* n : {"letter.txt", "data.json", "my file.tar.gz"}) put(QString::fromLatin1(n));
        QImage picture(20, 20, QImage::Format_RGB32);
        picture.fill(Qt::darkGreen);
        for (const char* n : {"a.png", "B.PNG", "c.jpg", "folder/deep.png"}) QVERIFY(picture.save(at(QString::fromLatin1(n))));
        Prefs::setFile(tmp_.filePath(u"prefs.conf"_s));
        Palette::setSource(tmp_.filePath(u"palette.json"_s));
    }
    void cleanup() {
        QCOMPARE(std::exchange(warnings_, {}), QStringList());
        if (win_) win_->deleteLater();
        win_ = nullptr;
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        engine_.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        Chooser::begin({});
        Browser::showOnly = {};
    }

    void requests() {
        Chooser::Request r;
        QVERIFY(!Chooser::parse("", r));
        QVERIFY(!Chooser::parse("[]", r));
        QVERIFY(!Chooser::parse("{\"mode\":\"format\"}", r));
        QVERIFY(Chooser::parse(R"({"mode":"save","name":"../../etc/x","folder":"relative","multiple":true,"filter":9,"filters":[{"name":"P","globs":["*.p"]}]})", r));
        QCOMPARE(r.name, u".._.._etc_x"_s);
        QVERIFY(r.folder.isEmpty());
        QVERIFY(!r.multiple);
        QCOMPARE(r.filter, 0);
        Chooser::Request odd;
        QVERIFY(Chooser::parse(R"({"mode":"open","folder":"/a%FFb/"})", odd));
        QCOMPARE(odd.folder, QByteArray("/a\xff""b"));
    }

    void onlySome() {
        const auto passes = [](const core::ShowOnly& only, const char* name, const char* mime, bool dir = false) {
            const core::Entry e{.name = name, .display = QString::fromLatin1(name), .sortKey = QCollator().sortKey(QString()), .mime = QString::fromLatin1(mime),
                                .kind = {}, .iconName = {}, .isDir = dir, .where = {}};
            return core::OnlyMatcher(only).passes(e);
        };
        QVERIFY(passes({}, "x", "a/b"));
        QVERIFY(passes({{u"*.png"_s}, {}, false}, "X.PNG", "image/png"));
        QVERIFY(passes({{u"*.[Pp][Nn][Gg]"_s}, {}, false}, "x.png", "image/png"));
        QVERIFY(!passes({{u"*.png"_s}, {}, false}, "x.png.txt", "text/plain"));
        QVERIFY(passes({{u"*.png"_s}, {}, false}, "folder", "inode/directory", true));
        QVERIFY(passes({{}, {u"image/*"_s}, false}, "x", "image/webp"));
        QVERIFY(passes({{}, {u"text/plain"_s}, false}, "x.py", "text/x-python"));  // is a kind of text
        QVERIFY(!passes({{}, {u"image/*"_s}, false}, "x", "text/plain"));
        QVERIFY(!passes({{}, {}, true}, "x", "text/plain"));
    }

    void oneFile() {
        open(R"({"mode":"open","title":"Pick a picture","filters":[{"name":"Pictures","globs":["*.png"],"mimes":["image/jpeg"]},{"name":"All","globs":["*"]}]})");
        QCOMPARE(win_->title(), u"Pick a picture"_s);
        QCOMPARE(browser_->model()->count(), 4);  // a folder and three pictures
        QVERIFY(!item("chooserGo")->isEnabled());
        browser_->setCurrentRow(row("folder"));
        QVERIFY(item("chooserGo")->isEnabled());
        click(item("chooserGo"));  // goes in
        QTRY_COMPARE(browser_->title(), u"folder"_s);
        QVERIFY(Chooser::answer.isEmpty());
        QTRY_COMPARE(browser_->model()->count(), 2);
        browser_->back();
        QTRY_COMPARE(browser_->model()->count(), 4);
        // The other filter, also in a tab that is not in front.
        engine_->singletonInstance<Chooser*>("Filer", "Chooser")->setFilter(1);
        QTRY_COMPARE(browser_->model()->count(), 7);
        browser_->selectAll();
        QVERIFY(!item("chooserGo")->isEnabled());  // one was asked for
        browser_->setCurrentRow(row("letter.txt"));
        QTest::keyClick(win_, Qt::Key_Return);
        QCOMPARE(answered(), QStringList(uri(u"letter.txt"_s)));
        QCOMPARE(QJsonDocument::fromJson(Chooser::answer)[u"filter"_s].toInt(), 1);
        QTRY_VERIFY(!win_->isVisible());
    }

    void searching() {
        if (QStandardPaths::findExecutable(u"fd"_s).isEmpty()) QSKIP("fd is not installed");
        open(R"({"mode":"open","filters":[{"name":"Pictures","globs":["*.png"]}]})");
        browser_->setFilter(u"e"_s);
        browser_->setFilter(u"de"_s);  // deep.png below; data.json and folder would not both fit
        QTRY_VERIFY(row("folder/deep.png") >= 0);
        QCOMPARE(row("data.json"), -1);
        browser_->openRow(row("folder/deep.png"));
        QCOMPARE(answered(), QStringList(uri(u"folder/deep.png"_s)));
    }

    void severalFiles() {
        open(R"({"mode":"open","multiple":true})");
        browser_->setCurrentRow(row("a.png"));
        browser_->choose(row("my file.tar.gz"), Browser::Toggle);
        QVERIFY(item("chooserGo")->isEnabled());
        browser_->choose(row("folder"), Browser::Toggle);
        QVERIFY(!item("chooserGo")->isEnabled());  // folders are not files
        browser_->choose(row("folder"), Browser::Toggle);
        click(item("chooserGo"));
        QCOMPARE(answered(), QStringList({uri(u"a.png"_s), uri(u"my file.tar.gz"_s)}));
        QVERIFY(answered()[1].contains("my%20file"_L1));
    }

    void aFolder() {
        open(R"({"mode":"folder"})");
        QCOMPARE(browser_->model()->count(), 1);
        QVERIFY(item("chooserGo")->isEnabled());  // the open one
        browser_->setCurrentRow(0);
        click(item("chooserGo"));
        QCOMPARE(answered(), QStringList(uri(u"folder"_s)));
    }
    void theOpenFolder() {
        open(R"({"mode":"folder"})");
        click(item("chooserGo"));
        QCOMPARE(answered(), QStringList(uri(QString())).replaceInStrings(QRegularExpression(u"/$"_s), QString()));
    }

    void saving() {
        open(R"({"mode":"save","name":"new.tar.gz"})");
        auto* name = item("chooserName");
        auto* input = qvariant_cast<QQuickItem*>(name->property("input"));
        QTRY_VERIFY(input->hasActiveFocus());
        QCOMPARE(input->property("selectedText").toString(), u"new"_s);
        QTest::keyClick(win_, 'Q');
        QCOMPARE(name->property("text").toString(), u"Q.tar.gz"_s);
        for (const char* bad : {"", " ", "..", "a/b"}) {
            name->setProperty("text", QString::fromLatin1(bad));
            QVERIFY2(!item("chooserGo")->isEnabled(), bad);
        }
        name->setProperty("text", u"Привет.txt"_s);
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(answered(), QStringList(uri(u"Привет.txt"_s)));
        QVERIFY(!QFile::exists(at(u"Привет.txt"_s)));  // writing is up to who asked
    }

    void savingOver() {
        open(R"({"mode":"save","name":"new.txt"})");
        auto* asking = win_->findChild<QQuickItem*>(u"asking"_s);
        browser_->setCurrentRow(row("letter.txt"));
        QCOMPARE(item("chooserName")->property("text").toString(), u"letter.txt"_s);
        click(item("chooserGo"));
        QTRY_VERIFY(asking->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Escape);
        QVERIFY(!asking->property("opened").toBool());
        QVERIFY(Chooser::answer.isEmpty() && win_->isVisible());
        // The name of a folder leads into it.
        item("chooserName")->setProperty("text", u"folder"_s);
        click(item("chooserGo"));
        QTRY_COMPARE(browser_->title(), u"folder"_s);
        browser_->back();
        QTRY_VERIFY(row("letter.txt") >= 0);
        item("chooserName")->setProperty("text", u"letter.txt"_s);
        click(item("chooserGo"));
        QTRY_VERIFY(asking->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(answered(), QStringList(uri(u"letter.txt"_s)));
        QCOMPARE(QFileInfo(at(u"letter.txt"_s)).size(), 1);
    }

    void savingWhereNotAllowed() {
        if (geteuid() == 0) QSKIP("root may write everywhere");
        const QByteArray folder = QFile::encodeName(at(u"folder/inner"_s));
        chmod(folder.constData(), 0500);
        open(R"({"mode":"save","name":"new.txt"})");
        QSignalSpy refused(engine_->singletonInstance<Chooser*>("Filer", "Chooser"), &Chooser::refused);
        browser_->open(folder);
        QTRY_COMPARE(browser_->title(), u"inner"_s);
        click(item("chooserGo"));
        QTRY_COMPARE(refused.size(), 1);
        QVERIFY(Chooser::answer.isEmpty());
        chmod(folder.constData(), 0700);
    }

    void givingUp() {
        open(R"({"mode":"open"})");
        browser_->setCurrentRow(1);
        QTest::keyClick(win_, Qt::Key_Escape);  // first lets go of the file
        QVERIFY(win_->isVisible());
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_VERIFY(!win_->isVisible());
        QVERIFY(Chooser::answer.isEmpty());
    }

    // An ordinary window with files to show, one tab for each folder.
    void shownFiles() {
        Browser::startSelect = {"a.png", "letter.txt"};
        Tabs::startMore = {{QFile::encodeName(at(u"folder"_s)), {"deep.png"}}};
        Browser::startPath = QFile::encodeName(tmp_.filePath(u"files"_s));
        engine_ = std::make_unique<QQmlApplicationEngine>();
        setupEngine(*engine_);
        engine_->loadFromModule("Filer", "Main");
        win_ = qobject_cast<QQuickWindow*>(engine_->rootObjects().value(0));
        auto* tabs = win_->property("tabs").value<Tabs*>();
        QCOMPARE(tabs->count(), 2);
        browser_ = tabs->current();
        QTRY_COMPARE(browser_->selectedCount(), 2);
        QVERIFY(browser_->isSelected(row("a.png"), 0) && browser_->isSelected(row("letter.txt"), 0));
        QVERIFY(!item("chooser")->isVisible());
        tabs->setCurrentIndex(1);
        browser_ = tabs->current();
        QTRY_COMPARE(browser_->selectedCount(), 1);
        QCOMPARE(browser_->currentRow(), row("deep.png"));
    }

    void showInFolder() {
        const QString daemon = QStandardPaths::findExecutable(u"dbus-daemon"_s);
        if (daemon.isEmpty()) QSKIP("dbus-daemon is not installed");
        QProcess p;
        p.start(daemon, {u"--session"_s, u"--nofork"_s, u"--print-address"_s, u"--address=unix:tmpdir="_s + tmp_.path()});
        QVERIFY(p.waitForReadyRead());
        const QString address = QString::fromLatin1(p.readLine().trimmed());
        QList<QStringList> started;
        QStringList tokens;
        FileManagerBus bus([&](const QStringList& args, const QString& token) { started << args; tokens << token; });
        QDBusConnection server = QDBusConnection::connectToBus(address, u"server"_s), client = QDBusConnection::connectToBus(address, u"client"_s);
        QVERIFY(bus.registerOn(server));
        FileManagerBus second([](const QStringList&, const QString&) {});
        QVERIFY(!second.registerOn(client));
        const auto call = [&](const QString& method, const QStringList& uris) {
            auto m = QDBusMessage::createMethodCall(u"org.freedesktop.FileManager1"_s, u"/org/freedesktop/FileManager1"_s, u"org.freedesktop.FileManager1"_s, method);
            m << uris << u"token7"_s;
            return client.call(m, QDBus::BlockWithGui).type();
        };
        QCOMPARE(call(u"ShowItems"_s, {u"file:///a/b%20c"_s, u"http://evil/x"_s}), QDBusMessage::ReplyMessage);
        QCOMPARE(started.value(0), QStringList({u"--select"_s, u"--"_s, u"file:///a/b%20c"_s}));
        QCOMPARE(tokens.value(0), u"token7"_s);
        QCOMPARE(call(u"ShowFolders"_s, {u"file:///a"_s}), QDBusMessage::ReplyMessage);
        QCOMPARE(started.value(1), QStringList({u"--"_s, u"file:///a"_s}));
        QCOMPARE(call(u"ShowFolders"_s, {u"--help"_s}), QDBusMessage::ReplyMessage);
        QCOMPARE(started.size(), 2);
        QDBusConnection::disconnectFromBus(u"server"_s);
        QDBusConnection::disconnectFromBus(u"client"_s);
        p.kill();
        p.waitForFinished();
    }
};

int main(int argc, char** argv) {
    QTemporaryDir own;  // nothing of the user
    qputenv("XDG_CACHE_HOME", QFile::encodeName(own.path()));
    qputenv("XDG_DATA_HOME", QFile::encodeName(own.path()) + "/data");
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(own.path()));
    qputenv("RCLONE_CONFIG", "/nonexistent/rclone.conf");
    QGuiApplication app(argc, argv);
    QGuiApplication::setQuitOnLastWindowClosed(false);
    TestChooser t;
    return QTest::qExec(&t, argc, argv);
}
#include "tst_chooser.moc"
