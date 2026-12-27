// Saves the real window as PNG:
//   filer-shot OUT.png FOLDER [WIDTH HEIGHT MODE ICONSIZE ROW PALETTE.json SCENE]
// SCENE: connect, tabs, menu, foldermenu, path, preview, closer (zoomed or selected) search, password or toast
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTimer>

#include "browser.h"
#include "chooser.h"
#include "operations.h"
#include "palette.h"
#include "prefs.h"
#include "setup.h"
#include "operations.h"
#include "tabs.h"

int main(int argc, char** argv) {
    setupSurface();
    QGuiApplication app(argc, argv);
    setupApplication();
    const QStringList a = app.arguments();
    if (a.size() < 3) return 2;
    Prefs::setFile(a[1] + QStringLiteral(".conf"));  // not the settings of the user
    if (a.size() > 8) Palette::setSource(a[8]);
    Browser::startPath = QFile::encodeName(a[2]);
    // FILER_CHOOSE='{"mode":"save"}': the window for other programs
    if (Chooser::Request request; Chooser::parse(qgetenv("FILER_CHOOSE"), request)) Chooser::begin(request);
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
        const QString scene = a.value(9);
        auto* tabs = win->property("tabs").value<Tabs*>();
        const auto key = [win](Qt::Key k, Qt::KeyboardModifiers m = {}) {
            QKeyEvent press(QEvent::KeyPress, k, m);
            QCoreApplication::sendEvent(win, &press);
        };
        if (scene == QLatin1String("tabs")) {
            tabs->addRow(tabs->current(), 0);
            tabs->addRow(tabs->current(), 1);
            // The pointer rests on the close button of the first tab.
            QTimer::singleShot(600, win, [win] {
                const QPointF at((win->width() - 208 - 12 - 12 - 28 - 4 - 8) / 3 + 208 + 12 - 14, 66);
                QMouseEvent move(QEvent::MouseMove, at, at, Qt::NoButton, {}, {});
                QCoreApplication::sendEvent(win, &move);
            });
        }
        if (scene == QLatin1String("archive")) tabs->current()->openRow(a[7].toInt());
        if (scene == QLatin1String("preview")) key(Qt::Key_Space);
        if (scene == QLatin1String("closer")) {
            key(Qt::Key_Space);
            QTimer::singleShot(500, win, [key] {
                for (int i = 0; i < 4; ++i) key(Qt::Key_Equal, Qt::ControlModifier);
                key(Qt::Key_A, Qt::ControlModifier);
            });
        }
        if (scene == QLatin1String("search")) {
            QMetaObject::invokeMethod(win->findChild<QObject*>(QStringLiteral("toolbar")), "startSearch");
            tabs->current()->setFilter(a.value(10));
        }
        if (scene == QLatin1String("password")) {
            auto* prompt = win->findChild<QObject*>(QStringLiteral("password"));
            QMetaObject::invokeMethod(prompt, "ask", Q_ARG(QVariant, QStringLiteral("Vault")));
            QMetaObject::invokeMethod(prompt, "refuse", Q_ARG(QVariant, QStringLiteral("The disk did not open. Check the password")));
        }
        if (scene == QLatin1String("several") || scene == QLatin1String("band")) {
            Browser* b = tabs->current();
            for (int row : {2, 3, 7}) b->choose(row, Browser::Toggle);
            b->choose(9, Browser::Walk);
        }
        if (scene == QLatin1String("band")) {
            const auto mouse = [win](QEvent::Type t, QPointF at) {
                QMouseEvent e(t, at, win->mapToGlobal(at), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, Qt::LeftButton, {});
                QCoreApplication::sendEvent(win, &e);
            };
            mouse(QEvent::MouseButtonPress, {win->width() - 30.0, 330});
            for (int i = 1; i < 6; ++i) mouse(QEvent::MouseMove, {win->width() - 30 - i * 80.0, 330 - i * 40.0});
        }
        if (scene == QLatin1String("menu")) key(Qt::Key_Menu);
        if (scene == QLatin1String("edit") || scene == QLatin1String("unsaved")) {  // of files made for it: nothing is saved
            key(Qt::Key_Space);
            QTimer::singleShot(400, win, [win, scene] {
                QObject* overlay = win->findChild<QObject*>(QStringLiteral("preview"));
                QMetaObject::invokeMethod(overlay, "edit");
                QTimer::singleShot(200, win, [win, scene, overlay] {
                    QKeyEvent press(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier, QStringLiteral("typed "));
                    QCoreApplication::sendEvent(win, &press);
                    if (scene == QLatin1String("unsaved")) QMetaObject::invokeMethod(overlay, "close");
                });
            });
        }
        if (scene == QLatin1String("pack")) {  // and the kind chosen, ".7z"
            Operations* ops = engine.singletonInstance<Operations*>("Filer", "Operations");
            ops->askPack(tabs->current());
            QObject* prompt = win->findChild<QObject*>(QStringLiteral("packing"));
            const QVariantList kinds = ops->property("packKinds").toList();
            for (int i = 0; i < kinds.size(); ++i)
                if (kinds[i].toMap().value(QStringLiteral("end")) == a.value(10)) prompt->setProperty("chosen", i);
            if (QObject* secret = win->findChild<QObject*>(QStringLiteral("packSecret"))) secret->setProperty("text", QStringLiteral("secret"));
        }
        // These change files: only for folders made for it, with XDG_DATA_HOME set.
        if (scene == QLatin1String("rename")) key(Qt::Key_F2);
        if (scene == QLatin1String("remove") || scene == QLatin1String("trash") || scene == QLatin1String("paste") || scene == QLatin1String("cut")) {
            if (qEnvironmentVariableIsEmpty("XDG_DATA_HOME")) qFatal("XDG_DATA_HOME is not set");
            auto* ops = engine.singletonInstance<Operations*>("Filer", "Operations");
            Browser* b = tabs->current();
            if (scene == QLatin1String("remove")) ops->remove(b);
            if (scene == QLatin1String("trash")) ops->trash(b);
            if (scene == QLatin1String("cut") || scene == QLatin1String("paste")) ops->copy(b, scene == QLatin1String("cut"));
            if (scene == QLatin1String("paste")) {  // into the folder given last
                b->open(QFile::encodeName(a.value(10)));
                QTimer::singleShot(300, win, [ops, b] { ops->paste(b); });
            }
        }
        if (scene == QLatin1String("connect")) {  // and the kind chosen, 0 to 5
            QObject* prompt = win->findChild<QObject*>(QStringLiteral("connecting"));
            QMetaObject::invokeMethod(prompt, "ask");
            if (QObject* kinds = win->findChild<QObject*>(QStringLiteral("connectKinds"))) kinds->setProperty("chosen", a.value(10).toInt());
            if (a.value(11) == QLatin1String("working")) prompt->setProperty("working", true);
        }
        if (scene == QLatin1String("foldermenu")) {
            tabs->current()->setCurrentRow(-1);
            key(Qt::Key_Menu);
        }
        if (scene == QLatin1String("path"))
            QMetaObject::invokeMethod(win->findChild<QObject*>(QStringLiteral("toolbar")), "editPath");
        if (scene == QLatin1String("toast")) emit tabs->current()->problem(QStringLiteral("The file this link points to is missing"));
        QTimer::singleShot(1500, win, [&] { QCoreApplication::exit(win->grabWindow().save(a[1]) ? 0 : 1); });
    });
    return app.exec();
}
