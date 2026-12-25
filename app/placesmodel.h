// Sidebar rows: home folders, bookmarks, disks, phones, clouds and servers.
#pragma once

#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

#include "core/drives.h"
#include "core/phones.h"
#include "core/places.h"
#include "core/remotes.h"

class PlacesModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT

public:
    enum Role { TitleRole = Qt::UserRole + 1, GlyphRole, SectionRole, PathRole, EjectableRole, BusyRole, DimRole, RemovableRole };

    explicit PlacesModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE int indexOf(const QByteArray& path) const;
    Q_INVOKABLE void open(int row);  // answers with ready(), for a disk or server once it is mounted
    Q_INVOKABLE void unlock(const QString& password);  // what passwordWanted() was about
    Q_INVOKABLE void eject(int row);
    Q_INVOKABLE int diskOf(const QByteArray& path) const;  // row to eject that holds a folder, or -1

    // Clouds and servers.
    Q_INVOKABLE QString freeName(const QString& wanted) const { return core::Remotes::freeName(wanted, remotes_.list()); }
    Q_INVOKABLE void addCloud(const QString& name, const QString& type) { remotes_.addCloud(name, type); }
    Q_INVOKABLE void addServer(const QString& name, const QString& type, const QString& address, const QString& user, const QString& password) {
        remotes_.addServer(name, {type, address, user}, password);
    }
    Q_INVOKABLE void cancelAdd() { remotes_.cancelAdd(); }
    Q_INVOKABLE void trust() { remotes_.trust(host_); }  // the server of hostUnknown()
    Q_INVOKABLE bool isRemovable(int row) const;
    Q_INVOKABLE QString titleOf(int row) const { return data(index(row), TitleRole).toString(); }
    Q_INVOKABLE void remove(const QString& name) { remotes_.remove(name); }

    static QString busName;  // of a connection made by a test, instead of the system bus

signals:
    void ready(const QByteArray& path);
    void passwordWanted(const QString& title, bool server);
    void passwordRefused(const QString& text, const QString& server);  // server: its name, or empty for a disk
    void leaving(const QByteArray& path);
    void notice(const QString& text);
    void connectWanted();
    void added();
    void addFailed(const QString& text);
    void hostUnknown(const QString& title, const QString& fingerprint);

private:
    enum Kind { Disk, Phone, Net, NewNet };
    struct Shown {
        Kind kind;
        QString id, title, glyph;
        QByteArray path;  // empty: not mounted
        bool ejectable = false, busy = false;
        bool operator==(const Shown&) const = default;
    };
    void rebuild();
    const Shown* shown(int row) const;

    QList<core::Place> places_;
    qsizetype homeCount_ = 0;
    core::Drives drives_;
    core::Phones phones_;
    core::Remotes remotes_;
    QList<Shown> shown_;
    QString asked_;  // whose password is wanted
    bool askedServer_ = false;
    QString host_;
};
