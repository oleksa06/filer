// A PDF as a list of page sizes, and an item that draws one page when it is
// on screen.
#pragma once

#include <QAbstractListModel>
#include <QMutex>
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

std::shared_ptr<PdfFile> openPdf(const QByteArray& path, const StopFlag& stop);  // null: not readable
QImage drawPage(PdfFile& file, int page, QSize size, const StopFlag& stop);

}  // namespace preview

class PdfDocument : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Made by PreviewLoader")

public:
    enum Role { RatioRole = Qt::UserRole + 1 };

    explicit PdfDocument(std::shared_ptr<preview::PdfFile> file, QObject* parent = nullptr);
    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override { return {{RatioRole, "ratio"}}; }
    const std::shared_ptr<preview::PdfFile>& file() const { return file_; }

private:
    std::shared_ptr<preview::PdfFile> file_;
};

class PdfPage : public ImageItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(PdfDocument* document MEMBER document_ NOTIFY sourceChanged)
    Q_PROPERTY(int page MEMBER page_ NOTIFY sourceChanged)

public:
    explicit PdfPage(QQuickItem* parent = nullptr);
    ~PdfPage() override;

signals:
    void sourceChanged();

protected:
    void geometryChange(const QRectF& now, const QRectF& before) override;
    void updatePolish() override;

private:
    PdfDocument* document_ = nullptr;
    int page_ = -1;
    QSize drawn_;
    preview::StopFlag stop_;
};
