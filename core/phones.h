// iPhones on a cable, through the programs of libimobiledevice: idevice_id finds
// them, ifuse mounts what they give away, which is mostly photos and videos.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QSocketNotifier>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <memory>

namespace core {

struct Phone {
    QString id;
    QString name;
    QByteArray folder;  // empty: not mounted
    bool busy = false;
    bool operator==(const Phone&) const = default;
};

class Phones : public QObject {
    Q_OBJECT

public:
    explicit Phones(QObject* parent = nullptr);
    ~Phones() override;

    const QList<Phone>& list() const { return list_; }
    void mount(const QString& id);  // answers with mounted() or problem()
    void eject(const QString& id);

signals:
    void changed();
    void mounted(const QByteArray& folder);
    void leaving(const QByteArray& folder);
    void ejected(const QString& name);
    void problem(const QString& text);

private:
    using Done = std::function<void(int code, const QByteArray& out, const QByteArray& said)>;
    void run(const QString& program, const QStringList& args, const Done& done);
    void look();
    void found(const QStringList& ids);
    void unmount(const QString& id, int attempt);
    void setBusy(const QString& id, bool on);
    Phone* find(const QString& id);

    QList<Phone> list_;
    QSet<QString> asked_;
    int usb_ = -1;
    std::unique_ptr<QSocketNotifier> notifier_;
    QTimer timer_;
    int looks_ = 0;
    bool looking_ = false;
};

}  // namespace core
