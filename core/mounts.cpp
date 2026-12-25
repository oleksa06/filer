#include "core/mounts.h"

#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QStandardPaths>
#include <QThread>
#include <algorithm>
#include <cerrno>

#include "core/entry.h"
#include "core/fsutil.h"

namespace core {

constexpr int kAnswerMs = 2000;
constexpr int kServerMs = 60000;  // a large folder takes a server a while
constexpr int kLookMs = 200;
constexpr int kMissesMost = 100;
constexpr int kTriesMost = 3;
constexpr int kSilentMost = 10;  // looks without an answer

// In the memory of the session: gone after logging out, and closed to other people.
static const QByteArray& base() {
    static const QByteArray dir = [] {
        const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        return QFile::encodeName(runtime) + "/filer";
    }();
    return dir;
}

QByteArray netFolder(const QString& name) { return base() + "/net/" + name.toUtf8(); }
QByteArray phoneFolder(const QString& name) { return base() + "/phone/" + name.toUtf8(); }
QByteArray netFile(const QString& name, const char* end) { return base() + "/run/" + name.toUtf8() + end; }

QByteArray mountRoot(const QByteArray& path) {
    for (const char* kind : {"/net/", "/phone/"}) {
        const QByteArray top = base() + kind;
        if (!path.startsWith(top) || path.size() == top.size()) continue;
        const qsizetype end = path.indexOf('/', top.size());
        return end < 0 ? path : path.left(end);
    }
    return {};
}

Storage storageOf(const QByteArray& path) {
    if (mountRoot(path).isEmpty()) return Storage::Disk;
    return path.startsWith(base() + "/net/") ? Storage::Net : Storage::Phone;
}

QList<Mounted> mountsBelow(const QByteArray& folder) {
    QList<Mounted> out;
    QFile f(QStringLiteral("/proc/self/mountinfo"));
    if (!f.open(QIODevice::ReadOnly)) return out;
    for (const QByteArray& line : f.readAll().split('\n')) {
        const QList<QByteArray> words = line.split(' ');
        const auto dash = words.indexOf("-");
        if (dash < 5 || words.size() <= dash + 1) continue;
        // Spaces and the like are written as \040.
        QByteArray path;
        const QByteArray& raw = words[4];
        for (qsizetype i = 0; i < raw.size(); ++i) {
            bool ok = false;
            const int code = raw[i] == '\\' ? raw.mid(i + 1, 3).toInt(&ok, 8) : 0;
            path += ok ? char(code) : raw[i];
            if (ok) i += 3;
        }
        if (path.startsWith(folder + '/')) out.append({path, words[dash + 1]});
    }
    return out;
}

bool makePrivateDir(const QByteArray& path) {
    if (mkdir(path.constData(), 0700) == 0 || errno == EEXIST) return true;
    return errno == ENOENT && path != "/" && makePrivateDir(parentPath(path)) && (mkdir(path.constData(), 0700) == 0 || errno == EEXIST);
}

static Fd connectTo(const QByteArray& socket) {
    sockaddr_un to{};
    to.sun_family = AF_UNIX;
    if (size_t(socket.size()) >= sizeof to.sun_path) return Fd();
    std::copy(socket.begin(), socket.end(), to.sun_path);
    Fd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    const timeval wait{kAnswerMs / 1000, 0};
    if (!fd.ok() || setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait) != 0) return Fd();
    if (connect(fd, reinterpret_cast<const sockaddr*>(&to), sizeof to) != 0) return Fd();
    return fd;
}

std::optional<QJsonObject> askNet(const QByteArray& socket, const QByteArray& command, const QJsonObject& input, int patienceMs) {
    const Fd fd = connectTo(socket);
    if (!fd.ok()) return {};
    const QByteArray body = QJsonDocument(input).toJson(QJsonDocument::Compact);
    // The old version of HTTP: the answer comes in one piece and ends with the connection.
    const QByteArray request = "POST /" + command + " HTTP/1.0\r\nContent-Type: application/json\r\nContent-Length: " +
                               QByteArray::number(body.size()) + "\r\n\r\n" + body;
    if (send(fd, request.constData(), size_t(request.size()), MSG_NOSIGNAL) != request.size()) return {};
    QByteArray answer;
    QElapsedTimer since;
    since.start();
    for (;;) {
        pollfd p{fd, POLLIN, 0};
        const int left = patienceMs - int(since.elapsed());
        if (left <= 0 || poll(&p, 1, left) <= 0) return {};
        char part[8192];
        const ssize_t n = recv(fd, part, sizeof part, 0);
        if (n < 0) return {};
        if (n == 0) break;
        answer.append(part, n);
    }
    const qsizetype head = answer.indexOf("\r\n\r\n");
    if (head < 0 || !answer.left(answer.indexOf('\r')).contains(" 200")) return {};
    const QJsonDocument doc = QJsonDocument::fromJson(answer.sliced(head + 4));
    return doc.isObject() ? std::optional(doc.object()) : std::nullopt;
}

