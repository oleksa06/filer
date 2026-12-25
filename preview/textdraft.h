// A text file while it is edited in a TextEdit: read and saved in the background.
#pragma once

#include <QObject>
#include <QPointer>
#include <QQuickTextDocument>
#include <QtQml/qqmlregistration.h>

#include "core/textfile.h"

class TextDraft : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool saving READ saving NOTIFY savingChanged)

public:
    using QObject::QObject;

    Q_INVOKABLE void open(const QByteArray& path);  // answers with opened() or refused()
    Q_INVOKABLE void close();                       // forgets all of it
    Q_INVOKABLE QString text() const { return file_.text; }
    // The document has been given text(). False if it does not keep every character of it.
    Q_INVOKABLE bool begin(QQuickTextDocument* document);
    Q_INVOKABLE int positionOf(int line, int column) const;
    Q_INVOKABLE int lineAt(int position) const;

    // One of the signals below follows, unless a save is under way already.
    Q_INVOKABLE void save(bool force = false, bool utf8 = false);
    bool saving() const { return saving_; }

signals:
    void opened();
    void refused(const QString& why);
    void savingChanged();
    void saved();
    void changed(bool gone);  // on disk, by somebody else
    void unfit();             // characters the old code of the file does not know
    void failed(const QString& why);

private:
    QString current() const;

    QByteArray path_;
    core::TextFile file_;
    QPointer<QQuickTextDocument> document_;
    int serial_ = 0;  // of the file: answers about an earlier one are dropped
    bool saving_ = false;
};
