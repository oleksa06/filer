// What the user does to files: clipboard, trash, renaming, undo. One for the
// whole window. As a model it lists the work that takes long enough to be seen.
#pragma once

#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QColor>
#include <QImage>
#include <QPointer>
#include <QSet>
#include <QtQml/qqmlregistration.h>

#include "browser.h"
#include "core/opqueue.h"

class QMimeData;
class QQuickItem;

class Operations : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)     // files of ours are held by the mouse
    Q_PROPERTY(bool accepting READ accepting WRITE setAccepting NOTIFY acceptingChanged)  // files can be dropped on us
    Q_PROPERTY(QVariantList packKinds READ packKinds NOTIFY packKindsChanged)  // {end, name, about, locks, ready}
    Q_PROPERTY(int cutSerial READ cutSerial NOTIFY cutChanged)

public:
    enum Role { JobRole = Qt::UserRole + 1, TitleRole, DetailRole, PartRole, StoppingRole };
    enum Choice { Skip, Replace, KeepBoth, Merge, Cancel };  // same order as core::Answer::Choice
    Q_ENUM(Choice)

    enum DropChoice { DropCopy, DropMove, ByDisk };  // moved on the same disk, copied to another one

    explicit Operations(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(rows_.size()); }
    bool busy() const { return queue_.busy(); }
    int cutSerial() const { return cutSerial_; }
    bool dragging() const { return dragging_; }
    bool accepting() const { return accepting_; }
    void setAccepting(bool on);

    // Files on this computer that a clipboard or a drag holds; nothing from the network.
    static bool hasFiles(const QMimeData* data);
    static QList<QByteArray> filesOf(const QMimeData* data, bool* cut = nullptr);

    // Hands the selected files to the mouse; comes back when they are let go.
    Q_INVOKABLE void drag(QQuickItem* view, Browser* from, const QImage& icon, qreal ratio, const QColor& fill, const QColor& ink, int fontSize);
    void drop(Browser* to, const QList<QByteArray>& files, const QByteArray& target, DropChoice choice);

    // About the selected files of a browser.
    Q_INVOKABLE void copy(Browser* from, bool cut = false);
    Q_INVOKABLE void paste(Browser* to);
    Q_INVOKABLE bool canPaste() const;
    Q_INVOKABLE void trash(Browser* from);
    Q_INVOKABLE void remove(Browser* from);      // for good: asks with wantsConsent()
    Q_INVOKABLE void emptyTrash(Browser* from);  // the same
    Q_INVOKABLE void consent();
    Q_INVOKABLE void putBack(Browser* from);
    Q_INVOKABLE void rename(Browser* from, const QByteArray& path, const QString& name);
    Q_INVOKABLE void askPack(Browser* from);  // answers with packWanted()
    Q_INVOKABLE void pack(const QString& name, const QString& password);  // what askPack() was about; the end of the name says the kind
    Q_INVOKABLE void extract(Browser* from, const QString& password = {});
    Q_INVOKABLE void unlock(const QString& password);  // the archives of passwordWanted()
    Q_INVOKABLE void leaveLocked();
    void extractArchive(const core::OpRequest& request, Browser* origin);
    Q_INVOKABLE void releaseCopies();
    Q_INVOKABLE void newFolder(Browser* in);
    Q_INVOKABLE void undo(Browser* from, int record = 0);  // 0: the last one
    Q_INVOKABLE void stop(int job);
    Q_INVOKABLE void stopAll();
    Q_INVOKABLE void answer(Operations::Choice choice, bool forAll);
    Q_INVOKABLE bool isCut(Browser* browser, int row, int serial) const;  // the serial only makes bindings notice

signals:
    void countChanged();
    void busyChanged();
    void cutChanged();
    void draggingChanged();
    void acceptingChanged();
    void notice(const QString& text);              // did not work
    void done(const QString& text, int record);    // worked; record: can be undone, or 0
    void failed(const QString& title, const QStringList& lines);
    void wantsConsent(const QString& title, const QString& text, const QString& action);
    void packKindsChanged();
    void packWanted(const QString& title, const QString& name);
    void passwordWanted(const QString& title, bool again);  // again: the last one was wrong
    void conflict(const QVariantMap& about);       // answer() is awaited
    void conflictGone();

private:
    QVariantList packKinds() const;
    void lookForTools();
    struct Row {
        int job;
        QString title, detail;
        double part = 0;
        bool stopping = false;
        bool operator==(const Row&) const = default;
    };
    struct Started {
        QPointer<Browser> origin;
        QElapsedTimer since;
        bool unlocking = false;
        core::OpRequest retry;  // the destination and member selection survive a password prompt
        QString what;  // "“photo.jpg”" or "12 items"
        qint64 spedBytes = 0, spedMs = 0;
        double speed = 0;  // bytes per ms
    };
    struct Record {
        int id;
        QList<core::OpChange> changes;
    };
    void add(const core::OpRequest& request, Browser* origin, qsizetype count, const QByteArray& first);
    void refresh();
    void finish(int job, core::OpKind kind, const core::OpResult& result);
    void showConflict();
    QString detailOf(const core::OpQueue::Status& s, Started& started) const;

    core::OpQueue queue_;
    QList<Row> rows_;
    QHash<int, Started> started_;
    QList<std::pair<int, core::Conflict>> conflicts_;  // the first one is being shown
    QList<Record> records_;
    int lastRecord_ = 0;
    bool wasBusy_ = false;

    struct Locked {
        core::OpRequest request;
        QPointer<Browser> origin;
        bool again;
    };
    void askPassword();
    QList<Locked> locked_;
    QList<std::shared_ptr<QTemporaryDir>> copies_;
    QList<QByteArray> packing_;
    QByteArray packTo_;
    QPointer<Browser> packFrom_;
    bool sevenZip_ = false, rar_ = false;  // are installed
    core::OpRequest asked_;  // waits for consent()
    QPointer<Browser> askedFrom_;

    QSet<QByteArray> cut_;
    int cutSerial_ = 0;
    bool settingClipboard_ = false;
    bool dragging_ = false, accepting_ = true;
};
