#include <sys/stat.h>
#include <unistd.h>

#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QtConcurrentRun>
#include <algorithm>
#include <chrono>
#include <cstring>

#include "appinfo.h"
#include "browser.h"
#include "chooser.h"
#include "core/archive.h"
#include "core/entry.h"
#include "core/filetypes.h"
#include "filemanagerbus.h"
#include "prefs.h"
#include "setup.h"
#include "tabs.h"

using namespace Qt::StringLiterals;

// A file without a thumbnail is no news, and neither is a row Qt stopped building.
static QtMessageHandler toStderr;
static void sayLess(QtMsgType type, const QMessageLogContext& context, const QString& text) {
    if (text.endsWith(QLatin1String("no thumbnail")) || text.startsWith(QLatin1String("DelegateModel::cancel"))) return;
    toStderr(type, context, text);
}

constexpr qint64 kRequestMost = 1 << 20;
constexpr int kTabsMost = 10;

static QByteArray pathOf(const QString& arg) {
    // By hand, because names are bytes and QUrl wants text.
    if (arg.startsWith("file://"_L1)) {
        const QByteArray rest = arg.sliced(7).toUtf8();
        return core::cleanPath(QByteArray::fromPercentEncoding(rest.sliced(std::max<qsizetype>(0, rest.indexOf('/')))));
    }
    return QFile::encodeName(QDir::cleanPath(QDir::current().absoluteFilePath(arg)));
}

static int run(int argc, char** argv) {
    toStderr = qInstallMessageHandler(sayLess);
    setupSurface();
    QGuiApplication app(argc, argv);
    setupApplication();

    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addVersionOption();
    const QCommandLineOption select(u"select"_s, u"Show these files in their folders, selected."_s);
    const QCommandLineOption choose(u"choose"_s, u"Let a file be chosen for another program, and print it (see app/chooser.h). \"-\" reads the request from the input."_s, u"request"_s);
    const QCommandLineOption bus(u"file-manager"_s, u"Answer \"show in folder\" of other programs; D-Bus starts this."_s);
    cli.addOptions({select, choose, bus});
    cli.addPositionalArgument(u"folder"_s, u"Folders and archives to open, or files to show (paths or file:// URLs)."_s, u"[folder...]"_s);
    cli.process(app);
    QByteArray openFile;
    if (cli.isSet(choose)) {
        QByteArray text = cli.value(choose).toUtf8();
        if (text == "-") {
            QFile in;
            text = in.open(stdin, QIODevice::ReadOnly) ? in.read(kRequestMost) : QByteArray();
        }
        Chooser::Request request;
        if (!Chooser::parse(text, request)) {
            fputs("filer: this is not a request, see app/chooser.h\n", stderr);
            return 2;
        }
        QGuiApplication::setDesktopFileName(QStringLiteral(APP_CHOOSER_ID));  // for window rules of its own
        Prefs::load();
        Chooser::begin(request);
        const auto isDir = [](const QByteArray& path) { return !path.isEmpty() && QFileInfo(QFile::decodeName(path)).isDir(); };
        if (!request.file.isEmpty() && isDir(core::parentPath(request.file))) {
            Browser::startPath = core::parentPath(request.file);
            Browser::startSelect = {core::baseName(request.file)};
        } else if (isDir(request.folder)) Browser::startPath = request.folder;
        else if (isDir(Prefs::chooserFolder)) Browser::startPath = Prefs::chooserFolder;
    } else {
        QList<Tabs::Start> starts;
        for (const QString& a : cli.positionalArguments()) {
            const QByteArray path = pathOf(a);
            const QFileInfo info(QFile::decodeName(path));
            // "Show in folder" of some programs just passes the file itself.
            if (!cli.isSet(select) && (info.isDir() || !info.exists())) {
                starts.append({path, {}});
                continue;
            }
            if (!cli.isSet(select) && cli.positionalArguments().size() == 1 && info.isFile()) openFile = path;
            const auto same = std::ranges::find_if(starts, [&](const Tabs::Start& s) { return s.path == core::parentPath(path) && !s.select.isEmpty(); });
            if (same != starts.end()) same->select.append(core::baseName(path));
            else starts.append({core::parentPath(path), {core::baseName(path)}});
        }
        if (starts.size() > kTabsMost) starts.resize(kTabsMost);
        if (!starts.isEmpty()) {
            const Tabs::Start first = starts.takeFirst();
            Browser::startPath = first.path;
            Browser::startSelect = first.select;
            Tabs::startMore = starts;
        }
    }

    QQmlApplicationEngine engine;
    setupEngine(engine);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); },
                     Qt::QueuedConnection);
    engine.loadFromModule("Filer", "Main");
    if (!openFile.isEmpty() && !engine.rootObjects().isEmpty()) {
        auto* browser = engine.rootObjects().first()->property("browser").value<Browser*>();
        QtConcurrent::run(core::ioPool(), [openFile] {
            core::FileTypes types;
            return core::isArchive(types.lookup(core::displayName(core::baseName(openFile)), S_IFREG, false).mime)
                   || core::isArchive(core::sniffMime(openFile));
        }).then(browser, [browser, openFile](bool archive) {
            if (archive && browser->location() == core::parentPath(openFile)) emit browser->archiveWanted(openFile);
        });
    }
    // FILER_TIMING=$(date +%s%N) filer: prints the time to the first frame and quits.
    if (const qint64 started = qEnvironmentVariable("FILER_TIMING").toLongLong(); started && !engine.rootObjects().isEmpty()) {
        auto* win = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QObject::connect(win, &QQuickWindow::frameSwapped, win, [started] {
            using namespace std::chrono;
            const auto now = duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count();
            fprintf(stderr, "first frame after %lld ms\n", (long long)(now - started) / 1000000);
            _exit(0);
        }, Qt::DirectConnection);
    }
    const int code = app.exec();
    if (!Browser::choosing) return code;
    fputs(Chooser::answer.constData(), stdout);
    return Chooser::answer.isEmpty() ? 1 : 0;
}

