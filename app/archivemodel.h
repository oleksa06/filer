#pragma once

#include <QAbstractListModel>
#include <QProcess>
#include <QtQml/qqmlregistration.h>

#include "core/archiveindex.h"
#include "operations.h"

class ArchiveModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool opened READ opened NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString folder READ folder NOTIFY changed)
    Q_PROPERTY(QString destination READ destination NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool more READ more NOTIFY changed)
    Q_PROPERTY(int selected READ selected NOTIFY selectionChanged)
    Q_PROPERTY(bool choosing READ choosing NOTIFY changed)

public:
    using QAbstractListModel::QAbstractListModel;
    ~ArchiveModel() override;
    enum Role { Name = Qt::UserRole + 1, Icon, Kind, Size, Directory, Where, Selected };
    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool opened() const { return !path_.isEmpty(); }
    bool loading() const { return loading_; }
    bool more() const { return index_.more; }
    bool choosing() const { return !chooser_.isNull(); }
    QString error() const { return index_.error; }
    QString title() const;
    QString folder() const;
    QString destination() const;
    int selected() const { return int(selected_.size()); }

    Q_INVOKABLE void open(const QByteArray& path);
    Q_INVOKABLE void close();
    Q_INVOKABLE void load(const QString& password);
    Q_INVOKABLE void search(const QString& query);
    Q_INVOKABLE void choose(int row, bool toggle, bool extend);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void up();
    Q_INVOKABLE void activate(int row, Operations* ops);
    Q_INVOKABLE void chooseDestination();
    Q_INVOKABLE void extract(Operations* ops, Browser* origin, bool selection);

signals:
    void changed();
    void selectionChanged();
    void locked(bool again);
    void ready();
    void problem(const QString& message);

private:
    void show(const core::EntryList& entries);
    void select(QSet<int> rows);
    void cancel();
    QByteArray path_, folder_, destination_, password_;
    core::ArchiveIndex index_;
    core::EntryList rows_;
    QSet<int> selected_;
    int anchor_ = -1;
    QPointer<QProcess> chooser_;
    bool loading_ = false, searching_ = false;
    std::shared_ptr<std::atomic_bool> stop_;
};
