// Loads the real window and drives it with synthetic input, offscreen.
#include <archive.h>
#include <archive_entry.h>

#include "core/archive.h"
#include "core/archivetool.h"

#include <QClipboard>
#include <QDrag>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QTimer>
#include <functional>
#include <QStandardPaths>
#include <QDir>
#include <QPainter>
#include <QPdfWriter>
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QStyleHints>
#include <QTest>

#include "browser.h"
#include "operations.h"
#include "palette.h"
#include "prefs.h"
#include "setup.h"
#include "tabs.h"

class TestWindow : public QObject {
    Q_OBJECT
    QTemporaryDir tmp_;
    QQmlApplicationEngine* engine_ = nullptr;
    QQuickWindow* win_ = nullptr;
    Browser* browser_ = nullptr;
    QStringList warnings_;

    void touch(const QString& name) {
        QFile f(tmp_.filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
    }

    QQuickItem* flick() { return win_->property("view").value<QQuickItem*>()->property("flick").value<QQuickItem*>(); }
    // What the view really shows first, whatever its coordinates are.
    int topRow() {
        int row = -1;
        const double y = flick()->property("contentY").toDouble();
        QMetaObject::invokeMethod(flick(), "indexAt", Q_RETURN_ARG(int, row), Q_ARG(double, 1.0), Q_ARG(double, y + 1));
        return row;
    }

    QPoint inWindow(QQuickItem* item, double x, double y) { return item->mapToScene(QPointF(x, y)).toPoint(); }
    void click(QPoint p) { QTest::mouseClick(win_, Qt::LeftButton, {}, p); }

    static QQuickItem* findWith(QQuickItem* root, const char* property) {
        if (root->metaObject()->indexOfProperty(property) >= 0) return root;
        for (QQuickItem* c : root->childItems())
            if (QQuickItem* hit = findWith(c, property)) return hit;
        return nullptr;
    }

    static QStringList list(std::initializer_list<const char*> names) {
        QStringList out;
        for (const char* n : names) out << QString::fromUtf8(n);
        return out;
    }
    // By the tree of items: findChild() does not see what a Repeater made.
    static QQuickItem* named(const QQuickItem* in, QLatin1String n) {
        for (QQuickItem* i : in->childItems()) {
            if (i->objectName() == n) return i;
            if (QQuickItem* found = named(i, n)) return found;
        }
        return nullptr;
    }
    QQuickItem* named(const char* n) { return named(win_->contentItem(), QLatin1String(n)); }
    QStringList shown() {
        QStringList out;
        for (int i = 0; i < browser_->model()->count(); ++i) out << browser_->model()->entry(i)->display;
        return out;
    }
    QStringList chosen() {
        QStringList out;
        for (int r : browser_->selectedRows()) out << browser_->model()->entry(r)->display;
        return out;
    }
    void type(const QString& s) {
        for (const QChar c : s) QTest::keyClick(win_, c.toLatin1());
    }
    // Files held above the window by the mouse, as the platform reports it.
    struct Held {
        QQuickWindow* win;
        QMimeData data;
        Qt::DropActions can = Qt::CopyAction | Qt::MoveAction;
        Qt::DropAction action = Qt::IgnoreAction;
        bool inside = false;
        Held(QQuickWindow* w, const QStringList& paths) : win(w) {
            QByteArray uris;
            for (const QString& p : paths) uris += "file://" + QFile::encodeName(p).toPercentEncoding("/") + "\r\n";
            data.setData(QStringLiteral("text/uri-list"), uris);
        }
        bool move(QPointF at, Qt::KeyboardModifiers keys = {}) {
            if (!inside) {
                QDragEnterEvent enter(at, can, &data, Qt::LeftButton, keys);
                QCoreApplication::sendEvent(win, &enter);
                inside = enter.isAccepted();
                action = enter.isAccepted() ? enter.dropAction() : Qt::IgnoreAction;
            }
            QDragMoveEvent e(at, can, &data, Qt::LeftButton, keys);
            QCoreApplication::sendEvent(win, &e);
            action = e.isAccepted() ? e.dropAction() : Qt::IgnoreAction;
            return e.isAccepted();
        }
        bool drop(QPointF at, Qt::KeyboardModifiers keys = {}) {
            move(at, keys);
            QDropEvent e(at, can, &data, Qt::LeftButton, keys);
            QCoreApplication::sendEvent(win, &e);
            inside = false;
            return e.isAccepted();
        }
        void leave() {
            QDragLeaveEvent e;
            QCoreApplication::sendEvent(win, &e);
            inside = false;
        }
    };
    static QPointF middle(QQuickItem* i) { return i->mapToScene({i->width() / 2, i->height() / 2}); }
    // The icon of a file in the current view.
    QQuickItem* iconOf(const QString& name) {
        auto* view = win_->property("view").value<QQuickItem*>();
        auto* flick = view->property("flick").value<QQuickItem*>();
        QMetaObject::invokeMethod(flick, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, dragItem_), Q_ARG(int, int(shown().indexOf(name))));
        return dragItem_ ? dragItem_->property("iconItem").value<QQuickItem*>() : nullptr;
    }
    QQuickItem* dragItem_ = nullptr;
    QString at(const char* n) { return tmp_.filePath(QLatin1String(n)); }

