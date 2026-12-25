// Opens files with the applications of the system.
#pragma once

#include <QByteArray>
#include <QFuture>
#include <QList>
#include <QString>

namespace core {

struct App {
    QString id;  // "org.gnome.Loupe.desktop"
    QString name;
    QString iconName;
    bool isDefault = false;
};

struct OpenResult {
    QString error;            // for people; empty when the application was started
    bool noDefault = false;  // nothing is set up for this type
};

// Everything runs on a worker thread. Defaults are only read, never changed.
QFuture<QList<App>> appsFor(const QByteArray& path);
QFuture<OpenResult> openFile(const QByteArray& path, const QString& appId = {});  // empty: the default one

// Several at once: files with the same application go to it together.
QFuture<OpenResult> openFiles(const QList<QByteArray>& paths, const QString& appId = {});

// "Exec=" of a desktop file as arguments, with %f, %u and friends filled in.
QList<QByteArray> expandExec(const QByteArray& exec, const QByteArray& path, const QByteArray& name);

}  // namespace core
