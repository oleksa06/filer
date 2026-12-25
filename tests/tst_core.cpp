#include <QTemporaryDir>
#include <QTest>
#include <QFile>

#include "core/layout.h"
#include "core/entry.h"
#include "core/filetypes.h"
#include "core/naturalsort.h"
#include "core/places.h"

#include <sys/stat.h>

using namespace core;

static EntryPtr make(const char* name, bool dir = false, qint64 size = 0, qint64 mtime = 0) {
    static const QCollator c = makeCollator();
    Entry e{name, displayName(name), c.sortKey(displayName(name)), {}, {}, {}, 0, -1, 0, 0, false, false, false, false, {}, 0};
    e.isDir = dir;
    e.size = size;
    e.mtimeNs = mtime;
    return std::make_shared<const Entry>(std::move(e));
}

static QByteArrayList names(const EntryList& l) {
    QByteArrayList out;
    for (const auto& e : l) out << e->name;
    return out;
}

class TestCore : public QObject {
    Q_OBJECT
private slots:
    void layouts() {
        QVERIFY(otherLayouts(QStringLiteral("вщс")).contains(QStringLiteral("doc")));
        QVERIFY(otherLayouts(QStringLiteral("jnx")).contains(QStringLiteral("отч")));
        QVERIFY(otherLayouts(QStringLiteral("sy")).contains(QStringLiteral("ін")));
        QVERIFY(otherLayouts(QStringLiteral("12")).isEmpty());
        QCOMPARE(latinKey(QChar(u'С')), QChar(u'C'));
        QCOMPARE(latinKey(QChar(u'ї')), QChar(u']'));
        QCOMPARE(latinKey(QChar(u'x')), QChar(u'x'));
    }
    void naturalOrder() {
        EntryList l{make("file10"), make("file2"), make("File1"), make("b", true), make("A", true)};
        sortEntries(l, {});
        QCOMPARE(names(l), (QByteArrayList{"A", "b", "File1", "file2", "file10"}));
    }
    void descendingKeepsFoldersFirst() {
        EntryList l{make("1"), make("2"), make("d", true)};
        sortEntries(l, {SortKey::Name, true});
        QCOMPARE(names(l), (QByteArrayList{"d", "2", "1"}));
    }
    void otherKeys() {
        EntryList l{make("small", false, 1, 30), make("big", false, 9, 10), make("also-small", false, 1, 20)};
        sortEntries(l, {SortKey::Size, true});
        QCOMPARE(names(l), (QByteArrayList{"big", "also-small", "small"}));
        sortEntries(l, {SortKey::Date, false});
        QCOMPARE(names(l), (QByteArrayList{"big", "also-small", "small"}));
    }
    void equalLookingNamesHaveOneOrder() {
        const auto a = make("\xff"), b = make("\xfe");  // both display as U+FFFD
        QVERIFY(lessThan(*a, *b, {}) != lessThan(*b, *a, {}));
    }
    void displayNames() {
        QCOMPARE(displayName("a\nb"), QStringLiteral(u"a\u240ab"));
        QCOMPARE(displayName("bad\xff"), QStringLiteral(u"bad\ufffd"));
        QCOMPARE(displayName("<b>x</b>"), QStringLiteral("<b>x</b>"));
        QCOMPARE(displayName("a\xe2\x80\xaegpj.exe"), QStringLiteral(u"a\ufffdgpj.exe"));
    }
    void paths() {
        QCOMPARE(cleanPath("//a/./b//"), QByteArray("/a/b"));
        QCOMPARE(cleanPath("/"), QByteArray("/"));
        QCOMPARE(parentPath("/a"), QByteArray("/"));
        QCOMPARE(parentPath("/a/b"), QByteArray("/a"));
        QCOMPARE(joinPath("/", "a"), QByteArray("/a"));
        QCOMPARE(baseName("/a/b"), QByteArray("b"));
    }
    void types() {
        FileTypes t;
        QCOMPARE(t.lookup(QStringLiteral("a.png"), S_IFREG, false).mime, QStringLiteral("image/png"));
        QCOMPARE(t.lookup(QStringLiteral("a.png"), S_IFDIR, false).mime, QStringLiteral("inode/directory"));
        QCOMPARE(t.lookup(QStringLiteral("a.png"), S_IFIFO, false).mime, QStringLiteral("inode/fifo"));
        QCOMPARE(t.lookup(QStringLiteral("a.tar.gz"), S_IFREG, false).mime,
                 QStringLiteral("application/x-compressed-tar"));
        QVERIFY(!t.lookup(QStringLiteral("noext"), S_IFREG, false).kind.isEmpty());
    }
    void places() {
        QTemporaryDir tmp;
        const QString dirs = tmp.filePath(QStringLiteral("dirs")), marks = tmp.filePath(QStringLiteral("marks"));
        QFile f(dirs);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("# x\nXDG_DOWNLOAD_DIR=\"$HOME/Down\"\nXDG_MUSIC_DIR=\"$HOME/\"\n");
        f.close();
        QFile g(marks);
        QVERIFY(g.open(QIODevice::WriteOnly));
        g.write("file:///h/Down Down\nfile:///h/My%20Games Games\nsftp://host/x\nfile:///srv\n");
        g.close();
        const auto home = homePlaces("/h", QFile::encodeName(dirs));
        QCOMPARE(home.size(), 2);
        QCOMPARE(home[1].path, QByteArray("/h/Down"));
        const auto extra = bookmarkPlaces(QFile::encodeName(marks), home);
        QCOMPARE(extra.size(), 2);
        QCOMPARE(extra[0].path, QByteArray("/h/My Games"));
        QCOMPARE(extra[0].title, QStringLiteral("Games"));
        QCOMPARE(extra[1].title, QStringLiteral("srv"));
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "tst_core.moc"
