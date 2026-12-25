// Servers through the real rclone: it serves a folder of this test, and Filer
// connects to it. Home, settings and mounts are all below a temporary folder.
#include <arpa/inet.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QtConcurrentRun>

#include "core/entry.h"
#include "core/fileops.h"
#include "core/foldersizer.h"
#include "core/mounts.h"
#include "core/remotes.h"
#include "core/textfile.h"

using namespace Qt::StringLiterals;
using namespace core;

constexpr int kWait = 20000;

static QByteArray bytes(const QString& s) { return QFile::encodeName(s); }

static void put(const QString& path, const QByteArray& body) {
    QFile f(path);
    QVERIFY2(f.open(QIODevice::WriteOnly), qPrintable(path));
    f.write(body);
}
static QByteArray get(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(missing)");
}

class TestRemotes : public QObject {
    Q_OBJECT

    QTemporaryDir tmp_;
    QProcess ssh_, dav_;
    int sshPort_ = 0, davPort_ = 0;
    std::unique_ptr<Remotes> remotes_;

    QString at(const QString& name) const { return tmp_.filePath(name); }
    QString served(const QString& name) const { return at(u"served/"_s + name); }
    QString there(const QString& server, const QString& name) const { return QFile::decodeName(netFolder(server)) + u'/' + name; }
    static int freePort() {
        const int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof a;
        bind(fd, reinterpret_cast<const sockaddr*>(&a), size);
        getsockname(fd, reinterpret_cast<sockaddr*>(&a), &size);
        close(fd);
        return ntohs(a.sin_port);
    }
    void serve(QProcess& p, const QString& kind, int port) {
        p.setStandardErrorFile(at(kind + u".log"_s));
        p.start(u"rclone"_s, {u"serve"_s, kind, at(u"served"_s), u"--addr"_s, u"127.0.0.1:%1"_s.arg(port), u"--user"_s, u"me"_s, u"--pass"_s, u"right"_s,
                              u"--dir-cache-time"_s, u"0"_s});
        QVERIFY(p.waitForStarted());
    }
    OpResult run(const OpRequest& request, std::function<Answer(const Conflict&)> ask = {}) {
        std::atomic_bool stop = false;
        OpProgress progress;
        return runOp(request, {stop, progress, ask, {}});
    }
    const Remote* find(const QString& name) {
        for (const Remote& r : remotes_->list())
            if (r.name == name) return &r;
        return nullptr;
    }

private slots:
    void initTestCase() {
        if (QStandardPaths::findExecutable(u"rclone"_s).isEmpty()) QSKIP("rclone is not installed");
        if (access("/dev/fuse", W_OK) != 0) QSKIP("nothing can be mounted here");
        QVERIFY(tmp_.isValid());
        for (const char* d : {"home", "run", "config", "cache", "data", "served/folder", "local", "bin"}) QVERIFY(QDir(tmp_.path()).mkpath(QString::fromLatin1(d)));
        chmod(bytes(at(u"run"_s)).constData(), 0700);
        qputenv("HOME", bytes(at(u"home"_s)));
        qputenv("XDG_RUNTIME_DIR", bytes(at(u"run"_s)));
        qputenv("XDG_CONFIG_HOME", bytes(at(u"config"_s)));
        qputenv("XDG_CACHE_HOME", bytes(at(u"cache"_s)));
        qputenv("XDG_DATA_HOME", bytes(at(u"data"_s)));
        qunsetenv("SSH_AUTH_SOCK");
        qunsetenv("RCLONE_CONFIG");
        // No browser of the user opens because of a test.
        put(at(u"bin/xdg-open"_s), "#!/bin/sh\necho \"$1\" >> '" + bytes(at(u"opened"_s)) + "'\n");
        chmod(bytes(at(u"bin/xdg-open"_s)).constData(), 0755);
        qputenv("PATH", bytes(at(u"bin"_s)) + ':' + qgetenv("PATH"));
        put(served(u"a.txt"_s), "from the server");
        put(served(u"folder/b.txt"_s), "inside");
        sshPort_ = freePort();
        davPort_ = freePort();
        serve(ssh_, u"sftp"_s, sshPort_);
        serve(dav_, u"webdav"_s, davPort_);
        QTest::qWait(1000);
        remotes_ = std::make_unique<Remotes>();
        // What people would read, for whoever wonders why a test failed.
        connect(remotes_.get(), &Remotes::problem, this, [](const QString& text) { qInfo().noquote() << text; });
    }
    void cleanupTestCase() {
        remotes_.reset();
        for (const Mounted& m : mountsBelow(bytes(tmp_.path()))) QProcess::execute(u"fusermount3"_s, {u"-uz"_s, QFile::decodeName(m.path)});
        for (QProcess* p : {&ssh_, &dav_}) {
            if (p->state() == QProcess::NotRunning) continue;
            ::kill(pid_t(p->processId()), SIGCONT);
            p->kill();
            p->waitForFinished();
        }
    }

