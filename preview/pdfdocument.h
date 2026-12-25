// A PDF as a list of page sizes, and an item that draws one page when it is
// on screen.
#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QMutex>
#include <QPoint>
#include <QPointer>
#include <QRectF>
#include <QSet>
#include <QSizeF>
#include <QtQml/qqmlregistration.h>
#include <memory>

#include "imageitem.h"
#include "stopfile.h"

namespace Poppler {
class Document;
}

namespace preview {

// Shared by the model and the drawing threads; one of them works at a time.
struct PdfFile {
    ~PdfFile();
    QMutex mutex;
    std::unique_ptr<StopFile> device;  // poppler reads from it as it goes
    std::unique_ptr<Poppler::Document> doc;
    QList<QSizeF> pages;  // points
    bool locked = false;
};

// The text of a page in reading order. Every character has a box, as parts of
// the page; those of spaces and line breaks, which we add, are empty.
struct PageText {
    QString text;
    QList<QRectF> boxes;
};

std::shared_ptr<PdfFile> openPdf(const QByteArray& path, const StopFlag& stop);  // null: not readable
QImage drawPage(PdfFile& file, int page, QSize size, const StopFlag& stop);
std::shared_ptr<const PageText> readText(PdfFile& file, int page, const StopFlag& stop);  // null: stopped

}  // namespace preview

class PdfDocument : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Made by PreviewLoader")

public:
    enum Role { RatioRole = Qt::UserRole + 1 };

    explicit PdfDocument(std::shared_ptr<preview::PdfFile> file, QObject* parent = nullptr);
    ~PdfDocument() override;
    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override { return {{RatioRole, "ratio"}}; }
    const std::shared_ptr<preview::PdfFile>& file() const { return file_; }

    void loadText(int page);
    bool hasText(int page) const { return texts_.contains(page); }
    // Selected characters as one box per line. `to` below zero: up to the end.
    QList<QRectF> marks(int page, int from, int to) const;

    // Points are parts of the page.
    Q_INVOKABLE int positionAt(int page, qreal x, qreal y) const;
    Q_INVOKABLE bool hasTextAt(int page, qreal x, qreal y) const;
    Q_INVOKABLE QPoint wordAt(int page, int position) const;
    // Pages not read yet are read first, so the clipboard may get it a bit later.
    Q_INVOKABLE void copy(int page1, int from, int page2, int to);

signals:
    void textLoaded(int page);

private:
    QHash<int, std::shared_ptr<const preview::PageText>> texts_;
    QSet<int> asked_;
    preview::StopFlag stop_ = preview::makeStop();
    preview::StopFlag copying_;
    std::shared_ptr<preview::PdfFile> file_;
};

class PdfPage : public ImageItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(PdfDocument* document READ document WRITE setDocument NOTIFY sourceChanged)
    Q_PROPERTY(int page MEMBER page_ NOTIFY sourceChanged)
    Q_PROPERTY(bool textReady READ textReady NOTIFY textReadyChanged)

public:
    explicit PdfPage(QQuickItem* parent = nullptr);
    ~PdfPage() override;
    PdfDocument* document() const { return document_; }
    void setDocument(PdfDocument* document);
    bool textReady() const { return document_ && document_->hasText(page_); }
    Q_INVOKABLE QList<QRectF> marks(int from, int to) const;

signals:
    void textReadyChanged();
    void sourceChanged();

protected:
    void geometryChange(const QRectF& now, const QRectF& before) override;
    void updatePolish() override;

private:
    QPointer<PdfDocument> document_;
    int page_ = -1;
    QSize drawn_;
    preview::StopFlag stop_;
};
