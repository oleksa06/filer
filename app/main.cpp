#include <unistd.h>

#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QUrl>
#include <chrono>

#include "browser.h"
#include "setup.h"

// A file without a thumbnail is no news, and neither is a row Qt stopped building.
static QtMessageHandler toStderr;
static void sayLess(QtMsgType type, const QMessageLogContext& context, const QString& text) {
    if (text.endsWith(QLatin1String("no thumbnail")) || text.startsWith(QLatin1String("DelegateModel::cancel"))) return;
    toStderr(type, context, text);
}

static int run(int argc, char** argv) {
    toStderr = qInstallMessageHandler(sayLess);
    setupSurface();
    QGuiApplication app(argc, argv);
    setupApplication();

    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addPositionalArgument(QStringLiteral("folder"), QStringLiteral("Folder to open (a path or a file:// URL)."),
                              QStringLiteral("[folder]"));
    cli.process(app);
    if (const QStringList args = cli.positionalArguments(); !args.isEmpty()) {
        const QString& a = args.first();
        const QString path = a.startsWith(QLatin1String("file://")) ? QUrl(a).toLocalFile() : a;
        const QFileInfo info(QDir::cleanPath(QDir::current().absoluteFilePath(path)));
        // "Show in folder" of other programs passes the file itself.
        const bool file = info.exists() && !info.isDir();
        Browser::startPath = QFile::encodeName(file ? info.path() : info.filePath());
        if (file) Browser::startSelect = QFile::encodeName(info.fileName());
    }

    QQmlApplicationEngine engine;
    setupEngine(engine);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); },
                     Qt::QueuedConnection);
    engine.loadFromModule("Filer", "Main");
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
    return app.exec();
}

int main(int argc, char** argv) {
    const int code = run(argc, argv);  // windows, settings and connections are gone after this
    // Threads that read a disk are never waited for, and may still be at it. They
    // must not see the global data of Qt being taken apart, so it is left alone.
    fflush(nullptr);
    _exit(code);
}
