// Sidebar rows: home folders, bookmarks and disks.
#pragma once

#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

#include "core/drives.h"
#include "core/places.h"

class PlacesModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT

public:
    enum Role { TitleRole = Qt::UserRole + 1, GlyphRole, SectionRole, PathRole, EjectableRole, BusyRole, DimRole };

    explicit PlacesModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE int indexOf(const QByteArray& path) const;
    Q_INVOKABLE void open(int row);  // answers with ready(), for a disk once it is mounted
    Q_INVOKABLE void unlock(const QString& password);  // the disk of passwordWanted()
    Q_INVOKABLE void eject(int row);
    Q_INVOKABLE int diskOf(const QByteArray& path) const;  // row of the disk to eject that holds a folder, or -1

    static QString busName;  // of a connection made by a test, instead of the system bus

signals:
    void ready(const QByteArray& path);
    void passwordWanted(const QString& title);
    void passwordRefused(const QString& text);
    void leaving(const QByteArray& path);
    void notice(const QString& text);

private:
    const core::Drive* drive(int row) const;
    QString asked_;  // disk whose password is wanted

    QList<core::Place> places_;
    qsizetype homeCount_ = 0;
    core::Drives drives_;
    QList<core::Drive> shown_;
};