static QByteArray socketOf(const QByteArray& path) { return netFile(QString::fromUtf8(baseName(mountRoot(path))), ".sock"); }

bool netAnswers(const QByteArray& path) { return connectTo(socketOf(path)).ok(); }

std::optional<Unsent> unsent(const QByteArray& path) {
    const auto answer = askNet(socketOf(path), "vfs/queue");
    if (!answer) return {};
    Unsent out;
    for (const QJsonValue& v : answer->value(QLatin1String("queue")).toArray()) {
        ++out.files;
        out.tries = std::max(out.tries, v[QLatin1String("tries")].toInt());
    }
    return out;
}

// All on one connection.
static bool isThere(const QByteArray& socket, const QByteArray& root, const QList<Sent>& what, const std::function<bool()>& halted) {
    const auto stats = askNet(socket, "vfs/stats");
    const QString fs = stats ? stats->value(QLatin1String("fs")).toString() : QString();
    if (fs.isEmpty()) return false;
    const auto below = [&](const QByteArray& path) { return QString::fromUtf8(path.sliced(std::min(root.size() + 1, path.size()))); };
    QHash<QByteArray, QSet<QString>> files;  // by folder, so that many files are one question
    for (const Sent& s : what) {
        if (halted()) return false;
        if (s.files < 0) {
            files[parentPath(s.path)].insert(QString::fromUtf8(baseName(s.path)));
            continue;
        }
        if (s.files == 0) continue;
        const auto size = askNet(socket, "operations/size", {{QStringLiteral("fs"), fs + below(s.path)}}, kServerMs);
        if (!size || size->value(QLatin1String("count")).toInteger() < s.files) return false;
    }
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        if (halted()) return false;
        const auto list = askNet(socket, "operations/list", {{QStringLiteral("fs"), fs}, {QStringLiteral("remote"), below(it.key())},
                                 {QStringLiteral("opt"), QJsonObject{{QStringLiteral("noModTime"), true}, {QStringLiteral("noMimeType"), true}, {QStringLiteral("filesOnly"), true}}}}, kServerMs);
        if (!list) return false;
        QSet<QString> missing = *it;
        for (const QJsonValue& v : list->value(QLatin1String("list")).toArray()) missing.remove(v[QLatin1String("Name")].toString());
        if (!missing.isEmpty()) return false;
    }
    return true;
}

bool waitSent(const QList<Sent>& what, const std::function<bool()>& halted, QString& error) {
    QHash<QByteArray, QList<Sent>> byRoot;
    for (const Sent& s : what) byRoot[mountRoot(s.path)].append(s);
    for (auto it = byRoot.cbegin(); it != byRoot.cend(); ++it) {
        const QByteArray socket = socketOf(it.key());
        for (int silent = 0, missed = 0;;) {
            if (halted()) return false;
            auto left = unsent(it.key());
            silent = left ? 0 : silent + 1;
            if (left && left->files == 0) {
                // An upload that began meanwhile may show half a file: so look at the queue again.
                if (isThere(socket, it.key(), *it, halted) && (left = unsent(it.key())) && left->files == 0) break;
                ++missed;
            }
            if (silent >= kSilentMost) error = QCoreApplication::translate("core", "The connection was lost before everything was sent");
            else if (left && left->tries >= kTriesMost)
                error = QCoreApplication::translate("core", "The server does not take the files. Is there space left on it?");
            else if (missed >= kMissesMost) error = QCoreApplication::translate("core", "The server does not show the files that were sent");
            if (!error.isEmpty()) return false;
            QThread::msleep(kLookMs);
        }
    }
    return true;
}

void forgetListing(const QByteArray& path) {
    const QByteArray root = mountRoot(path);
    if (storageOf(path) != Storage::Net) return;
    askNet(socketOf(path), "vfs/forget", root == path ? QJsonObject() : QJsonObject{{QStringLiteral("dir"), QString::fromUtf8(path.sliced(root.size() + 1))}});
}

}  // namespace core
