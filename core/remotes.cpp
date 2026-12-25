#include "core/remotes.h"

#include <fcntl.h>
#include <unistd.h>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QtConcurrentRun>
#include <algorithm>

#include "core/dirreader.h"
#include "core/fsutil.h"
#include "core/entry.h"
#include "core/mounts.h"

using namespace Qt::StringLiterals;

namespace core {

constexpr int kQuickMs = 15000;
constexpr int kProbeMs = 45000;
constexpr int kMountMs = 60000;
constexpr int kSignInMs = 10 * 60000;  // with a password, a second factor and a look for the phone
constexpr int kSendLookMs = 500;
constexpr int kTriesMost = 3;
constexpr int kBusyRetryMs = 400;
constexpr int kBusyRetries = 5;
constexpr int kNameMost = 64;

// ---- the settings of rclone

static QByteArray configPath() {
    if (const QByteArray own = qgetenv("RCLONE_CONFIG"); !own.isEmpty()) return own;
    return QFile::encodeName(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)) + "/rclone/rclone.conf";
}

static QByteArray readFile(const QByteArray& path) {
    QFile f(QFile::decodeName(path));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

using Section = QList<std::pair<QByteArray, QByteArray>>;

static QList<std::pair<QString, Section>> sections(const QByteArray& config) {
    QList<std::pair<QString, Section>> out;
    if (config.contains("\nRCLONE_ENCRYPT_V") || config.startsWith("RCLONE_ENCRYPT_V")) return out;
    for (const QByteArray& raw : config.split('\n')) {
        const QByteArray line = raw.trimmed();
        if (line.startsWith('[') && line.endsWith(']')) out.append({QString::fromUtf8(line.sliced(1, line.size() - 2)), {}});
        else if (const auto eq = line.indexOf('='); eq > 0 && !out.isEmpty() && line[0] != '#' && line[0] != ';')
            out.last().second.append({line.left(eq).trimmed(), line.sliced(eq + 1).trimmed()});
    }
    return out;
}

static Section sectionOf(const QByteArray& config, const QString& name) {
    for (const auto& [n, s] : sections(config))
        if (n == name) return s;
    return {};
}

static QByteArray valueOf(const Section& section, const char* key) {
    for (const auto& [k, v] : section)
        if (k == key) return v;
    return {};
}

QList<Remote> readRemotes(const QByteArray& config) {
    QList<Remote> out;
    for (const auto& [name, section] : sections(config)) {
        const QString type = QString::fromUtf8(valueOf(section, "type"));
        if (!type.isEmpty() && Remotes::isGoodName(name)) out.append({name, type, {}, false});
    }
    return out;
}

// ---- what went wrong

NetTrouble troubleOf(const QByteArray& said) {
    const QByteArray s = said.toLower();
    const auto any = [&](std::initializer_list<const char*> words) { return std::ranges::any_of(words, [&](const char* w) { return s.contains(w); }); };
    if (any({"key is unknown"})) return NetTrouble::UnknownHost;
    if (any({"key mismatch"})) return NetTrouble::OtherHost;
    if (any({"invalid_grant", "couldn't fetch token", "token expired", "aadsts", "empty token", "invalidauthenticationtoken"})) return NetTrouble::SignIn;
    if (any({"unable to authenticate", "ssh-agent", "passphrase", "401 unauthorized", "logon is invalid", "logon failure", "logon_failure",
             "access_denied", "bad username or authentication"}))
        return NetTrouble::Password;
    if (any({"connection refused", "no such host", "i/o timeout", "no route to host", "network is unreachable", "deadline exceeded",
             "connection timed out", "server misbehaving", "connection reset"}))
        return NetTrouble::Unreachable;
    return NetTrouble::Other;
}

QString lastLine(const QByteArray& said) {
    static const QRegularExpression head(uR"(^\d{4}/\d\d/\d\d \d\d:\d\d:\d\d [A-Z]+ *: *)"_s);
    const QList<QByteArray> lines = said.trimmed().split('\n');
    return displayName(lines.last().trimmed()).remove(head);
}

// ----

bool Remotes::isGoodName(const QString& name) {
    if (name.isEmpty() || name.size() > kNameMost || name.trimmed() != name || name[0] == u'-' || name == "."_L1 || name == ".."_L1) return false;
    return std::ranges::all_of(name, [](QChar c) { return c.isLetterOrNumber() || QStringView(u"_-.+@ ").contains(c); });
}

QString Remotes::freeName(const QString& wanted, const QList<Remote>& taken) {
    QString name = wanted;
    const auto used = [&] { return std::ranges::any_of(taken, [&](const Remote& r) { return r.name.compare(name, Qt::CaseInsensitive) == 0; }); };
    for (int n = 2; used(); ++n) name = wanted + u' ' + QString::number(n);
    return name;
}

Remotes::Remotes(QObject* parent) : QObject(parent), program_(QStandardPaths::findExecutable(u"rclone"_s)) {
    // The kernel tells about every mount that comes or goes, whoever did it.
    mountsFd_ = ::open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
    if (mountsFd_ >= 0 && installed()) {
        mounts_ = std::make_unique<QSocketNotifier>(mountsFd_, QSocketNotifier::Exception);
        connect(mounts_.get(), &QSocketNotifier::activated, this, [this] { refresh(); });
    }
    refresh();
}

Remotes::~Remotes() {
    mounts_.reset();
    if (mountsFd_ >= 0) ::close(mountsFd_);
    // Nobody is there any more to sign in for.
    if (adding_) adding_->kill();
}

void Remotes::refresh(const std::function<void()>& then) {
    if (!installed()) return;
    QtConcurrent::run(ioPool(), [] {
        QList<Remote> next = readRemotes(readFile(configPath()));
        for (const Mounted& m : mountsBelow(parentPath(netFolder(u"x"_s)))) {
            const QString name = QString::fromUtf8(baseName(m.path));
            const auto it = std::ranges::find_if(next, [&](const Remote& r) { return r.name == name; });
            if (it != next.end()) it->folder = m.path;
            else next.append({name, QString(), m.path, false});
        }
        return next;
    }).then(this, [this, then](const QList<Remote>& next) {
        apply(next);
        if (then) then();
    });
}

void Remotes::apply(QList<Remote> next) {
    // One that is only being set up is not there yet.
    if (adding_) next.removeIf([this](const Remote& r) { return r.name == adding_->objectName(); });
    for (Remote& r : next) r.busy = busy_.contains(r.name);
    for (const Remote& r : std::as_const(next))
        if (!r.folder.isEmpty() && !r.busy) dropIfDead(r.name, r.folder);
    if (next == list_) return;
    const QList<Remote> before = std::exchange(list_, next);
    emit changed();
    for (const Remote& r : before) {
        const Remote* now = find(r.name);
        if (!r.folder.isEmpty() && (!now || now->folder.isEmpty())) emit leaving(r.folder);
    }
}

// Its rclone has died: what is left of the mount only gives errors.
void Remotes::dropIfDead(const QString& name, const QByteArray& folder) {
    QtConcurrent::run(ioPool(), netAnswers, folder).then(this, [this, name, folder](bool alive) {
        const Remote* r = find(name);
        if (alive || !r || r->busy || r->folder != folder) return;
        setBusy(name, true);  // said once
        emit leaving(folder);
        emit problem(tr("The connection to “%1” was lost. What was not sent yet goes on when you connect again").arg(name));
        run(u"fusermount3"_s, {u"-uz"_s, QFile::decodeName(folder)}, [this, name](int, const QByteArray&, const QByteArray&) {
            refresh([this, name] { setBusy(name, false); });
        }, kQuickMs);
    });
}

const Remote* Remotes::find(const QString& name) const {
    const auto it = std::ranges::find_if(list_, [&](const Remote& r) { return r.name == name; });
    return it == list_.end() ? nullptr : &*it;
}

void Remotes::setBusy(const QString& name, bool on) {
    if (on) busy_.insert(name);
    else busy_.remove(name);
    for (Remote& r : list_)
        if (r.name == name && r.busy != on) {
            r.busy = on;
            emit changed();
        }
}

QProcess* Remotes::run(const QString& program, const QStringList& args, const Done& done, int timeoutMs, const QByteArray& input) {
    auto* p = new QProcess(this);
    connect(p, &QProcess::finished, this, [p, done](int code, QProcess::ExitStatus how) {
        p->deleteLater();
        done(how == QProcess::NormalExit ? code : -1, p->readAllStandardOutput(), p->readAllStandardError());
    });
    connect(p, &QProcess::errorOccurred, this, [p, done](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        done(-1, {}, p->errorString().toUtf8());
    });
    QTimer::singleShot(timeoutMs, p, [p] { p->kill(); });
    p->start(program, args);
    p->write(input);
    p->closeWriteChannel();
    return p;
}

// ---- new ones, and old ones to forget

void Remotes::create(const QString& name, const QStringList& args, int timeoutMs, const std::function<void()>& then) {
    if (!isGoodName(name)) return emit addFailed(tr("A name can have letters, digits, spaces and “- _ . + @”"));
    if (find(name)) return emit addFailed(tr("There is a connection called “%1” already").arg(name));
    if (adding_) return;
    adding_ = run(program_, QStringList{u"config"_s, u"create"_s, name} + args, [this, name, then](int code, const QByteArray&, const QByteArray& said) {
        const bool given = adding_ && adding_->property("cancelled").toBool();
        adding_ = nullptr;
        if (code == 0 && !given) return refresh(then);
        // It writes down the name before anybody has signed in.
        run(program_, {u"config"_s, u"delete"_s, name}, [this](int, const QByteArray&, const QByteArray&) { refresh(); }, kQuickMs);
        if (given) return;
        if (said.contains("address already in use")) return emit addFailed(tr("Another sign-in is still waiting in the browser. Finish it or close its window first"));
        emit addFailed(code < 0 ? tr("Nobody signed in") : tr("Signing in did not work: %1").arg(lastLine(said)));
    }, timeoutMs);
    adding_->setObjectName(name);
}

void Remotes::addCloud(const QString& name, const QString& type) {
    QStringList args{type};
    // Without the right to read the sites of a school or company, which it could refuse.
    if (type == "onedrive"_L1) args << u"disable_site_permission"_s << u"true"_s;
    if (type == "drive"_L1) args << u"scope"_s << u"drive"_s;
    create(name, args, kSignInMs, [this, name, type] {
        const auto finish = [this, name] {
            emit added(name);
            connectTo(name);
        };
        if (type != "onedrive"_L1) return finish();
        setBusy(name, true);
        takeMainDrive(name, [this, name, finish](bool ok) {
            setBusy(name, false);
            if (!ok) emit notice(tr("Microsoft did not say which storage of “%1” is the main one. If your files are missing, remove it and add it again").arg(name));
            finish();
        });
    });
}

void Remotes::takeMainDrive(const QString& name, const std::function<void(bool ok)>& then) {
    QtConcurrent::run(ioPool(), [name] { return sectionOf(readFile(configPath()), name); }).then(this, [this, name, then](const Section& s) {
        const QByteArray key = QJsonDocument::fromJson(valueOf(s, "token"))[u"access_token"_s].toString().toUtf8();
        if (key.isEmpty()) return then(false);
        QNetworkRequest ask(QUrl(u"https://graph.microsoft.com/v1.0/me/drive?$select=id"_s));
        ask.setRawHeader("Authorization", "Bearer " + key);
        ask.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);  // the key goes nowhere else
        ask.setTransferTimeout(kQuickMs);
        if (!web_) web_ = new QNetworkAccessManager(this);
        QNetworkReply* reply = web_->get(ask);
        connect(reply, &QNetworkReply::finished, this, [this, name, then, reply, now = valueOf(s, "drive_id")] {
            reply->deleteLater();
            const QString id = QJsonDocument::fromJson(reply->readAll())[u"id"_s].toString();
            if (id.isEmpty() || id.startsWith(u'-')) return then(false);
            if (id.toUtf8() == now) return then(true);
            // Given like this, they answer the questions rclone would ask.
            run(program_, {u"config"_s, u"update"_s, name, u"config_refresh_token"_s, u"false"_s, u"config_type"_s, u"onedrive"_s, u"config_driveid"_s, id},
                [then](int code, const QByteArray&, const QByteArray&) { then(code == 0); }, kProbeMs);
        });
    });
}

