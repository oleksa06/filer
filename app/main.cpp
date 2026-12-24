#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QUrl>

#include "browser.h"
#include "setup.h"

int main(int argc, char** argv) {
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
    return app.exec();
}
