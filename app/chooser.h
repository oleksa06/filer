// Filer as the window in which another program lets people open or save a file:
//   filer --choose '{"mode":"save","name":"letter.txt"}'     ("-": the same from its input)
// The answer is printed as {"uris":[...],"filter":0}, and the exit code is 0.
// Without one it is 1. Nothing is written: that is up to the program that asked.
//
// mode      open, folder or save
// multiple  several files or folders
// title, accept   what the window is for, and the text of its button
// folder, file    where to begin and what to select, percent-encoded like in a URI
// name      a suggestion for saving
// filters   [{"name":"Pictures","globs":["*.png"],"mimes":["image/*"]}]
// filter    which of them comes first
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include "browser.h"
#include "core/showonly.h"

class Chooser : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool active READ active CONSTANT)
    Q_PROPERTY(Mode mode READ mode CONSTANT)
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QString accept READ accept CONSTANT)
    Q_PROPERTY(QString name READ name CONSTANT)
    Q_PROPERTY(QStringList filters READ filters CONSTANT)
    Q_PROPERTY(int filter READ filter WRITE setFilter NOTIFY filterChanged)

public:
    enum Mode { Open, Folder, Save };
    Q_ENUM(Mode)

    struct Request {
        bool active = false;
        Mode mode = Open;
        bool multiple = false;
        QString title, accept, name;
        QByteArray folder, file;
        QStringList filterNames;
        QList<core::ShowOnly> filters;
        int filter = 0;
    };
    static bool parse(const QByteArray& json, Request& out);  // false: not a request
    static void begin(const Request& request);                // before the window is loaded
    static QByteArray answer;                                 // empty: none was given

    explicit Chooser(QObject* parent = nullptr) : QObject(parent) {}

    bool active() const { return request_.active; }
    Mode mode() const { return request_.mode; }
    QString title() const;
    QString accept() const;
    QString name() const { return request_.name; }
    QStringList filters() const { return request_.filterNames; }
    int filter() const { return request_.filter; }
    void setFilter(int index);

    // Whether the button would do something. The serial only makes bindings notice.
    Q_INVOKABLE bool ready(Browser* browser, const QString& name, int serial) const;
    // Answers with finished(), wantsReplace() or refused(), or enters a folder.
    Q_INVOKABLE void submit(Browser* browser, const QString& name);
    Q_INVOKABLE void replace();  // agreed to wantsReplace()
    Q_INVOKABLE QString nameOf(Browser* browser, int row) const;  // to save over it; empty for folders

signals:
    void filterChanged();
    void finished();
    void wantsReplace(const QString& name, const QString& folder);
    void refused(const QString& text);

private:
    void finish(const QList<QByteArray>& paths);
    static Request request_;
    QByteArray asked_;
};
