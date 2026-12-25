// Measures the real window on a real screen: filer-bench FOLDER
// Opens the folder, then scrolls through it on its own in every view.
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMutex>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QTemporaryDir>
#include <algorithm>
#include <cstdio>

#include "browser.h"
#include "prefs.h"
#include "setup.h"

static QElapsedTimer now;
static QMutex lock;
static QList<double> frames;  // ms

static void spin(const std::function<bool()>& until, int ms = 10000) {
    for (QDeadlineTimer end(ms); !until() && !end.hasExpired();) QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 5);
}
static QList<double> take() {
    const QMutexLocker l(&lock);
    return std::exchange(frames, {});
}
static void report(const char* what, const QList<double>& at, double budget) {
    QList<double> gaps;
    for (qsizetype i = 1; i < at.size(); ++i) gaps.append(at[i] - at[i - 1]);
    if (gaps.isEmpty()) return;
    std::sort(gaps.begin(), gaps.end());
    const auto late = std::count_if(gaps.begin(), gaps.end(), [&](double g) { return g > budget * 1.5; });
    printf("%-8s %4lld frames, median %.1f ms, 99%% %.1f ms, worst %.1f ms, late %lld\n", what, (long long)gaps.size(),
           gaps[gaps.size() / 2], gaps[gaps.size() * 99 / 100], gaps.last(), (long long)late);
}

int main(int argc, char** argv) {
    QTemporaryDir own;
    setupSurface();
    QGuiApplication app(argc, argv);
    setupApplication();
    if (argc < 2) return 2;
    Prefs::setFile(own.filePath(QStringLiteral("prefs.conf")));
    Browser::startPath = QFile::encodeName(own.path());
    QQmlApplicationEngine engine;
    setupEngine(engine);
    engine.loadFromModule("Filer", "Main");
    auto* win = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0));
    if (!win) return 1;
    now.start();
    QObject::connect(win, &QQuickWindow::frameSwapped, win, [] {
        const QMutexLocker l(&lock);
        frames.append(double(now.nsecsElapsed()) / 1e6);
    }, Qt::DirectConnection);
    spin([&] { return win->isExposed(); });
    spin([] { return false; }, 500);
    const double budget = 1000 / win->screen()->refreshRate();
    printf("screen %.0f Hz, a frame lasts %.1f ms\n", win->screen()->refreshRate(), budget);

    auto* browser = win->property("browser").value<Browser*>();
    auto* model = browser->model();
    take();
    const double start = double(now.nsecsElapsed()) / 1e6;
    browser->open(argv[1]);
    spin([&] { return model->rowsPath() == model->path() && model->count() > 0; });
    win->update();
    const double rows = double(now.nsecsElapsed()) / 1e6;
    double seen = 0;
    spin([&] {
        const QMutexLocker l(&lock);
        if (!frames.isEmpty() && frames.last() > rows) seen = frames.last();
        return seen > 0;
    });
    // The longest time the interface did not answer while the rest was read.
    double stall = 0, last = double(now.nsecsElapsed()) / 1e6;
    spin([&] {
        const double t = double(now.nsecsElapsed()) / 1e6;
        stall = std::max(stall, t - last);
        last = t;
        return model->state() == core::DirModel::Ready;
    });
    printf("%d files: first rows on screen after %.0f ms, all after %.0f ms, interface held up for at most %.0f ms\n",
           model->count(), seen - start, double(now.nsecsElapsed()) / 1e6 - start, stall);

    const char* names[] = {"grid", "list", "compact"};
    for (int mode = 0; mode < 3; ++mode) {
        win->setProperty("mode", mode);
        spin([] { return false; }, 400);
        auto* flick = win->property("view").value<QQuickItem*>()->property("flick").value<QQuickItem*>();
        const char* axis = mode == 2 ? "contentX" : "contentY";
        take();
        const double begin = double(now.nsecsElapsed()) / 1e6;
        // A brisk 4000 pixels a second.
        auto step = QObject::connect(win, &QQuickWindow::afterAnimating, win, [&] {
            flick->setProperty(axis, (double(now.nsecsElapsed()) / 1e6 - begin) * 4);
            win->update();
        });
        win->update();
        spin([] { return false; }, 3000);
        QObject::disconnect(step);
        report(names[mode], take(), budget);
    }
    return 0;
}
