#include "previewloader.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QMimeDatabase>
#include <QStringDecoder>
#include <QtConcurrentRun>

#include "core/archive.h"
#include "core/archivetool.h"
#include "core/entry.h"
#include "core/filetypes.h"
#include "core/foldersizer.h"
#include "imagedecode.h"
#include "movie.h"

using namespace Qt::StringLiterals;

namespace preview {

constexpr qint64 kTextLimit = 1 << 20;
constexpr int kSlowMs = 120;
constexpr int kArchiveItems = 10000;
constexpr int kArchiveMs = 3000;  // a tar has to be unpacked to be listed
constexpr int kDrawing = 480;
constexpr QSize kDetail(8192, 8192);  // safe as a texture everywhere
constexpr QSize kDrawingDetail(4096, 4096);

struct Content {
    PreviewLoader::Kind kind = PreviewLoader::None;
    QString note, name, type, iconName, sizeText, modified, created, details;
    QImage image;
    QSize imageSize;
    QList<TextLines::Line> lines;
    QList<ArchiveRows::Node> archive;
    QString mime;
    bool truncated = false;
    std::shared_ptr<Movie> movie;
    std::shared_ptr<PdfFile> pdf;
    QUrl media;
    bool video = false;
    bool locked = false;
};

static QThreadPool* previewPool() {
    static QThreadPool* pool = [] {
        auto* p = new QThreadPool;  // never waited for on exit
        p->setMaxThreadCount(4);
        return p;
    }();
    return pool;
}

// False if the bytes are not text.
static bool loadText(const QByteArray& path, const StopFlag& stop, Content& c) {
    StopFile file(path, stop);
    if (!file.isOpen()) return false;
    QByteArray bytes = file.read(kTextLimit);
    c.truncated = file.size() > kTextLimit;
    QString text;
    if (const auto bom = QStringConverter::encodingForData(bytes)) {
        text = QStringDecoder(*bom)(bytes);
    } else {
        if (bytes.left(8192).contains('\0')) return false;
        if (c.truncated) {
            // Do not end in the middle of a character.
            while (!bytes.isEmpty() && (bytes.back() & 0xC0) == 0x80) bytes.chop(1);
            if (!bytes.isEmpty() && (bytes.back() & 0x80)) bytes.chop(1);
        }
        QStringDecoder utf8(QStringConverter::Utf8);
        text = utf8(bytes);
        if (utf8.hasError()) {
            // Old Russian text files; Latin-1 can represent any bytes.
            QStringDecoder cyrillic("windows-1251");
            text = cyrillic.isValid() ? QString(cyrillic(bytes)) : QString::fromLatin1(bytes);
        }
    }
    c.lines = TextLines::split(text);
    return true;
}

static QUrl mediaUrl(const QByteArray& path) {
    return QUrl::fromEncoded("file://" + path.toPercentEncoding("/"));
}

static std::shared_ptr<const Content> load(const QByteArray& path, const QByteArray& password, QSize bound, const StopFlag& stop) {
    auto c = std::make_shared<Content>();
    c->kind = PreviewLoader::Info;
    c->name = core::displayName(core::baseName(path));
    struct statx st;
    if (statx(AT_FDCWD, path.constData(), 0, STATX_BASIC_STATS | STATX_BTIME, &st) != 0) {
        const bool link = statx(AT_FDCWD, path.constData(), AT_SYMLINK_NOFOLLOW, STATX_TYPE, &st) == 0;
        const core::TypeInfo t = core::FileTypes().lookup(c->name, 0, link);
        c->type = t.kind;
        c->iconName = t.iconName;
        c->note = link ? QCoreApplication::translate("preview", "The file this link points to is missing")
                       : QCoreApplication::translate("preview", "The file no longer exists");
        return c;
    }
    const auto ns = [](const statx_timestamp& t) { return qint64(t.tv_sec) * 1000000000 + t.tv_nsec; };
    c->modified = core::formatTime(ns(st.stx_mtime));
    if (st.stx_mask & STATX_BTIME) c->created = core::formatTime(ns(st.stx_btime));
    core::TypeInfo t = core::FileTypes().lookup(c->name, st.stx_mode, false);

    if (S_ISDIR(st.stx_mode)) {
        c->kind = PreviewLoader::Folder;
        c->type = t.kind;
        c->iconName = t.iconName;
        return c;
    }
    if (!S_ISREG(st.stx_mode)) {
        c->type = t.kind;
        c->iconName = t.iconName;
        return c;
    }

    c->sizeText = core::formatSize(qint64(st.stx_size));
    const QString mime = core::sniffMime(path);
    c->mime = mime;
    if (mime != t.mime) t = core::FileTypes::describe(QMimeDatabase().mimeTypeForName(mime));
    c->type = t.kind;
    c->iconName = t.iconName;
    if (access(path.constData(), R_OK) != 0) {
        c->note = QCoreApplication::translate("preview", "You don’t have permission to read this file");
        return c;
    }
    if (st.stx_size == 0) return c;

    if (canDecode(mime)) {
        const Decoded d = decodeImage(path, mime, bound, stop);
        if (!d.image.isNull()) {
            c->kind = PreviewLoader::Image;
            c->image = d.image;
            c->movie = Movie::open(path, mime, stop);
            c->imageSize = d.fullSize;
            // A drawing has no size of its own: show small ones large enough to see.
            if (mime.startsWith("image/svg"_L1) && std::max(d.fullSize.width(), d.fullSize.height()) < kDrawing)
                c->imageSize = d.fullSize.scaled(kDrawing, kDrawing, Qt::KeepAspectRatio);
            c->details = u"%1 × %2"_s.arg(d.fullSize.width()).arg(d.fullSize.height());
            return c;
        }
        c->note = QCoreApplication::translate("preview", "This picture is damaged or not supported");
        return c;
    }
    const QMimeType type = QMimeDatabase().mimeTypeForName(mime);
    if (type.inherits(u"application/pdf"_s)) {
        const auto pdf = openPdf(path, stop);
        if (!pdf) c->note = QCoreApplication::translate("preview", "This PDF is damaged");
        else if (pdf->locked) c->note = QCoreApplication::translate("preview", "This PDF is protected by a password");
        else {
            c->kind = PreviewLoader::Pdf;
            c->pdf = pdf;
            const auto n = pdf->pages.size();
            c->details = n == 1 ? QCoreApplication::translate("preview", "1 page")
                                : QCoreApplication::translate("preview", "%1 pages").arg(n);
        }
        return c;
    }
    if (core::isArchive(mime)) {
        const core::ArchiveList list = core::listArchive(path, *stop, kArchiveItems, kArchiveMs, password);
        c->locked = list.locked && core::hasSevenZip();
        if (list.locked) c->note = QCoreApplication::translate("preview", "This archive is protected by a password");
        else if (list.items.isEmpty()) c->note = !list.error.isEmpty() ? list.error : list.more ? QCoreApplication::translate("preview", "This archive is too large to look inside")
                                                 : QCoreApplication::translate("preview", "This archive is empty");
        else {
            c->kind = PreviewLoader::Archive;
            c->archive = ArchiveRows::build(list);
            const QString n = QLocale().toString(list.items.size());
            qint64 bytes = 0;
            for (const core::ArchiveItem& i : list.items) bytes += std::max<qint64>(0, i.size);
            // Cut short or damaged further on: say so instead of a wrong sum.
            if (list.more) c->details = QCoreApplication::translate("preview", "the first %1 items").arg(n);
            else if (!list.error.isEmpty()) c->details = QCoreApplication::translate("preview", "damaged, %1 items can be read").arg(n);
            else c->details = QCoreApplication::translate("preview", list.items.size() == 1 ? "1 item, %2" : "%1 items, %2").replace("%1"_L1, n).replace("%2"_L1, core::formatSize(bytes));
        }
        return c;
    }
    const bool video = mime.startsWith("video/"_L1) || mime == "application/vnd.ms-asf"_L1 ||
                       mime == "application/x-matroska"_L1;
    // A playlist is text that may lead to the network: show it as text.
    const bool playlist = mime.contains("mpegurl"_L1) || mime.contains("scpls"_L1) || type.inherits(u"text/plain"_s);
    if (!playlist && (video || mime.startsWith("audio/"_L1) || mime == "application/ogg"_L1)) {
        c->kind = PreviewLoader::Media;
        c->media = mediaUrl(path);
        c->video = video;
        return c;
    }
    // By content, not by name: many text files have types of their own.
    if (loadText(path, stop, *c)) c->kind = PreviewLoader::Text;
    return c;
}

}  // namespace preview

