#include "filemanagerbus.h"

#include <QUrl>

using namespace Qt::StringLiterals;

constexpr int kIdleMs = 10000;
constexpr int kUrisMost = 200;

FileManagerBus::FileManagerBus(Start start, QObject* parent) : QObject(parent), start_(std::move(start)) {
    timer_.setSingleShot(true);
    timer_.setInterval(kIdleMs);
    connect(&timer_, &QTimer::timeout, this, &FileManagerBus::idle);
    timer_.start();
}

bool FileManagerBus::registerOn(QDBusConnection bus) {
    return bus.registerObject(u"/org/freedesktop/FileManager1"_s, this, QDBusConnection::ExportScriptableSlots) &&
           bus.registerService(u"org.freedesktop.FileManager1"_s);
}

void FileManagerBus::open(QStringList args, const QStringList& uris, const QString& token) {
    timer_.start();
    qsizetype used = 0;
    args << u"--"_s;  // whatever they are called, they are no options
    for (const QString& u : uris)
        if (u.startsWith("file:///"_L1) && used++ < kUrisMost) args << u;
    if (used) start_(args, token);
}

void FileManagerBus::ShowFolders(const QStringList& uris, const QString& startupId) { open({}, uris, startupId); }
void FileManagerBus::ShowItems(const QStringList& uris, const QString& startupId) { open({u"--select"_s}, uris, startupId); }
// There is no window for these; seeing the file with its size and date comes closest.
void FileManagerBus::ShowItemProperties(const QStringList& uris, const QString& startupId) { ShowItems(uris, startupId); }
