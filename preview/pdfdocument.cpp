#include "pdfdocument.h"

#include <poppler-qt6.h>

#include <QClipboard>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QThreadPool>
#include <QtConcurrentRun>

#include "textlines.h"

namespace preview {

constexpr double kMostPixels = 16e6;  // of one drawn page: 64 MB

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

static bool leftToRight(const QString& s) {
    for (const QChar c : s) {
        const auto d = c.direction();
        if (d == QChar::DirR || d == QChar::DirAL || (d >= QChar::DirLRE && d <= QChar::DirPDF)) return false;
    }
    return true;
}

std::shared_ptr<const PageText> readText(PdfFile& file, int page, const StopFlag& stop) {
    auto out = std::make_shared<PageText>();
    const QMutexLocker lock(&file.mutex);
    if (stop->load()) return nullptr;
    if (page < 0 || page >= file.pages.size()) return out;
    const auto p = file.doc->page(page);
    if (!p) return out;
    const QSizeF size = file.pages[page];
    const auto part = [&](const QRectF& r) {
        return QRectF(r.x() / size.width(), r.y() / size.height(), r.width() / size.width(), r.height() / size.height());
    };
    const auto words = p->textList(
        Poppler::Page::Rotate0, [](const QVariant& flag) { return static_cast<std::atomic_bool*>(flag.value<void*>())->load(); },
        QVariant::fromValue(static_cast<void*>(stop.get())));
    if (stop->load()) return nullptr;
    for (const auto& w : words) {
        QString text = w->text();
        const QRectF box = w->boundingBox();
        if (leftToRight(text)) {
            int n = 0;  // poppler counts whole characters, not halves of a pair
            for (qsizetype i = 0; i < text.size(); ++i) {
                const bool second = i > 0 && text[i].isLowSurrogate() && text[i - 1].isHighSurrogate();
                out->boxes.append(second ? out->boxes.last() : part(w->charBoundingBox(n++)));
            }
        } else {
            // Poppler adds invisible marks here that have no boxes: share the word out.
            text.removeIf([](QChar c) { return c.category() == QChar::Other_Format; });
            const double step = box.width() / double(std::max<qsizetype>(1, text.size()));
            for (qsizetype i = 0; i < text.size(); ++i)
                out->boxes.append(part({box.right() - double(i + 1) * step, box.y(), step, box.height()}));
        }
        out->text += text;
        if (!w->nextWord() || w->hasSpaceAfter()) {
            out->text += w->nextWord() ? u' ' : u'\n';
            out->boxes.append(QRectF());
        }
    }
    return out;
}

}  // namespace preview

PdfDocument::PdfDocument(std::shared_ptr<preview::PdfFile> file, QObject* parent)
    : QAbstractListModel(parent), file_(std::move(file)) {}

PdfDocument::~PdfDocument() {
    *stop_ = true;
    if (copying_) *copying_ = true;
}

void PdfDocument::loadText(int page) {
    if (asked_.contains(page)) return;
    asked_.insert(page);
    QtConcurrent::run(preview::pdfPool(), [file = file_, page, stop = stop_] {
        return preview::readText(*file, page, stop);
    }).then(this, [this, page](const std::shared_ptr<const preview::PageText>& text) {
        if (!text) return;
        texts_.insert(page, text);
        emit textLoaded(page);
    });
}

QList<QRectF> PdfDocument::marks(int page, int from, int to) const {
    QList<QRectF> out;
    const auto t = texts_.value(page);
    if (!t) return out;
    const int end = to < 0 ? int(t->boxes.size()) : std::min(to, int(t->boxes.size()));
    QRectF line;
    for (int i = std::max(0, from); i < end; ++i) {
        if (!t->boxes[i].isNull()) line = line.isNull() ? t->boxes[i] : line.united(t->boxes[i]);
        if (!line.isNull() && (i + 1 == end || t->text[i] == u'\n')) out.append(std::exchange(line, {}));
    }
    return out;
}

// How far a point is from a box; lines count far more than places in a line.
static qreal distance(const QRectF& box, qreal x, qreal y) {
    const qreal dx = std::max({box.left() - x, x - box.right(), 0.0});
    const qreal dy = std::max({box.top() - y, y - box.bottom(), 0.0});
    return dx + 10 * dy;
}

int PdfDocument::positionAt(int page, qreal x, qreal y) const {
    const auto t = texts_.value(page);
    if (!t) return 0;
    int best = 0;
    qreal least = std::numeric_limits<qreal>::max();
    for (int i = 0; i < t->boxes.size(); ++i) {
        if (t->boxes[i].isNull()) continue;
        if (const qreal d = distance(t->boxes[i], x, y); d < least) {
            least = d;
            best = x > t->boxes[i].center().x() ? i + 1 : i;
        }
    }
    return best;
}

bool PdfDocument::hasTextAt(int page, qreal x, qreal y) const {
    constexpr qreal kNear = 0.02;
    const auto t = texts_.value(page);
    return t && std::any_of(t->boxes.begin(), t->boxes.end(),
                            [&](const QRectF& b) { return !b.isNull() && distance(b, x, y) < kNear; });
}

QPoint PdfDocument::wordAt(int page, int position) const {
    const auto t = texts_.value(page);
    return t ? wordAround(t->text, position) : QPoint(position, position);
}

void PdfDocument::copy(int page1, int from, int page2, int to) {
    if (page1 == page2 && from == to) return;
    if (copying_) *copying_ = true;
    copying_ = preview::makeStop();
    QtConcurrent::run(preview::pdfPool(), [=, file = file_, texts = texts_, stop = copying_] {
        QString out;
        for (int page = page1; page <= std::min<qsizetype>(page2, file->pages.size() - 1); ++page) {
            const auto known = texts.value(page);
            const auto t = known ? known : preview::readText(*file, page, stop);
            if (!t) return QString();
            const int start = page == page1 ? from : 0;
            out += QStringView(t->text).mid(std::min<qsizetype>(start, t->text.size()), page == page2 ? to - start : -1);
        }
        return out;
    }).then(this, [stop = copying_](const QString& text) {
        if (!*stop && !text.isEmpty()) QGuiApplication::clipboard()->setText(text);
    });
}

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
        emit textReadyChanged();
    });
}

void PdfPage::setDocument(PdfDocument* document) {
    if (document == document_) return;
    if (document_) document_->disconnect(this);
    document_ = document;
    if (document) connect(document, &PdfDocument::textLoaded, this, [this](int page) {
        if (page == page_) emit textReadyChanged();
    });
    emit sourceChanged();
}

QList<QRectF> PdfPage::marks(int from, int to) const {
    return document_ ? document_->marks(page_, from, to) : QList<QRectF>();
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
    QSizeF wanted = QSizeF(width(), height()) * window()->effectiveDevicePixelRatio();
    if (const double k = preview::kMostPixels / (wanted.width() * wanted.height()); k < 1) wanted *= std::sqrt(k);
    const QSize size = wanted.toSize();
    if (size == drawn_) return;
    drawn_ = size;
    if (stop_) *stop_ = true;
    stop_ = preview::makeStop();
    QtConcurrent::run(preview::pdfPool(), [file = document_->file(), page = page_, size, stop = stop_] {
        return preview::drawPage(*file, page, size, stop);
    }).then(this, [this, stop = stop_](const QImage& image) {
        if (*stop) return;
        setImage(image);
        if (document_) document_->loadText(page_);  // the picture goes first
    });
}
