// Sidebar rows. Drives join in step 4.
#pragma once

#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

#include "core/places.h"

class PlacesModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT

public:
    enum Role { TitleRole = Qt::UserRole + 1, GlyphRole, SectionRole, PathRole };

    explicit PlacesModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE int indexOf(const QByteArray& path) const;

private:
    QList<core::Place> places_;
    qsizetype homeCount_ = 0;
};
