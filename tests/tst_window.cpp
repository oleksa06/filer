// Loads the real window and drives it with synthetic input, offscreen.
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>

#include "browser.h"
#include "palette.h"
#include "setup.h"

class TestWindow : public QObject {
    Q_OBJECT
    QTemporaryDir tmp_;
    QQmlApplicationEngine* engine_ = nullptr;
    QQuickWindow* win_ = nullptr;
    Browser* browser_ = nullptr;

private slots:
    void initTestCase() {
        setupApplication();
        QDir d(tmp_.path());
        QVERIFY(d.mkpath(QStringLiteral("files/sub/deep")));
        for (int i = 0; i < 30; ++i) {
            QFile f(tmp_.filePath(QStringLiteral("files/%1.txt").arg(i)));
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        Palette::setSource(tmp_.filePath(QStringLiteral("palette.json")));
        Browser::startPath = QFile::encodeName(tmp_.filePath(QStringLiteral("files")));
        engine_ = new QQmlApplicationEngine(this);
        setupEngine(*engine_);
        QStringList warnings;
        connect(engine_, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& list) {
            for (const auto& e : list) warnings << e.toString();
        });
        engine_->loadFromModule("Filer", "Main");
        QCOMPARE(warnings, QStringList());
        QCOMPARE(engine_->rootObjects().size(), 1);
        win_ = qobject_cast<QQuickWindow*>(engine_->rootObjects().first());
        browser_ = win_->property("browser").value<Browser*>();
        QVERIFY(browser_);
        QVERIFY(QTest::qWaitForWindowActive(win_));
        QTRY_COMPARE(browser_->model()->count(), 31);
    }
    void cleanupTestCase() { delete engine_; }

    void keysNavigate() {
        QTest::keyClick(win_, Qt::Key_Down);
        QCOMPARE(browser_->currentRow(), 0);
        QTest::keyClick(win_, Qt::Key_Return);
        QTRY_COMPARE(browser_->title(), QStringLiteral("sub"));
        QTRY_COMPARE(browser_->model()->count(), 1);
        QTest::keyClick(win_, Qt::Key_Backspace);
        QTRY_COMPARE(browser_->model()->count(), 31);
        QCOMPARE(browser_->currentRow(), 0);  // the folder we came from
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
    void paletteIsLive() {
        QFile f(tmp_.filePath(QStringLiteral("palette.json")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{\"bg\":\"#fafafa\",\"text\":\"#101010\"}");
        f.close();
        QTRY_COMPARE(win_->color(), QColor(0xfa, 0xfa, 0xfa));
    }
};

QTEST_MAIN(TestWindow)
#include "tst_window.moc"
