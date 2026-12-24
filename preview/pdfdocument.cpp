#include "pdfdocument.h"

#include <poppler-qt6.h>

#include <QQuickWindow>
#include <QThreadPool>
#include <QtConcurrentRun>

namespace preview {

PdfFile::~PdfFile() { doc.reset(); }

// Off the interface thread: closing a large document takes a while, too.
static QThreadPool* pdfPool() {
    static QThreadPool* pool = [] {
        auto* p = new QThreadPool;
        p->setMaxThreadCount(2);
        return p;
    }();
    return pool;
}

std::shared_ptr<PdfFile> openPdf(const QByteArray& path, const StopFlag& stop) {
    auto f = std::make_shared<PdfFile>();
    // The flag of the opening job must not break reads that come later.
    f->device = std::make_unique<StopFile>(path, nullptr);
    if (!f->device->isOpen()) return nullptr;
    f->doc = Poppler::Document::load(f->device.get());
    if (!f->doc) return nullptr;
    f->locked = f->doc->isLocked();
    if (f->locked) return f;
    f->doc->setRenderHint(Poppler::Document::Antialiasing);
    f->doc->setRenderHint(Poppler::Document::TextAntialiasing);
    const int n = f->doc->numPages();
    f->pages.reserve(n);
    for (int i = 0; i < n && !stop->load(); ++i) {
        const auto page = f->doc->page(i);
        const QSizeF s = page ? page->pageSizeF() : QSizeF();
        f->pages.append(s.isEmpty() ? QSizeF(595, 842) : s);
    }
    return f;
}

QImage drawPage(PdfFile& file, int page, QSize size, const StopFlag& stop) {
    const QMutexLocker lock(&file.mutex);
    if (stop->load() || page < 0 || page >= file.pages.size() || size.isEmpty()) return {};
    const auto p = file.doc->page(page);
    if (!p) return {};
    const double dpi = 72.0 * size.width() / file.pages[page].width();
    const QImage image = p->renderToImage(
        dpi, dpi, 0, 0, size.width(), size.height(), Poppler::Page::Rotate0, nullptr, nullptr,
        [](const QVariant& flag) { return static_cast<std::atomic_bool*>(flag.value<void*>())->load(); },
        QVariant::fromValue(static_cast<void*>(stop.get())));
    return stop->load() ? QImage() : image;
}

}  // namespace preview

PdfDocument::PdfDocument(std::shared_ptr<preview::PdfFile> file, QObject* parent)
    : QAbstractListModel(parent), file_(std::move(file)) {}

int PdfDocument::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(file_->pages.size()); }

QVariant PdfDocument::data(const QModelIndex& index, int role) const {
    if (role != RatioRole || index.row() < 0 || index.row() >= file_->pages.size()) return {};
    const QSizeF s = file_->pages[index.row()];
    return s.height() / s.width();
}

PdfPage::PdfPage(QQuickItem* parent) : ImageItem(parent) {
    connect(this, &PdfPage::sourceChanged, this, [this] {
        drawn_ = {};
        polish();
    });
}

PdfPage::~PdfPage() {
    if (stop_) *stop_ = true;
}

void PdfPage::geometryChange(const QRectF& now, const QRectF& before) {
    ImageItem::geometryChange(now, before);
    if (now.size() != before.size()) polish();
}

void PdfPage::updatePolish() {
    if (!document_ || page_ < 0 || !window() || width() <= 0 || height() <= 0) return;
    const QSize size = (QSizeF(width(), height()) * window()->effectiveDevicePixelRatio()).toSize();
    if (size == drawn_) return;
    drawn_ = size;
    if (stop_) *stop_ = true;
    stop_ = preview::makeStop();
    QtConcurrent::run(preview::pdfPool(), [file = document_->file(), page = page_, size, stop = stop_] {
        return preview::drawPage(*file, page, size, stop);
    }).then(this, [this, stop = stop_](const QImage& image) {
        if (!*stop) setImage(image);
    });
}
