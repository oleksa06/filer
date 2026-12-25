#include "core/phones.h"

#include <linux/netlink.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QtConcurrentRun>
#include <algorithm>

#include "core/dirreader.h"
#include "core/entry.h"
#include "core/mounts.h"

using namespace Qt::StringLiterals;

namespace core {

constexpr int kLookMs = 1000;
constexpr int kLooks = 8;  // the service that talks to phones starts when one is plugged in
constexpr int kProgramMs = 20000;
constexpr int kBusyRetryMs = 400;
constexpr int kBusyRetries = 5;

Phones::Phones(QObject* parent) : QObject(parent) {
    if (QStandardPaths::findExecutable(u"ifuse"_s).isEmpty() || QStandardPaths::findExecutable(u"idevice_id"_s).isEmpty()) return;
    timer_.setInterval(kLookMs);
    connect(&timer_, &QTimer::timeout, this, &Phones::look);
    const auto start = [this] {
        looks_ = kLooks;
        timer_.start();
    };
    // The kernel says when something is plugged in or pulled out.
    usb_ = socket(AF_NETLINK, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
    sockaddr_nl from{};
    from.nl_family = AF_NETLINK;
    from.nl_groups = 1;
    if (usb_ >= 0 && bind(usb_, reinterpret_cast<const sockaddr*>(&from), sizeof from) == 0) {
        notifier_ = std::make_unique<QSocketNotifier>(usb_, QSocketNotifier::Read);
        connect(notifier_.get(), &QSocketNotifier::activated, this, [this, start] {
            char text[8192];
            bool usb = false;
            for (ssize_t n; (n = recv(usb_, text, sizeof text, 0)) > 0;) usb |= QByteArrayView(text, n).contains("DEVTYPE=usb_device");
            if (usb) start();
        });
    }
    look();
}

Phones::~Phones() {
    notifier_.reset();
    if (usb_ >= 0) close(usb_);
}

void Phones::run(const QString& program, const QStringList& args, const Done& done) {
    auto* p = new QProcess(this);
    connect(p, &QProcess::finished, this, [p, done](int code, QProcess::ExitStatus how) {
        p->deleteLater();
        done(how == QProcess::NormalExit ? code : -1, p->readAllStandardOutput(), p->readAllStandardError());
    });
    connect(p, &QProcess::errorOccurred, this, [p, done](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        done(-1, {}, {});
    });
    QTimer::singleShot(kProgramMs, p, [p] { p->kill(); });
    p->start(program, args);
    p->closeWriteChannel();
}

void Phones::look() {
    if (--looks_ <= 0) timer_.stop();
    if (looking_) return;
    looking_ = true;
    run(u"idevice_id"_s, {u"-l"_s}, [this](int code, const QByteArray& out, const QByteArray&) {
        looking_ = false;
        QStringList ids;
        for (const QByteArray& line : out.split('\n'))
            if (const QString id = QString::fromLatin1(line.split(' ').value(0).trimmed()); code == 0 && !id.isEmpty() && !ids.contains(id)) ids << id;
        found(ids);
    });
}

Phone* Phones::find(const QString& id) {
    const auto it = std::ranges::find_if(list_, [&](const Phone& p) { return p.id == id; });
    return it == list_.end() ? nullptr : &*it;
}

void Phones::found(const QStringList& ids) {
    const QList<Mounted> mounts = mountsBelow(parentPath(phoneFolder(u"x"_s)));
    QList<Phone> gone;
    bool news = false;
    for (qsizetype i = list_.size() - 1; i >= 0; --i)
        if (!ids.contains(list_[i].id)) {
            gone.append(list_.takeAt(i));
            asked_.remove(gone.last().id);
            news = true;
        }
    for (const QString& id : ids) {
        if (find(id)) continue;
        const QByteArray folder = phoneFolder(id);
        const bool there = std::ranges::any_of(mounts, [&](const Mounted& m) { return m.path == folder; });
        list_.append({id, u"iPhone"_s, there ? folder : QByteArray(), false});
        news = true;
    }
    if (news) emit changed();
    for (const Phone& p : std::as_const(gone)) {
        if (p.folder.isEmpty()) continue;
        emit leaving(p.folder);  // pulled out
        run(u"fusermount3"_s, {u"-uz"_s, QFile::decodeName(p.folder)}, [folder = p.folder](int, const QByteArray&, const QByteArray&) { rmdir(folder.constData()); });
    }
    for (const QString& id : ids) {
        if (asked_.contains(id)) continue;
        asked_.insert(id);
        run(u"idevicename"_s, {u"-u"_s, id}, [this, id](int code, const QByteArray& out, const QByteArray&) {
            Phone* p = find(id);
            const QString name = displayName(out.trimmed());
            if (code != 0 || name.isEmpty()) return void(asked_.remove(id));  // locked: asked again later
            if (!p || p->name == name) return;
            p->name = name;
            emit changed();
        });
    }
}

void Phones::setBusy(const QString& id, bool on) {
    Phone* p = find(id);
    if (!p || p->busy == on) return;
    p->busy = on;
    emit changed();
}

void Phones::mount(const QString& id) {
    const Phone* p = find(id);
    if (!p || p->busy) return;
    if (!p->folder.isEmpty()) return emit mounted(p->folder);
    setBusy(id, true);
    // Makes the phone ask whether it trusts this computer, if it has not yet.
    run(u"idevicepair"_s, {u"-u"_s, id, u"pair"_s}, [this, id](int code, const QByteArray&, const QByteArray&) {
        if (code != 0) {
            setBusy(id, false);
            return emit problem(tr("Unlock the iPhone, choose “Trust” on it, and click here again"));
        }
        const QByteArray folder = phoneFolder(id);
        QtConcurrent::run(ioPool(), makePrivateDir, folder).then(this, [this, id, folder](bool) {
            run(u"ifuse"_s, {QFile::decodeName(folder), u"-u"_s, id}, [this, id, folder](int, const QByteArray& out, const QByteArray& said) {
                const QList<Mounted> mounts = mountsBelow(parentPath(folder));
                const bool there = std::ranges::any_of(mounts, [&](const Mounted& m) { return m.path == folder; });
                if (Phone* p = find(id); p && there) p->folder = folder;
                setBusy(id, false);
                asked_.remove(id);
                look();  // now it also tells its name
                if (there) emit mounted(folder);
                else emit problem(tr("The iPhone could not be opened: %1").arg(displayName((said + out).trimmed().split('\n').last())));
            });
        });
    });
}

void Phones::eject(const QString& id) {
    const Phone* p = find(id);
    if (!p || p->busy || p->folder.isEmpty()) return;
    setBusy(id, true);
    emit leaving(p->folder);
    unmount(id, 0);
}

void Phones::unmount(const QString& id, int attempt) {
    const QByteArray folder = phoneFolder(id);
    run(u"fusermount3"_s, {u"-u"_s, QFile::decodeName(folder)}, [this, id, folder, attempt](int code, const QByteArray&, const QByteArray& said) {
        if (code != 0 && said.contains("busy") && attempt < kBusyRetries) {
            QTimer::singleShot(kBusyRetryMs, this, [this, id, attempt] { unmount(id, attempt + 1); });
            return;
        }
        Phone* p = find(id);
        const QString name = p ? p->name : QString();
        if (p && code == 0) p->folder.clear();
        setBusy(id, false);
        if (code == 0) {
            rmdir(folder.constData());
            emit changed();
            emit ejected(name);
        } else emit problem(tr("“%1” is in use by another program. Do not pull it out yet").arg(name));
    });
}

}  // namespace core
