// What is in an archive, as a tree whose folders open and close.
#pragma once

#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

namespace core {
struct ArchiveList;
}

class ArchiveRows : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Made by PreviewLoader")

public:
    enum Role { NameRole = Qt::UserRole + 1, IconRole, SizeRole, DepthRole, IsDirRole, OpenRole };

    // In order, everything inside a folder right after it.
    struct Node {
        QString name, icon, sizeText;
        int depth = 0;
        int end = 0;  // the first node that is not inside
        bool isDir = false, open = false;
    };

    using QAbstractListModel::QAbstractListModel;

    static QList<Node> build(const core::ArchiveList& list);  // takes a while, for a background thread
    void setNodes(const QList<Node>& nodes);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE void toggle(int row);

private:
    QList<int> visibleIn(int from, int to) const;

    QList<Node> nodes_;
    QList<int> shown_;
};