void Remotes::cancelAdd() {
    if (!adding_) return;
    adding_->setProperty("cancelled", true);
    adding_->kill();
}

void Remotes::addServer(const QString& name, const Server& server, const QString& password) {
    QString address = server.address.trimmed(), user = server.user.trimmed();
    QStringList args{server.type};
    if (server.type == "webdav"_L1) {
        if (!address.contains("://"_L1)) address.prepend("https://"_L1);
        args << u"url"_s << address << u"vendor"_s << (address.contains("/remote.php/"_L1) ? u"nextcloud"_s : u"other"_s);
    } else {
        address.remove(QRegularExpression(u"^([a-z]+://|\\\\\\\\)"_s));
        address = address.section(u'/', 0, 0).section(u'\\', 0, 0);
        if (const auto at = address.lastIndexOf(u'@'); at >= 0) {
            if (user.isEmpty()) user = address.left(at);
            address = address.sliced(at + 1);
        }
        static const QRegularExpression withPort(uR"(^(\[.+\]|[^:]+):(\d+)$)"_s);
        const auto m = withPort.match(address);
        QString host = m.hasMatch() ? m.captured(1) : address;
        host.remove(u'[').remove(u']');
        if (host.isEmpty() || host.startsWith(u'-')) return emit addFailed(tr("This is not the address of a server"));
        args << u"host"_s << host;
        if (m.hasMatch()) args << u"port"_s << m.captured(2);
    }
    if (!user.isEmpty()) args << u"user"_s << user;
    const QString ssh = QDir::homePath() + u"/.ssh"_s;
    QtConcurrent::run(ioPool(), [args, ssh, type = server.type, alone = password.isEmpty()]() mutable {
        if (type != "sftp"_L1) return args;
        // Known servers are shared with ssh, which must find the file.
        makePrivateDir(QFile::encodeName(ssh));
        const Fd known(::open(QFile::encodeName(ssh + u"/known_hosts"_s).constData(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600));
        args << u"known_hosts_file"_s << ssh + u"/known_hosts"_s;
        if (alone && qEnvironmentVariableIsEmpty("SSH_AUTH_SOCK"))
            for (const char* key : {"/id_ed25519", "/id_ecdsa", "/id_rsa"})
                if (QFile::exists(ssh + QLatin1StringView(key))) {
                    args << u"key_file"_s << ssh + QLatin1StringView(key);
                    break;
                }
        return args;
    }).then(this, [this, name, password](const QStringList& ready) {
        create(name, ready, kQuickMs, [this, name, password] {
            emit added(name);
            connectTo(name, password);
        });
    });
}

void Remotes::remove(const QString& name) {
    const Remote* r = find(name);
    if (!r || r->busy) return;
    if (!r->folder.isEmpty()) return emit problem(tr("Disconnect “%1” first").arg(name));
    run(program_, {u"config"_s, u"delete"_s, name}, [this, name](int code, const QByteArray&, const QByteArray& said) {
        if (code != 0) emit problem(tr("“%1” could not be removed: %2").arg(name, lastLine(said)));
        refresh();
    }, kQuickMs);
}

// ---- connecting

void Remotes::connectTo(const QString& name, const QString& password) {
    const Remote* r = find(name);
    if (!r || r->busy) return;
    if (!r->folder.isEmpty()) return emit connected(r->folder);
    setBusy(name, true);
    if (password.isEmpty()) return probe(name, {}, false);
    passwords_.insert(name, password);
    // The password is needed once more in the form rclone reads. It goes into a file
    // in memory that only we can open, for as long as connecting takes: given in
    // any other way, rclone would not find again what it had not sent yet.
    run(program_, {u"obscure"_s, u"-"_s}, [this, name](int code, const QByteArray& out, const QByteArray& said) {
        if (code != 0) return failed(name, {}, said, true);
        const QByteArray file = netFile(name, ".conf");
        QtConcurrent::run(ioPool(), [name, file, secret = out.trimmed()] {
            makePrivateDir(parentPath(file));
            QByteArray text = '[' + name.toUtf8() + "]\n";
            for (const auto& [k, v] : sectionOf(readFile(configPath()), name))
                if (k != "pass" && k != "key_file") text += k + " = " + v + '\n';
            text += "pass = " + secret + '\n';
            unlink(file.constData());
            const Fd fd(::open(file.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
            return fd.ok() && write(fd, text.constData(), size_t(text.size())) == text.size();
        }).then(this, [this, name, file](bool ok) {
            if (ok) probe(name, file, true);
            else failed(name, file, "the settings could not be written", true);
        });
    }, kQuickMs, password.toUtf8());
}

static QStringList withConfig(const QByteArray& config) {
    QStringList out{u"--ask-password=false"_s};
    if (!config.isEmpty()) out << u"--config"_s << QFile::decodeName(config);
    return out;
}

void Remotes::probe(const QString& name, const QByteArray& config, bool typed) {
    run(program_, withConfig(config) + QStringList{u"lsf"_s, name + u':', u"--dirs-only"_s, u"--max-depth"_s, u"1"_s, u"--retries"_s, u"1"_s,
                                                   u"--low-level-retries"_s, u"1"_s, u"--contimeout"_s, u"10s"_s},
        [this, name, config, typed](int code, const QByteArray&, const QByteArray& said) {
            if (code == 0) mount(name, config, typed);
            else failed(name, config, code < 0 ? QByteArray("i/o timeout") : said, typed);
        }, kProbeMs);
}

void Remotes::mount(const QString& name, const QByteArray& config, bool typed) {
    const QByteArray folder = netFolder(name), socket = netFile(name, ".sock"), log = netFile(name, ".log");
    QtConcurrent::run(ioPool(), [folder, socket, log] {
        makePrivateDir(parentPath(socket));
        unlink(socket.constData());  // left behind by one that died
        unlink(log.constData());
        return makePrivateDir(folder);
    }).then(this, [this, name, config, typed, folder, socket, log](bool) {
        const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/filer/net"_s;
        run(program_, withConfig(config) + QStringList{u"mount"_s, name + u':', QFile::decodeName(folder), u"--daemon"_s,
                u"--rc"_s, u"--rc-addr"_s, u"unix://"_s + QFile::decodeName(socket), u"--rc-no-auth"_s,
                u"--cache-dir"_s, cache, u"--vfs-cache-mode"_s, u"full"_s, u"--vfs-cache-max-size"_s, u"5G"_s, u"--vfs-cache-max-age"_s, u"24h"_s,
                u"--vfs-cache-min-free-space"_s, u"1G"_s, u"--vfs-write-back"_s, u"1s"_s, u"--log-file"_s, QFile::decodeName(log)},
            [this, name, config, typed, folder, log](int code, const QByteArray&, const QByteArray& said) {
                if (code != 0) return failed(name, config, said + readFile(log), typed);
                unlink(config.constData());
                passwords_.remove(name);
                refresh([this, name, folder] {
                    setBusy(name, false);
                    if (const Remote* r = find(name); r && !r->folder.isEmpty()) emit connected(folder);
                });
            }, kMountMs);
    });
}

void Remotes::failed(const QString& name, const QByteArray& config, const QByteArray& said, bool typed) {
    if (!config.isEmpty()) unlink(config.constData());
    const NetTrouble what = troubleOf(said);
    if (what == NetTrouble::UnknownHost) return askAboutHost(name);  // stays busy, and the password is still needed
    passwords_.remove(name);
    setBusy(name, false);
    switch (what) {
        case NetTrouble::Password:
            if (typed) emit passwordRefused(name, tr("“%1” did not accept this user name and password").arg(name));
            else emit passwordWanted(name);
            break;
        case NetTrouble::OtherHost:
            emit problem(tr("“%1” is not the server it was before, or somebody is in between. Nothing was sent. If it was set up anew, remove its old key from ~/.ssh/known_hosts").arg(name));
            break;
        case NetTrouble::Unreachable: emit problem(tr("“%1” does not answer. Is the address right, and the network on?").arg(name)); break;
        case NetTrouble::SignIn: emit problem(tr("The sign-in of “%1” has run out. Remove the connection and add it again").arg(name)); break;
        default: emit problem(tr("“%1” could not be connected: %2").arg(name, lastLine(said)));
    }
}

// ---- a server nobody has seen yet

void Remotes::askAboutHost(const QString& name) {
    const auto giveUp = [this, name](const QString& text) {
        passwords_.remove(name);
        setBusy(name, false);
        emit problem(text);
    };
    QtConcurrent::run(ioPool(), [name] { return sectionOf(readFile(configPath()), name); }).then(this, [this, name, giveUp](const Section& s) {
        const QString port = QString::fromUtf8(valueOf(s, "port"));
        run(u"ssh-keyscan"_s, {u"-T"_s, u"10"_s, u"-p"_s, port.isEmpty() ? u"22"_s : port, u"--"_s, QString::fromUtf8(valueOf(s, "host"))},
            [this, name, giveUp](int, const QByteArray& keys, const QByteArray&) {
                if (keys.trimmed().isEmpty()) return giveUp(tr("The key of “%1” could not be read. This needs the program ssh-keyscan").arg(name));
                run(u"ssh-keygen"_s, {u"-l"_s, u"-f"_s, u"-"_s}, [this, name, keys, giveUp](int, const QByteArray& out, const QByteArray&) {
                    QByteArray print;
                    for (const QByteArray& line : out.split('\n')) {
                        const QByteArray one = line.split(' ').value(1);
                        if (print.isEmpty() || line.endsWith("(ED25519)")) print = one.isEmpty() ? print : one;
                    }
                    if (print.isEmpty()) return giveUp(tr("The key of “%1” could not be read. This needs the program ssh-keyscan").arg(name));
                    keys_.insert(name, keys);
                    setBusy(name, false);
                    emit hostUnknown(name, QString::fromLatin1(print));
                }, kQuickMs, keys);
            }, kQuickMs);
    });
}

void Remotes::trust(const QString& name) {
    const QByteArray keys = keys_.take(name);
    if (keys.isEmpty()) return;
    const QByteArray file = QFile::encodeName(QDir::homePath()) + "/.ssh/known_hosts";
    QtConcurrent::run(ioPool(), [keys, file] {
        const Fd fd(::open(file.constData(), O_RDWR | O_APPEND | O_CREAT | O_CLOEXEC, 0600));
        char last = '\n';
        if (const off_t size = fd.ok() ? lseek(fd, 0, SEEK_END) : 0; size > 0 && pread(fd, &last, 1, size - 1) != 1) last = '\n';
        const QByteArray text = (last == '\n' ? QByteArray() : QByteArray("\n")) + keys;
        return fd.ok() && write(fd, text.constData(), size_t(text.size())) == text.size();
    }).then(this, [this, name](bool ok) {
        const QString password = passwords_.take(name);
        if (ok) connectTo(name, password);
        else emit problem(tr("~/.ssh/known_hosts could not be written"));
    });
}

// ---- disconnecting

void Remotes::disconnectFrom(const QString& name) {
    const Remote* r = find(name);
    if (!r || r->busy || r->folder.isEmpty()) return;
    setBusy(name, true);
    release(name, false, false);
}

void Remotes::release(const QString& name, bool told, bool quiet) {
    QtConcurrent::run(ioPool(), unsent, netFolder(name)).then(this, [this, name, told, quiet](const std::optional<Unsent>& left) {
        if (!left || left->files == 0) {
            // rclone learns a moment later that a file is complete.
            if (!quiet && left) return QTimer::singleShot(kSendLookMs, this, [this, name, told] { release(name, told, true); });
            emit leaving(netFolder(name));
            return unmount(name, 0);
        }
        if (left->tries >= kTriesMost) {
            setBusy(name, false);
            return emit problem(tr("“%1” does not take %n file(s). It stays connected and keeps trying", nullptr, left->files).arg(name));
        }
        if (!told) emit notice(tr("“%1” is still being sent %n file(s), and disconnects after that", nullptr, left->files).arg(name));
        QTimer::singleShot(kSendLookMs, this, [this, name] { release(name, true, false); });
    });
}

void Remotes::unmount(const QString& name, int attempt) {
    run(u"fusermount3"_s, {u"-u"_s, QFile::decodeName(netFolder(name))}, [this, name, attempt](int code, const QByteArray&, const QByteArray& said) {
        // Our own previews and counters let go a moment later.
        if (code != 0 && said.contains("busy") && attempt < kBusyRetries) {
            QTimer::singleShot(kBusyRetryMs, this, [this, name, attempt] { unmount(name, attempt + 1); });
            return;
        }
        refresh([this, name, code, said] {
            setBusy(name, false);
            const Remote* r = find(name);
            if (!r || r->folder.isEmpty()) {
                rmdir(netFolder(name).constData());
                emit disconnected(name);
            } else emit problem(said.contains("busy") ? tr("“%1” is in use by another program").arg(name)
                                                      : tr("“%1” could not be disconnected: %2").arg(name, lastLine(said)));
        });
    }, kQuickMs);
}

}  // namespace core
