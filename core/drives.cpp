#include "core/drives.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <limits>

#include "core/entry.h"

using namespace Qt::StringLiterals;

namespace core {

constexpr int kSettleMs = 80;       // one plugged in stick is a burst of signals
constexpr int kBusyRetryMs = 400;   // our own previews and counters let go a moment later
constexpr int kBusyRetries = 5;
constexpr int kInsideMs = 200;
constexpr int kInsideTries = 15;
constexpr int kNoTimeout = std::numeric_limits<int>::max();  // a password may be asked, or gigabytes written out

static const QString kService = u"org.freedesktop.UDisks2"_s;
static const QString kRoot = u"/org/freedesktop/UDisks2"_s;
static const QString kManager = u"org.freedesktop.DBus.ObjectManager"_s;
static const QString kBlock = u"org.freedesktop.UDisks2.Block"_s;
static const QString kFilesystem = u"org.freedesktop.UDisks2.Filesystem"_s;
static const QString kEncrypted = u"org.freedesktop.UDisks2.Encrypted"_s;
static const QString kPartition = u"org.freedesktop.UDisks2.Partition"_s;
static const QString kDrive = u"org.freedesktop.UDisks2.Drive"_s;
static const QString kLoop = u"org.freedesktop.UDisks2.Loop"_s;

// Paths come as bytes with a zero at the end.
static QByteArray bytes(QByteArray b) {
    while (b.endsWith('\0')) b.chop(1);
    return b;
}

static QString pathOf(const QVariantMap& map, const QString& key) { return map.value(key).value<QDBusObjectPath>().path(); }

static QList<QByteArray> mountPoints(const DBusInterfaces& object) {
    QList<QByteArray> out;
    const QVariant v = object.value(kFilesystem).value(u"MountPoints"_s);
    const auto list = v.metaType() == QMetaType::fromType<QDBusArgument>() ? qdbus_cast<QByteArrayList>(v) : v.value<QByteArrayList>();
    for (const QByteArray& b : list) out.append(bytes(b));
    return out;
}

// The physical device behind a block device, also through encryption.
static QString driveOf(const DBusObjects& objects, const DBusInterfaces& object) {
    const QVariantMap block = object.value(kBlock);
    const QString backing = pathOf(block, u"CryptoBackingDevice"_s);
    const QString own = pathOf(block, u"Drive"_s);
    if (own.size() <= 1 && backing.size() > 1) return pathOf(objects.value(QDBusObjectPath(backing)).value(kBlock), u"Drive"_s);
    return own;
}

static bool isBelow(const QByteArray& path, const char* dir) {
    return path == dir || path.startsWith(QByteArray(dir) + '/');
}

QList<Drive> readDrives(const DBusObjects& objects) {
    QList<Drive> out;
    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        const DBusInterfaces& object = *it;
        const QVariantMap block = object.value(kBlock);
        if (block.isEmpty() || block.value(u"HintIgnore"_s).toBool()) continue;
        const bool locked = object.contains(kEncrypted) && pathOf(object.value(kEncrypted), u"CleartextDevice"_s).size() <= 1;
        if (!object.contains(kFilesystem) && !locked) continue;

        // Partitions that belong to the firmware or to Windows recovery.
        const QString type = object.value(kPartition).value(u"Type"_s).toString().toLower();
        if (type == "c12a7328-f81f-11d2-ba4b-00a0c93ec93b"_L1 || type == "de94bba4-06d1-4d40-a16a-bfd50179d6ac"_L1) continue;
        const QList<QByteArray> mounts = mountPoints(object);
        const bool root = mounts.contains("/");
        const bool inner = !root && std::any_of(mounts.begin(), mounts.end(), [](const QByteArray& m) {
            for (const char* d : {"/boot", "/efi", "/usr", "/var", "/home", "/tmp", "/nix"})
                if (isBelow(m, d)) return true;
            return false;
        });
        if (inner) continue;

        const QVariantMap drive = objects.value(QDBusObjectPath(driveOf(objects, object))).value(kDrive);
        const QString bus = drive.value(u"ConnectionBus"_s).toString();
        Drive d;
        d.id = it.key().path();
        d.locked = locked;
        d.mountPoint = root ? QByteArray("/") : mounts.value(0);
        d.external = drive.value(u"Removable"_s).toBool() || bus == "usb"_L1 || bus == "sdio"_L1;
        const bool canLeave = drive.value(u"Ejectable"_s).toBool() || drive.value(u"CanPowerOff"_s).toBool();
        // A disk inside the computer can only be unmounted, and only if someone mounted it by hand.
        d.ejectable = !root && ((d.external && (canLeave || !mounts.isEmpty())) || isBelow(d.mountPoint, "/run/media") ||
                                (!mounts.isEmpty() && !block.value(u"HintSystem"_s).toBool()));
        d.title = displayName(block.value(u"HintName"_s).toString().toUtf8());
        if (d.title.isEmpty()) d.title = displayName(block.value(u"IdLabel"_s).toString().toUtf8());
        if (d.title.isEmpty() && root) d.title = QCoreApplication::translate("core", "System");
        if (d.title.isEmpty())
            d.title = QCoreApplication::translate("core", "%1 Disk").arg(formatSize(block.value(u"Size"_s).toLongLong()));
        out.append(d);
    }
    // The system comes first.
    std::stable_sort(out.begin(), out.end(), [](const Drive& a, const Drive& b) { return a.mountPoint == "/" && b.mountPoint != "/"; });
    return out;
}