// Without a window of its own: every request gets a Filer to itself.
static int answerBus(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    FileManagerBus bus([](const QStringList& args, const QString& token) {
        QProcess p;
        const QString self = QCoreApplication::applicationFilePath();
        // As a service of systemd we would take the window along when we go, and
        // the clouds that are connected in it: they get a scope of their own.
        QFile group(u"/proc/self/cgroup"_s);
        const bool service = group.open(QIODevice::ReadOnly) && group.readAll().trimmed().endsWith(".service");
        if (const QString run = service ? QStandardPaths::findExecutable(u"systemd-run"_s) : QString(); !run.isEmpty()) {
            p.setProgram(run);
            p.setArguments(QStringList{u"--user"_s, u"--scope"_s, u"--collect"_s, u"--quiet"_s, u"--"_s, self} + args);
        } else {
            p.setProgram(self);
            p.setArguments(args);
        }
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        if (!token.isEmpty()) env.insert(u"XDG_ACTIVATION_TOKEN"_s, token);
        p.setProcessEnvironment(env);
        p.startDetached();
    });
    QObject::connect(&bus, &FileManagerBus::idle, &app, &QCoreApplication::quit);
    if (!bus.registerOn(QDBusConnection::sessionBus())) {
        fputs("filer: another file manager answers already\n", stderr);
        return 1;
    }
    return app.exec();
}

int main(int argc, char** argv) {
    const bool bus = argc > 1 && strcmp(argv[1], "--file-manager") == 0;
    const int code = bus ? answerBus(argc, argv) : run(argc, argv);  // windows, settings and connections are gone after this
    // Threads that read a disk are never waited for, and may still be at it. They
    // must not see the global data of Qt being taken apart, so it is left alone.
    fflush(nullptr);
    _exit(code);
}
