// Clouds and servers, through the program rclone: it signs in, and mounts them
// as folders. A mount outlives the window, because other programs may be using
// its files and because it may still be sending some. Connections are kept in
// the settings of rclone, passwords of servers nowhere.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QSocketNotifier>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

class QNetworkAccessManager;
class QProcess;

namespace core {

struct Remote {
    QString name;
    QString type;       // as rclone calls it: "onedrive", "sftp"
    QByteArray folder;  // empty: not connected
    bool busy = false;
    bool operator==(const Remote&) const = default;
};

struct Server {
    QString type;     // "sftp", "smb" or "webdav"
    QString address;  // host, host:port, or the whole address for webdav
    QString user;
};

// The connections in the settings of rclone; an encrypted file has none for us.
QList<Remote> readRemotes(const QByteArray& config);

enum class NetTrouble { Password, UnknownHost, OtherHost, Unreachable, SignIn, Other };
NetTrouble troubleOf(const QByteArray& said);
QString lastLine(const QByteArray& said);  // without the time and the level

class Remotes : public QObject {
    Q_OBJECT

public:
    explicit Remotes(QObject* parent = nullptr);
    ~Remotes() override;

    const QList<Remote>& list() const { return list_; }
    bool installed() const { return !program_.isEmpty(); }
    void refresh() { refresh({}); }

    static QString freeName(const QString& wanted, const QList<Remote>& taken);
    static bool isGoodName(const QString& name);

    // A new one. A cloud signs in in the browser; cancelAdd() gives up on that.
    void addCloud(const QString& name, const QString& type);
    void addServer(const QString& name, const Server& server, const QString& password);
    void cancelAdd();
    // A OneDrive account can have several storages, and rclone takes the first, which
    // may be an internal one. Microsoft says which is "My files".
    void takeMainDrive(const QString& name, const std::function<void(bool ok)>& then);
    void remove(const QString& name);  // only the connection, no files

    void connectTo(const QString& name, const QString& password = {});  // answers with connected() or a question
    void trust(const QString& name);  // the key hostUnknown() told about, and connects
    void disconnectFrom(const QString& name);

signals:
    void changed();
    void added(const QString& name);
    void addFailed(const QString& text);
    void connected(const QByteArray& folder);
    void passwordWanted(const QString& name);
    void passwordRefused(const QString& name, const QString& text);
    void hostUnknown(const QString& name, const QString& fingerprint);
    void leaving(const QByteArray& folder);
    void disconnected(const QString& name);
    void notice(const QString& text);
    void problem(const QString& text);

private:
    using Done = std::function<void(int code, const QByteArray& out, const QByteArray& said)>;
    QProcess* run(const QString& program, const QStringList& args, const Done& done, int timeoutMs, const QByteArray& input = {});
    void refresh(const std::function<void()>& then);
    void apply(QList<Remote> next);
    void create(const QString& name, const QStringList& args, int timeoutMs, const std::function<void()>& then);
    void probe(const QString& name, const QByteArray& config, bool typed);  // whether it lets us in, and then mounts it
    void mount(const QString& name, const QByteArray& config, bool typed);
    void failed(const QString& name, const QByteArray& config, const QByteArray& said, bool typed);
    void askAboutHost(const QString& name);
    void release(const QString& name, bool told, bool quiet);
    void unmount(const QString& name, int attempt);
    void dropIfDead(const QString& name, const QByteArray& folder);
    void setBusy(const QString& name, bool on);
    const Remote* find(const QString& name) const;

    QString program_;
    QList<Remote> list_;
    QSet<QString> busy_;
    QHash<QString, QByteArray> keys_;    // of hosts that wait for trust()
    QHash<QString, QString> passwords_;  // typed, until the host is trusted
    QPointer<QProcess> adding_;
    QNetworkAccessManager* web_ = nullptr;
    std::unique_ptr<QSocketNotifier> mounts_;
    int mountsFd_ = -1;
};

}  // namespace core
