#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QClipboard>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QPainter>
#include <QPdfWriter>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include "imagedecode.h"
#include "pdfdocument.h"
#include "core/archive.h"
#include "previewloader.h"
#include "thumbnails.h"

using namespace preview;
using namespace Qt::StringLiterals;

class TestPreview : public QObject {
    Q_OBJECT
    QTemporaryDir tmp_;

    QByteArray path(const QString& name) { return QFile::encodeName(tmp_.filePath(name)); }
    QByteArray put(const QString& name, const QByteArray& body) {
        QFile f(tmp_.filePath(name));
        if (f.open(QIODevice::WriteOnly)) f.write(body);
        return path(name);
    }
    QByteArray picture(const QString& name, QSize size) {
        QImage i(size, QImage::Format_RGB32);
        i.fill(Qt::darkCyan);
        QPainter p(&i);
        for (int k = 0; k < size.width(); k += 7) p.fillRect(k, k % size.height(), 5, 90, QColor::fromHsv(k % 360, 200, 220));
        p.end();
        i.save(tmp_.filePath(name), nullptr, 90);
        return path(name);
    }
    static void show(PreviewLoader& l, const QByteArray& p) {
        QSignalSpy spy(&l, &PreviewLoader::loaded);
        l.setPath(p);
        // Not QTRY_VERIFY: it looks every 50 ms, too rarely to measure with.
        const auto ready = [&] { return !spy.isEmpty() && !l.busy() && l.kind() != PreviewLoader::None; };
        for (QDeadlineTimer end(5000); !ready() && !end.hasExpired();) QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
        QVERIFY(ready());
    }

private slots:
    void initTestCase() {
        QVERIFY(QFile::encodeName(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)).startsWith("/tmp/"));
    }

    void archives() {
        core::ArchiveList list;
        list.items = {{"b.txt", 5, 0, false}, {"dir/10", 1, 0, false}, {"dir/2", 1, 0, false}, {"dir/sub/x", 1, 0, false}, {"dir", 0, 0, true}, {QByteArray("n/").repeated(3000) + "end", 1, 0, false}};
        ArchiveRows rows;
        rows.setNodes(ArchiveRows::build(list));
        const auto names = [&] {
            QStringList out;
            for (int i = 0; i < std::min(rows.rowCount(), 6); ++i) out << rows.data(rows.index(i), ArchiveRows::NameRole).toString();
            return out;
        };
        QCOMPARE(names(), (QStringList{u"dir"_s, u"sub"_s, u"x"_s, u"2"_s, u"10"_s, u"n"_s}));
        rows.toggle(1);
        QCOMPARE(names(), (QStringList{u"dir"_s, u"sub"_s, u"2"_s, u"10"_s, u"n"_s, u"n"_s}));
        rows.toggle(0);
        QCOMPARE(names().mid(0, 2), (QStringList{u"dir"_s, u"n"_s}));
        rows.toggle(0);  // what was closed inside stays closed
        QCOMPARE(names().mid(0, 4), (QStringList{u"dir"_s, u"sub"_s, u"2"_s, u"10"_s}));
        // Many: only the way down to the first choice is open.
        list.items.clear();
        for (int i = 0; i < 5000; ++i) list.items.append({"top/in/" + QByteArray::number(i % 50) + "/f" + QByteArray::number(i), 1, 0, false});
        rows.setNodes(ArchiveRows::build(list));
        QCOMPARE(rows.rowCount(), 52);

        QTemporaryDir dir;
        const auto look = [&](const char* name, const QByteArray& body) {
            QFile f(dir.filePath(QLatin1String(name)));
            if (!f.open(QIODevice::WriteOnly)) qFatal("write");
            f.write(body);
            f.close();
            PreviewLoader l;
            l.setPath(QFile::encodeName(f.fileName()));
            QSignalSpy ready(&l, &PreviewLoader::serialChanged);
            if (!ready.wait(5000)) qFatal("no answer");
            return std::pair(l.kind(), l.note());
        };
        const auto bad = look("bad.zip", QByteArray("PK\x03\x04 and then rubbish").repeated(20));
        QCOMPARE(bad.first, PreviewLoader::Info);
        QVERIFY(!bad.second.isEmpty());
        QVERIFY(!look("none.tar.gz", "text").second.isEmpty());
    }

    void text() {
        PreviewLoader l;
        show(l, put(u"a.md"_s, "# <b>x</b>\r\n![i](http://127.0.0.1/x.png)\n"));
        QCOMPARE(l.kind(), PreviewLoader::Text);
        QCOMPARE(l.lines()->text(0, 0, 9, 0), u"# <b>x</b>\n![i](http://127.0.0.1/x.png)\n"_s);
        QCOMPARE(l.lines()->text(1, 4, 0, 2), u"<b>x</b>\n![i]"_s);
        show(l, put(u"old.txt"_s, "\xcf\xf0\xe8\xe2\xe5\xf2"));  // windows-1251
        QCOMPARE(l.lines()->lines().first().text, u"Привет"_s);
        QCOMPARE(l.lines()->wordAt(0, 3), QPoint(0, 6));
        show(l, put(u"long.txt"_s, QByteArray(3 << 20, 'x')));
        QCOMPARE(l.kind(), PreviewLoader::Text);
        QVERIFY(l.truncated());
        QVERIFY(l.lines()->length(0) <= 1000);
        QCOMPARE(l.lines()->text(0, 0, 2, 10), QString(2010, u'x'));  // no line breaks of our own
        show(l, put(u"b.bin"_s, QByteArray("\0\1\2\3", 4)));
        QCOMPARE(l.kind(), PreviewLoader::Info);
        // A playlist may name an address: never hand it to the player.
        show(l, put(u"list.m3u8"_s, "#EXTM3U\nhttp://127.0.0.1/a.ts\n"));
        QCOMPARE(l.kind(), PreviewLoader::Text);
    }

    void specialFiles() {
        PreviewLoader l;
        QCOMPARE(mkfifo(path(u"pipe.png"_s).constData(), 0600), 0);
        show(l, path(u"pipe.png"_s));
        QCOMPARE(l.kind(), PreviewLoader::Info);
        QCOMPARE(symlink("nowhere", path(u"broken"_s).constData()), 0);
        show(l, path(u"broken"_s));
        QVERIFY(!l.note().isEmpty());
        show(l, "/dev/zero");
        QCOMPARE(l.kind(), PreviewLoader::Info);
        const QByteArray closed = put(u"closed.txt"_s, "x");
        chmod(closed.constData(), 0);
        if (geteuid() != 0) {
            show(l, closed);
            QCOMPARE(l.kind(), PreviewLoader::Info);
            QVERIFY(!l.note().isEmpty());
        }
        show(l, path(QString()));
        QCOMPARE(l.kind(), PreviewLoader::Folder);
        QTRY_VERIFY(!l.details().isEmpty());
    }

    void svgStaysLocal() {
        // Neither a pipe nor an address inside a drawing may be waited for.
        QCOMPARE(mkfifo(path(u"trap"_s).constData(), 0600), 0);
        const QByteArray svg = put(u"x.svg"_s, "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' "
                                               "width='10' height='10'><image width='5' height='5' xlink:href='" + path(u"trap"_s) +
                                               "'/><image width='5' height='5' xlink:href='http://127.0.0.1:9/x.png'/>"
                                               "<script>while(true){}</script><rect width='10' height='10' fill='red'/></svg>");
        PreviewLoader l;
        show(l, svg);
        QCOMPARE(l.kind(), PreviewLoader::Image);
        QCOMPARE(l.image().pixelColor(l.image().rect().center()), QColor(Qt::red));
        // What was taken out leaves nothing behind.
        show(l, put(u"y.svg"_s, "<svg xmlns='http://www.w3.org/2000/svg' width='10' height='10'><image width='10' height='10' "
                                "href='/etc/passwd'/></svg>"));
        QCOMPARE(l.image().pixelColor(l.image().rect().center()).alpha(), 0);
    }

    void pictures() {
        PreviewLoader l;
        l.setProperty("bound", QSize(1200, 800));
        const QByteArray big = picture(u"big.jpg"_s, QSize(5472, 3648));
        QElapsedTimer t;
        t.start();
        show(l, big);
        qInfo("20 MP JPEG: %lld ms", t.elapsed());
        QCOMPARE(l.kind(), PreviewLoader::Image);
        QCOMPARE(l.imageSize(), QSize(5472, 3648));
        QCOMPARE(l.image().size(), QSize(1200, 800));
        l.refine();
        QTRY_COMPARE(l.image().size(), QSize(5472, 3648));
        const QByteArray png = picture(u"big.png"_s, QSize(5472, 3648));
        t.start();
        show(l, png);
        qInfo("20 MP PNG: %lld ms", t.elapsed());
        show(l, put(u"bad.png"_s, "nope"));
        QCOMPARE(l.kind(), PreviewLoader::Info);
        QVERIFY(!l.note().isEmpty());
    }

    // A small photo without any JPEG inside: green, with a red left half.
    static QByteArray dng(int w, int h, int orientation) {
        QByteArray tags, extra;
        const int count = 18, extraAt = 8 + 2 + count * 12 + 4;
        const auto u16 = [](QByteArray& to, quint16 v) { to.append(char(v & 255)).append(char(v >> 8)); };
        const auto u32 = [&](QByteArray& to, quint32 v) { u16(to, quint16(v)); u16(to, quint16(v >> 16)); };
        const auto tag = [&](int id, int type, const QByteArray& value, int n) {
            u16(tags, quint16(id));
            u16(tags, quint16(type));
            u32(tags, quint32(n));
            if (value.size() <= 4) return void(tags += value.leftJustified(4, '\0'));
            u32(tags, quint32(extraAt + extra.size()));
            extra += value;
            if (extra.size() % 2) extra += '\0';
        };
        const auto s = [&](int v) { QByteArray b; u16(b, quint16(v)); return b; };
        const auto l = [&](std::initializer_list<int> v) { QByteArray b; for (int x : v) u32(b, quint32(x)); return b; };
        constexpr int kPixels = 1024;
        tag(254, 4, l({0}), 1); tag(256, 4, l({w}), 1); tag(257, 4, l({h}), 1); tag(258, 3, s(16), 1); tag(259, 3, s(1), 1);
        tag(262, 3, s(32803), 1); tag(271, 2, "Test", 5); tag(272, 2, "Camera", 7); tag(273, 4, l({kPixels}), 1);
        tag(274, 3, s(orientation), 1); tag(277, 3, s(1), 1); tag(278, 4, l({h}), 1); tag(279, 4, l({w * h * 2}), 1);
        tag(33421, 3, s(2) + s(2), 2); tag(33422, 1, QByteArray("\0\1\1\2", 4), 4); tag(50706, 1, QByteArray("\1\4\0\0", 4), 4);
        tag(50721, 10, l({1, 1, 0, 1, 0, 1, 0, 1, 1, 1, 0, 1, 0, 1, 0, 1, 1, 1}), 9); tag(50728, 5, l({1, 1, 1, 1, 1, 1}), 3);
        QByteArray out("II*\0\x08\0\0\0", 8);
        u16(out, count);
        out += tags + QByteArray(4, '\0') + extra;
        out = out.leftJustified(kPixels, '\0');
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const bool red = x % 2 == 0 && y % 2 == 0, green = (x + y) % 2;
                u16(out, x < w / 2 ? (red ? 50000 : 500) : (green ? 50000 : 500));
            }
        return out;
    }

    void rawPhotos() {
        PreviewLoader l;
        show(l, put(u"lying.dng"_s, dng(320, 200, 1)));
        QCOMPARE(l.kind(), PreviewLoader::Image);
        QVERIFY(l.imageSize().width() > l.imageSize().height());
        const QColor left = l.image().pixelColor(l.image().width() / 4, l.image().height() / 2);
        const QColor right = l.image().pixelColor(l.image().width() * 3 / 4, l.image().height() / 2);
        QVERIFY(left.red() > 2 * left.green() && right.green() > 2 * right.red());
        show(l, put(u"standing.dng"_s, dng(320, 200, 6)));  // turned clockwise: the left half is on top
        QCOMPARE(l.kind(), PreviewLoader::Image);
        QVERIFY(l.imageSize().height() > l.imageSize().width() && l.image().height() > l.image().width());
        const QColor top = l.image().pixelColor(l.image().width() / 2, l.image().height() / 4);
        QVERIFY(top.red() > 2 * top.green());
        QVERIFY(!thumbnail(path(u"standing.dng"_s), 128, makeStop()).isNull());
        QDir(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/thumbnails"_s).removeRecursively();
        for (const char* n : {"a.cr2", "b.nef", "c.dng", "d.cr3"}) {
            show(l, put(QString::fromLatin1(n), QByteArray("II*\0\x08\0\0\0\xff\xff", 10) + QByteArray(5000, '\x7f')));
            QVERIFY(l.kind() != PreviewLoader::Image);
        }
        const StopFlag stop = makeStop();
        *stop = true;
        QVERIFY(decodeImage(path(u"lying.dng"_s), u"image/x-adobe-dng"_s, QSize(800, 800), stop).image.isNull());
    }

    // FILER_RAW_SAMPLES names a folder of photos from real cameras.
    void rawSamples() {
        const QDir dir(qEnvironmentVariable("FILER_RAW_SAMPLES"));
        if (dir.path() == "."_L1) QSKIP("no samples given");
        int bad = 0;
        for (const QString& n : dir.entryList(QDir::Files)) {
            PreviewLoader l;
            QElapsedTimer t;
            t.start();
            show(l, QFile::encodeName(dir.filePath(n)));
            const qint64 ms = t.elapsed();
            qInfo("%s: %lld ms, %dx%d of %dx%d", qPrintable(n), ms, l.image().width(), l.image().height(), l.imageSize().width(), l.imageSize().height());
            if (l.kind() != PreviewLoader::Image) {
                qWarning("%s: %s, %s", qPrintable(n), qPrintable(l.type()), qPrintable(l.note()));
                ++bad;
                continue;
            }
            const double shape = double(l.image().width()) / l.image().height(), real = double(l.imageSize().width()) / l.imageSize().height();
            if (qAbs(shape - real) < 0.1) continue;
            qWarning("%s: the shape is wrong", qPrintable(n));
            ++bad;
        }
        QCOMPARE(bad, 0);
    }

    void movingPictures() {
        const auto frame = [](char index, char delay) {
            return QByteArray("\x21\xf9\x04\x00", 4) + delay + QByteArray("\0\0\0\x2c\0\0\0\0\1\0\1\0\0\x02\x02", 15) + index + QByteArray("\x01\0", 2);
        };
        const QByteArray head = QByteArray("GIF89a\1\0\1\0\x80\0\0", 13) + QByteArray("\xff\0\0\0\0\xff", 6);
        PreviewLoader l;
        QList<QColor> seen;
        QList<qint64> at;
        QElapsedTimer t;
        connect(&l, &PreviewLoader::imageChanged, &l, [&] {
            if (l.image().isNull()) return;
            seen << l.image().pixelColor(0, 0);
            at << t.elapsed();
        });
        t.start();
        show(l, put(u"two.gif"_s, head + frame('\x44', 5) + frame('\x4c', 5) + ';'));
        QCOMPARE(l.kind(), PreviewLoader::Image);
        QTRY_VERIFY(seen.size() >= 8);  // round and round
        QVERIFY(seen.contains(QColor(Qt::red)) && seen.contains(QColor(Qt::blue)));
        const double each = double(at.last() - at[2]) / double(at.size() - 3);
        QVERIFY2(each > 45 && each < 75, qPrintable(QString::number(each)));  // 50 ms, as the file says
        l.setPath({});
        const auto count = seen.size();
        QTest::qWait(150);
        QCOMPARE(seen.size(), count);  // nothing goes on behind a closed preview
        // One frame is an ordinary picture.
        show(l, put(u"one.gif"_s, head + frame('\x44', 5) + ';'));
        const auto still = seen.size();
        QTest::qWait(150);
        QCOMPARE(seen.size(), still);
    }

    void stopping() {
        const QByteArray big = picture(u"stop.png"_s, QSize(5472, 3648));
        const StopFlag stop = makeStop();
        *stop = true;
        QElapsedTimer t;
        t.start();
        QVERIFY(decodeImage(big, u"image/png"_s, QSize(800, 800), stop).image.isNull());
        QVERIFY(t.elapsed() < 50);
        // Only the last file asked for is delivered.
        PreviewLoader l;
        l.setPath(big);
        show(l, put(u"quick.txt"_s, "hi"));
        QTest::qWait(400);
        QCOMPARE(l.kind(), PreviewLoader::Text);
    }

    void pdf() {
        {
            QPdfWriter w(tmp_.filePath(u"d.pdf"_s));
            w.setPageSize(QPageSize(QPageSize::A4));
            QPainter p(&w);
            p.fillRect(0, 0, w.width(), w.height(), Qt::blue);
            w.newPage();
            p.fillRect(0, 0, w.width(), w.height(), Qt::green);
        }
        PreviewLoader l;
        show(l, path(u"d.pdf"_s));
        QCOMPARE(l.kind(), PreviewLoader::Pdf);
        QCOMPARE(l.pdf()->rowCount(), 2);
        const QImage page = drawPage(*l.pdf()->file(), 1, QSize(210, 297), makeStop());
        QCOMPARE(page.pixelColor(105, 150), QColor(Qt::green));
        show(l, put(u"bad.pdf"_s, "%PDF-1.4 nothing"));
        QVERIFY(l.kind() == PreviewLoader::Info || l.pdf()->rowCount() == 0);
    }

    void pdfText() {
        // Turned and cropped pages: the boxes must lie where the ink is.
        const QByteArray body = "BT /F 20 Tf 100 150 Td (Hello big world) Tj 0 -30 Td (second) Tj ET";
        const auto page = [&](const QByteArray& extra) {
            return "%PDF-1.4\n1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj\n2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj\n"
                   "3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 400 300]" + extra +
                   "/Contents 4 0 R/Resources<</Font<</F 5 0 R>>>>>>endobj\n4 0 obj<</Length " + QByteArray::number(body.size()) +
                   ">>stream\n" + body + "\nendstream endobj\n5 0 obj<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>endobj\n"
                   "trailer<</Root 1 0 R>>\n%%EOF\n";
        };
        int n = 0;
        for (const char* extra : {"", "/CropBox[50 50 350 250]", "/Rotate 90", "/Rotate 180/CropBox[50 50 350 250]"}) {
            const auto file = openPdf(put(u"t%1.pdf"_s.arg(n++), page(extra)), makeStop());
            QVERIFY(file && file->pages.size() == 1);
            const auto t = readText(*file, 0, makeStop());
            QCOMPARE(t->boxes.size(), t->text.size());
            QVERIFY2(t->text.contains(u"Hello"_s) && t->text.contains(u"second"_s), extra);
            QRectF boxes;
            for (const QRectF& b : t->boxes) boxes = boxes.united(b);
            const QSize size = (file->pages[0] * 2).toSize();
            const QImage image = drawPage(*file, 0, size, makeStop());
            QRect ink;
            for (int y = 0; y < size.height(); ++y)
                for (int x = 0; x < size.width(); ++x)
                    if (qGray(image.pixel(x, y)) < 128) ink |= QRect(x, y, 1, 1);
            QVERIFY2(!ink.isEmpty(), extra);
            const QRectF there(boxes.x() * size.width(), boxes.y() * size.height(), boxes.width() * size.width(), boxes.height() * size.height());
            QVERIFY2(there.adjusted(-6, -6, 6, 6).contains(QRectF(ink)), extra);
            QVERIFY2(there.width() < ink.width() + 30 && there.height() < ink.height() + 30, extra);
        }

        PreviewLoader l;
        show(l, path(u"t0.pdf"_s));
        PdfDocument* d = l.pdf();
        QCOMPARE(d->positionAt(0, 0.5, 0.5), 0);  // not read yet
        d->loadText(0);
        QTRY_VERIFY(d->hasText(0));
        QVERIFY(d->hasTextAt(0, 0.27, 0.48));
        QVERIFY(!d->hasTextAt(0, 0.05, 0.9));
        QCOMPARE(d->wordAt(0, d->positionAt(0, 0.27, 0.48)), QPoint(0, 5));
        QCOMPARE(d->marks(0, 0, -1).size(), 2);  // two lines
        QCOMPARE(d->marks(0, 0, 5).size(), 1);
        d->copy(0, 0, 0, 9);
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), u"Hello big"_s);
        d->copy(0, 6, 1, 0);
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), u"big world\nsecond\n"_s);
    }

    void thumbnailsFollowTheSpecification() {
        QCOMPARE(thumbUri("/a b/\xd1\x8f&(1)~.png"), QByteArray("file:///a%20b/%D1%8F&(1)~.png"));
        const QByteArray file = picture(u"th umb.png"_s, QSize(900, 600));
        const QImage first = thumbnail(file, 128, makeStop());
        QCOMPARE(first.size(), QSize(128, 85));
        const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/thumbnails/"_s;
        const QString name = QString::fromLatin1(QCryptographicHash::hash(thumbUri(file), QCryptographicHash::Md5).toHex()) + u".png"_s;
        const QImage r(cache + u"normal/"_s + name);
        QVERIFY(!r.isNull());
        QCOMPARE(r.text(u"Thumb::URI"_s).toLatin1(), thumbUri(file));
        struct stat st;
        QCOMPARE(stat(file.constData(), &st), 0);
        QCOMPARE(r.text(u"Thumb::MTime"_s).toLongLong(), qint64(st.st_mtim.tv_sec));
        QCOMPARE(int(QFile::permissions(cache + u"normal/"_s + name) & 0x0777), int(QFile::ReadUser | QFile::WriteUser));

        // One made by another program is taken as it is, unless the file is newer.
        QImage foreign(100, 60, QImage::Format_RGB32);
        foreign.fill(Qt::magenta);
        foreign.setText(u"Thumb::MTime"_s, QString::number(st.st_mtim.tv_sec));
        QVERIFY(foreign.save(cache + u"normal/"_s + name));
        QCOMPARE(thumbnail(file, 128, makeStop()).pixelColor(5, 5), QColor(Qt::magenta));
        const timespec times[2] = {{0, UTIME_OMIT}, {st.st_mtim.tv_sec - 100, 0}};
        QCOMPARE(utimensat(AT_FDCWD, file.constData(), times, 0), 0);
        QCOMPARE(thumbnail(file, 128, makeStop()).size(), QSize(128, 85));

        // Small pictures are not copied; failures are remembered.
        QCOMPARE(thumbnail(picture(u"small.png"_s, QSize(40, 30)), 128, makeStop()).size(), QSize(40, 30));
        const QByteArray bad = put(u"bad2.png"_s, "nope");
        QCOMPARE(utimensat(AT_FDCWD, bad.constData(), times, 0), 0);
        QVERIFY(thumbnail(bad, 128, makeStop()).isNull());
        QCOMPARE(QDir(cache + u"normal"_s).entryList(QDir::Files).size(), 1);
        QCOMPARE(QDir(cache + u"fail"_s).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
    }
};

int main(int argc, char** argv) {
    QTemporaryDir cache;
    qputenv("XDG_CACHE_HOME", QFile::encodeName(cache.path()));
    QGuiApplication app(argc, argv);
    TestPreview t;
    return QTest::qExec(&t, argc, argv);
}
#include "tst_preview.moc"
