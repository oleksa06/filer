// Saves the real window as PNG:
//   filer-shot OUT.png FOLDER [WIDTH HEIGHT MODE ICONSIZE ROW PALETTE.json]
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTimer>

#include "browser.h"
#include "palette.h"
#include "setup.h"

int main(int argc, char** argv) {
    setupSurface();
    QGuiApplication app(argc, argv);
    setupApplication();
    const QStringList a = app.arguments();
    if (a.size() < 3) return 2;
    if (a.size() > 8) Palette::setSource(a[8]);
    Browser::startPath = QFile::encodeName(a[2]);
    QQmlApplicationEngine engine;
    setupEngine(engine);
    engine.loadFromModule("Filer", "Main");
    if (engine.rootObjects().isEmpty()) return 1;
    auto* win = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (a.size() > 4) win->resize(a[3].toInt(), a[4].toInt());
    if (a.size() > 5) win->setProperty("mode", a[5].toInt());
    if (a.size() > 6 && a[6].toInt() > 0) win->setProperty("iconSize", a[6].toInt());
    QTimer::singleShot(600, win, [&] {
        if (a.size() > 7) win->property("browser").value<Browser*>()->setCurrentRow(a[7].toInt());
        QTimer::singleShot(1500, win, [&] { QCoreApplication::exit(win->grabWindow().save(a[1]) ? 0 : 1); });
    });
    return app.exec();
}
