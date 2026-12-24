// Loads what the preview shows for one file. The interface sees a new file
// only when it is ready, or as "loading" if that takes noticeably long.
#pragma once

#include <QImage>
#include <QObject>
#include <QStringListModel>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlregistration.h>
#include <memory>

#include "pdfdocument.h"
#include "stopfile.h"

namespace preview {
struct Content;
}

class PreviewLoader : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QByteArray path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(QSize bound MEMBER bound_ NOTIFY boundChanged)  // pixels; pictures are decoded no larger
    Q_PROPERTY(Kind kind READ kind NOTIFY loaded)
    Q_PROPERTY(bool busy READ busy NOTIFY loaded)
    Q_PROPERTY(QString note READ note NOTIFY loaded)  // why there is no better preview
    Q_PROPERTY(QString name READ name NOTIFY loaded)
    Q_PROPERTY(QString type READ type NOTIFY loaded)
    Q_PROPERTY(QString iconName READ iconName NOTIFY loaded)
    Q_PROPERTY(QString sizeText READ sizeText NOTIFY loaded)
    Q_PROPERTY(QString modified READ modified NOTIFY loaded)
    Q_PROPERTY(QString created READ created NOTIFY loaded)
    Q_PROPERTY(QString details READ details NOTIFY loaded)  // "3024 × 4032", "12 pages"
    Q_PROPERTY(QImage image READ image NOTIFY loaded)
    Q_PROPERTY(QSize imageSize READ imageSize NOTIFY loaded)
    Q_PROPERTY(QStringListModel* lines READ lines CONSTANT)
    Q_PROPERTY(bool truncated READ truncated NOTIFY loaded)
    Q_PROPERTY(PdfDocument* pdf READ pdf NOTIFY loaded)
    Q_PROPERTY(QUrl media READ media NOTIFY loaded)
    Q_PROPERTY(bool video READ video NOTIFY loaded)

public:
    enum Kind { None, Info, Folder, Image, Pdf, Media, Text };
    Q_ENUM(Kind)

    explicit PreviewLoader(QObject* parent = nullptr);
    ~PreviewLoader() override;

    QByteArray path() const { return path_; }
    void setPath(const QByteArray& path);  // empty: let everything go

    Kind kind() const;
    bool busy() const { return busy_; }
    QString note() const;
    QString name() const;
    QString type() const;
    QString iconName() const;
    QString sizeText() const;
    QString modified() const;
    QString created() const;
    QString details() const;
    QImage image() const;
    QSize imageSize() const;
    QStringListModel* lines() { return &lines_; }
    bool truncated() const;
    PdfDocument* pdf() const { return pdf_.get(); }
    QUrl media() const;
    bool video() const;

signals:
    void pathChanged();
    void boundChanged();
    void loaded();

private:
    void publish(const std::shared_ptr<const preview::Content>& content);

    QByteArray path_;
    QSize bound_{1920, 1200};
    bool busy_ = false;
    std::shared_ptr<const preview::Content> content_;
    QStringListModel lines_;
    std::unique_ptr<PdfDocument> pdf_;
    preview::StopFlag stop_;
    QTimer slow_;
};
