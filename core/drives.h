// Disks known to udisks2: shows them, mounts them and makes them safe to pull
// out. Follows its signals, so whatever udiskie does shows up here as well.
#pragma once

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantMap>
#include <functional>

namespace core {

using DBusInterfaces = QMap<QString, QVariantMap>;
using DBusObjects = QMap<QDBusObjectPath, DBusInterfaces>;

struct Drive {
    QString id;  // object path of the block device
    QString title;
    QByteArray mountPoint;  // empty: not mounted
    bool external = false;
    bool ejectable = false;
    bool locked = false;  // encrypted and closed
    bool busy = false;    // being mounted or ejected
    bool operator==(const Drive&) const = default;
};

// What people should see, in the order of the device names.
QList<Drive> readDrives(const DBusObjects& objects);

class Drives : public QObject {
    Q_OBJECT

public:
    explicit Drives(const QDBusConnection& bus, QObject* parent = nullptr);

    const QList<Drive>& list() const { return list_; }
    void mount(const QString& id);  // answers with mounted() or problem()
    void unlock(const QString& id, const QString& password);  // and mount it
    // Unmounts everything on the same device and lets it go.
    void eject(const QString& id);

signals:
    void changed();
    void mounted(const QByteArray& path);
    void passwordWanted(const QString& id, const QString& title);
    void passwordRefused(const QString& id, const QString& text);
    void leaving(const QByteArray& path);  // let go of everything below: it is about to vanish or already has
    void ejected(const QString& title);
    void problem(const QString& text);

private slots:
    void refreshSoon();

private:
    struct Step {
        QString path, interface, method;
    };
    void refresh(const std::function<void()>& then = {});
    void apply(const DBusObjects& objects);
    void setBusy(const QString& id, bool on);
    void call(const Step& step, const std::function<void(const QDBusMessage&)>& done, const QVariantList& first = {});
    void mountInside(const QString& locked, const QString& inside, const QString& title, int attempt);
    void run(const QString& id, const QString& title, QList<Step> steps, int attempt);
    const Drive* find(const QString& id) const;

    QDBusConnection bus_;
    DBusObjects objects_;
    QList<Drive> list_;
    QSet<QString> busy_;
    QTimer refreshTimer_;
};

}  // namespace core
Q_DECLARE_METATYPE(core::DBusInterfaces)
Q_DECLARE_METATYPE(core::DBusObjects)
