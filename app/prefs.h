// What the window remembers between runs: ~/.config/filer/filer.conf.
#pragma once

#include <QObject>
#include <QtQml/qqmlregistration.h>

#include "core/dirreader.h"

class Prefs : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(int viewMode MEMBER viewMode_ NOTIFY changed)
    Q_PROPERTY(int iconSize MEMBER iconSize_ NOTIFY changed)

    Q_PROPERTY(QString archiveKind MEMBER archiveKind_ NOTIFY changed)  // the last one made, ".zip"

public:
    explicit Prefs(QObject* parent = nullptr);
    ~Prefs() override;  // writes the file once, when the window is gone

    static void load();  // before the first Browser exists
    static core::ViewOptions folderOptions;  // for the next tab
    static QByteArray chooserFolder;  // where another program was given a file last
    static void setFile(const QString& file);  // used by tests

signals:
    void changed();

private:
    static QString file_;
    QString archiveKind_;
    int viewMode_ = 0;
    int iconSize_ = 0;  // 0: the default of the theme
};
