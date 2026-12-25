#include "rawdecode.h"

#include <libraw/libraw.h>

#include <QBuffer>
#include <QHash>
#include <QImageReader>
#include <QMimeDatabase>
#include <QTransform>
#include <algorithm>

namespace preview {

constexpr int kGoodEnough = 1920;       // a JPEG of half this size is still preferred to developing
constexpr unsigned kMemoryMb = 1024;
constexpr qint64 kLongestJpeg = 128 << 20;

bool isRaw(const QString& mime) {
    static thread_local QHash<QString, bool> known;
    const auto it = known.constFind(mime);
    if (it != known.cend()) return *it;
    const bool raw = QMimeDatabase().mimeTypeForName(mime).inherits(QStringLiteral("image/x-dcraw"));
    known.insert(mime, raw);
    return raw;
}

namespace {

// Lets libraw read through StopFile: stopped readers and pulled out disks end as errors.
class Stream : public LibRaw_abstract_datastream {
public:
    explicit Stream(StopFile& f) : f_(f) {}
    int valid() override { return f_.isOpen(); }
    int read(void* to, size_t size, size_t count) override {
        if (size == 0 || count == 0) return 0;
        const qint64 got = f_.read(static_cast<char*>(to), qint64(size * count));
        return got <= 0 ? 0 : int((size_t(got) + size - 1) / size);
    }
    int seek(INT64 offset, int whence) override {
        const qint64 base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? f_.pos() : f_.size();
        return f_.seek(std::clamp<qint64>(base + offset, 0, f_.size())) ? 0 : -1;
    }
    INT64 tell() override { return f_.pos(); }
    INT64 size() override { return f_.size(); }
    int get_char() override {
        char c;
        return f_.getChar(&c) ? uchar(c) : -1;
    }
    char* gets(char* to, int size) override { return f_.readLine(to, size) > 0 ? to : nullptr; }
    int scanf_one(const char* format, void* value) override {
        QByteArray word;
        char c;
        while (f_.getChar(&c)) {
            if (isspace(uchar(c))) {
                if (word.isEmpty()) continue;
                break;
            }
            if (word.size() > 24) break;
            word += c;
        }
        return word.isEmpty() ? EOF : sscanf(word.constData(), format, value);
    }
    int eof() override { return f_.atEnd(); }

private:
    StopFile& f_;
};

QImage embedded(LibRaw& raw, QSize bound) {
    const libraw_thumbnail_t& t = raw.imgdata.thumbnail;
    if (!t.thumb || t.tlength == 0) return {};
    if (t.tformat == LIBRAW_THUMBNAIL_BITMAP) {
        if (qint64(t.twidth) * t.theight * 3 > qint64(t.tlength)) return {};
        return QImage(reinterpret_cast<const uchar*>(t.thumb), t.twidth, t.theight, t.twidth * 3, QImage::Format_RGB888).copy();
    }
    if (t.tformat != LIBRAW_THUMBNAIL_JPEG || qint64(t.tlength) > kLongestJpeg) return {};
    QByteArray bytes = QByteArray::fromRawData(t.thumb, qsizetype(t.tlength));
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "jpeg");
    const QSize size = reader.size();
    // Turned later, by what the photo itself says; so fit either way round.
    const int side = std::max(bound.width(), bound.height());
    if (std::max(size.width(), size.height()) > side) reader.setScaledSize(size.scaled(side, side, Qt::KeepAspectRatio));
    return reader.read();
}

QImage developed(LibRaw& raw, bool half) {
    raw.imgdata.params.half_size = half;
    raw.imgdata.params.use_camera_wb = 1;
    raw.imgdata.params.output_bps = 8;
    raw.imgdata.params.user_qual = 2;
    if (raw.unpack() != LIBRAW_SUCCESS || raw.dcraw_process() != LIBRAW_SUCCESS) return {};
    libraw_processed_image_t* p = raw.dcraw_make_mem_image();
    if (!p) return {};
    QImage image;
    if (p->type == LIBRAW_IMAGE_BITMAP && p->bits == 8 && (p->colors == 3 || p->colors == 1))
        image = QImage(p->data, p->width, p->height, p->width * p->colors,
                       p->colors == 3 ? QImage::Format_RGB888 : QImage::Format_Grayscale8).copy();
    LibRaw::dcraw_clear_mem(p);
    return image;
}

}  // namespace

