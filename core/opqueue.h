// Runs file operations in the background, one at a time per disk; those that
// only rename things do not wait for the others.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <memory>

#include "core/fileops.h"

namespace core {

class OpQueue : public QObject {
    Q_OBJECT

public:
    enum State { Preparing, Waiting, Running, Asking, Stopping };
    struct Status {
        int id = 0;
        OpKind kind = OpKind::Copy;
        State state = Preparing;
        qint64 bytes = 0, totalBytes = 0, items = 0, totalItems = 0;
        bool counting = false, finishing = false;
        QByteArray current;
    };

    explicit OpQueue(QObject* parent = nullptr);
    ~OpQueue() override;  // stops everything and gives it a moment to tidy up

    int add(const OpRequest& request);
    void cancel(int id);
    void answer(int id, const Answer& answer);
    bool busy() const { return !jobs_.empty(); }
    QList<Status> jobs() const;

signals:
    void changed();  // progress; several times a second while there are jobs
    void question(int id, const core::Conflict& conflict);
    void finished(int id, core::OpKind kind, const core::OpResult& result);

private:
    struct Control;
    struct Job {
        int id;
        OpRequest request;
        std::shared_ptr<Control> control;
        State state = Preparing;
        bool quick = false;
        QSet<quint64> disks;
        QElapsedTimer since;
    };
    Job* find(int id);
    void tick();
    void schedule();
    void run(Job& job);
    void finish(int id, const OpResult& result);

    std::vector<std::unique_ptr<Job>> jobs_;  // in the order they were asked for
    QTimer timer_;
    int lastId_ = 0;
};

}  // namespace core
