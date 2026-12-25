// Where servers, clouds and phones are mounted, and what is special there: no
// trash, no counting or thumbnails that would download everything, and files
// that are only really written when the server has them.
#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <atomic>
#include <functional>
#include <optional>

namespace core {

enum class Storage { Disk, Phone, Net };

QByteArray netFolder(const QString& name);    // where a connection is mounted
QByteArray phoneFolder(const QString& name);
QByteArray netFile(const QString& name, const char* end);  // private files about a connection, in memory

// These only look at the text of the path and never touch the disk.
Storage storageOf(const QByteArray& path);
QByteArray mountRoot(const QByteArray& path);  // of the connection or phone it lies in, or empty

struct Mounted {
    QByteArray path, type;  // type: "fuse.rclone"
};
QList<Mounted> mountsBelow(const QByteArray& folder);

bool makePrivateDir(const QByteArray& path);  // with what is missing above it

// Asks the rclone behind a connection. Blocks for as long as `patienceMs`: not for the interface thread.
std::optional<QJsonObject> askNet(const QByteArray& socket, const QByteArray& command, const QJsonObject& input = {}, int patienceMs = 2000);

bool netAnswers(const QByteArray& path);  // false: the program behind the mount is gone

struct Unsent {
    int files = 0;
    int tries = 0;  // the most often a file was refused
};
std::optional<Unsent> unsent(const QByteArray& path);  // on the connection a path lies in; nothing: it does not answer

struct Sent {
    QByteArray path;  // on a connection
    int files = -1;   // in a folder, all the way down; -1: it is a file itself
};
// Until the server has these: that nothing waits to be sent does not prove it,
// because rclone learns a moment later that a file is complete. So the server is
// asked. False with an error for people, or without one when halted.
bool waitSent(const QList<Sent>& what, const std::function<bool()>& halted, QString& error);

void forgetListing(const QByteArray& path);  // the next look at a folder asks the server again

}  // namespace core
