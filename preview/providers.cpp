#include "providers.h"

#include <QIcon>
#include <QMutex>
#include <QPixmap>
#include <QQmlEngine>
#include <QQuickAsyncImageProvider>
#include <QThread>
#include <QThreadPool>
#include <atomic>

#include "thumbnails.h"

using namespace Qt::StringLiterals;

namespace preview {

namespace {

class IconProvider : public QQuickImageProvider {
public:
    IconProvider() : QQuickImageProvider(QQuickImageProvider::Pixmap) {}
    QPixmap requestPixmap(const QString& id, QSize* size, const QSize& requested) override {
        const QSize want = requested.isValid() ? requested : QSize(64, 64);
        for (const QString& name : id.split(u',')) {
            if (!QIcon::hasThemeIcon(name)) continue;
            const QPixmap pm = QIcon::fromTheme(name).pixmap(want, 1.0);
            if (pm.isNull()) continue;
            if (size) *size = pm.size();
            return pm;
        }
        QPixmap none(1, 1);
        none.fill(Qt::transparent);
        return none;
    }
};

// Shared by the response and its job: either may end first.
struct Job {
    QMutex mutex;
    class ThumbResponse* response = nullptr;
    StopFlag stop = makeStop();
};

class ThumbResponse : public QQuickImageResponse {
public:
    explicit ThumbResponse(std::shared_ptr<Job> job) : job_(std::move(job)) { job_->response = this; }
    ~ThumbResponse() override {
        const QMutexLocker lock(&job_->mutex);
        job_->response = nullptr;
        *job_->stop = true;
    }
    QQuickTextureFactory* textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(image_); }
    QString errorString() const override { return image_.isNull() ? u"no thumbnail"_s : QString(); }
    // The row went off screen.
    void cancel() override { *job_->stop = true; }

    QImage image_;

private:
    std::shared_ptr<Job> job_;
};

class ThumbProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse* requestImageResponse(const QString& id, const QSize& requested) override {
        auto job = std::make_shared<Job>();
        auto* response = new ThumbResponse(job);
        const QByteArray path = QByteArray::fromHex(id.section(u'/', 1).toLatin1());
        const int size = std::max(requested.width(), requested.height()) > 128 ? 256 : 128;
        // Newest first: what was asked for last is what is on screen now.
        static std::atomic_int order = 0;
        pool()->start(
            [job, path, size] {
                QImage image;
                if (!*job->stop) image = thumbnail(path, size, job->stop);
                const QMutexLocker lock(&job->mutex);
                if (!job->response) return;
                job->response->image_ = std::move(image);
                emit job->response->finished();
            },
            ++order);
        return response;
    }

private:
    static QThreadPool* pool() {
        static QThreadPool* p = [] {
            auto* made = new QThreadPool;  // not waited for on exit
            made->setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 2, 2, 6));
            made->setThreadPriority(QThread::LowPriority);
            return made;
        }();
        return p;
    }
};

}  // namespace

void addImageProviders(QQmlEngine& engine) {
    engine.addImageProvider(u"icon"_s, new IconProvider);
    engine.addImageProvider(u"thumb"_s, new ThumbProvider);
}

}  // namespace preview
