// Text of a preview, line by line. Very long lines are cut into pieces for the
// view, and glued together again when copied.
#pragma once

#include <QAbstractListModel>
#include <QPoint>
#include <QtQml/qqmlregistration.h>

class TextLines : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Made by PreviewLoader")

public:
    struct Line {
        QString text;
        bool continues = false;  // the next piece belongs to the same line
    };

    using QAbstractListModel::QAbstractListModel;

    static QList<Line> split(const QString& text);
    void setLines(const QList<Line>& lines);
    const QList<Line>& lines() const { return lines_; }

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;

    Q_INVOKABLE int length(int row) const;
    // Ends of the word at a position; both are the position itself where there is none.
    Q_INVOKABLE QPoint wordAt(int row, int column) const;
    // From one position to another, in either order.
    Q_INVOKABLE QString text(int row1, int column1, int row2, int column2) const;
    Q_INVOKABLE void copy(int row1, int column1, int row2, int column2) const;

private:
    QList<Line> lines_;
};