    void fillFile(const QString& name, const QByteArray& body) {
        QFile f(tmp_.filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(body);
    }
    QByteArray contentOf(const QString& name) {
        QFile f(tmp_.filePath(name));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
    }

private slots:
    void initTestCase() {
        setupApplication();
        QDir d(tmp_.path());
        QVERIFY(d.mkpath(QStringLiteral("files/sub/deep")));
        for (int i = 0; i < 30; ++i) {
            QFile f(tmp_.filePath(QStringLiteral("files/%1.txt").arg(i)));
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        Prefs::setFile(tmp_.filePath(QStringLiteral("prefs.conf")));
        Palette::setSource(tmp_.filePath(QStringLiteral("palette.json")));
        Browser::startPath = QFile::encodeName(tmp_.filePath(QStringLiteral("files")));
        engine_ = new QQmlApplicationEngine(this);
        setupEngine(*engine_);
        connect(engine_, &QQmlEngine::warnings, this, [this](const QList<QQmlError>& list) {
            for (const auto& e : list) warnings_ << e.toString();
        });
        engine_->loadFromModule("Filer", "Main");
        QCOMPARE(warnings_, QStringList());
        QCOMPARE(engine_->rootObjects().size(), 1);
        win_ = qobject_cast<QQuickWindow*>(engine_->rootObjects().first());
        browser_ = win_->property("browser").value<Browser*>();
        QVERIFY(browser_);
        QVERIFY(QTest::qWaitForWindowActive(win_));
        QTRY_COMPARE(browser_->model()->count(), 31);
    }
    void cleanupTestCase() {
        QCOMPARE(warnings_, QStringList());
        delete win_;
        // Views let their rows go with deleteLater(), and no event loop runs after this.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        delete engine_;
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    void keysNavigate() {
        QTest::keyClick(win_, Qt::Key_Down);
        QCOMPARE(browser_->currentRow(), 0);
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(browser_->title(), QStringLiteral("sub"));
        QTRY_COMPARE(browser_->model()->count(), 1);
        QTest::keyClick(win_, Qt::Key_Backspace);
        QTRY_COMPARE(browser_->model()->count(), 31);
        QCOMPARE(browser_->currentRow(), -1);  // nothing stays marked
        QCOMPARE(browser_->selectedCount(), 0);
        QTest::keyClick(win_, Qt::Key_Down);  // but the keys go on from the folder we came from
        QCOMPARE(browser_->currentRow(), 0);
        QTest::keyClick(win_, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(browser_->title(), QStringLiteral("sub"));
        QTest::keyClick(win_, Qt::Key_Right, Qt::AltModifier);
        QTRY_COMPARE(browser_->model()->count(), 31);
    }
    void viewsAndSelection() {
        browser_->setCurrentRow(20);
        for (const auto key : {Qt::Key_2, Qt::Key_3, Qt::Key_1}) {
            QTest::keyClick(win_, key, Qt::ControlModifier);
            QCOMPARE(browser_->currentRow(), 20);
        }
        QCOMPARE(win_->property("mode").toInt(), 0);
        browser_->sortBy(Browser::ByName);
        QTRY_COMPARE(browser_->currentRow(), 11);  // same file in reverse order
        browser_->sortBy(Browser::ByName);
        QTRY_COMPARE(browser_->currentRow(), 20);
    }

    void placeIsKept() {
        for (int i = 100; i < 400; ++i) touch(QStringLiteral("files/%1.txt").arg(i));
        QTRY_COMPARE(browser_->model()->count(), 331);
        for (const auto key : {Qt::Key_2, Qt::Key_1}) {
            QTest::keyClick(win_, key, Qt::ControlModifier);
            QTest::qWait(50);
            flick()->setProperty("contentY", 1003.0);
            browser_->setCurrentRow(1);
            const int top = browser_->placeRow();
            const QByteArray name = browser_->model()->entry(top)->name;
            QVERIFY(top > 5);
            // Coming back to the folder.
            browser_->openRow(0);
            QTRY_COMPARE(browser_->model()->count(), 1);
            browser_->back();
            QTRY_COMPARE(browser_->model()->count(), 331);
            QCOMPARE(browser_->lastRow(), 1);  // known, but not marked
            QCOMPARE(browser_->selectedCount(), 0);
            QCOMPARE(browser_->placeRow(), top);
            QTRY_COMPARE(topRow(), top);
            // Files appearing above do not push the view away from what is being looked at.
            for (int i = 0; i < 12; ++i) touch(QStringLiteral("files/#%1").arg(i));
            QTRY_COMPARE(browser_->model()->count(), 343);
            QTRY_COMPARE(browser_->placeRow(), top + 12);
            QCOMPARE(browser_->model()->entry(browser_->placeRow())->name, name);
            // In a grid the file may now stand further along the first line.
            const int perLine = std::max(1, flick()->property("columns").toInt());
            QCOMPARE(topRow() / perLine, (top + 12) / perLine);
            for (int i = 0; i < 12; ++i) QFile::remove(tmp_.filePath(QStringLiteral("files/#%1").arg(i)));
            QTRY_COMPARE(browser_->model()->count(), 331);
        }
    }

    void pathField() {
        const auto type = [&](const QString& text) {
            QTest::keyClick(win_, Qt::Key_L, Qt::ControlModifier);
            for (const QChar c : text) QTest::keyClick(win_, c.toLatin1());
            QTest::keyClick(win_, Qt::Key_Return);
        };
        type(QStringLiteral("sub/deep"));
        QTRY_COMPARE(browser_->title(), QStringLiteral("deep"));
        QSignalSpy problem(browser_, &Browser::problem);
        type(QStringLiteral("missing"));
        QTRY_COMPARE(problem.size(), 1);
        QTest::keyClick(win_, Qt::Key_Escape);
        QCOMPARE(browser_->title(), QStringLiteral("deep"));
        type(QStringLiteral("../../200.txt"));  // a file opens its folder
        QTRY_COMPARE(browser_->title(), QStringLiteral("files"));
        QTRY_VERIFY(browser_->currentRow() > 0);
        QCOMPARE(browser_->model()->entry(browser_->currentRow())->name, QByteArray("200.txt"));
        // The view has the keyboard again.
        QTest::keyClick(win_, Qt::Key_Home);
        QCOMPARE(browser_->currentRow(), 0);
    }

    void tabs() {
        auto* t = win_->property("tabs").value<Tabs*>();
        QTest::keyClick(win_, Qt::Key_T, Qt::ControlModifier);
        QCOMPARE(t->count(), 2);
        QCOMPARE(t->currentIndex(), 1);
        Browser* second = t->current();
        QCOMPARE(second->location(), browser_->location());
        QTRY_COMPARE(second->model()->state(), core::DirModel::Ready);
        QTRY_COMPARE(win_->property("view").value<QQuickItem*>()->property("browser").value<Browser*>(), second);
        QTest::qWait(20);
        QTest::keyClick(win_, Qt::Key_Home);
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(second->title(), QStringLiteral("sub"));
        QCOMPARE(browser_->title(), QStringLiteral("files"));
        QTest::keyClick(win_, Qt::Key_Tab, Qt::ControlModifier);
        QCOMPARE(t->current(), browser_);
        t->addRow(browser_, 0);
        QCOMPARE(t->count(), 3);
        QCOMPARE(t->current(), browser_);  // opens in the background
        t->close(2);
        t->close(1);
        QCOMPARE(t->count(), 1);
        QCOMPARE(t->current(), browser_);
        QTest::qWait(20);
        QTest::keyClick(win_, Qt::Key_End);  // keys still arrive
        QCOMPARE(browser_->currentRow(), browser_->model()->count() - 1);
    }

    void freeSpaceClearsSelection() {
        browser_->openRow(0);  // one folder inside: plenty of free space
        QTRY_COMPARE(browser_->title(), QStringLiteral("sub"));
        for (const auto key : {Qt::Key_2, Qt::Key_3, Qt::Key_1}) {
            QTest::keyClick(win_, key, Qt::ControlModifier);
            QTest::qWait(50);
            click(inWindow(flick(), 60, 15));
            QCOMPARE(browser_->currentRow(), 0);
            click(inWindow(flick(), flick()->width() / 2, flick()->height() / 2));
            QCOMPARE(browser_->currentRow(), -1);
        }
        QTest::keyClick(win_, Qt::Key_Down);  // the keyboard still works
        QCOMPARE(browser_->currentRow(), 0);
    }

    void clickOnPath() {
        auto* input = win_->findChild<QQuickItem*>(QStringLiteral("pathInput"));
        QVERIFY(input && !input->isVisible());
        const auto selected = [&] { return input->property("selectedText").toString(); };
        QVERIFY(input);
        const auto text = [&] { return input->property("text").toString(); };
        const QPoint bar(win_->width() - 200, 26);  // right of the path
        click(bar);
        QTRY_VERIFY(input->isVisible());
        QCOMPARE(text(), browser_->locationText());
        QCOMPARE(selected(), QString());
        QCOMPARE(input->property("cursorPosition").toInt(), text().size());
        click(inWindow(flick(), 60, 15));  // a file takes the keyboard back
        QVERIFY(!input->isVisible());
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        click(bar);
        click(bar);
        QTRY_VERIFY(input->isVisible());
        QCOMPARE(selected(), text());
        QTest::keyClick(win_, Qt::Key_Escape);
        QVERIFY(!input->isVisible());
        browser_->back();
        QTRY_COMPARE(browser_->title(), QStringLiteral("files"));
        QTRY_COMPARE(browser_->model()->state(), core::DirModel::Ready);
    }

    void previewByKeyboard() {
        QObject* overlay = win_->findChild<QObject*>(QStringLiteral("preview"));
        const auto progress = [&] { return overlay->property("progress").toDouble(); };
        browser_->setCurrentRow(-1);
        QTest::keyClick(win_, Qt::Key_Space);
        QVERIFY(!overlay->property("opened").toBool());  // nothing to show
        browser_->setCurrentRow(3);
        QTest::keyClick(win_, Qt::Key_Space);
        QTRY_COMPARE(progress(), 1.0);
        QTest::keyClick(win_, Qt::Key_Right);
        QCOMPARE(browser_->currentRow(), 4);
        QVERIFY(overlay->property("opened").toBool());
        // Turned around half way.
        QTest::keyClick(win_, Qt::Key_Space);
        QTRY_VERIFY(progress() < 0.9);
        QTest::keyClick(win_, Qt::Key_Space);
        QVERIFY(progress() > 0);
        QTRY_COMPARE(progress(), 1.0);
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_COMPARE(progress(), 0.0);
        QTest::keyClick(win_, Qt::Key_Right);  // the keyboard is back at the files
        QCOMPARE(browser_->currentRow(), 5);
    }

    void previewByMouse() {
        QImage wide(3000, 1500, QImage::Format_RGB32);
        wide.fill(Qt::red);
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("look")));
        QVERIFY(wide.save(tmp_.filePath(QStringLiteral("look/1.png"))));
        QFile f(tmp_.filePath(QStringLiteral("look/2.txt")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("first line\nsecond line\nthird");
        f.close();
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("look"))));
        QTRY_COMPARE(browser_->model()->count(), 2);
        QObject* overlay = win_->findChild<QObject*>(QStringLiteral("preview"));
        auto* panel = win_->findChild<QQuickItem*>(QStringLiteral("previewPanel"));
        QTest::keyClick(win_, Qt::Key_Home);
        QTest::keyClick(win_, Qt::Key_Space);
        QTRY_COMPARE(overlay->property("progress").toDouble(), 1.0);
        QQuickItem* image = nullptr;
        QTRY_VERIFY((image = findWith(panel, "shift")));
        const double before = panel->height();
        const QPoint middle = inWindow(panel, panel->width() / 2, panel->height() / 2);
        const auto wheel = [&](QPoint at, int delta) {
            QWheelEvent e(at, win_->mapToGlobal(at), {}, QPoint(0, delta), Qt::NoButton, {}, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(win_, &e);
        };
        wheel(middle + QPoint(200, 0), 240);
        QVERIFY(qAbs(image->property("zoom").toDouble() - 1.44) < 0.01);
        QVERIFY(image->property("shift").toPointF().x() < -50);  // the point under the pointer stays
        QTRY_VERIFY(panel->height() > before + 50);              // and the panel grows
        const double x = image->property("shift").toPointF().x();
        QTest::mousePress(win_, Qt::LeftButton, {}, middle);
        QTest::mouseMove(win_, middle + QPoint(40, 0));
        QTest::mouseRelease(win_, Qt::LeftButton, {}, middle + QPoint(40, 0));
        QCOMPARE(image->property("shift").toPointF().x(), x + 40);
        QTest::keyClick(win_, Qt::Key_0, Qt::ControlModifier);
        QCOMPARE(image->property("zoom").toDouble(), 1.0);
        wheel(middle, 240);
        QTest::keyClick(win_, Qt::Key_Right);  // the next file starts afresh

        QQuickItem* text = nullptr;
        QTRY_VERIFY((text = findWith(panel, "anchor")));
        QTRY_VERIFY(panel->height() < before);
        QTest::qWait(250);
        QTest::keyClick(win_, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(win_, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("first line\nsecond line\nthird"));
        const QPoint start = inWindow(text, 21, 5);
        QTest::mousePress(win_, Qt::LeftButton, {}, start);
        QTest::mouseMove(win_, start + QPoint(-15, 22));
        QTest::mouseRelease(win_, Qt::LeftButton, {}, start + QPoint(-15, 22));
        QTest::keyClick(win_, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("first line\n"));
        QTest::mouseDClick(win_, Qt::LeftButton, {}, start + QPoint(20, 0));
        QTest::keyClick(win_, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("first"));
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_COMPARE(overlay->property("progress").toDouble(), 0.0);
        browser_->back();
        QTRY_VERIFY(browser_->model()->count() > 100);
    }

    void previewOfPdf() {
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("paper")));
        {
            QPdfWriter w(tmp_.filePath(QStringLiteral("paper/a.pdf")));
            QPainter p(&w);
            p.setFont(QFont(QStringLiteral("DejaVu Sans"), 30));
            for (int i = 0; i < 4; ++i) {
                if (i) w.newPage();
                p.drawText(QRect(0, 0, w.width(), w.height() / 10), 0, QStringLiteral("Alpha beta gamma %1").arg(i));
            }
        }
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("paper"))));
        QTRY_COMPARE(browser_->model()->count(), 1);
        QObject* overlay = win_->findChild<QObject*>(QStringLiteral("preview"));
        auto* panel = win_->findChild<QQuickItem*>(QStringLiteral("previewPanel"));
        QTest::keyClick(win_, Qt::Key_Home);
        QTest::keyClick(win_, Qt::Key_Space);
        QTRY_COMPARE(overlay->property("progress").toDouble(), 1.0);
        QQuickItem* view = nullptr;
        QTRY_VERIFY((view = findWith(panel, "pageWidth")));
        const auto place = [&](QPointF at) {
            QVariant v;
            QMetaObject::invokeMethod(view, "place", Q_RETURN_ARG(QVariant, v), Q_ARG(QVariant, at.x()), Q_ARG(QVariant, at.y()));
            return v.toMap();
        };
        // The first word: find the text, then double click it.
        const auto textAt = [&](double x, double y) {
            QVariant v;
            QMetaObject::invokeMethod(view, "overText", Q_RETURN_ARG(QVariant, v), Q_ARG(QVariant, x), Q_ARG(QVariant, y));
            return v.toBool();
        };
        QPoint word;
        QTRY_VERIFY(([&] {
            for (int y = 5; y < 300; y += 5)
                for (int x = 5; x < view->width(); x += 10)
                    if (textAt(x, y)) {
                        word = QPoint(x + 25, y + 10);
                        return true;
                    }
            return false;
        })());
        QGuiApplication::clipboard()->clear();
        QTest::mouseDClick(win_, Qt::LeftButton, {}, inWindow(view, word.x(), word.y()));
        QTest::keyClick(win_, Qt::Key_C, Qt::ControlModifier);
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("Alpha"));
        // Ctrl and the wheel: the point under the pointer stays, plain wheel scrolls.
        const auto wheel = [&](QPoint at, int delta, Qt::KeyboardModifiers m) {
            const QPoint p = inWindow(view, at.x(), at.y());
            QWheelEvent e(p, win_->mapToGlobal(p), {}, QPoint(0, delta), Qt::NoButton, m, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(win_, &e);
        };
        const QPoint spot(int(view->width() / 2) + 40, 200);
        const QVariantMap before = place(spot);
        for (int i = 0; i < 3; ++i) wheel(spot, 120, Qt::ControlModifier);
        QVERIFY(qAbs(view->property("zoom").toDouble() - 1.728) < 0.01);
        const QVariantMap after = place(spot);
        QCOMPARE(after[QStringLiteral("page")], before[QStringLiteral("page")]);
        QVERIFY(qAbs(after[QStringLiteral("x")].toDouble() - before[QStringLiteral("x")].toDouble()) < 0.01);
        QVERIFY(qAbs(after[QStringLiteral("y")].toDouble() - before[QStringLiteral("y")].toDouble()) < 0.01);
        QTest::qWait(400);
        // Where there is no text a drag moves the page.
        const double y = view->property("contentY").toDouble();
        const QPoint empty = inWindow(view, view->width() / 2, view->height() - 60);
        QTest::mousePress(win_, Qt::LeftButton, {}, empty);
        QTest::mouseMove(win_, empty - QPoint(0, 50));
        QTest::mouseRelease(win_, Qt::LeftButton, {}, empty - QPoint(0, 50));
        QCOMPARE(view->property("contentY").toDouble(), y + 50);
        wheel(spot, -120, {});
        QTRY_VERIFY(view->property("contentY").toDouble() > y + 60);
        QTest::keyClick(win_, Qt::Key_0, Qt::ControlModifier);
        QCOMPARE(view->property("zoom").toDouble(), 1.0);
        QTest::keyClick(win_, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(win_, Qt::Key_C, Qt::ControlModifier);
        QTRY_VERIFY(QGuiApplication::clipboard()->text().contains(QStringLiteral("gamma 3")));
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_COMPARE(overlay->property("progress").toDouble(), 0.0);
        browser_->back();
        QTRY_VERIFY(browser_->model()->count() > 100);
    }

    void search() {
        QDir d(tmp_.path());
        QVERIFY(d.mkpath(QStringLiteral("find/one/two")));
        for (const char* n : {"alpha.txt", "beta.txt", "one/alphabet.txt", "one/two/my alpha.txt"}) touch(QStringLiteral("find/") + QLatin1String(n));
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("find"))));
        QTRY_COMPARE(browser_->model()->count(), 3);
        auto* input = win_->findChild<QQuickItem*>(QStringLiteral("searchInput"));
        const auto name = [&](int row) {
            const core::Entry* e = browser_->model()->entry(row);  // none while the results change
            return e ? e->name : QByteArray();
        };
        QTest::keyClick(win_, Qt::Key_F, Qt::ControlModifier);
        QVERIFY(input->hasActiveFocus());
        for (const char c : {'a', 'l', 'p', 'h', 'a'}) QTest::keyClick(win_, c);
        QCOMPARE(browser_->filter(), QStringLiteral("alpha"));
        QTRY_COMPARE(browser_->model()->count(), 3);
        QTRY_VERIFY(!browser_->model()->searching());
        QCOMPARE(name(0), QByteArray("alpha.txt"));
        QCOMPARE(name(1), QByteArray("one/alphabet.txt"));
        QCOMPARE(name(2), QByteArray("one/two/my alpha.txt"));
        QCOMPARE(browser_->currentRow(), 0);  // ready for Enter
        for (const auto view : {Qt::Key_2, Qt::Key_3, Qt::Key_1}) {
            QTest::keyClick(win_, view, Qt::ControlModifier);
            QTest::qWait(30);
        }
        // Into the list, to a file deeper, and preview it.
        input->forceActiveFocus();
        QTest::keyClick(win_, Qt::Key_Down);
        QVERIFY(!input->hasActiveFocus());
        QTest::keyClick(win_, Qt::Key_End);
        QCOMPARE(browser_->currentRow(), 2);
        QObject* overlay = win_->findChild<QObject*>(QStringLiteral("preview"));
        QTest::keyClick(win_, Qt::Key_Space);
        QTRY_COMPARE(overlay->property("progress").toDouble(), 1.0);
        QTest::keyClick(win_, Qt::Key_Escape);  // the preview first, the search next
        QTRY_COMPARE(overlay->property("progress").toDouble(), 0.0);
        QCOMPARE(browser_->filter(), QStringLiteral("alpha"));

        // To its folder, and back to the results.
        browser_->showInFolder(2);
        QTRY_COMPARE(browser_->title(), QStringLiteral("two"));
        QTRY_COMPARE(browser_->currentRow(), 0);
        QVERIFY(!input->isVisible());
        browser_->back();
        QTRY_COMPARE(browser_->lastRow(), 2);
        QCOMPARE(browser_->currentRow(), -1);
        QCOMPARE(browser_->filter(), QStringLiteral("alpha"));
        QVERIFY(input->isVisible());
        QCOMPARE(input->property("text").toString(), QStringLiteral("alpha"));
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_COMPARE(browser_->model()->count(), 3);
        QCOMPARE(browser_->filter(), QString());
        QTRY_COMPARE(name(browser_->lastRow()), QByteArray("one"));  // on the way to the file
        QVERIFY(!input->isVisible());

        // Enter right after typing opens what fits the query, not what was there before.
        browser_->setCurrentRow(1);
        QTest::keyClick(win_, Qt::Key_F, Qt::ControlModifier);
        QTest::keyClick(win_, 'o');
        QTest::keyClick(win_, 'n');
        QTest::keyClick(win_, 'e');
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(browser_->title(), QStringLiteral("one"));
        QTRY_COMPARE(browser_->model()->count(), 2);
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("files"))));
        QTRY_VERIFY(browser_->model()->count() > 100);
    }

    void typing() {
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("type/inside")));
        for (const char* n : {"apple", "arm", "doc one", "document", "отчёт", "zebra"}) touch(QStringLiteral("type/") + QString::fromUtf8(n));
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("type"))));
        QTRY_COMPARE(browser_->model()->count(), 7);
        const auto type = [&](const QString& s) {
            for (const QChar c : s) QTest::sendKeyEvent(QTest::Click, win_, Qt::Key(c.toUpper().unicode()), QString(c), {});
        };
        const auto name = [&] { return browser_->currentRow() < 0 ? QString() : browser_->model()->entry(browser_->currentRow())->display; };
        const auto pause = [&] { QTRY_VERIFY(!browser_->isTyping()); };
        QObject* overlay = win_->findChild<QObject*>(QStringLiteral("preview"));
        type(QStringLiteral("docu"));
        QCOMPARE(name(), QStringLiteral("document"));
        pause();
        type(QStringLiteral("doc o"));  // the space belongs to the name
        QCOMPARE(name(), QStringLiteral("doc one"));
        QVERIFY(!overlay->property("opened").toBool());
        pause();
        type(QStringLiteral("a"));
        QCOMPARE(name(), QStringLiteral("apple"));
        type(QStringLiteral("a"));
        QCOMPARE(name(), QStringLiteral("arm"));
        pause();
        type(QStringLiteral("яу"));  // "ze" with the Russian layout on
        QCOMPARE(name(), QStringLiteral("zebra"));
        pause();
        type(QStringLiteral("jnx"));  // and the other way round
        QCOMPARE(name(), QStringLiteral("отчёт"));
        pause();
        QTest::keyClick(win_, Qt::Key_Escape);
        QCOMPARE(browser_->currentRow(), -1);

        // The usual keys of a text field with a Cyrillic layout.
        QTest::keyClick(win_, Qt::Key_L, Qt::ControlModifier);
        auto* input = win_->findChild<QQuickItem*>(QStringLiteral("pathInput"));
        QVERIFY(input->hasActiveFocus());
        input->setProperty("text", QStringLiteral("/copied"));
        QTest::sendKeyEvent(QTest::Click, win_, Qt::Key(u'Ф'), QString(), Qt::ControlModifier);
        QTest::sendKeyEvent(QTest::Click, win_, Qt::Key(u'С'), QString(), Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("/copied"));
        QTest::keyClick(win_, Qt::Key_Escape);

        // Tab to the sidebar and back.
        auto* places = win_->findChild<QQuickItem*>(QStringLiteral("places"));
        QTest::keyClick(win_, Qt::Key_Tab);
        QVERIFY(places->hasActiveFocus());
        QTest::keyClick(win_, Qt::Key_Tab);
        QVERIFY(!places->hasActiveFocus());
        QTest::keyClick(win_, Qt::Key_Down);
        QCOMPARE(browser_->currentRow(), 0);
        QTest::keyClick(win_, Qt::Key_Tab);
        QTest::keyClick(win_, Qt::Key_Home);
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(browser_->location(), QFile::encodeName(QDir::homePath()));
        QVERIFY(!places->hasActiveFocus());
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("files"))));
        QTRY_VERIFY(browser_->model()->count() > 100);
    }

    void password() {
        auto* prompt = win_->findChild<QQuickItem*>(QStringLiteral("password"));
        auto* input = named(prompt, QLatin1String("passwordInput"));
        QSignalSpy accepted(prompt, SIGNAL(accepted(QString)));
        QVERIFY(QMetaObject::invokeMethod(prompt, "ask", Q_ARG(QVariant, QStringLiteral("Vault")), Q_ARG(QVariant, false)));
        QVERIFY(input->hasActiveFocus());
        QTest::keyClick(win_, Qt::Key_Return);
        QCOMPARE(accepted.size(), 0);  // nothing typed
        QTest::keyClick(win_, 'a');
        QTest::keyClick(win_, ' ');
        QTest::keyClick(win_, 'b');
        QVERIFY(!input->property("displayText").toString().contains(u'a'));
        QTest::keyClick(win_, Qt::Key_Return);
        QCOMPARE(accepted.size(), 1);
        QCOMPARE(accepted[0][0].toString(), QStringLiteral("a b"));
        QCOMPARE(input->property("text").toString(), QString());  // not kept
        QMetaObject::invokeMethod(prompt, "refuse", Q_ARG(QVariant, QStringLiteral("No")));
        QVERIFY(input->hasActiveFocus());
        QTest::keyClick(win_, Qt::Key_Escape);
        QVERIFY(!prompt->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Home);
        QCOMPARE(browser_->currentRow(), 0);  // the keyboard is back at the files
    }

    // A new server from the sidebar, and forgetting it again.
    void connecting() {
        if (QStandardPaths::findExecutable(QStringLiteral("rclone")).isEmpty()) QSKIP("rclone is not installed");
        auto* places = named("places");
        auto* prompt = win_->findChild<QQuickItem*>(QStringLiteral("connecting"));
        auto* asking = win_->findChild<QQuickItem*>(QStringLiteral("asking"));
        auto* toast = win_->findChild<QQuickItem*>(QStringLiteral("toast"));
        const auto rowOf = [&](const QString& title) -> QQuickItem* {
            for (int i = 0; i < places->property("count").toInt(); ++i) {
                QQuickItem* row = nullptr;
                QMetaObject::invokeMethod(places, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, row), Q_ARG(int, i));
                if (row && row->property("label").toString() == title) return row;
            }
            return nullptr;
        };
        QTRY_VERIFY(rowOf(QStringLiteral("Known")));
        const auto click = [&](QQuickItem* item, Qt::MouseButton button = Qt::LeftButton) { QTest::mouseClick(win_, button, {}, inWindow(item, 20, 12)); };
        click(rowOf(QStringLiteral("Connect…")));
        QVERIFY(prompt->property("opened").toBool());
        auto* name = named(prompt, QLatin1String("connectName"));
        auto* go = named(prompt, QLatin1String("connectGo"));
        QCOMPARE(name->property("text").toString(), QStringLiteral("OneDrive"));
        QVERIFY(go->isEnabled());
        QVERIFY(!named(prompt, QLatin1String("connectAddress"))->isVisible());
        QTest::keyClick(win_, Qt::Key_Escape);
        QVERIFY(!prompt->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Home);
        QCOMPARE(browser_->currentRow(), 0);

        click(rowOf(QStringLiteral("Connect…")));
        click(named(prompt, QLatin1String("kindwebdav")));
        QVERIFY(!go->isEnabled());  // no address yet
        QVERIFY(QMetaObject::invokeMethod(named(prompt, QLatin1String("connectAddress")), "focusInput"));
        for (const char c : QByteArray("http://127.0.0.1:1")) QTest::keyClick(win_, c);
        QVERIFY(go->isEnabled());
        QTest::keyClick(win_, Qt::Key_Return);
        QTest::keyClick(win_, Qt::Key_Return);
        QTest::keyClick(win_, 'p');
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!prompt->property("opened").toBool(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(findWith(toast, "text") && rowOf(QStringLiteral("WebDAV")) && !rowOf(QStringLiteral("WebDAV"))->property("working").toBool(), 20000);
        QCOMPARE(browser_->title(), QStringLiteral("files"));  // it does not answer, so nothing opened

        // Only connections can be removed.
        click(rowOf(QStringLiteral("Home")), Qt::RightButton);
        QVERIFY(!asking->property("opened").toBool());
        click(rowOf(QStringLiteral("WebDAV")), Qt::RightButton);
        QVERIFY(asking->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!rowOf(QStringLiteral("WebDAV")), 10000);
        QVERIFY(rowOf(QStringLiteral("Known")));
        QTest::keyClick(win_, Qt::Key_Home);
        QCOMPARE(browser_->currentRow(), 0);
    }

    void selecting() {
        QDir d(tmp_.path());
        QVERIFY(d.mkpath(QStringLiteral("pick/folder")));
        for (int i = 10; i < 70; ++i) touch(QStringLiteral("pick/%1").arg(i));
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("pick"))));
        QTRY_COMPARE(browser_->model()->count(), 61);
        using Rows = QList<int>;
        const auto rows = [&] { return browser_->selectedRows(); };
        const auto spot = [&](int row, double x = 30, double y = 12) {
            QQuickItem* item = nullptr;
            QMetaObject::invokeMethod(flick(), "itemAtIndex", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, row));
            return item ? inWindow(item, x, y) : QPoint();
        };
        const auto press = [&](int row, Qt::KeyboardModifiers m = {}) { QTest::mouseClick(win_, Qt::LeftButton, m, spot(row)); };
        const auto drag = [&](QPoint from, QPoint to, Qt::KeyboardModifiers m = {}) {
            QTest::mousePress(win_, Qt::LeftButton, m, from);
            for (int i = 1; i <= 5; ++i) QTest::mouseMove(win_, from + (to - from) * i / 5);
        };
        const auto drop = [&](QPoint at) { QTest::mouseRelease(win_, Qt::LeftButton, {}, at); };

        for (const auto view : {Qt::Key_1, Qt::Key_2, Qt::Key_3}) {
            QTest::keyClick(win_, view, Qt::ControlModifier);
            QTest::qWait(50);
            press(2);
            press(4, Qt::ControlModifier);
            press(6, Qt::ControlModifier);
            QCOMPARE(rows(), (Rows{2, 4, 6}));
            press(6, Qt::ControlModifier);
            QCOMPARE(rows(), (Rows{2, 4}));
            QCOMPARE(browser_->currentRow(), 4);  // no keyboard place outside the selection
            press(3);
            press(5, Qt::ShiftModifier);
            QCOMPARE(rows(), (Rows{3, 4, 5}));
            press(1, Qt::ShiftModifier);  // the other way from the same start
            QCOMPARE(rows(), (Rows{1, 2, 3}));
            press(6, Qt::ControlModifier);
            press(7, Qt::ControlModifier | Qt::ShiftModifier);
            QCOMPARE(rows(), (Rows{1, 2, 3, 6, 7}));
            // They stay together while the button is down; a click leaves one.
            QTest::mousePress(win_, Qt::LeftButton, {}, spot(2));
            QCOMPARE(browser_->selectedCount(), 5);
            QTest::mouseRelease(win_, Qt::LeftButton, {}, spot(2));
            QCOMPARE(rows(), (Rows{2}));
            QTest::keyClick(win_, Qt::Key_A, Qt::ControlModifier);
            QCOMPARE(browser_->selectedCount(), 61);
            QTest::keyClick(win_, Qt::Key_Escape);
            QCOMPARE(rows(), Rows());
        }

        // The rubber band. Grid: from the gap left of the first name to the fourth file.
        QTest::keyClick(win_, Qt::Key_1, Qt::ControlModifier);
        QTest::qWait(50);
        QPoint from = spot(0, 1, 2), to = spot(3, 30, 20);
        drag(from, to);
        QCOMPARE(rows(), (Rows{0, 1, 2, 3}));
        QTest::mouseMove(win_, spot(1, 30, 20));  // smaller again
        QCOMPARE(rows(), (Rows{0, 1}));
        drop(spot(1, 30, 20));
        QCOMPARE(rows(), (Rows{0, 1}));
        drag(from, to, Qt::ControlModifier);  // turns around what it touches
        QCOMPARE(rows(), (Rows{2, 3}));
        drop(to);
        // A drag that starts on a file is no rubber band.
        drag(spot(1, 60, 30), spot(3, 60, 30));
        QCOMPARE(rows(), (Rows{1}));
        drop(spot(3, 60, 30));
        // List: from the empty right part of a line, down beyond the edge.
        QTest::keyClick(win_, Qt::Key_2, Qt::ControlModifier);
        QTest::qWait(50);
        flick()->setProperty("contentY", 0.0);
        QTest::qWait(20);
        from = spot(3, 300, 16);
        to = QPoint(from.x() - 100, win_->height() + 40);
        drag(from, to);
        QVERIFY(browser_->selectedCount() > 5);
        QTRY_COMPARE(browser_->selectedCount(), 58);  // scrolled to the very end
        drop(to);
        QCOMPARE(rows().first(), 3);
        QTest::keyClick(win_, Qt::Key_3, Qt::ControlModifier);
        QTest::qWait(50);
        from = spot(1, 150, 5);
        to = spot(4, 100, 5);
        drag(from, to);
        QCOMPARE(rows(), (Rows{1, 2, 3, 4}));
        drop(to);

        // Keys.
        QTest::keyClick(win_, Qt::Key_1, Qt::ControlModifier);
        QTest::qWait(50);
        QTest::keyClick(win_, Qt::Key_Home);
        QTest::keyClick(win_, Qt::Key_Right, Qt::ShiftModifier);
        QTest::keyClick(win_, Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(rows(), (Rows{0, 1, 2}));
        QTest::keyClick(win_, Qt::Key_Left, Qt::ShiftModifier);
        QCOMPARE(rows(), (Rows{0, 1}));
        QTest::keyClick(win_, Qt::Key_Right, Qt::ControlModifier);
        QTest::keyClick(win_, Qt::Key_Right, Qt::ControlModifier);
        QCOMPARE(rows(), (Rows{0, 1}));
        QCOMPARE(browser_->currentRow(), 3);
        QVERIFY(browser_->cursorShown());
        QTest::keyClick(win_, Qt::Key_Space, Qt::ControlModifier);
        QCOMPARE(rows(), (Rows{0, 1, 3}));
        // The preview goes through them and leaves them selected.
        QObject* overlay = win_->findChild<QObject*>(QStringLiteral("preview"));
        QTest::keyClick(win_, Qt::Key_Space);
        QVERIFY(overlay->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Left);
        QCOMPARE(browser_->currentRow(), 1);
        QTest::keyClick(win_, Qt::Key_Right);
        QTest::keyClick(win_, Qt::Key_Right);
        QCOMPARE(browser_->currentRow(), 3);
        QCOMPARE(rows(), (Rows{0, 1, 3}));
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_COMPARE(overlay->property("progress").toDouble(), 0.0);

        // Files that leave the screen leave the selection, the others stay in it.
        const auto names = [&] {
            QStringList out;
            for (int r : rows()) out << browser_->model()->entry(r)->display;
            return out;
        };
        QCOMPARE(names(), (QStringList{QStringLiteral("folder"), QStringLiteral("10"), QStringLiteral("12")}));
        QVERIFY(QFile::remove(tmp_.filePath(QStringLiteral("pick/10"))));
        touch(QStringLiteral("pick/0"));
        QTRY_COMPARE(names(), (QStringList{QStringLiteral("folder"), QStringLiteral("12")}));
        QTRY_VERIFY(browser_->model()->rowOf("0") == 1);
        browser_->sortBy(Browser::ByName);
        QTRY_COMPARE(browser_->model()->rowOf("0"), 60);
        QCOMPARE(browser_->selectedCount(), 2);
        browser_->sortBy(Browser::ByName);
        QTRY_COMPARE(browser_->model()->rowOf("0"), 1);
        QVERIFY(QFile::rename(tmp_.filePath(QStringLiteral("pick/12")), tmp_.filePath(QStringLiteral("pick/12b"))));
        QTRY_VERIFY(browser_->model()->rowOf("12b") > 0);
        QCOMPARE(names(), (QStringList{QStringLiteral("folder"), QStringLiteral("12b")}));
        browser_->setFilter(QStringLiteral("2"));
        QTRY_VERIFY(browser_->model()->settled() && !names().contains(QStringLiteral("folder")));
        browser_->setFilter({});
        QTRY_COMPARE(browser_->model()->count(), 61);
        QVERIFY(browser_->selectedCount() <= 1);
        // The menu is about all of them.
        press(2);
        press(3, Qt::ControlModifier);
        QTest::mouseClick(win_, Qt::RightButton, {}, spot(3));
        QCOMPARE(browser_->selectedCount(), 2);
        QTest::qWait(200);
        QTest::keyClick(win_, Qt::Key_Escape);
        QTest::qWait(200);
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("files"))));
        QTRY_VERIFY(browser_->model()->count() > 100);
        QVERIFY(browser_->selectedCount() <= 1);
    }

    void selectingMany() {
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("many")));
        for (int i = 0; i < 50000; ++i) touch(QStringLiteral("many/%1").arg(i));
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("many"))));
        QTRY_COMPARE_WITH_TIMEOUT(browser_->model()->count(), 50000, 20000);
        QTRY_COMPARE(browser_->model()->state(), core::DirModel::Ready);
        QElapsedTimer t;
        t.start();
        QTest::keyClick(win_, Qt::Key_A, Qt::ControlModifier);
        const double all = double(t.nsecsElapsed()) / 1e6;
        QCOMPARE(browser_->selectedCount(), 50000);
        browser_->beginBlock(false, false);
        t.start();
        browser_->selectBlock(0, 49999, 0, 0, 1);
        browser_->selectBlock(0, 49998, 0, 0, 1);
        const double band = double(t.nsecsElapsed()) / 1e6;
        QCOMPARE(browser_->selectedCount(), 49999);
        qInfo("50000 files: select all %.1f ms, one step of the rubber band %.1f ms", all, band / 2);
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("files"))));
        QTRY_VERIFY(browser_->model()->settled());
    }

    // ---- changing files

    void cutFeedback() {
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("cut/folder")));
        touch(QStringLiteral("cut/a"));
        touch(QStringLiteral("cut/b"));
        touch(QStringLiteral("cut/folder/a"));
        browser_->open(QFile::encodeName(at("cut")));
        QTRY_COMPARE(shown(), list({"folder", "a", "b"}));
        auto* clipboard = QGuiApplication::clipboard();
        const auto marked = [&](const char* name, bool cut) {
            auto* icon = iconOf(QLatin1String(name));
            if (!icon || (icon->opacity() < 1) != cut) return false;
            auto* badge = named(dragItem_, QLatin1String("cutBadge"));
            return bool(badge && badge->isVisible()) == cut;
        };
        browser_->setCurrentRow(0);
        browser_->choose(1, Browser::Toggle);
        QTest::keyClick(win_, Qt::Key_X, Qt::ControlModifier);
        QTRY_VERIFY(marked("folder", true) && marked("a", true));
        emit clipboard->dataChanged();  // Wayland reports our own offer a second time.
        browser_->setCurrentRow(2);
        for (auto key : {Qt::Key_2, Qt::Key_3, Qt::Key_1}) {
            QTest::keyClick(win_, key, Qt::ControlModifier);
            QTRY_VERIFY(marked("folder", true) && marked("a", true) && marked("b", false));
        }
        browser_->open(QFile::encodeName(at("cut/folder")));
        QTRY_COMPARE(shown(), list({"a"}));
        QTRY_VERIFY(marked("a", false));
        browser_->back();
        QTRY_COMPARE(shown(), list({"folder", "a", "b"}));
        QTRY_VERIFY(marked("a", true));
        browser_->setCurrentRow(2);
        QTest::keyClick(win_, Qt::Key_C, Qt::ControlModifier);
        QTRY_VERIFY(marked("folder", false) && marked("a", false) && marked("b", false));
        QTest::keyClick(win_, Qt::Key_X, Qt::ControlModifier);
        QTRY_VERIFY(marked("b", true));
        clipboard->setText(QStringLiteral("replacement"));
        QTRY_VERIFY(marked("b", false));
    }

    void operations() {
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("work/dir")));
        for (const char* n : {"a.txt", "b.txt", "c.tar.gz"}) fillFile(QStringLiteral("work/") + QLatin1String(n), n);
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("work"))));
        QTRY_COMPARE(shown(), (list({"dir", "a.txt", "b.txt", "c.tar.gz"})));
        auto* input = named("renameInput");
        const auto text = [&] { return input->property("text").toString(); };

        // Rename. The extension is left alone; keys of the field do not reach the files.
        browser_->setCurrentRow(1);
        QTest::keyClick(win_, Qt::Key_F2);
        QTRY_VERIFY(input->hasActiveFocus());
        QCOMPARE(text(), QStringLiteral("a.txt"));
        QCOMPARE(input->property("selectedText").toString(), QStringLiteral("a"));
        QTest::keyClick(win_, Qt::Key_Delete);
        QTest::keyClick(win_, Qt::Key_Down);
        QCOMPARE(browser_->currentRow(), 1);
        QCOMPARE(shown().size(), 4);
        type(QStringLiteral("zz"));
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(shown(), (list({"dir", "b.txt", "c.tar.gz", "zz.txt"})));
        QTRY_COMPARE(chosen(), list({"zz.txt"}));
        QTRY_VERIFY(!input->hasActiveFocus());
        QTest::keyClick(win_, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(shown(), (list({"dir", "a.txt", "b.txt", "c.tar.gz"})));
        // Esc leaves the name; a taken one is refused.
        browser_->setCurrentRow(3);
        QTest::keyClick(win_, Qt::Key_F2);
        QTRY_VERIFY(input->hasActiveFocus());
        QCOMPARE(input->property("selectedText").toString(), QStringLiteral("c"));
        type(QStringLiteral("x"));
        QTest::keyClick(win_, Qt::Key_Escape);
        QTest::qWait(100);
        QCOMPARE(shown().last(), QStringLiteral("c.tar.gz"));
        auto* toast = named("toast");
        browser_->setCurrentRow(1);
        QTest::keyClick(win_, Qt::Key_F2);
        QTRY_VERIFY(input->hasActiveFocus());
        type(QStringLiteral("b"));
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_VERIFY(toast->isVisible());
        QCOMPARE(contentOf(QStringLiteral("work/a.txt")), QByteArray("a.txt"));
        QCOMPARE(contentOf(QStringLiteral("work/b.txt")), QByteArray("b.txt"));

        // A click elsewhere takes the new name, and the keys belong to the files again.
        browser_->setCurrentRow(1);
        QTest::keyClick(win_, Qt::Key_F2);
        QTRY_VERIFY(input->hasActiveFocus());
        type(QStringLiteral("d"));
        QTest::mouseClick(win_, Qt::LeftButton, {}, QPoint(win_->width() - 40, win_->height() - 80));
        QTRY_COMPARE(shown(), list({"dir", "b.txt", "c.tar.gz", "d.txt"}));
        QVERIFY(!input->hasActiveFocus());
        QTest::keyClick(win_, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(shown(), list({"dir", "a.txt", "b.txt", "c.tar.gz"}));
        QTRY_COMPARE(chosen(), list({"a.txt"}));

        // Copy next to itself; the copy is selected.
        browser_->setCurrentRow(1);
        browser_->choose(2, Browser::Toggle);
        QTest::keyClick(win_, Qt::Key_C, Qt::ControlModifier);
        QVERIFY(QGuiApplication::clipboard()->mimeData());
        QCOMPARE(QGuiApplication::clipboard()->mimeData()->data(QStringLiteral("text/uri-list")).count("file://"), 2);
        QTest::keyClick(win_, Qt::Key_V, Qt::ControlModifier);
        QTRY_COMPARE(chosen(), (list({"a 2.txt", "b 2.txt"})));
        // To the trash and back.
        QTest::keyClick(win_, Qt::Key_Delete);
        QTRY_COMPARE(shown(), (list({"dir", "a.txt", "b.txt", "c.tar.gz"})));
        QVERIFY(browser_->currentRow() >= 0);
        QTest::keyClick(win_, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(shown().size(), 6);
        QTRY_COMPARE(chosen(), (list({"a 2.txt", "b 2.txt"})));
        QTest::keyClick(win_, Qt::Key_Z, Qt::ControlModifier);  // the copying itself
        QTRY_COMPARE(shown().size(), 4);

        // A new folder asks for its name at once.
        QTest::keyClick(win_, Qt::Key_N, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(input->hasActiveFocus());
        QCOMPARE(text(), QStringLiteral("New Folder"));
        QCOMPARE(input->property("selectedText").toString(), text());
        type(QStringLiteral("box"));
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_VERIFY(shown().contains(QStringLiteral("box")));

        // Cut and paste into it.
        browser_->setCurrentRow(int(shown().indexOf(QStringLiteral("a.txt"))));
        QTest::keyClick(win_, Qt::Key_X, Qt::ControlModifier);
        QTRY_VERIFY(!input->hasActiveFocus());
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("work/box"))));
        QTRY_COMPARE(browser_->model()->state(), core::DirModel::Ready);
        QTest::keyClick(win_, Qt::Key_V, Qt::ControlModifier);
        QTRY_COMPARE(shown(), list({"a.txt"}));
        QVERIFY(!QFile::exists(tmp_.filePath(QStringLiteral("work/a.txt"))));
        const QMimeData* left = QGuiApplication::clipboard()->mimeData();  // null when there is nothing
        QVERIFY(!left || !left->hasUrls());
        browser_->back();
        QTRY_COMPARE(browser_->title(), QStringLiteral("work"));
        QTRY_COMPARE(shown().size(), 4);
    }

    void consent() {
        auto* asking = named("asking");
        const auto opened = [&] { return asking->property("opened").toBool(); };
        browser_->setCurrentRow(int(shown().indexOf(QStringLiteral("b.txt"))));
        QTest::keyClick(win_, Qt::Key_Delete, Qt::ShiftModifier);
        QTRY_VERIFY(opened());
        QVERIFY(asking->property("title").toString().contains(QStringLiteral("b.txt")));
        // Nothing works behind it.
        QTest::keyClick(win_, Qt::Key_Delete);
        QTest::keyClick(win_, Qt::Key_W, Qt::ControlModifier);
        QTest::keyClick(win_, Qt::Key_Escape);
        QVERIFY(!opened());
        QTest::qWait(100);
        QCOMPARE(contentOf(QStringLiteral("work/b.txt")), QByteArray("b.txt"));
        // Tab reaches Cancel.
        QTest::keyClick(win_, Qt::Key_Delete, Qt::ShiftModifier);
        QTRY_VERIFY(opened());
        QTest::keyClick(win_, Qt::Key_Tab);
        QTest::keyClick(win_, Qt::Key_Return);
        QVERIFY(!opened());
        QTest::qWait(100);
        QCOMPARE(contentOf(QStringLiteral("work/b.txt")), QByteArray("b.txt"));
        QTest::keyClick(win_, Qt::Key_Delete, Qt::ShiftModifier);
        QTRY_VERIFY(opened());
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_VERIFY(!QFile::exists(tmp_.filePath(QStringLiteral("work/b.txt"))));
        QTRY_VERIFY(!shown().contains(QStringLiteral("b.txt")));
        QVERIFY(!QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Trash/files")).exists(QStringLiteral("b.txt")));
    }

    void conflicts() {
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("from")));
        QStringList urls;
        for (const char* n : {"1", "2", "3", "4"}) {
            fillFile(QStringLiteral("from/") + QLatin1String(n), "new");
            fillFile(QStringLiteral("work/box/") + QLatin1String(n), "old");
        }
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("from"))));
        QTRY_COMPARE(shown().size(), 4);
        QTest::keyClick(win_, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(win_, Qt::Key_C, Qt::ControlModifier);
        browser_->open(QFile::encodeName(tmp_.filePath(QStringLiteral("work/box"))));
        QTRY_COMPARE(shown().size(), 5);
        QTest::keyClick(win_, Qt::Key_V, Qt::ControlModifier);
        auto* prompt = named("conflict");
        const auto name = [&] { return prompt->property("about").toMap().value(QStringLiteral("name")).toString(); };
        QTRY_VERIFY(prompt->property("opened").toBool());
        QTRY_COMPARE(name(), QStringLiteral("1"));
        QTest::keyClick(win_, Qt::Key_Left);  // Keep Both
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(name(), QStringLiteral("2"));
        QTest::keyClick(win_, Qt::Key_Left);
        QTest::keyClick(win_, Qt::Key_Left);  // Skip
        QTest::keyClick(win_, Qt::Key_Space);
        QTRY_COMPARE(name(), QStringLiteral("3"));
        // Backwards from the main button: Keep Both, Skip, Stop, the box.
        for (int i = 0; i < 4; ++i) QTest::keyClick(win_, Qt::Key_Backtab, Qt::ShiftModifier);
        QVERIFY(named("forAll")->hasActiveFocus());
        QTest::keyClick(win_, Qt::Key_Space);
        QVERIFY(named("forAll")->property("checked").toBool());
        QTest::keyClick(win_, Qt::Key_Left);
        QTest::keyClick(win_, Qt::Key_Return);  // Replace all
        QTRY_COMPARE(contentOf(QStringLiteral("work/box/4")), QByteArray("new"));
        QVERIFY(!prompt->property("opened").toBool());
        QCOMPARE(contentOf(QStringLiteral("work/box/1")), QByteArray("old"));
        QCOMPARE(contentOf(QStringLiteral("work/box/1 2")), QByteArray("new"));
        QCOMPARE(contentOf(QStringLiteral("work/box/2")), QByteArray("old"));
        QCOMPARE(contentOf(QStringLiteral("work/box/3")), QByteArray("new"));
        QTRY_COMPARE(shown().size(), 6);
        QTest::qWait(150);
        QTest::keyClick(win_, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(contentOf(QStringLiteral("work/box/3")), QByteArray("old"));
        QTRY_COMPARE(shown().size(), 5);

        // The window does not close on top of an open question.
        QTest::keyClick(win_, Qt::Key_V, Qt::ControlModifier);
        QTRY_VERIFY(prompt->property("opened").toBool());
        win_->close();
        QVERIFY(win_->isVisible());
        auto* asking = named("asking");
        QVERIFY(asking->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Escape);
        QVERIFY(!asking->property("opened").toBool());
        QMetaObject::invokeMethod(prompt, "answer", Q_ARG(QVariant, 4));  // Stop
        QTRY_VERIFY(!prompt->property("opened").toBool());
        QTest::qWait(100);
        QCOMPARE(contentOf(QStringLiteral("work/box/1")), QByteArray("old"));
    }

    void trashPlace() {
        browser_->open(core::homeTrash());
        QTRY_COMPARE(browser_->title(), QStringLiteral("Trash"));
        QCOMPARE(browser_->crumbs(), list({"Trash"}));
        QVERIFY(browser_->inTrash());
        QTRY_VERIFY(shown().contains(QStringLiteral("a 2.txt")));
        // Renaming makes no sense here, and deleting asks.
        browser_->setCurrentRow(0);
        QTest::keyClick(win_, Qt::Key_F2);
        QVERIFY(!named("renameInput")->isVisible());
        const auto count = shown().size();
        auto* asking = named("asking");
        QTest::keyClick(win_, Qt::Key_Delete);
        QTRY_VERIFY(asking->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(shown().size(), count - 1);
        // The button for all of it: asks, Esc keeps everything.
        auto* empty = named("emptyTrash");
        const auto press = [&] { QTest::mouseClick(win_, Qt::LeftButton, {}, empty->mapToScene({empty->width() / 2, empty->height() / 2}).toPoint()); };
        QVERIFY(empty->isVisible());
        press();
        QTRY_VERIFY(asking->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Escape);
        QTest::qWait(250);  // the prompt fades
        QCOMPARE(shown().size(), count - 1);
        press();
        QTRY_VERIFY(asking->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(shown().size(), 0);
        QTRY_VERIFY(!empty->isEnabled());
        QTest::keyClick(win_, Qt::Key_Backspace);
        QTRY_COMPARE(browser_->location(), QFile::encodeName(QDir::homePath()));
        QVERIFY(!empty->isVisible());
        browser_->open(QFile::encodeName(tmp_.path()));
        QTRY_VERIFY(shown().contains(QStringLiteral("work")));
    }

    void dropping() {
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("drag/in/deep")));
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("other")));
        for (const char* n : {"drag/a", "drag/b", "drag/c", "drag/d", "other/x", "other/y"}) fillFile(QLatin1String(n), n);
        browser_->open(QFile::encodeName(at("drag")));
        QTRY_COMPARE(shown(), list({"in", "a", "b", "c", "d"}));
        QTRY_VERIFY(iconOf(QStringLiteral("in")));
        const QPointF folder = middle(iconOf(QStringLiteral("in"))), file = middle(iconOf(QStringLiteral("b")));
        auto* spot = named("folderSpot");
        const auto over = [&] { return spot->property("over").toBool(); };
        const auto row = [&] { return spot->property("row").toInt(); };

        // Into a folder: moved on the same disk, copied with Ctrl.
        {
            Held h(win_, {at("drag/a")});
            QTRY_VERIFY(h.move(folder) && h.action == Qt::MoveAction);  // once the disk was asked
            QVERIFY(over());
            QCOMPARE(row(), 0);
            QVERIFY(h.move(folder, Qt::ControlModifier));
            QCOMPARE(h.action, Qt::CopyAction);
            // The folder it lies in already, and itself: nothing to do.
            QVERIFY(!h.move(file));
            QVERIFY(!over());
            QVERIFY(h.move(file, Qt::ControlModifier));
            QCOMPARE(row(), -1);
            QVERIFY(h.drop(folder));
            QVERIFY(!over());
            QTRY_VERIFY(!QFile::exists(at("drag/a")));
            QTRY_COMPARE(contentOf(QStringLiteral("drag/in/a")), QByteArray("drag/a"));
        }
        QTRY_COMPARE(shown().size(), 4);
        // At once, before anything is known of the disks.
        {
            Held h(win_, {at("drag/b")});
            QVERIFY(h.drop(folder));
            QTRY_VERIFY(!QFile::exists(at("drag/b")));
            QTRY_COMPARE(contentOf(QStringLiteral("drag/in/b")), QByteArray("drag/b"));
        }
        {
            Held h(win_, {at("drag/c")});
            QVERIFY(h.drop(folder, Qt::ControlModifier));
            QTRY_COMPARE(contentOf(QStringLiteral("drag/in/c")), QByteArray("drag/c"));
            QVERIFY(QFile::exists(at("drag/c")));
        }
        // A folder does not go into itself or below.
        {
            Held h(win_, {at("drag/in")});
            QVERIFY(!h.move(folder, Qt::ControlModifier));
            QVERIFY(!h.drop(folder));
        }
        // From another program that only lets things be copied: never taken away from it.
        {
            Held h(win_, {at("other/x")});
            h.can = Qt::CopyAction;
            QVERIFY(h.move(file, Qt::ShiftModifier));
            QCOMPARE(h.action, Qt::CopyAction);
            QVERIFY(over());
            QVERIFY(h.drop(file));
            QTRY_VERIFY(shown().contains(QStringLiteral("x")));
            QTRY_COMPARE(chosen(), list({"x"}));
            QVERIFY(QFile::exists(at("other/x")));
        }
        // Nothing from the network, and no other data.
        {
            Held h(win_, {});
            h.data.setData(QStringLiteral("text/uri-list"), "https://example.org/a.png\r\nfile://elsewhere/etc/passwd\r\n");
            QVERIFY(!h.move(folder));
            QVERIFY(!h.drop(folder));
            h.data.clear();
            h.data.setText(at("other/y"));
            QVERIFY(!h.move(folder));
        }
        // Not behind a question or the preview.
        {
            Held h(win_, {at("other/y")});
            browser_->setCurrentRow(1);
            QTest::keyClick(win_, Qt::Key_Delete, Qt::ShiftModifier);
            QTRY_VERIFY(named("asking")->property("opened").toBool());
            QVERIFY(!h.move(folder));
            QVERIFY(!h.drop(folder));
            QTest::keyClick(win_, Qt::Key_Escape);
        }
        // Leaving clears the marks.
        {
            Held h(win_, {at("other/y")});
            QVERIFY(h.move(folder));
            h.leave();
            QVERIFY(!over() && !spot->property("present").toBool());
        }
        // Rows that change under a resting pointer: the target follows.
        {
            QVERIFY(QDir(at("drag")).mkdir(QStringLiteral("aa")));
            QTRY_COMPARE(shown().first(), QStringLiteral("aa"));
            QTRY_VERIFY(iconOf(QStringLiteral("in")));
            Held h(win_, {at("other/y")});
            const QPointF second = middle(iconOf(QStringLiteral("in")));
            QVERIFY(h.move(second));
            QCOMPARE(spot->property("target").toByteArray(), QFile::encodeName(at("drag/in")));
            QVERIFY(QDir(at("drag")).mkdir(QStringLiteral("ab")));
            QTRY_COMPARE(shown().at(1), QStringLiteral("ab"));
            QTRY_COMPARE(spot->property("target").toByteArray(), QFile::encodeName(at("drag/ab")));
            QVERIFY(h.drop(second));
            QTRY_VERIFY(QFile::exists(at("drag/ab/y")));
        }
    }

    void droppingElsewhere() {
        fillFile(QStringLiteral("other/t"), "t");
        fillFile(QStringLiteral("other/s"), "s");
        fillFile(QStringLiteral("other/p"), "p");
        // The trash in the sidebar.
        auto* places = named("places");
        QQuickItem* trash = nullptr;
        for (int i = 0; i < places->property("count").toInt() && !trash; ++i) {
            QQuickItem* item = nullptr;
            QMetaObject::invokeMethod(places, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, i));
            if (item && item->property("label").toString() == QStringLiteral("Trash")) trash = item;
        }
        QVERIFY(trash);
        {
            Held h(win_, {at("other/t")});
            QVERIFY(h.drop(middle(trash)));
            QTRY_VERIFY(!QFile::exists(at("other/t")));
            QVERIFY(QFile::exists(QFile::decodeName(core::homeTrash()) + QStringLiteral("/t")));
            Held again(win_, {QFile::decodeName(core::homeTrash()) + QStringLiteral("/t")});
            QVERIFY(!again.move(middle(trash)));
        }
        // Out of the trash by hand: its note goes too.
        {
            Held h(win_, {QFile::decodeName(core::homeTrash()) + QStringLiteral("/t")});
            const QPointF free(win_->width() - 40, win_->height() - 80);
            QVERIFY(h.drop(free, Qt::ShiftModifier));
            QTRY_VERIFY(QFile::exists(at("drag/t")));
            QTRY_VERIFY(!QFile::exists(QFile::decodeName(core::homeTrash()) + QStringLiteral("/../info/t.trashinfo")));
        }
        // The path above: one level up.
        {
            QQuickItem* crumb = nullptr;
            const std::function<void(QQuickItem*)> find = [&](QQuickItem* in) {
                for (QQuickItem* c : in->childItems()) {
                    if (c->inherits("DropSpot") && c->property("target").toByteArray() == QFile::encodeName(tmp_.path())) crumb = c;
                    find(c);
                }
            };
            find(named("toolbar"));
            QVERIFY(crumb);
            Held h(win_, {at("other/p")});
            QVERIFY(h.drop(middle(crumb)));
            QTRY_VERIFY(QFile::exists(at("p")));
        }
        // A tab: dropped on it, or held above it until it opens.
        auto* tabs = win_->property("tabs").value<Tabs*>();
        tabs->addRow(browser_, int(shown().indexOf(QStringLiteral("in"))));
        QCOMPARE(tabs->count(), 2);
        QTest::qWait(200);
        const QPointF second(win_->width() * 0.75, 66);
        {
            Held h(win_, {at("other/s")});
            QVERIFY(h.move(second));
            QCOMPARE(tabs->currentIndex(), 0);
            QTRY_COMPARE(tabs->currentIndex(), 1);
            QVERIFY(h.drop(second));
            QTRY_VERIFY(QFile::exists(at("drag/in/s")));
        }
        tabs->close(1);
        QTRY_COMPARE(tabs->count(), 1);
    }

    void draggingOut() {
        auto* ops = qmlEngine(win_->contentItem()->childItems().first())->singletonInstance<Operations*>("Filer", "Operations");
        QVERIFY(ops);
        QTRY_VERIFY(iconOf(QStringLiteral("c")));
        browser_->setCurrentRow(int(shown().indexOf(QStringLiteral("c"))));
        browser_->choose(int(shown().indexOf(QStringLiteral("d"))), Browser::Toggle);
        QCOMPARE(browser_->selectedCount(), 2);
        // Caught in the act: what is held, then let go.
        QByteArray uris;
        int size = 0;
        const auto watch = connect(ops, &Operations::draggingChanged, this, [&] {
            if (!ops->dragging()) return;
            const auto* drag = win_->findChild<QDrag*>(Qt::FindDirectChildrenOnly);
            if (!drag) return;
            uris = drag->mimeData()->data(QStringLiteral("text/uri-list"));
            size = drag->pixmap().width();
        });
        const auto pull = [&] {
            const QPoint from = middle(iconOf(QStringLiteral("c"))).toPoint();
            QTest::mousePress(win_, Qt::LeftButton, {}, from);
            for (int i = 1; i < 8; ++i) QTest::mouseMove(win_, from + QPoint(i * 5, i * 3), 10);
        };
        QTimer::singleShot(1500, this, [&] { QDrag::cancel(); });
        pull();
        QTRY_VERIFY(!uris.isEmpty());
        QTRY_VERIFY(!ops->dragging());
        disconnect(watch);
        QCOMPARE(uris.count("file://"), 2);
        QVERIFY(uris.contains("/drag/c\r\n") && uris.contains("/drag/d\r\n"));
        QVERIFY(size > 0);
        QVERIFY(QFile::exists(at("drag/c")));
        QCOMPARE(browser_->selectedCount(), 2);
        // The mouse is free again: a rubber band works right away.
        const QPoint corner(win_->width() - 30, win_->height() - 60);
        QTest::mousePress(win_, Qt::LeftButton, {}, corner);
        QCOMPARE(browser_->selectedCount(), 0);
        for (int i = 1; i < 30; ++i) QTest::mouseMove(win_, corner - QPoint(i * 24, i * 20), 5);
        QTRY_VERIFY(browser_->selectedCount() > 1);
        QTest::mouseRelease(win_, Qt::LeftButton, {}, corner - QPoint(700, 580));
        browser_->open(QFile::encodeName(tmp_.path()));
        QTRY_VERIFY(shown().contains(QStringLiteral("other")));
    }

    void browseArchive() {
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("browse/src/sub")));
        fillFile(QStringLiteral("browse/src/a.txt"), "a");
        fillFile(QStringLiteral("browse/src/sub/b.txt"), "b");
        fillFile(QStringLiteral("browse/src/sub/c.txt"), "c");
        const auto src = QFile::encodeName(at("browse/src"));
        const auto zip = QFile::encodeName(at("browse/trip.zip"));
        std::atomic_bool stop = false;
        core::OpProgress progress;
        const auto packed = core::runOp({core::OpKind::Compress, {src}, zip, {}}, {stop, progress, {}, {}});
        QCOMPARE(packed.errorCount, 0);
        browser_->open(QFile::encodeName(at("browse")));
        QTRY_COMPARE(shown(), list({"src", "trip.zip"}));
        auto* panel = named("archivePane");
        auto* rows = named("archiveRows");
        auto* model = win_->findChild<QObject*>(QStringLiteral("archiveModel"));
        QVERIFY(panel && rows && model);
        const auto opened = [&] { return panel->property("opened").toBool(); };
        const auto count = [&] { return rows->property("count").toInt(); };
        QTRY_VERIFY(iconOf(QStringLiteral("trip.zip")));
        QTest::mouseDClick(win_, Qt::LeftButton, {}, middle(iconOf(QStringLiteral("trip.zip"))).toPoint());
        QTRY_VERIFY(opened());
        QTRY_COMPARE(count(), 1);
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(count(), 2);
        QCOMPARE(model->property("folder").toString(), QStringLiteral("src"));
        QTest::keyClick(win_, Qt::Key_Return);
        QCOMPARE(model->property("folder").toString(), QStringLiteral("src/sub"));
        QTest::keyClick(win_, Qt::Key_Backspace);
        QCOMPARE(model->property("folder").toString(), QStringLiteral("src"));
        QTest::keyClick(win_, Qt::Key_F, Qt::ControlModifier);
        type(QStringLiteral("b.txt"));
        QTRY_COMPARE(count(), 1);
        QTest::keyClick(win_, Qt::Key_Return);
        QTest::keyClick(win_, Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(model->property("selected").toInt(), 1);
        QCOMPARE(chosen(), list({"trip.zip"}));
        QTest::keyClick(win_, Qt::Key_Delete);
        QVERIFY(QFile::exists(at("browse/trip.zip")));
        click(middle(named("archiveExtract")).toPoint());
        QTRY_VERIFY(!opened());
        QTRY_COMPARE(chosen(), list({"b.txt"}));
        QCOMPARE(contentOf(QStringLiteral("browse/b.txt")), QByteArray("b"));
        QCOMPARE(shown(), list({"src", "b.txt", "trip.zip"}));
        QTest::keyClick(win_, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(shown(), list({"src", "trip.zip"}));
        browser_->setCurrentRow(1);
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(count(), 1);
        QTest::keyClick(win_, Qt::Key_Escape);
        QVERIFY(!opened());
        QVERIFY(!named("preview")->isVisible());
        QCOMPARE(chosen(), list({"trip.zip"}));
    }

    void archives() {
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("pack/Trip/Day 1")));
        fillFile(QStringLiteral("pack/Trip/Day 1/a.txt"), "one");
        fillFile(QStringLiteral("pack/Trip/b.txt"), "two");
        fillFile(QStringLiteral("pack/note.txt"), "three");
        browser_->open(QFile::encodeName(at("pack")));
        QTRY_COMPARE(shown(), list({"Trip", "note.txt"}));
        auto* ops = qmlEngine(win_->contentItem()->childItems().first())->singletonInstance<Operations*>("Filer", "Operations");
        auto* packing = named("packing");
        // One thing gives its name, several do not.
        browser_->setCurrentRow(0);
        ops->askPack(browser_);
        QVERIFY(packing->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(chosen(), list({"Trip.zip"}));
        browser_->setCurrentRow(int(shown().indexOf(QStringLiteral("note.txt"))));
        ops->askPack(browser_);
        QVERIFY(packing->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(chosen(), list({"note.zip"}));
        browser_->selectAll();
        QVERIFY(!browser_->onlyArchives());
        ops->askPack(browser_);
        QVERIFY(packing->property("opened").toBool());
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(chosen(), list({"Archive.zip"}));
        QVERIFY(browser_->onlyArchives());

        // Looking inside.
        browser_->setCurrentRow(int(shown().indexOf(QStringLiteral("Trip.zip"))));
        QTest::qWait(50);
        QTest::keyClick(win_, Qt::Key_Space);
        auto* panel = named("previewPanel");
        QTRY_VERIFY(named(panel, QLatin1String("archiveView")));
        auto* view = named(panel, QLatin1String("archiveView"));
        QTRY_COMPARE(view->property("count").toInt(), 4);  // Trip, Day 1, a.txt, b.txt
        QTest::qWait(400);
        const auto row = [&](int i) {
            QQuickItem* item = nullptr;
            QMetaObject::invokeMethod(view, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, i));
            return item;
        };
        QVERIFY(row(1));
        QCOMPARE(row(1)->property("name").toString(), QStringLiteral("Day 1"));
        QTest::mouseClick(win_, Qt::LeftButton, {}, middle(row(1)).toPoint());
        QTRY_COMPARE(view->property("count").toInt(), 3);
        QTest::mouseClick(win_, Qt::LeftButton, {}, middle(row(1)).toPoint());
        QTRY_COMPARE(view->property("count").toInt(), 4);
        // And out of there with the button; beside the folder that is there already.
        QTest::mouseClick(win_, Qt::LeftButton, {}, middle(named(panel, QLatin1String("extractButton"))).toPoint());
        QTRY_COMPARE(chosen(), list({"Trip 2"}));
        QCOMPARE(contentOf(QStringLiteral("pack/Trip 2/Day 1/a.txt")), QByteArray("one"));
        QTRY_VERIFY(!named("preview")->isVisible());
        QTest::keyClick(win_, Qt::Key_Z, Qt::ControlModifier);
        QTRY_VERIFY(!QFile::exists(at("pack/Trip 2")));

        // The dialog: kinds by mouse and keyboard, a password that can be looked at.
        browser_->setCurrentRow(int(shown().indexOf(QStringLiteral("note.txt"))));
        QTest::qWait(50);
        ops->askPack(browser_);
        auto* pick7 = named("kind.7z");
        QVERIFY(pick7);
        if (core::hasSevenZip()) {
            auto* hidden = named("packSecret");
            QTest::mouseClick(win_, Qt::LeftButton, {}, middle(named("kind.tar.gz")).toPoint());
            QVERIFY(!hidden->isEnabled());
            QTest::mouseClick(win_, Qt::LeftButton, {}, middle(pick7).toPoint());
            QVERIFY(hidden->isEnabled());
            QTest::mouseClick(win_, Qt::LeftButton, {}, middle(hidden).toPoint());
            type(QStringLiteral("key"));
            QCOMPARE(hidden->property("text").toString(), QStringLiteral("key"));
            QTest::qWait(50);  // the eye finds its place
            QTest::mouseClick(win_, Qt::LeftButton, {}, middle(named(hidden, QLatin1String("eye"))).toPoint());
            QVERIFY(hidden->property("shown").toBool());
            QTest::keyClick(win_, Qt::Key_Return);
            QTRY_COMPARE(chosen(), list({"note.7z"}));
            QCOMPARE(hidden->property("text").toString(), QString());  // not kept
            QVERIFY(core::listArchive(QFile::encodeName(at("pack/note.7z")), false, 10, 5000).locked);
            // Double click and Space have separate password prompts.
            auto* unlock = named("archiveUnlock");
            QTest::keyClick(win_, Qt::Key_Return);
            QTRY_VERIFY(unlock->property("opened").toBool());
            type(QStringLiteral("wrong"));
            QTest::keyClick(win_, Qt::Key_Return);
            QTRY_VERIFY(!unlock->property("problem").toString().isEmpty());
            type(QStringLiteral("key"));
            QTest::keyClick(win_, Qt::Key_Return);
            QTRY_COMPARE(named("archiveRows")->property("count").toInt(), 1);
            QVERIFY(!unlock->property("opened").toBool());
            QTest::keyClick(win_, Qt::Key_Escape);
            QVERIFY(!named("archivePane")->property("opened").toBool());
            // A look inside asks for the password, and extracting then does not ask again.
            QTest::qWait(50);
            QTest::keyClick(win_, Qt::Key_Space);
            QTRY_VERIFY(named(panel, QLatin1String("unlockButton")) && named(panel, QLatin1String("unlockButton"))->isVisible());
            QTest::qWait(400);
            auto* peek = named("peek");
            QTest::mouseClick(win_, Qt::LeftButton, {}, middle(named(panel, QLatin1String("unlockButton"))).toPoint());
            QVERIFY(peek->property("opened").toBool());
            type(QStringLiteral("no"));
            QTest::keyClick(win_, Qt::Key_Return);
            QTRY_VERIFY(!peek->property("problem").toString().isEmpty());
            type(QStringLiteral("key"));
            QTest::keyClick(win_, Qt::Key_Return);
            QTRY_VERIFY(!peek->property("opened").toBool());
            QTRY_VERIFY(named(panel, QLatin1String("archiveView")));
            QTRY_COMPARE(named(panel, QLatin1String("archiveView"))->property("count").toInt(), 1);
            QTest::qWait(300);
            QTest::mouseClick(win_, Qt::LeftButton, {}, middle(named(panel, QLatin1String("extractButton"))).toPoint());
            QTRY_COMPARE(chosen(), list({"note 2.txt"}));
            QTRY_VERIFY(!named("preview")->isVisible());
            ops->askPack(browser_);  // the kind is remembered
            QCOMPARE(named("packName")->property("tail").toString(), QStringLiteral(".7z"));
        }
        auto* called = named("packName");
        called->setProperty("text", QStringLiteral("a/b"));
        QTest::keyClick(win_, Qt::Key_Return);
        QVERIFY(packing->property("opened").toBool());  // no name for a file
        QTest::keyClick(win_, Qt::Key_Escape);
        QVERIFY(!packing->property("opened").toBool());

        // With a password: asked for, asked for again, and given up.
        const QByteArray locked = QFile::encodeName(at("pack/locked.zip"));
        archive* a = archive_write_new();
        archive_write_set_format_zip(a);
        QCOMPARE(archive_write_set_options(a, "zip:encryption=aes256"), ARCHIVE_OK);
        archive_write_set_passphrase(a, "key");
        QCOMPARE(archive_write_open_filename(a, locked.constData()), ARCHIVE_OK);
        archive_entry* e = archive_entry_new();
        archive_entry_set_pathname(e, "secret.txt");
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_entry_set_size(e, 4);
        archive_write_header(a, e);
        archive_write_data(a, "gold", 4);
        archive_entry_free(e);
        archive_write_free(a);
        QTRY_VERIFY(shown().contains(QStringLiteral("locked.zip")));
        browser_->setCurrentRow(int(shown().indexOf(QStringLiteral("locked.zip"))));
        auto* prompt = named("secret");
        const auto opened = [&] { return prompt->property("opened").toBool(); };
        ops->extract(browser_);
        QTRY_VERIFY(opened());
        QVERIFY(prompt->property("title").toString().contains(QStringLiteral("locked.zip")));
        QCOMPARE(prompt->property("problem").toString(), QString());
        type(QStringLiteral("no"));
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_VERIFY(opened() && !prompt->property("problem").toString().isEmpty());
        QTest::keyClick(win_, Qt::Key_Escape);
        QVERIFY(!opened());
        QVERIFY(!QFile::exists(at("pack/secret.txt")));
        ops->extract(browser_);
        QTRY_VERIFY(opened());
        type(QStringLiteral("key"));
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(chosen(), list({"secret.txt"}));
        QCOMPARE(contentOf(QStringLiteral("pack/secret.txt")), QByteArray("gold"));
        QVERIFY(!opened());
        browser_->open(QFile::encodeName(tmp_.path()));
        QTRY_VERIFY(shown().contains(QStringLiteral("pack")));
    }

    // Editing a text in the preview: by keys and mouse, with every question it may ask.
    void editing() {
        QVERIFY(QDir(tmp_.path()).mkpath(QStringLiteral("texts")));
        QByteArray many;
        for (int i = 0; i < 300; ++i) many += "line " + QByteArray::number(i) + "\r\n";
        fillFile(QStringLiteral("texts/a.txt"), "one\r\ntwo\xC2\xA0three\r\n");
        fillFile(QStringLiteral("texts/b.txt"), many);
        fillFile(QStringLiteral("texts/c.txt"), "");
        browser_->open(QFile::encodeName(at("texts")));
        QTRY_COMPARE(shown(), list({"a.txt", "b.txt", "c.txt"}));
        QObject* overlay = named("preview");
        auto* panel = named("previewPanel");
        auto* asking = named("asking");
        const auto editing = [&] { return overlay->property("editing").toBool(); };
        const auto modified = [&] { return overlay->property("modified").toBool(); };
        const auto asked = [&] { return asking->property("opened").toBool(); };
        const auto edit = [&] { return named(panel, QLatin1String("textEdit")); };
        const auto look = [&](int row) {
            browser_->setCurrentRow(row);
            QTest::qWait(30);
            QTest::keyClick(win_, Qt::Key_Space);
            QTRY_COMPARE(overlay->property("progress").toDouble(), 1.0);
            QTRY_VERIFY(panel->property("canEdit").toBool());
        };
        const auto begin = [&] {
            QTest::keyClick(win_, Qt::Key_F4);
            QTRY_VERIFY(editing() && edit() && edit()->hasActiveFocus());
        };

        look(0);
        begin();
        QVERIFY(!modified());
        type(QStringLiteral("x y"));  // a space, and letters that would search for files
        QVERIFY(modified());
        QCOMPARE(browser_->currentRow(), 0);
        QTest::keyClick(win_, Qt::Key_Return, Qt::ShiftModifier);
        QTest::keyClick(win_, Qt::Key_S, Qt::ControlModifier);
        QTRY_COMPARE(contentOf(QStringLiteral("texts/a.txt")), QByteArray("x y\r\none\r\ntwo\xC2\xA0three\r\n"));
        QTRY_VERIFY(!modified());
        QVERIFY(editing());
        // Undo goes back past the save, and does not touch files.
        for (int i = 0; i < 8 && edit()->property("text").toString().startsWith(u'x'); ++i) QTest::keyClick(win_, Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(edit()->property("text").toString().startsWith(QStringLiteral("one")));
        QVERIFY(modified());

        // Esc asks; Cancel goes on with the text, the other answer gives it up.
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_VERIFY(asked());
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_VERIFY(!asked() && edit()->hasActiveFocus());
        QVERIFY(editing() && modified());
        QTest::mouseClick(win_, Qt::LeftButton, {}, QPoint(5, 5));  // beside it
        QTRY_VERIFY(asked());
        QTest::qWait(200);
        QTest::mouseClick(win_, Qt::LeftButton, {}, middle(named(asking, QLatin1String("otherAnswer"))).toPoint());
        QTRY_VERIFY(!editing());
        QTRY_COMPARE(overlay->property("progress").toDouble(), 0.0);
        QCOMPARE(contentOf(QStringLiteral("texts/a.txt")), QByteArray("x y\r\none\r\ntwo\xC2\xA0three\r\n"));
        QTest::keyClick(win_, Qt::Key_End);  // the keyboard is back at the files
        QCOMPARE(browser_->currentRow(), 2);

        // Somebody else was faster: theirs, then mine.
        look(0);
        begin();
        type(QStringLiteral("mine "));
        fillFile(QStringLiteral("texts/a.txt"), "theirs\n");
        QTest::keyClick(win_, Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(asked());
        QCOMPARE(contentOf(QStringLiteral("texts/a.txt")), QByteArray("theirs\n"));
        QTest::qWait(200);
        QTest::mouseClick(win_, Qt::LeftButton, {}, middle(named(asking, QLatin1String("otherAnswer"))).toPoint());
        QTRY_VERIFY(editing() && edit() && edit()->property("text").toString() == QStringLiteral("theirs\n"));
        QVERIFY(!modified());
        type(QStringLiteral("mine "));
        fillFile(QStringLiteral("texts/a.txt"), "again\n");
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_VERIFY(asked());
        QTest::keyClick(win_, Qt::Key_Return);  // save, and then the next question
        QTRY_VERIFY(asked() && asking->property("title").toString().contains(QStringLiteral("another program")));
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(contentOf(QStringLiteral("texts/a.txt")), QByteArray("mine theirs\n"));
        QTRY_VERIFY(!editing());  // Esc had asked for that
        QVERIFY(overlay->property("opened").toBool());

        // Deleted while it is open: the text stays, and can be saved.
        begin();
        type(QStringLiteral("!"));
        QVERIFY(QFile::remove(at("texts/a.txt")));
        QTRY_COMPARE(shown(), list({"b.txt", "c.txt"}));
        QVERIFY(editing() && edit()->property("text").toString().startsWith(u'!'));
        QTest::keyClick(win_, Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(asked());
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(contentOf(QStringLiteral("texts/a.txt")), QByteArray("!mine theirs\n"));
        // Closing the window asks as well.
        type(QStringLiteral("?"));
        win_->close();
        QTRY_VERIFY(asked());
        QVERIFY(win_->isVisible());
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_VERIFY(!asked());
        QTest::keyClick(win_, Qt::Key_Z, Qt::ControlModifier);
        QTRY_VERIFY(!modified());
        QTest::keyClick(win_, Qt::Key_Escape);  // nothing to ask about
        QTRY_VERIFY(!editing());
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_COMPARE(overlay->property("progress").toDouble(), 0.0);
        QTRY_COMPARE(shown(), list({"a.txt", "b.txt", "c.txt"}));

        // An empty file, with the buttons this time; and the place in a long one.
        look(2);
        QTest::qWait(250);
        QVERIFY(!named(panel, QLatin1String("saveButton"))->isVisible());
        QTest::mouseClick(win_, Qt::LeftButton, {}, middle(named(panel, QLatin1String("editButton"))).toPoint());
        QTRY_VERIFY(editing() && edit() && edit()->hasActiveFocus());
        QVERIFY(!named(panel, QLatin1String("editButton"))->isVisible());
        type(QStringLiteral("new"));
        QTest::qWait(250);
        QTest::mouseClick(win_, Qt::LeftButton, {}, middle(named(panel, QLatin1String("saveButton"))).toPoint());
        QVERIFY(edit()->hasActiveFocus());
        QTRY_COMPARE(contentOf(QStringLiteral("texts/c.txt")), QByteArray("new"));
        QTRY_VERIFY(!modified());
        QTest::keyClick(win_, Qt::Key_Escape);
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_COMPARE(overlay->property("progress").toDouble(), 0.0);
        look(1);
        for (int i = 0; i < 3; ++i) QTest::keyClick(win_, Qt::Key_PageDown);
        QTest::qWait(50);
        QVariant place;
        QMetaObject::invokeMethod(findWith(panel, "anchor"), "place", Q_RETURN_ARG(QVariant, place));
        const int top = place.toMap().value(QStringLiteral("top")).toInt();
        QVERIFY(top > 40);
        begin();
        type(QStringLiteral("#"));
        QVERIFY(edit()->property("text").toString().contains(QStringLiteral("\n#line %1\n").arg(top)));
        QTest::keyClick(win_, Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(!modified());
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_VERIFY(!editing());
        QTest::qWait(150);
        QMetaObject::invokeMethod(findWith(panel, "anchor"), "place", Q_RETURN_ARG(QVariant, place));
        QVERIFY2(qAbs(place.toMap().value(QStringLiteral("top")).toInt() - top) <= 1, qPrintable(QString::number(place.toMap().value(QStringLiteral("top")).toInt())));
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_COMPARE(overlay->property("progress").toDouble(), 0.0);

        // The largest there may be.
        QByteArray large;
        while (large.size() < (1 << 20) - 100) large += "    const auto value = compute(" + QByteArray::number(large.size()) + ");\n";
        fillFile(QStringLiteral("texts/d.txt"), large);
        QTRY_COMPARE(shown().size(), 4);
        look(3);
        QElapsedTimer t;
        t.start();
        QTest::keyClick(win_, Qt::Key_F4);
        while (!(editing() && edit() && edit()->hasActiveFocus()) && t.elapsed() < 10000) QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        win_->grabWindow();
        const auto opened = t.restart();
        type(QStringLiteral("abcdefghij"));
        const auto typed = t.restart();
        win_->grabWindow();
        qInfo() << "1 MB text: opened in" << opened << "ms, a letter takes" << typed / 10.0 << "ms, a frame" << t.elapsed() << "ms";
        if (qEnvironmentVariableIsSet("FILER_SPEED")) {
            for (const int kb : {20, 100, 1000}) {  // one line, as in packed JSON
                QQmlComponent c(engine_);
                c.setData("import QtQuick; import Filer.Preview; TextEdit { width: 700; wrapMode: TextEdit.Wrap; font { family: Theme.mono; pixelSize: Theme.fontBody } }", {});
                std::unique_ptr<QObject> one(c.create());
                t.restart();
                one->setProperty("text", QString(QStringLiteral("{\"key\":12345},")).repeated(kb * 1024 / 14));
                const auto set = t.restart();
                QMetaObject::invokeMethod(one.get(), "insert", Q_ARG(int, 5), Q_ARG(QString, QStringLiteral("x")));
                qInfo() << kb << "KB in one line: opened in" << set << "ms, a letter takes" << t.elapsed() << "ms";
            }
        }
        QTest::keyClick(win_, Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(!modified());
        QCOMPARE(contentOf(QStringLiteral("texts/d.txt")), "abcdefghij" + large);
        QTest::keyClick(win_, Qt::Key_Escape);
        QTest::keyClick(win_, Qt::Key_Escape);
        QTRY_COMPARE(overlay->property("progress").toDouble(), 0.0);
        browser_->open(QFile::encodeName(tmp_.path()));
        QTRY_VERIFY(shown().contains(QStringLiteral("texts")));
    }

    void menus() {
        browser_->setCurrentRow(5);
        QSignalSpy apps(browser_, &Browser::appsListed);
        QTest::keyClick(win_, Qt::Key_Menu);
        QTRY_COMPARE(apps.size(), 1);
        QTest::qWait(200);
        QTest::keyClick(win_, Qt::Key_Escape);
        QTest::qWait(200);
        QTest::keyClick(win_, Qt::Key_Left);
        QCOMPARE(browser_->currentRow(), 4);
    }
    void paletteIsLive() {
        QFile f(tmp_.filePath(QStringLiteral("palette.json")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{\"bg\":\"#fafafa\",\"text\":\"#101010\"}");
        f.close();
        QTRY_COMPARE(win_->color(), QColor(0xfa, 0xfa, 0xfa));
    }
};

int main(int argc, char** argv) {
    QTemporaryDir cache;  // thumbnails of the test do not belong in the cache of the user
    qputenv("XDG_CACHE_HOME", QFile::encodeName(cache.path()));
    qputenv("XDG_DATA_HOME", QFile::encodeName(cache.path()) + "/data");  // and neither does its trash
    // Nor are the clouds of the user for tests.
    const QString remotes = cache.filePath(QStringLiteral("rclone.conf"));
    if (QFile f(remotes); f.open(QIODevice::WriteOnly)) f.write("[Known]\ntype = onedrive\n");
    qputenv("RCLONE_CONFIG", QFile::encodeName(remotes));
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(cache.path()));  // where they are mounted
    QGuiApplication app(argc, argv);
    TestWindow t;
    return QTest::qExec(&t, argc, argv);
}
#include "tst_window.moc"
