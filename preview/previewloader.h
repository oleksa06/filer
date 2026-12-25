// Loads what the preview shows for one file. The interface sees a new file
// only when it is ready, or as "loading" if that takes noticeably long.
#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlregistration.h>
#include <memory>

#include "archiverows.h"
#include "pdfdocument.h"
#include "stopfile.h"
#include "textlines.h"

namespace preview {
struct Content;
class Movie;
}

class PreviewLoader : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QByteArray path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(QSize bound MEMBER bound_ NOTIFY boundChanged)  // pixels; pictures are decoded no larger
    Q_PROPERTY(int serial READ serial NOTIFY serialChanged)  // another file is shown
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
    Q_PROPERTY(QImage image READ image NOTIFY imageChanged)  // moves by itself in a GIF
    Q_PROPERTY(int decodedWidth READ decodedWidth NOTIFY imageChanged)  // of `image`, in pixels
    Q_PROPERTY(QSize imageSize READ imageSize NOTIFY loaded)
    Q_PROPERTY(TextLines* lines READ lines CONSTANT)
    Q_PROPERTY(ArchiveRows* archive READ archive CONSTANT)
    Q_PROPERTY(bool editable READ editable NOTIFY loaded)  // all of it is text, or it is empty
    Q_PROPERTY(bool locked READ locked NOTIFY loaded)  // an archive that unlock() can open
    Q_PROPERTY(bool truncated READ truncated NOTIFY loaded)
    Q_PROPERTY(PdfDocument* pdf READ pdf NOTIFY loaded)
    Q_PROPERTY(QUrl media READ media NOTIFY loaded)
    Q_PROPERTY(bool video READ video NOTIFY loaded)

public:
    enum Kind { None, Info, Folder, Image, Pdf, Media, Text, Archive };
    Q_ENUM(Kind)

    explicit PreviewLoader(QObject* parent = nullptr);
    ~PreviewLoader() override;

    QByteArray path() const { return path_; }
    void setPath(const QByteArray& path);  // empty: let everything go

    // Loads it again with a password, which is kept only as long as the file is shown.
    Q_INVOKABLE void unlock(const QString& password);
    Q_INVOKABLE QString password() const { return password_; }
    bool locked() const;
    bool editable() const;
    Q_INVOKABLE void reload() { if (!path_.isEmpty()) start(); }

    // The picture in all its detail, for looking closer. Arrives as another loaded().
    Q_INVOKABLE void refine();
    Q_INVOKABLE bool isBelow(const QByteArray& dir) const { return path_.startsWith(dir); }

    int serial() const { return serial_; }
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
    QImage image() const { return image_; }
    int decodedWidth() const { return image().width(); }
    QSize imageSize() const;
    TextLines* lines() { return &lines_; }
    ArchiveRows* archive() { return &archive_; }
    bool truncated() const;
    PdfDocument* pdf() const { return pdf_.get(); }
    QUrl media() const;
    bool video() const;

signals:
    void pathChanged();
    void boundChanged();
    void loaded();
    void imageChanged();
    void serialChanged();
    void unlockWanted();  // sent by the view of a locked file

private:
    void start();
    void setImage(const QImage& image);
    void playNext(const std::shared_ptr<preview::Movie>& movie);
    void publish(const std::shared_ptr<const preview::Content>& content);

    QByteArray path_;
    QString password_;
    QSize bound_{1920, 1200};
    bool busy_ = false;
    bool refined_ = false;
    int serial_ = 0;
    std::shared_ptr<const preview::Content> content_;
    QImage image_;
    QElapsedTimer shown_;  // the current frame, for
    int delay_ = 0;        // this long
    TextLines lines_;
    ArchiveRows archive_;
    std::unique_ptr<PdfDocument> pdf_;
    preview::StopFlag stop_;
    QTimer slow_;
};
