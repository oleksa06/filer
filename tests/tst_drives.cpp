// Talks to a made-up udisks2 on a bus of its own; real disks are never touched.
#include <QDBusMetaType>
#include <QDBusVirtualObject>
#include <QProcess>
#include <QSignalSpy>
#include <QTest>

#include "core/drives.h"

using namespace core;
using namespace Qt::StringLiterals;

static const QString kBase = u"/org/freedesktop/UDisks2/"_s;
static QString iface(const char* name) { return u"org.freedesktop.UDisks2."_s + QLatin1String(name); }
static QVariant path(const QString& p) { return QVariant::fromValue(QDBusObjectPath(p)); }

class FakeUdisks : public QDBusVirtualObject {
public:
    using QDBusVirtualObject::QDBusVirtualObject;
    DBusObjects objects;
    QStringList calls;
    QHash<QString, QStringList> errors;  // by method, one per call

    void addDrive(const QString& name, const QVariantMap& props) { objects[QDBusObjectPath(kBase + u"drives/"_s + name)][iface("Drive")] = props; }
    void addBlock(const QString& name, const QString& drive, const QString& label, const QList<QByteArray>& mounts, bool system = false) {
        DBusInterfaces& o = objects[block(name)];
        o[iface("Block")] = {{u"Drive"_s, path(drive.isEmpty() ? u"/"_s : kBase + u"drives/"_s + drive)},
                             {u"IdLabel"_s, label}, {u"Size"_s, quint64(16000000000)}, {u"HintSystem"_s, system},
                             {u"HintIgnore"_s, false}, {u"CryptoBackingDevice"_s, path(u"/"_s)}};
        setMounts(name, mounts);
    }
    void setMounts(const QString& name, const QList<QByteArray>& mounts) {
        QByteArrayList raw;
        for (const QByteArray& m : mounts) raw << m + '\0';
        objects[block(name)][iface("Filesystem")] = {{u"MountPoints"_s, QVariant::fromValue(raw)}};
    }
    static QDBusObjectPath block(const QString& name) { return QDBusObjectPath(kBase + u"block_devices/"_s + name); }
    void announce(QDBusConnection bus, const QString& name) {
        auto m = QDBusMessage::createSignal(block(name).path(), u"org.freedesktop.DBus.Properties"_s, u"PropertiesChanged"_s);
        m << iface("Filesystem") << QVariantMap() << QStringList{u"MountPoints"_s};
        bus.send(m);
    }

    QString introspect(const QString&) const override { return {}; }
    bool handleMessage(const QDBusMessage& m, const QDBusConnection& bus) override {
        if (m.member() == "GetManagedObjects"_L1) return bus.send(m.createReply(QVariant::fromValue(objects)));
        const QString name = m.path().section(u'/', -1);
        calls << m.member() + u' ' + name;
        if (QStringList& e = errors[m.member()]; !e.isEmpty())
            if (const QString error = e.takeFirst(); !error.isEmpty())
                return bus.send(m.createErrorReply(u"org.freedesktop.UDisks2.Error."_s + error, u"no luck"_s));
        QVariantList answer;
        if (m.member() == "Mount"_L1) {
            setMounts(name, {"/run/media/me/" + name.toUtf8()});
            answer << QString(u"/run/media/me/"_s + name);
        }
        if (m.member() == "Unlock"_L1) {
            if (m.arguments()[0].toString() != u"пароль 1"_s) return bus.send(m.createErrorReply(u"org.freedesktop.UDisks2.Error.Failed"_s, u"no"_s));
            const QString outer = m.path();
            QTimer::singleShot(300, this, [this, outer] {
                addBlock(u"dm_2d0"_s, {}, u"Inside"_s, {});
                objects[block(u"dm_2d0"_s)][iface("Block")][u"CryptoBackingDevice"_s] = path(outer);
                objects[QDBusObjectPath(outer)][iface("Encrypted")][u"CleartextDevice"_s] = path(block(u"dm_2d0"_s).path());
            });
            answer << path(block(u"dm_2d0"_s).path());
        }
        if (m.member() == "Unmount"_L1) setMounts(name, {});
        return bus.send(m.createReply(answer));
    }
};

class TestDrives : public QObject {
    Q_OBJECT
    QProcess daemon_;
    std::unique_ptr<FakeUdisks> fake_;
    std::unique_ptr<Drives> drives_;

