#include <QCommandLineParser>
#include <QDir>
#include <QFile>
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
        Browser::startPath = QFile::encodeName(QDir::cleanPath(QDir::current().absoluteFilePath(path)));
    }

    QQmlApplicationEngine engine;
    setupEngine(engine);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); },
                     Qt::QueuedConnection);
    engine.loadFromModule("Filer", "Main");
    return app.exec();
}