using preview::Content;

PreviewLoader::PreviewLoader(QObject* parent) : QObject(parent), content_(std::make_shared<Content>()) {
    slow_.setSingleShot(true);
    slow_.setInterval(preview::kSlowMs);
    connect(&slow_, &QTimer::timeout, this, [this] {
        // Name and icon are cheap; the rest follows.
        auto c = std::make_shared<Content>();
        c->kind = Info;
        c->name = core::displayName(core::baseName(path_));
        c->iconName = core::FileTypes().lookup(c->name, S_IFREG, false).iconName;
        busy_ = true;
        publish(c);
    });
}

PreviewLoader::~PreviewLoader() {
    if (stop_) *stop_ = true;
}

void PreviewLoader::setPath(const QByteArray& path) {
    if (path == path_) return;
    path_ = path;
    password_.clear();
    start();
    emit pathChanged();
}

bool PreviewLoader::locked() const { return content_->locked; }

void PreviewLoader::unlock(const QString& password) {
    if (!locked()) return;
    password_ = password;
    start();
}

void PreviewLoader::start() {
    if (stop_) *stop_ = true;
    slow_.stop();
    if (path_.isEmpty()) {
        busy_ = false;
        publish(std::make_shared<Content>());
        return;
    }
    stop_ = preview::makeStop();
    slow_.start();
    QtConcurrent::run(preview::previewPool(), [path = path_, password = password_.toUtf8(), bound = bound_, stop = stop_] {
        return preview::load(path, password, bound, stop);
    }).then(this, [this, path = path_, stop = stop_](const std::shared_ptr<const Content>& c) {
        if (*stop) return;
        slow_.stop();
        busy_ = false;
        refined_ = false;
        publish(c);
        ++serial_;
        emit serialChanged();
        if (c->movie) {
            delay_ = 0;
            shown_.start();
            playNext(c->movie);
        }
        if (c->kind != Folder) return;
        // The size arrives later and only fills in the text.
        QtConcurrent::run(preview::previewPool(), [path, stop] { return core::folderTotals(path, *stop); })
            .then(this, [this, stop, c](const std::optional<core::FolderTotals>& t) {
                if (*stop) return;
                auto full = std::make_shared<Content>(*c);
                if (t) {
                    full->sizeText = core::formatSize(t->bytes);
                    full->details = t->items == 1 ? tr("1 item") : tr("%1 items").arg(QLocale().toString(t->items));
                } else full->note = tr("This folder cannot be read");
                publish(full);
            });
    });
}