    void settings() {
        const auto list = readRemotes("[One]\ntype = onedrive\ntoken = {\"a\":\"[b]\"}\n\n[my nas]\ntype = smb\nhost = x\n[-bad]\ntype = sftp\n[../up]\ntype = sftp\n[empty]\n");
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].name, u"One"_s);
        QCOMPARE(list[1].type, u"smb"_s);
        QVERIFY(readRemotes("# Encrypted rclone configuration File\n\nRCLONE_ENCRYPT_V0:\n[x]\ntype = a\n").isEmpty());
        QCOMPARE(Remotes::freeName(u"one"_s, list), u"one 2"_s);
        for (const char* bad : {"", "a/b", "..", "-x", " x", "x ", "a:b", "a\nb"}) QVERIFY2(!Remotes::isGoodName(QString::fromLatin1(bad)), bad);
        QVERIFY(Remotes::isGoodName(u"Моё облако 2"_s));
    }

    void whatWentWrong() {
        QCOMPARE(troubleOf("ssh: handshake failed: knownhosts: key is unknown"), NetTrouble::UnknownHost);
        QCOMPARE(troubleOf("knownhosts: key mismatch"), NetTrouble::OtherHost);
        QCOMPARE(troubleOf("ssh: unable to authenticate, attempted methods [none password]"), NetTrouble::Password);
        QCOMPARE(troubleOf("dial tcp 1.2.3.4:22: connect: connection refused"), NetTrouble::Unreachable);
        QCOMPARE(troubleOf("couldn't fetch token: invalid_grant"), NetTrouble::SignIn);
        QCOMPARE(lastLine("2026/12/25 11:22:11 NOTICE: x\n2026/12/25 11:22:11 CRITICAL: Failed: why\n"), u"Failed: why"_s);
    }

    void places() {
        const QByteArray root = netFolder(u"My NAS"_s);
        QCOMPARE(storageOf(root), Storage::Net);
        QCOMPARE(storageOf(root + "/a/b"), Storage::Net);
        QCOMPARE(mountRoot(root + "/a/b"), root);
        QCOMPARE(storageOf(phoneFolder(u"x"_s) + "/DCIM"), Storage::Phone);
        QCOMPARE(storageOf(parentPath(root)), Storage::Disk);
        QCOMPARE(storageOf("/home"), Storage::Disk);
    }

    // A new ssh server: its key is shown, a wrong password is refused, the right one connects.
    void newServer() {
        QSignalSpy host(remotes_.get(), &Remotes::hostUnknown), refused(remotes_.get(), &Remotes::passwordRefused), connected(remotes_.get(), &Remotes::connected),
            failed(remotes_.get(), &Remotes::addFailed), problem(remotes_.get(), &Remotes::problem);
        remotes_->addServer(u"My NAS"_s, {u"sftp"_s, u"ssh://me@127.0.0.1:%1/x"_s.arg(sshPort_), {}}, u"wrong"_s);
        QTRY_COMPARE_WITH_TIMEOUT(host.size() + problem.size() + failed.size(), 1, kWait);
        QCOMPARE(host.size(), 1);
        QVERIFY(host[0][1].toString().startsWith("SHA256:"_L1));
        QVERIFY(!get(at(u"home/.ssh/known_hosts"_s)).contains("127.0.0.1"));
        remotes_->trust(u"My NAS"_s);
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, kWait);
        QVERIFY(get(at(u"home/.ssh/known_hosts"_s)).contains("127.0.0.1"));
        remotes_->connectTo(u"My NAS"_s, u"right"_s);
        QTRY_COMPARE_WITH_TIMEOUT(connected.size(), 1, kWait);
        QCOMPARE(connected[0][0].toByteArray(), netFolder(u"My NAS"_s));
        QCOMPARE(get(there(u"My NAS"_s, u"a.txt"_s)), QByteArray("from the server"));
        // The password is nowhere: neither as it is nor the way rclone hides it.
        const QByteArray config = get(at(u"config/rclone/rclone.conf"_s));
        QVERIFY(config.contains("[My NAS]"));
        QVERIFY(!config.contains("pass"));
        QVERIFY(!QFile::exists(QFile::decodeName(netFile(u"My NAS"_s, ".conf"))));
        QVERIFY(problem.isEmpty());
        // Again: it is there already.
        remotes_->connectTo(u"My NAS"_s);
        QCOMPARE(connected.size(), 2);
        // No second one of this name.
        remotes_->addServer(u"My NAS"_s, {u"sftp"_s, u"127.0.0.1"_s, {}}, {});
        QTRY_COMPARE(failed.size(), 1);
    }

    void wantsPassword() {
        QSignalSpy wanted(remotes_.get(), &Remotes::passwordWanted), connected(remotes_.get(), &Remotes::connected);
        remotes_->addServer(u"Dav"_s, {u"webdav"_s, u"http://127.0.0.1:%1"_s.arg(davPort_), u"me"_s}, {});
        QTRY_COMPARE_WITH_TIMEOUT(wanted.size(), 1, kWait);
        remotes_->connectTo(u"Dav"_s, u"right"_s);
        QTRY_COMPARE_WITH_TIMEOUT(connected.size(), 1, kWait);
        QCOMPARE(get(there(u"Dav"_s, u"folder/b.txt"_s)), QByteArray("inside"));
    }

    void nobodyThere() {
        QSignalSpy problem(remotes_.get(), &Remotes::problem);
        remotes_->addServer(u"Gone"_s, {u"webdav"_s, u"http://127.0.0.1:%1"_s.arg(freePort()), u"me"_s}, u"x"_s);
        QTRY_COMPARE_WITH_TIMEOUT(problem.size(), 1, kWait);
        QVERIFY2(problem[0][0].toString().contains("does not answer"_L1), qPrintable(problem[0][0].toString()));
        QTRY_VERIFY(find(u"Gone"_s) && !find(u"Gone"_s)->busy);
        remotes_->remove(u"Gone"_s);
        QTRY_VERIFY_WITH_TIMEOUT(!find(u"Gone"_s), kWait);
    }

    void signInGivenUp() {
        QSignalSpy failed(remotes_.get(), &Remotes::addFailed);
        remotes_->addCloud(u"Cloud"_s, u"drive"_s);
        QTRY_VERIFY_WITH_TIMEOUT(get(at(u"opened"_s)).contains("http") || !failed.isEmpty(), kWait);
        // rclone always listens at the same port, and another test may be there.
        if (!failed.isEmpty() && failed[0][0].toString().contains("Another sign-in"_L1)) QSKIP("the port is taken");
        QVERIFY(!find(u"Cloud"_s));
        remotes_->cancelAdd();
        QTRY_VERIFY_WITH_TIMEOUT(!get(at(u"config/rclone/rclone.conf"_s)).contains("[Cloud]"), kWait);
        QVERIFY(failed.isEmpty());
    }

    // FILER_ONEDRIVE_SAMPLE=copy of an rclone.conf with a signed in "OneDrive": the copy is changed.
    void mainDrive() {
        const QByteArray sample = qgetenv("FILER_ONEDRIVE_SAMPLE");
        if (sample.isEmpty()) QSKIP("only with an account");
        const QByteArray drive = get(QFile::decodeName(sample)).replace("drive_id = ", "drive_id = x");
        put(QFile::decodeName(sample), drive);
        qputenv("RCLONE_CONFIG", sample);
        int answer = -1;
        remotes_->takeMainDrive(u"OneDrive"_s, [&](bool ok) { answer = ok; });
        QTRY_VERIFY_WITH_TIMEOUT(answer >= 0, 60000);
        qunsetenv("RCLONE_CONFIG");
        QCOMPARE(answer, 1);
        QVERIFY(!get(QFile::decodeName(sample)).contains("drive_id = x"));
    }

    void files_data() {
        QTest::addColumn<QString>("server");
        QTest::newRow("ssh") << u"My NAS"_s;
        QTest::newRow("webdav") << u"Dav"_s;
    }
    void files() {
        QFETCH(QString, server);
        const QByteArray root = netFolder(server);
        const auto path = [&](const QString& n) { return bytes(there(server, n)); };
        const QByteArray big(6000000, 'x');
        QDir(at(u"local"_s)).removeRecursively();
        QVERIFY(QDir(tmp_.path()).mkpath(u"local/tree/deep"_s));
        put(at(u"local/one.bin"_s), big);
        put(at(u"local/tree/deep/Кот.txt"_s), "cat");
        put(at(u"local/tree/empty"_s), "");

        // Done means that the server has it.
        OpResult r = run({OpKind::Copy, {bytes(at(u"local/one.bin"_s)), bytes(at(u"local/tree"_s))}, root, {}});
        QVERIFY2(r.errors.isEmpty(), r.errors.isEmpty() ? "" : qPrintable(r.errors[0].text));
        QCOMPARE(get(served(u"one.bin"_s)), big);
        QCOMPARE(get(served(u"tree/deep/Кот.txt"_s)), QByteArray("cat"));
        QVERIFY(QFile::exists(served(u"tree/empty"_s)));

        // Replacing: no trash there, and nothing left over.
        put(at(u"local/one.bin"_s), "new");
        r = run({OpKind::Copy, {bytes(at(u"local/one.bin"_s))}, root, {}}, [](const Conflict&) { return Answer{Answer::Replace, false}; });
        QVERIFY(r.errors.isEmpty());
        QCOMPARE(get(served(u"one.bin"_s)), QByteArray("new"));

        // Given up, or taken over: the old one is still there.
        put(at(u"local/one.bin"_s), QByteArray(3000000, 'y'));
        {
            std::atomic_bool stop = false;
            OpProgress progress;
            r = runOp({OpKind::Copy, {bytes(at(u"local/one.bin"_s))}, root, {}},
                      {stop, progress, [](const Conflict&) { return Answer{Answer::Replace, false}; }, [&] { if (progress.bytes >= 3000000) stop = true; }});
            QVERIFY(r.cancelled && r.changes.isEmpty());
            QCOMPARE(get(QFile::decodeName(path(u"one.bin"_s))), QByteArray("new"));
        }

        // Folders that meet, with a file in the one that is there.
        QVERIFY(QDir(tmp_.path()).mkpath(u"local/more/tree/deep"_s));
        put(at(u"local/more/tree/deep/second.txt"_s), "2");
        r = run({OpKind::Move, {bytes(at(u"local/more/tree"_s))}, root, {}}, [](const Conflict&) { return Answer{Answer::Merge, false}; });
        QVERIFY(r.errors.isEmpty());
        QCOMPARE(get(served(u"tree/deep/second.txt"_s)), QByteArray("2"));
        QCOMPARE(get(served(u"tree/deep/Кот.txt"_s)), QByteArray("cat"));
        QVERIFY(!QFile::exists(at(u"local/more/tree"_s)));

        // Many at once are not waited for one by one.
        QList<QByteArray> many;
        for (int i = 0; i < 40; ++i) {
            put(at(u"local/n%1"_s.arg(i)), "n");
            many.append(bytes(at(u"local/n%1"_s.arg(i))));
        }
        QVERIFY(QDir(QFile::decodeName(root)).mkdir(u"many"_s));
        QElapsedTimer since;
        since.start();
        r = run({OpKind::Move, many, path(u"many"_s), {}});
        QVERIFY(r.errors.isEmpty());
        QCOMPARE(QDir(served(u"many"_s)).entryList(QDir::Files).size(), 40);
        QVERIFY(!QFile::exists(at(u"local/n0"_s)));
        qInfo("40 small files moved in %lld ms", since.elapsed());
        QVERIFY(run({OpKind::Delete, {path(u"many"_s)}, {}, {}}).errors.isEmpty());

        // Moving there and back.
        put(at(u"local/m.txt"_s), "moved");
        r = run({OpKind::Move, {bytes(at(u"local/m.txt"_s))}, root, {}});
        QVERIFY(r.errors.isEmpty());
        QCOMPARE(get(served(u"m.txt"_s)), QByteArray("moved"));
        QVERIFY(!QFile::exists(at(u"local/m.txt"_s)));
        QVERIFY(QDir(at(u"local"_s)).removeRecursively() && QDir().mkpath(at(u"local"_s)));
        r = run({OpKind::Move, {path(u"m.txt"_s), path(u"tree"_s)}, bytes(at(u"local"_s)), {}});
        QVERIFY2(r.errors.isEmpty(), r.errors.isEmpty() ? "" : qPrintable(r.errors[0].text));
        QCOMPARE(get(at(u"local/tree/deep/Кот.txt"_s)), QByteArray("cat"));
        QTRY_VERIFY(!QFile::exists(served(u"tree"_s)) && !QFile::exists(served(u"m.txt"_s)));

        // Renaming, a new folder, text, deleting.
        r = run({OpKind::Rename, {path(u"one.bin"_s)}, "two.bin", {}});
        QVERIFY(r.errors.isEmpty());
        r = run({OpKind::Rename, {path(u"two.bin"_s)}, "a.txt", {}});
        QCOMPARE(r.errors.size(), 1);
        r = run({OpKind::NewFolder, {}, path(u"made"_s), {}});
        QVERIFY(r.errors.isEmpty());
        QTRY_VERIFY(QFile::exists(served(u"two.bin"_s)) && QFile::exists(served(u"made"_s)));
        const TextFile text = readTextFile(path(u"two.bin"_s));
        QVERIFY(text.error.isEmpty());
        QCOMPARE(saveTextFile(path(u"two.bin"_s), text, u"edited"_s, {}).how, Saved::Done);
        QTRY_COMPARE_WITH_TIMEOUT(get(served(u"two.bin"_s)), QByteArray("edited"), kWait);
        r = run({OpKind::Trash, {path(u"two.bin"_s)}, {}, {}});
        QCOMPARE(r.errors.size(), 1);
        r = run({OpKind::Delete, {path(u"two.bin"_s), path(u"made"_s)}, {}, {}});
        QVERIFY(r.errors.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(QDir(at(u"served"_s)).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot), QStringList({u"a.txt"_s, u"folder"_s}), kWait);

        // Folders are not counted: each would be a question to the server.
        std::atomic_bool stop = false;
        QVERIFY(!folderTotals(root, stop));
    }

    // Somebody else changed the server: asking again shows it.
    void readAgain() {
        const QString folder = there(u"My NAS"_s, u"folder"_s);
        QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 1);
        put(served(u"folder/later.txt"_s), "x");
        forgetListing(bytes(folder));
        QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 2);
        QVERIFY(QFile::remove(served(u"folder/later.txt"_s)));
        forgetListing(bytes(folder));
    }

    // The server stops answering in the middle of a move: the original stays.
    void originalStays() {
        put(at(u"local/precious.txt"_s), "precious");
        ::kill(pid_t(dav_.processId()), SIGSTOP);
        std::atomic_bool stop = false;
        OpProgress progress;
        const OpRequest request{OpKind::Move, {bytes(at(u"local/precious.txt"_s))}, netFolder(u"Dav"_s), {}};
        const auto job = QtConcurrent::run([&] { return runOp(request, {stop, progress, {}, {}}); });
        QTest::qWait(3000);
        QVERIFY(!job.isFinished());
        QCOMPARE(get(at(u"local/precious.txt"_s)), QByteArray("precious"));
        stop = true;
        ::kill(pid_t(dav_.processId()), SIGCONT);
        QTRY_VERIFY_WITH_TIMEOUT(job.isFinished(), kWait);
        QVERIFY(job.result().cancelled);
        QCOMPARE(get(at(u"local/precious.txt"_s)), QByteArray("precious"));
        QTRY_COMPARE_WITH_TIMEOUT(QDir(at(u"served"_s)).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot), QStringList({u"a.txt"_s, u"folder"_s}), kWait);
    }

    // rclone dies with something unsent: the mount goes away by itself, and the file arrives after connecting again.
    void sentAfterCrash() {
        QSignalSpy leaving(remotes_.get(), &Remotes::leaving), connected(remotes_.get(), &Remotes::connected);
        QFile late(there(u"My NAS"_s, u"late.txt"_s));
        QVERIFY(late.open(QIODevice::WriteOnly));
        late.write("late");
        ::kill(pid_t(ssh_.processId()), SIGSTOP);
        late.close();
        QTRY_COMPARE(unsent(netFolder(u"My NAS"_s))->files, 1);
        QCOMPARE(QProcess::execute(u"pkill"_s, {u"-9"_s, u"-f"_s, u"rclone.*mount My NAS: "_s + QRegularExpression::escape(tmp_.path())}), 0);
        ::kill(pid_t(ssh_.processId()), SIGCONT);
        remotes_->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!leaving.isEmpty(), kWait);
        QTRY_VERIFY_WITH_TIMEOUT(find(u"My NAS"_s)->folder.isEmpty(), kWait);
        QVERIFY(!QFile::exists(served(u"late.txt"_s)));
        remotes_->connectTo(u"My NAS"_s, u"right"_s);
        QTRY_COMPARE_WITH_TIMEOUT(connected.size(), 1, kWait);
        QTRY_COMPARE_WITH_TIMEOUT(get(served(u"late.txt"_s)), QByteArray("late"), kWait);
        QVERIFY(QFile::remove(served(u"late.txt"_s)));
    }

    // Disconnecting waits for what is not sent, and for programs that use it.
    void disconnecting() {
        QSignalSpy gone(remotes_.get(), &Remotes::disconnected), problem(remotes_.get(), &Remotes::problem);
        QFile open(there(u"Dav"_s, u"a.txt"_s));
        QVERIFY(open.open(QIODevice::ReadOnly));
        remotes_->disconnectFrom(u"Dav"_s);
        QTRY_COMPARE_WITH_TIMEOUT(problem.size(), 1, kWait);
        QVERIFY(problem[0][0].toString().contains("in use"_L1));
        open.close();
        put(there(u"Dav"_s, u"last.txt"_s), "last");
        QTRY_VERIFY(!find(u"Dav"_s)->busy);
        remotes_->remove(u"Dav"_s);  // not while it is connected
        QCOMPARE(problem.size(), 2);
        remotes_->disconnectFrom(u"Dav"_s);
        QTRY_COMPARE_WITH_TIMEOUT(gone.size(), 1, kWait);
        QCOMPARE(get(served(u"last.txt"_s)), QByteArray("last"));
        QVERIFY(mountsBelow(netFolder(u"Dav"_s)).isEmpty());
        QVERIFY(find(u"Dav"_s)->folder.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestRemotes)
#include "tst_remotes.moc"
