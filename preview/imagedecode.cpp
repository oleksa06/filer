#include "imagedecode.h"

#include <libheif/heif.h>
#include <zlib.h>

#include <QBuffer>
#include <QImageReader>
#include <QSet>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <memory>

#include "rawdecode.h"

using namespace Qt::StringLiterals;

namespace preview {

static bool isHeif(const QString& mime) {
    return mime == "image/heif"_L1 || mime == "image/heic"_L1 || mime == "image/avif"_L1 ||
           mime == "image/heif-sequence"_L1 || mime == "image/heic-sequence"_L1;
}

bool canDecode(const QString& mime) {
    static const QSet<QString> known = [] {
        QSet<QString> s{u"image/svg+xml-compressed"_s};
        for (const QByteArray& m : QImageReader::supportedMimeTypes())
            if (m.startsWith("image/")) s.insert(QString::fromLatin1(m));
        return s;
    }();
    return isHeif(mime) || isRaw(mime) || known.contains(mime);
}

static Decoded decodeHeif(const QByteArray& path, QSize bound, const StopFlag& stop) {
    Decoded out;
    StopFile file(path, stop);
    if (!file.isOpen()) return out;
    const QByteArray bytes = file.readAll();
    const std::unique_ptr<heif_context, decltype(&heif_context_free)> ctx(heif_context_alloc(), heif_context_free);
    if (heif_context_read_from_memory_without_copy(ctx.get(), bytes.constData(), size_t(bytes.size()), nullptr).code)
        return out;
    heif_image_handle* h = nullptr;
    if (heif_context_get_primary_image_handle(ctx.get(), &h).code) return out;
    const std::unique_ptr<heif_image_handle, decltype(&heif_image_handle_release)> handle(h, heif_image_handle_release);
    out.fullSize = QSize(heif_image_handle_get_width(h), heif_image_handle_get_height(h));

    // Small targets are served by the embedded thumbnail, if it is large enough.
    std::unique_ptr<heif_image_handle, decltype(&heif_image_handle_release)> thumb(nullptr, heif_image_handle_release);
    heif_item_id id;
    if (heif_image_handle_get_list_of_thumbnail_IDs(h, &id, 1) == 1) {
        heif_image_handle* t = nullptr;
        if (!heif_image_handle_get_thumbnail(h, id, &t).code) thumb.reset(t);
        const QSize want = out.fullSize.scaled(bound, Qt::KeepAspectRatio);
        if (t && heif_image_handle_get_width(t) >= want.width() && heif_image_handle_get_height(t) >= want.height())
            h = t;
    }

    const std::unique_ptr<heif_decoding_options, decltype(&heif_decoding_options_free)> opt(
        heif_decoding_options_alloc(), heif_decoding_options_free);
    opt->convert_hdr_to_8bit = 1;
    opt->progress_user_data = stop.get();
    opt->cancel_decoding = [](void* flag) { return int(static_cast<std::atomic_bool*>(flag)->load()); };
    heif_image* i = nullptr;
    if (heif_decode_image(h, &i, heif_colorspace_RGB, heif_chroma_interleaved_RGBA, opt.get()).code) return out;
    const std::unique_ptr<heif_image, decltype(&heif_image_release)> image(i, heif_image_release);
    int stride = 0;
    const uint8_t* data = heif_image_get_plane_readonly(i, heif_channel_interleaved, &stride);
    if (!data) return out;
    const QImage view(data, heif_image_get_width(i, heif_channel_interleaved),
                      heif_image_get_height(i, heif_channel_interleaved), stride, QImage::Format_RGBA8888);
    const QSize size = view.size().boundedTo(view.size().scaled(bound, Qt::KeepAspectRatio));
    out.image = size == view.size() ? view.copy() : view.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return out;
}

// svgz is a gzip stream.
static QByteArray gunzip(const QByteArray& in) {
    constexpr qsizetype kLimit = 64 << 20;  // a small file can unpack into gigabytes
    z_stream z{};
    if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) return {};
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.constData()));
    z.avail_in = uInt(in.size());
    QByteArray out;
    char buf[65536];
    int r = Z_OK;
    while (r == Z_OK && out.size() < kLimit) {
        z.next_out = reinterpret_cast<Bytef*>(buf);
        z.avail_out = sizeof buf;
        r = inflate(&z, Z_NO_FLUSH);
        out.append(buf, qsizetype(sizeof buf - z.avail_out));
    }
    inflateEnd(&z);
    return r == Z_STREAM_END ? out : QByteArray();
}

// A transparent dot: an <image> without any reference makes Qt complain.
static const QString kNothing =
    u"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGNgYGBgAAAABQABpfZFQAAAAABJRU5ErkJggg=="_s;

// Qt SVG opens any local file a drawing refers to, and hangs if that is a pipe.
// Only references inside the drawing itself are left in.
static QByteArray selfContained(const QByteArray& svg) {
    QByteArray out;
    QXmlStreamReader in(svg);
    QXmlStreamWriter w(&out);
    while (!in.atEnd()) {
        in.readNext();
        if (in.isDTD()) continue;
        if (!in.isStartElement()) {
            if (!in.hasError() && !in.isEntityReference()) w.writeCurrentToken(in);
            continue;
        }
        w.writeStartElement(in.namespaceUri(), in.name());
        for (const auto& ns : in.namespaceDeclarations()) w.writeNamespace(ns.namespaceUri(), ns.prefix());
        for (const auto& a : in.attributes()) {
            const QStringView value = a.value().trimmed();
            const bool inside = value.startsWith(u'#') || value.startsWith("data:"_L1, Qt::CaseInsensitive);
            if (a.name() != "href"_L1 || inside) w.writeAttribute(a);
            else if (in.name() == "image"_L1) w.writeAttribute(a.qualifiedName().toString(), kNothing);
        }
    }
    return in.hasError() ? QByteArray() : out;
}

Decoded decodeImage(const QByteArray& path, const QString& mime, QSize bound, const StopFlag& stop) {
    if (isHeif(mime)) return decodeHeif(path, bound, stop);
    if (isRaw(mime)) return decodeRaw(path, bound, stop);
    Decoded out;
    StopFile file(path, stop);
    if (!file.isOpen()) return out;
    const bool vector = mime.startsWith("image/svg"_L1);
    QByteArray drawing;
    QBuffer buffer(&drawing);
    if (vector) {
        drawing = file.readAll();
        if (drawing.startsWith("\x1f\x8b")) drawing = gunzip(drawing);
        drawing = selfContained(drawing);
        if (drawing.isEmpty() || !buffer.open(QIODevice::ReadOnly)) return out;
    }
    QImageReader reader(vector ? static_cast<QIODevice*>(&buffer) : &file);
    if (vector) reader.setFormat("svg");
    else reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    QSize raw = reader.size();
    const bool turned = reader.transformation() & QImageIOHandler::TransformationRotate90;
    if (raw.isValid()) {
        out.fullSize = turned ? raw.transposed() : raw;
        QSize want = out.fullSize.scaled(bound, Qt::KeepAspectRatio);
        if (vector || want.width() < out.fullSize.width()) {
            // JPEG decodes straight to a smaller size, which is several times faster.
            reader.setScaledSize((turned ? want.transposed() : want).expandedTo(QSize(1, 1)));
        }
    }
    out.image = reader.read();
    if (stop->load()) out.image = QImage();
    if (!out.fullSize.isValid()) out.fullSize = out.image.size();
    if (out.image.width() > bound.width() || out.image.height() > bound.height())
        out.image = out.image.scaled(bound, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return out;
}

}  // namespace preview
