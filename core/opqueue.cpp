#include "core/opqueue.h"

#include <fcntl.h>

#include <QThreadPool>
#include <QWaitCondition>
#include <QtConcurrentRun>
#include <algorithm>
#include <optional>

#include "core/dirreader.h"
#include "core/entry.h"
#include "core/fsutil.h"

namespace core {

constexpr int kTickMs = 50;
constexpr int kPrepareMs = 2000;  // a disk that does not answer holds up the others no longer
constexpr int kTidyMs = 3000;
constexpr int kThreads = 16;

struct OpQueue::Control {
    std::atomic_bool stop = false;
    OpProgress progress;
    QMutex mutex;
    QWaitCondition answered;
    std::optional<Conflict> asked;  // not passed on yet
    std::optional<Answer> answer;

    // On the working thread.
    Answer ask(const Conflict& conflict) {
        const QMutexLocker lock(&mutex);
        asked = conflict;
        answer.reset();
        while (!answer && !stop) answered.wait(&mutex);
        return answer.value_or(Answer{Answer::Cancel, false});
    }
    void halt() {
        const QMutexLocker lock(&mutex);
        stop = true;
        answered.wakeAll();
    }
};

// A pool of its own: a long copy must not take a thread away from reading folders.
static QThreadPool* opPool() {
    static QThreadPool* pool = [] {
        auto* p = new QThreadPool;
        p->setMaxThreadCount(kThreads);
        return p;
    }();
    return pool;
}

OpQueue::OpQueue(QObject* parent) : QObject(parent) {
    timer_.setInterval(kTickMs);
    connect(&timer_, &QTimer::timeout, this, &OpQueue::tick);
}

OpQueue::~OpQueue() {
    if (jobs_.empty()) return;
    for (const auto& j : jobs_) j->control->halt();
    opPool()->waitForDone(kTidyMs);
}

OpQueue::Job* OpQueue::find(int id) {
    const auto it = std::ranges::find_if(jobs_, [id](const auto& j) { return j->id == id; });
    return it == jobs_.end() ? nullptr : it->get();
}

int OpQueue::add(const OpRequest& request) {
    auto job = std::make_unique<Job>(Job{.id = ++lastId_, .request = request, .control = std::make_shared<Control>(), .state = Preparing, .quick = false, .disks = {}, .since = {}});
    job->since.start();
    const int id = job->id;
    jobs_.push_back(std::move(job));
    timer_.start();

    struct Plan {
        QSet<quint64> disks;
        bool quick;
    };
    QtConcurrent::run(ioPool(), [request] {
        Plan plan{{}, request.kind != OpKind::Copy && request.kind != OpKind::Delete && request.kind != OpKind::EmptyTrash && request.kind != OpKind::Extract &&
                       request.kind != OpKind::Compress};
        struct stat st;
        for (const QByteArray& path : request.sources)
            if (statAt(AT_FDCWD, path, st) == 0) plan.disks.insert(st.st_dev);
        for (const OpChange& c : request.changes)
            for (const QByteArray& path : {c.to, parentPath(c.from)})
                if (!path.isEmpty() && stat(path.constData(), &st) == 0) plan.disks.insert(st.st_dev);
        if (request.kind == OpKind::Copy || request.kind == OpKind::Move || request.kind == OpKind::EmptyTrash ||
            (request.kind == OpKind::Extract && !request.target.isEmpty()))
            if (stat(request.target.constData(), &st) == 0) plan.disks.insert(st.st_dev);
        // From disk to disk means copying. The trash never does.
        if (plan.disks.size() > 1 && request.kind != OpKind::Trash) plan.quick = false;
        return plan;
    }).then(this, [this, id](const Plan& plan) {
        Job* j = find(id);
        if (!j || j->state != Preparing) return;
        j->disks = plan.disks;
        j->quick = plan.quick;
        j->state = Waiting;
        schedule();
    });
    emit changed();
    return id;
}

void OpQueue::schedule() {
    QSet<quint64> taken;
    for (const auto& j : jobs_)
        if (j->state != Preparing && j->state != Waiting && !j->quick) taken += j->disks;
    std::vector<Job*> start;
    for (const auto& j : jobs_) {
        // Order matters: what comes later may depend on this one.
        if (j->state == Preparing && j->since.elapsed() < kPrepareMs) break;
        if (j->state != Waiting) continue;
        if (j->quick || !taken.intersects(j->disks)) start.push_back(j.get());
        if (!j->quick) taken += j->disks;
    }
    for (Job* j : start) run(*j);
}

void OpQueue::run(Job& job) {
    job.state = Running;
    const int id = job.id;
    QtConcurrent::run(opPool(), [request = job.request, control = job.control] {
        return runOp(request, OpContext{control->stop, control->progress, [&](const Conflict& c) { return control->ask(c); }, {}});
    }).then(this, [this, id](const OpResult& result) { finish(id, result); });
}

void OpQueue::finish(int id, const OpResult& result) {
    const auto it = std::ranges::find_if(jobs_, [id](const auto& j) { return j->id == id; });
    if (it == jobs_.end()) return;
    const OpKind kind = (*it)->request.kind;
    jobs_.erase(it);
    if (jobs_.empty()) timer_.stop();
    schedule();
    emit changed();
    emit finished(id, kind, result);
}

void OpQueue::cancel(int id) {
    Job* j = find(id);
    if (!j) return;
    j->control->halt();
    if (j->state == Preparing || j->state == Waiting) return finish(id, OpResult{.changes = {}, .errors = {}, .errorCount = 0, .cancelled = true});
    j->state = Stopping;
    emit changed();
}

void OpQueue::answer(int id, const Answer& answer) {
    Job* j = find(id);
    if (!j || j->state != Asking) return;
    j->state = Running;
    {
        const QMutexLocker lock(&j->control->mutex);
        j->control->answer = answer;
        j->control->answered.wakeAll();
    }
    emit changed();
}

void OpQueue::tick() {
    schedule();
    QList<std::pair<int, Conflict>> asked;
    for (const auto& j : jobs_) {
        if (j->state != Running) continue;
        const QMutexLocker lock(&j->control->mutex);
        if (!j->control->asked) continue;
        asked.append({j->id, *std::exchange(j->control->asked, {})});
        j->state = Asking;
    }
    emit changed();
    for (const auto& [id, conflict] : std::as_const(asked)) emit question(id, conflict);
}

QList<OpQueue::Status> OpQueue::jobs() const {
    QList<Status> out;
    for (const auto& j : jobs_) {
        const OpProgress& p = j->control->progress;
        const qint64 bytes = std::max<qint64>(0, p.totalBytes), items = std::max<qint64>(0, p.totalItems);
        out.append({j->id, j->request.kind, j->state, std::min<qint64>(p.bytes, bytes), bytes, std::min<qint64>(p.items, items), items,
                    p.counting, p.finishing, p.current()});
    }
    return out;
}

}  // namespace core
