// A place where files can be dropped: a folder on screen, a tab, a row of the
// sidebar. From this program or from another one.
#pragma once

#include <QHash>
#include <QPointer>
#include <QQuickItem>

#include "browser.h"

class QDropEvent;
class QMimeData;

class DropSpot : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariant target READ target WRITE setTarget NOTIFY targetChanged)  // the folder; empty: nothing fits here
    Q_PROPERTY(Browser* browser MEMBER browser_)          // where the user will look for the files
    Q_PROPERTY(bool present READ present NOTIFY presentChanged)  // files are held above it
    Q_PROPERTY(bool over READ over NOTIFY overChanged)    // and may be dropped
    Q_PROPERTY(QPointF at READ at NOTIFY atChanged)

public:
    explicit DropSpot(QQuickItem* parent = nullptr);

    QVariant target() const { return target_; }
    void setTarget(const QVariant& path);
    bool present() const { return present_; }
    bool over() const { return over_; }
    QPointF at() const { return at_; }

signals:
    void targetChanged();
    void presentChanged();
    void overChanged();
    void atChanged();

protected:
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void follow(const QDropEvent* e);
    void leave();
    void update();
    void learnDisk();
    Qt::DropAction decide() const;

    QByteArray target_;
    QPointer<Browser> browser_;
    QList<QByteArray> files_;
    QHash<QByteArray, bool> sameDisk_;  // by target, as far as known
    QSet<QByteArray> asked_;
    int visit_ = 0;
    Qt::DropActions possible_;
    Qt::KeyboardModifiers keys_;
    bool present_ = false, over_ = false;
    QPointF at_;
};