void PreviewLoader::refine() {
    if (refined_ || busy_ || content_->kind != Image || content_->movie) return;
    refined_ = true;
    const bool drawing = content_->mime.startsWith("image/svg"_L1);
    if (!drawing && content_->image.width() >= content_->imageSize.width()) return;  // all there already
    QtConcurrent::run(preview::previewPool(), [path = path_, mime = content_->mime, drawing, stop = stop_] {
        return preview::decodeImage(path, mime, drawing ? preview::kDrawingDetail : preview::kDetail, stop).image;
    }).then(this, [this, stop = stop_](const QImage& image) {
        if (*stop || image.isNull()) return;
        auto better = std::make_shared<Content>(*content_);
        better->image = image;
        publish(better);
    });
}

void PreviewLoader::publish(const std::shared_ptr<const Content>& content) {
    const std::unique_ptr<PdfDocument> old = std::move(pdf_);  // outlives the views that drop it below
    content_ = content;
    if (content->pdf) pdf_ = std::make_unique<PdfDocument>(content->pdf);
    lines_.setLines(content->lines);
    archive_.setNodes(content->archive);
    setImage(content->image);
    emit loaded();
}

void PreviewLoader::setImage(const QImage& image) {
    if (image.cacheKey() == image_.cacheKey()) return;
    image_ = image;
    emit imageChanged();
}

void PreviewLoader::playNext(const std::shared_ptr<preview::Movie>& movie) {
    QtConcurrent::run(preview::previewPool(), [movie] { return movie->next(); })
        .then(this, [this, movie, stop = stop_](const preview::Movie::Frame& f) {
            if (*stop || f.image.isNull()) return;
            // Decoded ahead of time: wait until the frame before it had its share.
            const int wait = std::max(0, delay_ - int(shown_.elapsed()));
            QTimer::singleShot(wait, Qt::PreciseTimer, this, [this, movie, stop, f] {
                if (*stop) return;
                setImage(f.image);
                shown_.start();
                delay_ = f.delay;
                playNext(movie);
            });
        });
}

PreviewLoader::Kind PreviewLoader::kind() const { return content_->kind; }
QString PreviewLoader::note() const { return content_->note; }
QString PreviewLoader::name() const { return content_->name; }
QString PreviewLoader::type() const { return content_->type; }
QString PreviewLoader::iconName() const { return content_->iconName; }
QString PreviewLoader::sizeText() const { return content_->sizeText; }
QString PreviewLoader::modified() const { return content_->modified; }
QString PreviewLoader::created() const { return content_->created; }
QString PreviewLoader::details() const { return content_->details; }
QSize PreviewLoader::imageSize() const { return content_->imageSize; }
bool PreviewLoader::truncated() const { return content_->truncated; }
QUrl PreviewLoader::media() const { return content_->media; }
bool PreviewLoader::video() const { return content_->video; }