Decoded decodeRaw(const QByteArray& path, QSize bound, const StopFlag& stop) {
    Decoded out;
    StopFile file(path, stop);
    if (!file.isOpen()) return out;
    Stream stream(file);
    const auto raw = std::make_unique<LibRaw>();  // too large for the stack
    raw->imgdata.rawparams.max_raw_memory_mb = kMemoryMb;
    raw->set_progress_handler([](void* flag, LibRaw_progress, int, int) { return int(static_cast<std::atomic_bool*>(flag)->load()); },
                              stop.get());
    if (raw->open_datastream(&stream) != LIBRAW_SUCCESS) return out;
    const libraw_image_sizes_t& s = raw->imgdata.sizes;
    const bool sideways = s.flip == 5 || s.flip == 6;
    out.fullSize = sideways ? QSize(s.height, s.width) : QSize(s.width, s.height);

    // The smallest finished picture that is large enough, or the largest there is.
    const int full = std::max(s.width, s.height), side = std::max(bound.width(), bound.height());
    const libraw_thumbnail_list_t& list = raw->imgdata.thumbs_list;
    const auto length = [&](int i) { return std::max<int>(list.thumblist[i].twidth, list.thumblist[i].theight); };
    // Tiny ones are often padded with black to another shape.
    const auto fits = [&](int i) {
        const double w = list.thumblist[i].twidth, h = list.thumblist[i].theight;
        return w > 0 && h > 0 && std::abs(std::max(w, h) / std::min(w, h) - double(full) / std::max<int>(1, std::min(s.width, s.height))) < 0.05;
    };
    // Canon also keeps a small one without white balance; it is not a JPEG.
    const auto finished = [&](int i) { return list.thumblist[i].tformat == LIBRAW_INTERNAL_THUMBNAIL_JPEG; };
    const auto better = [&](int a, int b) {
        if (finished(a) != finished(b)) return finished(a);
        if (fits(a) != fits(b)) return fits(a);
        return length(b) < side ? length(a) > length(b) : length(a) >= side && length(a) < length(b);
    };
    int best = -1;
    for (int i = 0; i < list.thumbcount; ++i) {
        const auto format = list.thumblist[i].tformat;
        if (format == LIBRAW_INTERNAL_THUMBNAIL_JPEGXL || format == LIBRAW_INTERNAL_THUMBNAIL_UNKNOWN) continue;
        if (best < 0 || better(i, best)) best = i;
    }
    if (best >= 0 && raw->unpack_thumb_ex(best) == LIBRAW_SUCCESS) out.image = embedded(*raw, bound);
    const int have = std::max(out.image.width(), out.image.height());
    if (have * 2 >= std::min({full, side, kGoodEnough})) {
        // Some cameras store the small picture upright already.
        const bool upright = sideways && out.image.height() > out.image.width();
        const int angle = upright ? 0 : s.flip == 3 ? 180 : s.flip == 5 ? 270 : s.flip == 6 ? 90 : 0;
        if (angle) out.image = out.image.transformed(QTransform().rotate(angle));
    } else if (!stop->load()) {
        if (const QImage own = developed(*raw, full / 2 >= std::min(side, kGoodEnough)); !own.isNull()) out.image = own;
    }
    // Some Fuji sensors sit at 45 degrees: their size says nothing about the photo.
    if (raw->is_fuji_rotated() && !out.image.isNull() && raw->adjust_sizes_info_only() == LIBRAW_SUCCESS)
        out.fullSize = QSize(s.iwidth, s.iheight);
    if (stop->load()) out.image = QImage();
    if (out.image.width() > bound.width() || out.image.height() > bound.height())
        out.image = out.image.scaled(bound, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return out;
}

}  // namespace preview
