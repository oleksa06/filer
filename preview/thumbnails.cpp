#include "thumbnails.h"

#include <sys/stat.h>
#include <unistd.h>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QImageReader>
#include <QImageWriter>
#include <QMimeDatabase>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>

#include "appinfo.h"
#include "core/filetypes.h"
#include "core/mounts.h"
#include "imagedecode.h"
#include "pdfdocument.h"

using namespace Qt::StringLiterals;

namespace preview {

constexpr int kVideoTimeoutMs = 15000;
constexpr int kSettleSecs = 5;
constexpr qint64 kNetMost = 1 << 20;  // more is not downloaded for a thumbnail

QByteArray thumbUri(const QByteArray& path) { return "file://" + path.toPercentEncoding("!$&'()*+,;=:@/"); }

static QString cacheRoot() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/thumbnails"_s;
}

static QImage readCached(const QString& file, const QByteArray& mtime) {
    QImageReader r(file, "png");
    // The labels may be stored after the pixels, so they are known only now.
    const QImage image = r.read();
    return image.text(u"Thumb::MTime"_s).toLatin1() == mtime ? image : QImage();
}

// Written under a temporary name first, so nobody reads half a picture.
static void store(const QString& file, QImage image, const QByteArray& uri, const QByteArray& mtime) {
    const QString dir = QFileInfo(file).path();
    if (!QDir().mkpath(dir)) return;
    QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QTemporaryFile tmp(dir + u"/" APP_NAME "-XXXXXX.png"_s);  // created with 0600, as the specification asks
    if (!tmp.open()) return;
    image.setText(u"Thumb::URI"_s, QString::fromLatin1(uri));
    image.setText(u"Thumb::MTime"_s, QString::fromLatin1(mtime));
    image.setText(u"Software"_s, u"" APP_DISPLAY_NAME ""_s);
    if (!image.save(&tmp, "PNG") || !tmp.flush()) return;
    if (rename(QFile::encodeName(tmp.fileName()).constData(), QFile::encodeName(file).constData()) == 0)
        tmp.setAutoRemove(false);
}

// One frame, taken by the ffmpeg program: a crash on a broken file stays there.
static QImage videoFrame(const QByteArray& path, int size, const StopFlag& stop) {
    const QString name = QFile::decodeName(path);
    if (QFile::encodeName(name) != path) return {};  // QProcess cannot pass such bytes on
    const QString fit = u"thumbnail=24,scale=%1:%1:force_original_aspect_ratio=decrease"_s.arg(size);
    for (const char* at : {"3", "0"}) {  // short clips have no third second
        QProcess p;
        p.start(u"ffmpeg"_s, {u"-v"_s, u"error"_s, u"-nostdin"_s, u"-threads"_s, u"2"_s, u"-protocol_whitelist"_s,
                              u"file,pipe"_s, u"-ss"_s, QString::fromLatin1(at), u"-i"_s, u"file:"_s + name, u"-an"_s,
                              u"-sn"_s, u"-frames:v"_s, u"1"_s, u"-vf"_s, fit, u"-f"_s, u"image2pipe"_s, u"-c:v"_s,
                              u"png"_s, u"pipe:1"_s});
        for (int waited = 0; !p.waitForFinished(50); waited += 50) {
            if (p.state() == QProcess::NotRunning) break;
            if (stop->load() || waited > kVideoTimeoutMs) {
                p.kill();
                p.waitForFinished();
                return {};
            }
        }
        const QImage image = QImage::fromData(p.readAllStandardOutput(), "PNG");
        if (!image.isNull()) return image;
    }
    return {};
}

static QImage make(const QByteArray& path, int size, const StopFlag& stop, bool& original) {
    const QString mime = core::sniffMime(path);
    if (canDecode(mime)) {
        const Decoded d = decodeImage(path, mime, QSize(size, size), stop);
        // Small pictures are shown as they are and need no copy in the cache.
        original = !d.image.isNull() && !mime.startsWith("image/svg"_L1) && d.fullSize.width() <= size && d.fullSize.height() <= size;
        return d.image;
    }
    if (mime == "application/pdf"_L1) {
        const auto pdf = openPdf(path, stop);
        if (!pdf || pdf->pages.isEmpty()) return {};
        return drawPage(*pdf, 0, pdf->pages[0].scaled(size, size, Qt::KeepAspectRatio).toSize(), stop);
    }
    if (mime.startsWith("video/"_L1)) return videoFrame(path, size, stop);
    return {};
}

QImage thumbnail(const QByteArray& path, int size, const StopFlag& stop) {
    struct stat st;
    if (stat(path.constData(), &st) != 0 || !S_ISREG(st.st_mode)) return {};
    const QByteArray uri = thumbUri(path), mtime = QByteArray::number(qint64(st.st_mtim.tv_sec));
    const QString root = cacheRoot();
    const QString name =
        QString::fromLatin1(QCryptographicHash::hash(uri, QCryptographicHash::Md5).toHex()) + u".png"_s;
    static const struct {
        int size;
        const char* dir;
    } kFlavours[] = {{128, "/normal/"}, {256, "/large/"}, {512, "/x-large/"}, {1024, "/xx-large/"}};

    QString target;
    int targetSize = 0;
    for (const auto& f : kFlavours) {
        if (f.size < size) continue;
        const QString file = root + QLatin1StringView(f.dir) + name;
        if (target.isEmpty()) target = file, targetSize = f.size;
        if (const QImage hit = readCached(file, mtime); !hit.isNull()) return hit;
    }
    if (target.isEmpty() || stop->load()) return {};
    // Thumbnails of thumbnails would never end.
    if (path.startsWith(QFile::encodeName(root) + '/')) return {};
    const QString failed = root + u"/fail/" APP_NAME "-" APP_VERSION "/"_s + name;
    if (!readCached(failed, mtime).isNull()) return {};

    if (st.st_size > kNetMost && core::storageOf(path) == core::Storage::Net) return {};

    bool original = false;
    const QImage image = make(path, targetSize, stop, original);
    if (stop->load() || original) return image;
    // A file still being written fails now and works a moment later.
    const bool settled = QDateTime::currentSecsSinceEpoch() - st.st_mtim.tv_sec > kSettleSecs;
    if (!image.isNull()) store(target, image, uri, mtime);
    else if (settled) {
        QImage mark(1, 1, QImage::Format_ARGB32);
        mark.fill(Qt::transparent);
        store(failed, mark, uri, mtime);
    }
    return image;
}

}  // namespace preview