    const Drive* find(const QString& name) {
        for (const Drive& d : drives_->list())
            if (d.id.endsWith(u'/' + name)) return &d;
        return nullptr;
    }
    static QDBusConnection server() { return QDBusConnection(u"server"_s); }

private slots:
    void initTestCase() {
        qDBusRegisterMetaType<QByteArrayList>();
        qDBusRegisterMetaType<DBusInterfaces>();
        qDBusRegisterMetaType<DBusObjects>();
        daemon_.start(u"dbus-daemon"_s, {u"--session"_s, u"--nofork"_s, u"--print-address=1"_s});
        QVERIFY(daemon_.waitForReadyRead(5000));
        const QString address = QString::fromLatin1(daemon_.readLine().trimmed());
        QVERIFY(QDBusConnection::connectToBus(address, u"server"_s).isConnected());
        QVERIFY(QDBusConnection::connectToBus(address, u"client"_s).isConnected());
        QVERIFY(server().registerService(u"org.freedesktop.UDisks2"_s));
    }
    void cleanupTestCase() {
        QDBusConnection::disconnectFromBus(u"client"_s);
        QDBusConnection::disconnectFromBus(u"server"_s);
        daemon_.kill();
        daemon_.waitForFinished();
    }
    void init() {
        fake_ = std::make_unique<FakeUdisks>();
        fake_->addDrive(u"inner"_s, {{u"Removable"_s, false}, {u"ConnectionBus"_s, QString()}});
        fake_->addDrive(u"stick"_s, {{u"Removable"_s, true}, {u"ConnectionBus"_s, u"usb"_s}, {u"MediaRemovable"_s, true},
                                     {u"Ejectable"_s, true}, {u"CanPowerOff"_s, true}});
        fake_->addDrive(u"case"_s, {{u"Removable"_s, true}, {u"ConnectionBus"_s, u"usb"_s}, {u"CanPowerOff"_s, true}});
        fake_->addBlock(u"nvme0n1p1"_s, u"inner"_s, {}, {"/boot"}, true);
        fake_->addBlock(u"nvme0n1p2"_s, u"inner"_s, {}, {"/"}, true);
        fake_->addBlock(u"nvme0n1p3"_s, u"inner"_s, u"Windows"_s, {}, true);
        fake_->addBlock(u"nvme0n1p4"_s, u"inner"_s, u"EFI"_s, {}, true);
        fake_->objects[FakeUdisks::block(u"nvme0n1p4"_s)][iface("Partition")] = {{u"Type"_s, u"C12A7328-F81F-11D2-BA4B-00A0C93EC93B"_s}};
        fake_->addBlock(u"sda1"_s, u"stick"_s, u"KINGSTON"_s, {"/run/media/me/KINGSTON"});
        fake_->addBlock(u"sda2"_s, u"stick"_s, {}, {});
        fake_->addBlock(u"sdb1"_s, u"case"_s, u"Backup"_s, {});
        QVERIFY(server().registerVirtualObject(u"/org/freedesktop/UDisks2"_s, fake_.get(), QDBusConnection::SubPath));
        drives_ = std::make_unique<Drives>(QDBusConnection(u"client"_s));
        QTRY_VERIFY(!drives_->list().isEmpty());
    }
    void cleanup() {
        drives_.reset();
        server().unregisterObject(u"/org/freedesktop/UDisks2"_s, QDBusConnection::UnregisterTree);
        fake_.reset();
    }

    void list() {
        QStringList titles;
        for (const Drive& d : drives_->list()) titles << d.title;
        QCOMPARE(titles, (QStringList{u"System"_s, u"Windows"_s, u"KINGSTON"_s, u"16.0 GB Disk"_s, u"Backup"_s}));
        QVERIFY(!find(u"nvme0n1p2"_s)->ejectable && !find(u"nvme0n1p3"_s)->ejectable);
        QVERIFY(find(u"sda1"_s)->ejectable && find(u"sda1"_s)->external);
        QCOMPARE(find(u"sda1"_s)->mountPoint, QByteArray("/run/media/me/KINGSTON"));
    }

    void mounting() {
        QSignalSpy mounted(drives_.get(), &Drives::mounted), problem(drives_.get(), &Drives::problem);
        drives_->mount(find(u"sda1"_s)->id);  // udiskie did it already: nothing to call
        QCOMPARE(mounted.size(), 1);
        QVERIFY(fake_->calls.isEmpty());
        drives_->mount(find(u"sdb1"_s)->id);
        QVERIFY(find(u"sdb1"_s)->busy);
        drives_->mount(find(u"sdb1"_s)->id);  // an impatient second click
        QTRY_COMPARE(mounted.size(), 2);
        QCOMPARE(mounted[1][0].toByteArray(), QByteArray("/run/media/me/sdb1"));
        QCOMPARE(fake_->calls, QStringList{u"Mount sdb1"_s});
        QVERIFY(!find(u"sdb1"_s)->busy);
        // Udiskie wins the race.
        fake_->errors[u"Mount"_s] = {u"AlreadyMounted"_s};
        const QString id = find(u"sda2"_s)->id;
        drives_->mount(id);
        fake_->setMounts(u"sda2"_s, {"/run/media/me/two"});
        QTRY_COMPARE(mounted.size(), 3);
        QCOMPARE(problem.size(), 0);
        // Refused; closing the password window is no news.
        fake_->errors[u"Mount"_s] = {u"Failed"_s, u"NotAuthorizedDismissed"_s};
        drives_->mount(find(u"nvme0n1p3"_s)->id);
        QTRY_COMPARE(problem.size(), 1);
        QVERIFY(problem[0][0].toString().contains(u"no luck"_s));
        drives_->mount(find(u"nvme0n1p3"_s)->id);
        QTRY_VERIFY(!find(u"nvme0n1p3"_s)->busy);
        QCOMPARE(problem.size(), 1);
    }