Drives::Drives(const QDBusConnection& bus, QObject* parent) : QObject(parent), bus_(bus) {
    qDBusRegisterMetaType<DBusInterfaces>();
    qDBusRegisterMetaType<DBusObjects>();
    refreshTimer_.setSingleShot(true);
    refreshTimer_.setInterval(kSettleMs);
    connect(&refreshTimer_, &QTimer::timeout, this, [this] { refresh(); });
    if (!bus_.isConnected()) return;
    bus_.connect(kService, kRoot, kManager, u"InterfacesAdded"_s, this, SLOT(refreshSoon()));
    bus_.connect(kService, kRoot, kManager, u"InterfacesRemoved"_s, this, SLOT(refreshSoon()));
    // An empty path: the properties of any disk.
    bus_.connect(kService, QString(), u"org.freedesktop.DBus.Properties"_s, u"PropertiesChanged"_s, this, SLOT(refreshSoon()));
    auto* watcher = new QDBusServiceWatcher(kService, bus_, QDBusServiceWatcher::WatchForRegistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &Drives::refreshSoon);
    refresh();
}

void Drives::refreshSoon() {
    if (!refreshTimer_.isActive()) refreshTimer_.start();
}

void Drives::refresh(const std::function<void()>& then) {
    const auto m = QDBusMessage::createMethodCall(kService, kRoot, kManager, u"GetManagedObjects"_s);
    auto* w = new QDBusPendingCallWatcher(bus_.asyncCall(m), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w, then] {
        w->deleteLater();
        const QDBusPendingReply<DBusObjects> reply = *w;
        if (reply.isValid()) apply(reply.value());
        if (then) then();
    });
}

void Drives::apply(const DBusObjects& objects) {
    objects_ = objects;
    QList<Drive> next = readDrives(objects);
    for (Drive& d : next) d.busy = busy_.contains(d.id);
    if (next == list_) return;
    const QList<Drive> before = std::exchange(list_, next);
    emit changed();
    // Unmounted by someone else, or pulled out.
    for (const Drive& d : before) {
        const auto same = [&](const Drive& n) { return n.mountPoint == d.mountPoint; };
        if (!d.mountPoint.isEmpty() && std::none_of(next.begin(), next.end(), same)) emit leaving(d.mountPoint);
    }
}

const Drive* Drives::find(const QString& id) const {
    for (const Drive& d : list_)
        if (d.id == id) return &d;
    return nullptr;
}

void Drives::setBusy(const QString& id, bool on) {
    if (on) busy_.insert(id);
    else busy_.remove(id);
    for (Drive& d : list_)
        if (d.id == id && d.busy != on) {
            d.busy = on;
            emit changed();
            return;
        }
}

void Drives::call(const Step& step, const std::function<void(const QDBusMessage&)>& done,
                  const QVariantList& first) {
    auto m = QDBusMessage::createMethodCall(kService, step.path, step.interface, step.method);
    for (const QVariant& v : first) m << v;
    m << QVariantMap();
    m.setInteractiveAuthorizationAllowed(true);
    auto* w = new QDBusPendingCallWatcher(bus_.asyncCall(m, kNoTimeout), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [w, done] {
        w->deleteLater();
        done(w->reply());
    });
}

void Drives::mount(const QString& id) {
    const Drive* d = find(id);
    if (!d || d->busy) return;
    if (!d->mountPoint.isEmpty()) return emit mounted(d->mountPoint);
    if (d->locked) return emit passwordWanted(id, d->title);
    const QString title = d->title;
    setBusy(id, true);
    call({id, kFilesystem, u"Mount"_s}, [this, id, title](const QDBusMessage& r) {
        const QString error = r.type() == QDBusMessage::ErrorMessage ? r.errorName() : QString();
        const QString why = r.errorMessage();
        // Udiskie may have been faster: then the disk simply has a mount point now.
        refresh([this, id, title, error, why] {
            setBusy(id, false);
            const Drive* now = find(id);
            if (now && !now->mountPoint.isEmpty()) emit mounted(now->mountPoint);
            else if (!error.endsWith("NotAuthorizedDismissed"_L1)) emit problem(tr("“%1” could not be mounted: %2").arg(title, why));
        });
    });
}

