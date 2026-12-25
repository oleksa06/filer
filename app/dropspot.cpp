#include "dropspot.h"

#include <QDragEnterEvent>
#include <QQmlEngine>
#include <QtConcurrentRun>
#include <algorithm>

#include "core/dirreader.h"
#include "core/entry.h"
#include "core/fsutil.h"
#include "operations.h"

static Operations* operations(const QObject* of) {
    QQmlEngine* engine = qmlEngine(of);
    return engine ? engine->singletonInstance<Operations*>("Filer", "Operations") : nullptr;
}

DropSpot::DropSpot(QQuickItem* parent) : QQuickItem(parent) { setFlag(ItemAcceptsDrops); }

void DropSpot::setTarget(const QVariant& path) {
    const QByteArray next = path.toByteArray();
    if (next == target_) return;
    target_ = next;
    emit targetChanged();
    if (present_) update();
}

// What would happen on letting go now.
Qt::DropAction DropSpot::decide() const {
    if (target_.isEmpty() || files_.isEmpty()) return Qt::IgnoreAction;
    const bool canMove = possible_ & Qt::MoveAction, canCopy = possible_ & Qt::CopyAction;
    if (const QByteArray trash = core::trashAround(target_); !trash.isEmpty()) {
        const bool already = std::ranges::any_of(files_, [](const QByteArray& f) { return !core::trashAround(f).isEmpty(); });
        return canMove && !already && target_ == trash ? Qt::MoveAction : Qt::IgnoreAction;
    }
    bool here = true;  // they already lie in this folder
    for (const QByteArray& f : files_) {
        if (target_ == f || (target_.startsWith(f) && target_[f.size()] == '/')) return Qt::IgnoreAction;
        here = here && core::parentPath(f) == target_;
    }
    if (keys_ & Qt::ControlModifier) return canCopy ? Qt::CopyAction : Qt::IgnoreAction;
    if (here) return Qt::IgnoreAction;
    if (!canCopy) return canMove ? Qt::MoveAction : Qt::IgnoreAction;
    return canMove && ((keys_ & Qt::ShiftModifier) || sameDisk_.value(target_)) ? Qt::MoveAction : Qt::CopyAction;
}

void DropSpot::update() {
    learnDisk();
    const bool over = present_ && decide() != Qt::IgnoreAction;
    if (over == over_) return;
    over_ = over;
    emit overChanged();
}

// The pointer has moved on by the time the disk answers; the next movement shows it.
void DropSpot::learnDisk() {
    if (target_.isEmpty() || files_.isEmpty() || asked_.contains(target_)) return;
    asked_.insert(target_);
    QtConcurrent::run(core::ioPool(), core::sameDisk, files_, target_).then(this, [this, target = target_, visit = visit_](bool same) {
        if (visit == visit_) sameDisk_.insert(target, same);
    });
}

void DropSpot::follow(const QDropEvent* e) {
    possible_ = e->possibleActions();
    keys_ = e->modifiers();
    if (e->position() != at_) {
        at_ = e->position();
        emit atChanged();  // may change the target
    }
    update();
}

void DropSpot::dragEnterEvent(QDragEnterEvent* e) {
    const Operations* ops = operations(this);
    if (!ops || !ops->accepting() || !Operations::hasFiles(e->mimeData())) return e->ignore();
    ++visit_;
    asked_.clear();
    sameDisk_.clear();
    files_ = Operations::filesOf(e->mimeData());
    if (files_.isEmpty()) return e->ignore();
    if (!present_) {
        present_ = true;
        emit presentChanged();
    }
    follow(e);
    // Taken even if nothing can be dropped here, or there would be no news of the pointer.
    const Qt::DropAction action = decide();
    e->setDropAction(action == Qt::IgnoreAction ? Qt::CopyAction : action);
    e->accept();
}

void DropSpot::dragMoveEvent(QDragMoveEvent* e) {
    follow(e);
    const Qt::DropAction action = decide();
    if (action == Qt::IgnoreAction) return e->ignore();
    e->setDropAction(action);
    e->accept();
}

void DropSpot::dragLeaveEvent(QDragLeaveEvent*) { leave(); }

void DropSpot::leave() {
    if (!present_) return;
    present_ = false;
    files_.clear();
    ++visit_;
    update();
    emit presentChanged();
}

void DropSpot::dropEvent(QDropEvent* e) {
    files_ = Operations::filesOf(e->mimeData());
    follow(e);
    const Qt::DropAction action = decide();
    Operations* ops = operations(this);
    if (!ops || !ops->accepting() || action == Qt::IgnoreAction) {
        e->ignore();
        return leave();
    }
    e->setDropAction(action);
    e->accept();
    // Not a word from the disk yet: found out before the work starts.
    const bool open = action == Qt::CopyAction && (possible_ & Qt::MoveAction) && !(keys_ & Qt::ControlModifier) && !sameDisk_.contains(target_);
    // Later: the other side waits for the end of this event.
    QMetaObject::invokeMethod(ops, [ops, to = browser_, files = files_, target = target_, action, open] {
        ops->drop(to, files, target, open ? Operations::ByDisk : action == Qt::MoveAction ? Operations::DropMove : Operations::DropCopy);
    }, Qt::QueuedConnection);
    leave();
}
