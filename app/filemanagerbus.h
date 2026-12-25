// "Show in folder" of browsers and other programs: org.freedesktop.FileManager1.
// D-Bus starts `filer --file-manager` when somebody asks; it opens windows and
// goes away again.
#pragma once

#include <QDBusConnection>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <functional>

class FileManagerBus : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.FileManager1")

public:
    using Start = std::function<void(const QStringList& args, const QString& token)>;
    // `start` opens a window; the token lets it come to the front.
    explicit FileManagerBus(Start start, QObject* parent = nullptr);
    bool registerOn(QDBusConnection bus);  // false: somebody else does this already

signals:
    void idle();

public slots:
    Q_SCRIPTABLE void ShowFolders(const QStringList& uris, const QString& startupId);
    Q_SCRIPTABLE void ShowItems(const QStringList& uris, const QString& startupId);
    Q_SCRIPTABLE void ShowItemProperties(const QStringList& uris, const QString& startupId);

private:
    void open(QStringList args, const QStringList& uris, const QString& token);
    Start start_;
    QTimer timer_;
};
