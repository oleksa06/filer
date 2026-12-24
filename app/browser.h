// One open location: its folder model, history, current row and scroll place.
#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include "core/dirmodel.h"

struct DirModelForeign {
    Q_GADGET
    QML_FOREIGN(core::DirModel)
    QML_NAMED_ELEMENT(DirModel)
    QML_UNCREATABLE("Owned by Browser")
};

class Browser : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by Tabs")
    Q_PROPERTY(core::DirModel* model READ model CONSTANT)
    Q_PROPERTY(QByteArray location READ location NOTIFY locationChanged)
    Q_PROPERTY(QString locationText READ locationText NOTIFY locationChanged)
    Q_PROPERTY(QString title READ title NOTIFY locationChanged)
    Q_PROPERTY(QStringList crumbs READ crumbs NOTIFY locationChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY locationChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY locationChanged)
    Q_PROPERTY(int currentRow READ currentRow WRITE setCurrentRow NOTIFY currentRowChanged)
    Q_PROPERTY(SortKey sortKey READ sortKey NOTIFY sortChanged)
    Q_PROPERTY(bool sortDescending READ sortDescending NOTIFY sortChanged)
    Q_PROPERTY(bool showHidden READ showHidden WRITE setShowHidden NOTIFY showHiddenChanged)

public:
    enum SortKey { ByName, ByDate, BySize, ByKind };  // same order as core::SortKey
    Q_ENUM(SortKey)

    explicit Browser(QObject* parent = nullptr);

    core::DirModel* model() { return &model_; }
    QByteArray location() const { return model_.path(); }
    QString locationText() const { return core::displayName(location()); }
    QString title() const;
    QStringList crumbs() const;
    bool canGoBack() const { return pos_ > 0; }
    bool canGoForward() const { return pos_ + 1 < history_.size(); }
    int currentRow() const { return currentRow_; }
    void setCurrentRow(int row);
    SortKey sortKey() const { return SortKey(model_.options().order.key); }
    bool sortDescending() const { return model_.options().order.descending; }
    bool showHidden() const { return model_.options().showHidden; }
    void setShowHidden(bool on);

    void start(const QByteArray& path);  // the first folder, without history

    Q_INVOKABLE void open(const QByteArray& path);
    Q_INVOKABLE void openText(const QString& text);  // typed by hand: ~, relative, file://
    Q_INVOKABLE QByteArray rowPath(int row) const { return model_.entryPath(row); }
    Q_INVOKABLE void openRow(int row);               // enters a folder, starts an application for a file
    Q_INVOKABLE void openRowWith(int row, const QString& appId);
    Q_INVOKABLE void listApps(int row);  // answers with appsListed()
    Q_INVOKABLE void openCrumb(int index);
    Q_INVOKABLE void back();
    Q_INVOKABLE void forward();
    Q_INVOKABLE void up();
    Q_INVOKABLE void reload() { model_.reload(); }
    Q_INVOKABLE void sortBy(Browser::SortKey key);  // the same key again flips the order

    // The first visible file and how far it is scrolled off, remembered for
    // every folder until the program ends.
    Q_INVOKABLE void rememberPlace(int row, double offset);  // row 0, offset 0: the top
    Q_INVOKABLE int placeRow() const;                       // -1: not there (yet)
    Q_INVOKABLE double placeOffset() const;
    Q_INVOKABLE bool takeReveal();  // true once after a move that chose the current row itself

    static QByteArray startPath;    // where the first window opens
    static QByteArray startSelect;  // a file to select there

signals:
    void locationChanged();
    void currentRowChanged();
    void sortChanged();
    void showHiddenChanged();
    void appsListed(int row, const QVariantList& apps);  // {id, name, icon}
    void textAccepted();
    void problem(const QString& text);

private:
    void go(const QByteArray& path, const QByteArray& select = {});
    void openPath(const QByteArray& path, const QString& appId);
    void setRow(int row);
    void syncRow();
    QList<QByteArray> crumbPaths() const;

    core::DirModel model_;
    QList<QByteArray> history_;
    qsizetype pos_ = -1;
    QByteArray currentName_;  // survives re-sorting and re-reading
    int currentRow_ = -1;
    bool reveal_ = false;
};