void Drives::unlock(const QString& id, const QString& password) {
    const Drive* d = find(id);
    if (!d || d->busy) return;
    if (!d->locked) return mount(id);
    const QString title = d->title;
    setBusy(id, true);
    call({id, kEncrypted, u"Unlock"_s}, [this, id, title](const QDBusMessage& r) {
        if (r.type() != QDBusMessage::ErrorMessage) return mountInside(id, r.arguments().value(0).value<QDBusObjectPath>().path(), title, 0);
        // Udiskie may have asked as well, and been answered first.
        refresh([this, id, title, error = r.errorName()] {
            setBusy(id, false);
            const QString inside = pathOf(objects_.value(QDBusObjectPath(id)).value(kEncrypted), u"CleartextDevice"_s);
            if (inside.size() > 1) return mountInside(id, inside, title, 0);
            // The service does not tell a wrong password from other failures.
            const bool cancelled = error.endsWith("NotAuthorizedDismissed"_L1);
            emit passwordRefused(id, cancelled ? QString() : tr("The disk did not open. Check the password"));
        });
    }, {password});
}

// What is inside needs a moment to be recognised.
void Drives::mountInside(const QString& locked, const QString& inside, const QString& title, int attempt) {
    refresh([this, locked, inside, title, attempt] {
        if (find(inside)) {
            setBusy(locked, false);
            return mount(inside);
        }
        if (attempt >= kInsideTries) {
            setBusy(locked, false);
            return emit problem(tr("“%1” is unlocked, but there is nothing in it that can be shown").arg(title));
        }
        QTimer::singleShot(kInsideMs, this, [=, this] { mountInside(locked, inside, title, attempt + 1); });
    });
}

void Drives::eject(const QString& id) {
    const Drive* d = find(id);
    if (!d || d->busy || !d->ejectable) return;
    const QString drivePath = driveOf(objects_, objects_.value(QDBusObjectPath(id)));
    const QVariantMap drive = objects_.value(QDBusObjectPath(drivePath)).value(kDrive);
    const bool whole = d->external && !drive.isEmpty();  // a stick leaves with all of its partitions
    QList<Step> unmount, lock, last;
    QList<QByteArray> gone;
    for (auto it = objects_.cbegin(); it != objects_.cend(); ++it) {
        const QString path = it.key().path();
        if (path != id && !(whole && driveOf(objects_, *it) == drivePath)) continue;
        for (const QByteArray& m : mountPoints(*it)) {
            unmount.append({path, kFilesystem, u"Unmount"_s});
            gone.append(m);
        }
        const QString backing = pathOf(it->value(kBlock), u"CryptoBackingDevice"_s);
        if (backing.size() > 1) lock.append({backing, kEncrypted, u"Lock"_s});
        if (it->contains(kLoop) && !it->value(kLoop).value(u"Autoclear"_s).toBool()) last.append({path, kLoop, u"Delete"_s});
    }
    if (whole) {
        // A card reader stays, only its card goes; switching it off would last until the next boot.
        if (drive.value(u"MediaRemovable"_s).toBool() && drive.value(u"Ejectable"_s).toBool()) last.append({drivePath, kDrive, u"Eject"_s});
        else if (drive.value(u"CanPowerOff"_s).toBool()) last.append({drivePath, kDrive, u"PowerOff"_s});
    }
    const QString title = d->title;
    setBusy(id, true);
    for (const QByteArray& m : gone) emit leaving(m);
    run(id, title, unmount + lock + last, 0);
}

void Drives::run(const QString& id, const QString& title, QList<Step> steps, int attempt) {
    if (steps.isEmpty()) {
        refresh([this, id, title] {
            setBusy(id, false);
            emit ejected(title);
        });
        return;
    }
    call(steps.first(), [this, id, title, steps, attempt](const QDBusMessage& r) mutable {
        const QString error = r.type() == QDBusMessage::ErrorMessage ? r.errorName() : QString();
        if (error.isEmpty() || error.endsWith(".NotMounted"_L1)) {
            steps.removeFirst();
            return run(id, title, steps, 0);
        }
        if (error.endsWith(".DeviceBusy"_L1) && attempt < kBusyRetries) {
            QTimer::singleShot(kBusyRetryMs, this, [this, id, title, steps, attempt] { run(id, title, steps, attempt + 1); });
            return;
        }
        refresh([this, id, title, error, why = r.errorMessage()] {
            setBusy(id, false);
            if (error.endsWith("NotAuthorizedDismissed"_L1)) return;
            emit problem(error.endsWith(".DeviceBusy"_L1) ? tr("“%1” is in use by another program. Do not pull it out yet").arg(title)
                                                         : tr("“%1” could not be ejected: %2").arg(title, why));
        });
    });
}

}  // namespace core