    void ejecting() {
        fake_->setMounts(u"sda2"_s, {"/run/media/me/two"});
        fake_->announce(server(), u"sda2"_s);
        QTRY_VERIFY(!find(u"sda2"_s)->mountPoint.isEmpty());
        QSignalSpy leaving(drives_.get(), &Drives::leaving), ejected(drives_.get(), &Drives::ejected);
        fake_->errors[u"Unmount"_s] = {u"DeviceBusy"_s, u"NotMounted"_s};
        drives_->eject(find(u"sda1"_s)->id);
        QCOMPARE(leaving.size(), 2);  // before anything is unmounted
        QTRY_COMPARE(ejected.size(), 1);
        // Both partitions; the reader itself is not switched off.
        QCOMPARE(fake_->calls, (QStringList{u"Unmount sda1"_s, u"Unmount sda1"_s, u"Unmount sda2"_s, u"Eject stick"_s}));
        fake_->calls.clear();
        drives_->eject(find(u"sdb1"_s)->id);
        QTRY_COMPARE(ejected.size(), 2);
        QCOMPARE(fake_->calls, QStringList{u"PowerOff case"_s});
    }

    void ejectingFails() {
        QSignalSpy ejected(drives_.get(), &Drives::ejected), problem(drives_.get(), &Drives::problem);
        fake_->errors[u"Unmount"_s] = QStringList(20, u"DeviceBusy"_s);
        drives_->eject(find(u"sda1"_s)->id);
        QTRY_COMPARE_WITH_TIMEOUT(problem.size(), 1, 8000);
        QCOMPARE(ejected.size(), 0);
        QVERIFY(!fake_->calls.contains(u"Eject stick"_s));  // never let go of a disk that is in use
        QVERIFY(!find(u"sda1"_s)->busy);
    }

    void encrypted() {
        const auto outer = FakeUdisks::block(u"sdc1"_s), inner = FakeUdisks::block(u"dm_2d0"_s);
        fake_->addBlock(u"sdc1"_s, u"case"_s, u"Vault"_s, {});
        fake_->objects[outer].remove(iface("Filesystem"));
        fake_->objects[outer][iface("Encrypted")] = {{u"CleartextDevice"_s, path(u"/"_s)}};
        fake_->announce(server(), u"sdb1"_s);
        QTRY_VERIFY(find(u"sdc1"_s));
        QVERIFY(find(u"sdc1"_s)->locked);
        QSignalSpy wanted(drives_.get(), &Drives::passwordWanted), refused(drives_.get(), &Drives::passwordRefused);
        QSignalSpy mounted(drives_.get(), &Drives::mounted), ejected(drives_.get(), &Drives::ejected);
        drives_->mount(outer.path());
        QCOMPARE(wanted.size(), 1);
        QVERIFY(fake_->calls.isEmpty());
        drives_->unlock(outer.path(), u"wrong"_s);
        QTRY_COMPARE(refused.size(), 1);
        QVERIFY(!find(u"sdc1"_s)->busy);
        // The right one: what is inside turns up a little later, is mounted and takes the place of the shell.
        drives_->unlock(outer.path(), u"пароль 1"_s);
        QTRY_COMPARE(mounted.size(), 1);
        QCOMPARE(mounted[0][0].toByteArray(), QByteArray("/run/media/me/dm_2d0"));
        QCOMPARE(fake_->calls, (QStringList{u"Unlock sdc1"_s, u"Unlock sdc1"_s, u"Mount dm_2d0"_s}));
        fake_->calls.clear();
        QTRY_VERIFY(find(u"dm_2d0"_s) && !find(u"dm_2d0"_s)->mountPoint.isEmpty());
        QVERIFY(!find(u"sdc1"_s));
        drives_->eject(inner.path());
        QTRY_COMPARE(ejected.size(), 1);
        QCOMPARE(fake_->calls, (QStringList{u"Unmount dm_2d0"_s, u"Lock sdc1"_s, u"PowerOff case"_s}));
    }

    void pulledOut() {
        QSignalSpy leaving(drives_.get(), &Drives::leaving);
        fake_->objects.remove(FakeUdisks::block(u"sda1"_s));
        fake_->announce(server(), u"sda2"_s);
        QTRY_COMPARE(leaving.size(), 1);
        QCOMPARE(leaving[0][0].toByteArray(), QByteArray("/run/media/me/KINGSTON"));
        QVERIFY(!find(u"sda1"_s));
    }

    void noBus() {
        Drives d(QDBusConnection(u"nothing"_s));
        QTest::qWait(50);
        QVERIFY(d.list().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestDrives)
#include "tst_drives.moc"
