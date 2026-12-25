// The open tabs. Each owns a Browser that stays alive while hidden, so a tab
// keeps its place and follows its folder.
#pragma once

#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

#include "browser.h"

class Tabs : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentChanged)
    Q_PROPERTY(Browser* current READ current NOTIFY currentChanged)

public:
    enum Role { BrowserRole = Qt::UserRole + 1 };

    explicit Tabs(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(tabs_.size()); }
    int currentIndex() const { return current_; }
    void setCurrentIndex(int index);
    Browser* current() const { return tabs_.value(current_); }

    Q_INVOKABLE void add();                           // same folder as the current tab
    Q_INVOKABLE void addRow(Browser* from, int row);  // a folder in the background
    Q_INVOKABLE void close(int index);                // never the last one: that is closing the window
    Q_INVOKABLE void leave(const QByteArray& dir);    // tabs inside go home
    Q_INVOKABLE void next(int step);

    struct Start {
        QByteArray path;
        QList<QByteArray> select;
    };
    static QList<Start> startMore;  // tabs beside the first one
    Q_INVOKABLE void applyShowOnly();

signals:
    void countChanged();
    void currentChanged();

private:
    void insert(int at, const QByteArray& path, const QList<QByteArray>& select = {});

    QList<Browser*> tabs_;
    int current_ = 0;
};
