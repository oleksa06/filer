#include "operations.h"

#include <sys/stat.h>

#include <QClipboard>
#include <QDrag>
#include <QFontMetricsF>
#include <QFile>
#include <QGuiApplication>
#include <QLocale>
#include <QMimeData>
#include <QPainter>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSysInfo>
#include <QtConcurrentRun>
#include <algorithm>

#include "core/archivetool.h"
#include "core/dirreader.h"
#include "core/entry.h"
#include "core/filetypes.h"
#include "core/fsutil.h"
#include "core/mounts.h"
#include "core/launcher.h"
#include "core/trash.h"

using namespace Qt::StringLiterals;
using core::OpKind;

constexpr int kShowAfterMs = 400;   // shorter work leaves no trace on the screen
constexpr int kFollowMs = 2000;     // later the user is busy with something else
constexpr int kTellAfterMs = 5000;  // long enough to be told that it is over
constexpr int kSpeedMs = 1000;
constexpr int kGuessAfterMs = 3000;
constexpr int kRecords = 50;
constexpr int kLines = 6;

static const QString kGnomeFiles = u"x-special/gnome-copied-files"_s;
static const QString kUriList = u"text/uri-list"_s;
static const QString kKdeCut = u"application/x-kde-cutselection"_s;

static QString nameOf(const QByteArray& path) { return core::displayName(core::baseName(path)); }

Operations::Operations(QObject* parent) : QAbstractListModel(parent) {
    lookForTools();
    connect(&queue_, &core::OpQueue::changed, this, &Operations::refresh);
    connect(&queue_, &core::OpQueue::finished, this, &Operations::finish);
    connect(&queue_, &core::OpQueue::question, this, [this](int job, const core::Conflict& c) {
        conflicts_.append({job, c});
        if (conflicts_.size() == 1) showConflict();
    });
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, [this] {
        // Wayland can notify us again after setMimeData() for the very same offer.
        if (cut_.isEmpty() || (cutData_ && QGuiApplication::clipboard()->mimeData() == cutData_)) return;
        cut_.clear();
        ++cutSerial_;
        emit cutChanged();
    });
}

int Operations::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QHash<int, QByteArray> Operations::roleNames() const {
    return {{JobRole, "job"}, {TitleRole, "title"}, {DetailRole, "detail"}, {PartRole, "part"}, {StoppingRole, "stopping"}};
}

QVariant Operations::data(const QModelIndex& index, int role) const {
    if (index.row() < 0 || index.row() >= rows_.size()) return {};
    const Row& r = rows_[index.row()];
    switch (role) {
        case JobRole: return r.job;
        case TitleRole: return r.title;
        case DetailRole: return r.detail;
        case PartRole: return r.part;
        case StoppingRole: return r.stopping;
        default: return {};
    }
}

// ---- the work that is under way

void Operations::add(const core::OpRequest& request, Browser* origin, qsizetype count, const QByteArray& first) {
    Started s;
    s.origin = origin;
    s.since.start();
    s.unlocking = request.kind == OpKind::Extract && !request.password.isEmpty();
    if (request.kind == OpKind::Extract) {
        s.retry = request;
        s.retry.password.clear();
    }
    s.what = count == 1 ? tr("“%1”").arg(nameOf(first)) : tr("%1 items").arg(QLocale().toString(count));
    const int job = queue_.add(request);
    started_.insert(job, s);
    refresh();
}

static QString titleOf(OpKind kind, const QString& what) {
    switch (kind) {
        case OpKind::Copy: return Operations::tr("Copying %1").arg(what);
        case OpKind::Move: return Operations::tr("Moving %1").arg(what);
        case OpKind::Rename: return Operations::tr("Renaming %1").arg(what);
        case OpKind::NewFolder: return Operations::tr("Making a folder");
        case OpKind::Trash: return Operations::tr("Moving %1 to the trash").arg(what);
        case OpKind::Delete: return Operations::tr("Deleting %1").arg(what);
        case OpKind::PutBack: return Operations::tr("Putting back %1").arg(what);
        case OpKind::EmptyTrash: return Operations::tr("Emptying the trash");
        case OpKind::Extract: return Operations::tr("Extracting %1").arg(what);
        case OpKind::Compress: return Operations::tr("Compressing %1").arg(what);
        case OpKind::Undo: return Operations::tr("Undoing");
    }
    return {};
}

QString Operations::detailOf(const core::OpQueue::Status& s, Started& started) const {
    using Q = core::OpQueue;
    if (s.state == Q::Stopping) return tr("Stopping…");
    if (s.state == Q::Asking) return tr("Waiting for your answer");
    if (s.state == Q::Waiting) return tr("Waiting for the disk");
    if (s.state == Q::Preparing || s.counting) return tr("Preparing…");
    if (s.finishing) return tr("Writing everything out…");
    if (s.totalBytes <= 0) return tr("%1 of %2").arg(QLocale().toString(s.items), QLocale().toString(s.totalItems));
    const qint64 now = started.since.elapsed();
    if (now - started.spedMs >= kSpeedMs) {
        const double latest = double(s.bytes - started.spedBytes) / double(now - started.spedMs);
        started.speed = started.speed > 0 ? 0.7 * started.speed + 0.3 * latest : latest;
        started.spedBytes = s.bytes;
        started.spedMs = now;
    }
    const QString text = tr("%1 of %2").arg(core::formatSize(s.bytes), core::formatSize(s.totalBytes));
    if (now < kGuessAfterMs || started.speed <= 0) return text;
    const auto secs = qint64(double(s.totalBytes - s.bytes) / started.speed / 1000);
    if (secs < 1) return text;
    return tr("%1, %2 left").arg(text, secs < 60 ? tr("%1 s").arg(secs) : secs < 3600 ? tr("%1 min").arg((secs + 30) / 60) : tr("%1 h").arg((secs + 1800) / 3600));
}

void Operations::refresh() {
    QList<Row> next;
    for (const core::OpQueue::Status& s : queue_.jobs()) {
        const auto it = started_.find(s.id);
        if (it == started_.end() || it->since.elapsed() < kShowAfterMs) continue;
        const double part = s.totalBytes > 0 ? double(s.bytes) / double(s.totalBytes) : s.totalItems > 0 ? double(s.items) / double(s.totalItems) : 0;
        next.append({s.id, titleOf(s.kind, it->what), detailOf(s, *it), part, s.state == core::OpQueue::Stopping});
    }
    // Jobs keep their order: some go, others come at the end.
    const auto before = rows_.size();
    for (qsizetype i = rows_.size() - 1; i >= 0; --i) {
        if (std::ranges::any_of(next, [&](const Row& r) { return r.job == rows_[i].job; })) continue;
        beginRemoveRows({}, int(i), int(i));
        rows_.removeAt(i);
        endRemoveRows();
    }
    for (qsizetype i = 0; i < next.size(); ++i) {
        if (i < rows_.size() && rows_[i].job == next[i].job) {
            if (rows_[i] == next[i]) continue;
            rows_[i] = next[i];
            emit dataChanged(index(int(i)), index(int(i)));
        } else {
            beginInsertRows({}, int(i), int(i));
            rows_.insert(i, next[i]);
            endInsertRows();
        }
    }
    if (rows_.size() != before) emit countChanged();
    if (busy() != wasBusy_) {
        wasBusy_ = busy();
        emit busyChanged();
    }
}

void Operations::finish(int job, OpKind kind, const core::OpResult& result) {
    const Started started = started_.take(job);
    const bool shown = !conflicts_.isEmpty() && conflicts_[0].first == job;
    conflicts_.removeIf([job](const auto& c) { return c.first == job; });
    if (shown) {
        emit conflictGone();
        showConflict();
    }
    refresh();

    if (result.temporary) {
        copies_.append(result.temporary);
        core::openFile(result.changes.first().to).then(this, [this](const core::OpenResult& r) {
            if (!r.error.isEmpty()) emit notice(r.error);
        });
        return;
    }
    int record = 0;
    const bool lasting = std::ranges::any_of(result.changes, [](const core::OpChange& c) { return c.what != core::OpChange::Deleted; });
    if (lasting && kind != OpKind::Undo) {
        record = ++lastRecord_;
        records_.append({record, result.changes});
        if (records_.size() > kRecords) records_.removeFirst();
    }

    // Select what has arrived, if the user is still there and waiting for it.
    if (Browser* b = started.origin; b && started.since.elapsed() < kFollowMs) {
        QList<QByteArray> names;
        for (const core::OpChange& c : result.changes)
            if (c.what != core::OpChange::Trashed && c.what != core::OpChange::Deleted && core::parentPath(c.to) == b->location()) names.append(core::baseName(c.to));
        if (!names.isEmpty()) b->expect(names, kind == OpKind::NewFolder);
    }

    if (!result.locked.isEmpty()) {
        auto request = started.retry;
        request.sources = result.locked;
        locked_.append({request, started.origin, started.unlocking});
        if (locked_.size() == 1) askPassword();
    }
    if (result.errorCount > 0) {
        const auto line = [](const core::OpError& e) { return tr("“%1”: %2").arg(nameOf(e.path), e.text); };
        QString hint;
        if (kind == OpKind::Trash && result.errors[0].text == core::opErrorText(ENOTSUP)) hint = tr(". Shift+Delete removes for good");
        if (result.errorCount == 1 && started.since.elapsed() < kFollowMs) return emit notice(line(result.errors[0]) + hint);
        QStringList lines;
        for (const core::OpError& e : result.errors.first(std::min<qsizetype>(kLines, result.errors.size()))) lines.append(line(e));
        if (result.errorCount > lines.size()) lines.append(tr("and %1 more").arg(QLocale().toString(result.errorCount - lines.size())));
        return emit failed(result.errorCount == 1 ? tr("One item was left out") : tr("%1 items were left out").arg(QLocale().toString(result.errorCount)), lines);
    }
    if (result.cancelled) return;
    if (kind == OpKind::Trash) emit done(tr("%1 moved to the trash").arg(started.what), record);
    else if (started.since.elapsed() > kTellAfterMs && kind == OpKind::Copy) emit done(tr("%1 copied").arg(started.what), 0);
    else if (kind == OpKind::Extract && result.locked.isEmpty() && !started.retry.target.isEmpty() &&
             (!started.origin || started.origin->location() != started.retry.target))
        emit done(tr("Extracted to %1").arg(core::displayName(started.retry.target)), record);
    else if (started.since.elapsed() > kTellAfterMs && kind == OpKind::Extract && result.locked.isEmpty()) emit done(tr("%1 extracted").arg(started.what), 0);
    else if (started.since.elapsed() > kTellAfterMs && kind == OpKind::Compress) emit done(tr("%1 compressed").arg(started.what), 0);
    else if (started.since.elapsed() > kTellAfterMs && kind == OpKind::Move) emit done(tr("%1 moved").arg(started.what), 0);
}

void Operations::stop(int job) { queue_.cancel(job); }

void Operations::stopAll() {
    for (const core::OpQueue::Status& s : queue_.jobs()) queue_.cancel(s.id);
}

// ---- questions

void Operations::showConflict() {
    if (conflicts_.isEmpty()) return;
    const core::Conflict& c = conflicts_[0].second;
    const auto side = [&](const QByteArray& path, bool dir, qint64 size, qint64 time) {
        const core::TypeInfo t = core::FileTypes().lookup(nameOf(path), dir ? S_IFDIR : S_IFREG, false);
        const bool visual = !dir && size > 0 && (t.mime.startsWith("image/"_L1) || t.mime.startsWith("video/"_L1) || t.mime == "application/pdf"_L1);
        return QVariantMap{{u"icon"_s, t.iconName},
                           {u"thumb"_s, visual ? QString(QString::number(time) + u'/' + QString::fromLatin1(path.toHex())) : QString()},
                           {u"facts"_s, dir ? core::formatTime(time) : tr("%1, %2").arg(core::formatSize(size), core::formatTime(time))}};
    };
    const auto jobs = queue_.jobs();
    const auto job = std::ranges::find_if(jobs, [&](const auto& s) { return s.id == conflicts_[0].first; });
    emit conflict({{u"name"_s, nameOf(c.target)},
                   {u"folder"_s, nameOf(core::parentPath(c.target))},
                   {u"folders"_s, c.sourceIsDir && c.targetIsDir},
                   {u"forGood"_s, core::storageOf(c.target) != core::Storage::Disk},
                   {u"several"_s, job != jobs.end() && job->totalItems > 1},
                   {u"there"_s, side(c.target, c.targetIsDir, c.targetSize, c.targetTime)},
                   {u"coming"_s, side(c.source, c.sourceIsDir, c.sourceSize, c.sourceTime)}});
}

void Operations::answer(Choice choice, bool forAll) {
    if (conflicts_.isEmpty()) return;
    const int job = conflicts_.takeFirst().first;
    if (choice == Cancel) queue_.cancel(job);
    else queue_.answer(job, {core::Answer::Choice(choice), forAll});
    showConflict();
}

// ---- clipboard

static QByteArray urisOf(const QList<QByteArray>& paths) {
    QByteArray out;
    for (const QByteArray& p : paths) out += "file://" + p.toPercentEncoding("/") + "\n";
    return out;
}

bool Operations::hasFiles(const QMimeData* data) { return data && (data->hasFormat(kGnomeFiles) || data->hasFormat(kUriList)); }

QList<QByteArray> Operations::filesOf(const QMimeData* data, bool* cut) {
    if (!hasFiles(data)) return {};
    QList<QByteArray> lines, paths;
    const bool gnome = data->hasFormat(kGnomeFiles);
    lines = data->data(gnome ? kGnomeFiles : kUriList).split('\n');
    if (gnome) {
        const bool first = lines.takeFirst().trimmed() == "cut";
        if (cut) *cut = first;
    } else if (cut) *cut = data->data(kKdeCut).startsWith('1');
    const QByteArray host = QSysInfo::machineHostName().toUtf8();
    for (const QByteArray& l : std::as_const(lines)) {
        const QByteArray uri = l.trimmed();
        if (!uri.startsWith("file://")) continue;
        const QByteArray rest = uri.sliced(7), at = rest.left(rest.indexOf('/'));
        if (!rest.contains('/') || !(at.isEmpty() || at == "localhost" || at == host)) continue;
        paths.append(core::cleanPath(QByteArray::fromPercentEncoding(rest.sliced(rest.indexOf('/')))));
    }
    paths.removeAll("/");
    return paths;
}

void Operations::copy(Browser* from, bool cut) {
    const QList<QByteArray> paths = from->selectedPaths();
    if (paths.isEmpty()) return;
    const QByteArray uris = urisOf(paths);
    QStringList text;
    for (const QByteArray& p : paths) text << QString::fromUtf8(p);
    auto* data = new QMimeData;
    // The way Nautilus and its relatives tell copying from cutting, and that of Dolphin.
    data->setData(kGnomeFiles, (cut ? "cut\n" : "copy\n") + uris.chopped(1));
    data->setData(kKdeCut, cut ? "1" : "0");
    data->setData(kUriList, QByteArray(uris).replace('\n', "\r\n"));
    data->setText(text.join(u'\n'));
    cut_ = cut ? QSet<QByteArray>(paths.begin(), paths.end()) : QSet<QByteArray>();
    cutData_ = cut ? data : nullptr;
    QGuiApplication::clipboard()->setMimeData(data);
    ++cutSerial_;
    emit cutChanged();
}

bool Operations::canPaste() const { return hasFiles(QGuiApplication::clipboard()->mimeData()); }

void Operations::paste(Browser* to) {
    bool cut = false;
    const QList<QByteArray> paths = filesOf(QGuiApplication::clipboard()->mimeData(), &cut);
    if (paths.isEmpty()) return emit notice(tr("There are no files to paste"));
    add({cut ? OpKind::Move : OpKind::Copy, paths, to->location(), {}}, to, paths.size(), paths[0]);
    if (cut) QGuiApplication::clipboard()->clear();  // they are not there any more
}

// ---- dragging

void Operations::setAccepting(bool on) {
    if (on == accepting_) return;
    accepting_ = on;
    emit acceptingChanged();
}

// The icon, and for several files how many there are.
static QPixmap dragPicture(QImage icon, qreal ratio, qsizetype count, const QColor& fill, const QColor& ink, int fontSize) {
    if (icon.isNull()) return {};
    icon.setDevicePixelRatio(ratio);
    if (count < 2) return QPixmap::fromImage(icon);
    QFont font = QGuiApplication::font();
    font.setPixelSize(fontSize);
    font.setWeight(QFont::DemiBold);
    const QString text = QLocale().toString(count);
    const qreal high = fontSize * 1.6, wide = std::max(high, QFontMetricsF(font).horizontalAdvance(text) + high * 0.7);
    const QSizeF size = icon.deviceIndependentSize();
    // The badge sits on the corner, half outside.
    const QRectF badge(std::max(0.0, size.width() - wide / 2), 0, wide, high);
    QImage all((QSizeF(std::max(size.width(), badge.right()), size.height() + high / 2) * ratio).toSize(), QImage::Format_ARGB32_Premultiplied);
    all.setDevicePixelRatio(ratio);
    all.fill(Qt::transparent);
    QPainter p(&all);
    p.setRenderHint(QPainter::Antialiasing);
    p.drawImage(QPointF(0, high / 2), icon);
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawRoundedRect(badge, high / 2, high / 2);
    p.setPen(ink);
    p.setFont(font);
    p.drawText(badge, Qt::AlignCenter, text);
    p.end();
    return QPixmap::fromImage(all);
}

void Operations::drag(QQuickItem* view, Browser* from, const QImage& icon, qreal ratio, const QColor& fill, const QColor& ink, int fontSize) {
    const QList<QByteArray> paths = from->selectedPaths();
    if (dragging_ || paths.isEmpty() || !view->window()) return;
    auto* data = new QMimeData;
    data->setData(kUriList, urisOf(paths).replace('\n', "\r\n"));
    auto* drag = new QDrag(view->window());  // outlives tabs that get closed meanwhile
    drag->setMimeData(data);
    const QPixmap picture = dragPicture(icon, ratio, paths.size(), fill, ink, fontSize);
    drag->setPixmap(picture);
    drag->setHotSpot(QPointF(picture.deviceIndependentSize().width() / 2, picture.deviceIndependentSize().height() / 2).toPoint());
    dragging_ = true;
    emit draggingChanged();
    // Whoever gets them does the work, so nothing is removed here even after a move.
    drag->exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);
    dragging_ = false;
    emit draggingChanged();
}

void Operations::drop(Browser* to, const QList<QByteArray>& files, const QByteArray& target, DropChoice choice) {
    if (files.isEmpty()) return;
    if (!core::trashAround(target).isEmpty()) return add({OpKind::Trash, files, {}, {}}, to, files.size(), files[0]);
    if (choice != ByDisk) return add({choice == DropMove ? OpKind::Move : OpKind::Copy, files, target, {}}, to, files.size(), files[0]);
    QtConcurrent::run(core::ioPool(), core::sameDisk, files, target).then(this, [this, to = QPointer(to), files, target](bool same) {
        drop(to, files, target, same ? DropMove : DropCopy);
    });
}

bool Operations::isCut(Browser* browser, int row, int) const { return !cut_.isEmpty() && cut_.contains(browser->rowPath(row)); }

// ---- everything else

void Operations::trash(Browser* from) {
    if (from->inTrash()) return remove(from);  // there is no trash for the trash
    if (core::storageOf(from->location()) != core::Storage::Disk) return remove(from);  // nor for a server or a phone
    const QList<QByteArray> paths = from->selectedPaths();
    if (!paths.isEmpty()) add({OpKind::Trash, paths, {}, {}}, from, paths.size(), paths[0]);
}

void Operations::remove(Browser* from) {
    const QList<QByteArray> paths = from->selectedPaths();
    if (paths.isEmpty()) return;
    asked_ = {OpKind::Delete, paths, {}, {}};  // these, whatever is selected later
    askedFrom_ = from;
    emit wantsConsent(paths.size() == 1 ? tr("Delete “%1” for good?").arg(nameOf(paths[0])) : tr("Delete %1 items for good?").arg(QLocale().toString(paths.size())),
                      core::storageOf(paths[0]) == core::Storage::Disk ? tr("This cannot be undone.") : tr("There is no trash here. This cannot be undone."), tr("Delete"));
}

void Operations::emptyTrash(Browser* from) {
    if (!from->inTrash()) return;
    asked_ = {OpKind::EmptyTrash, {}, from->location(), {}};
    askedFrom_ = from;
    emit wantsConsent(tr("Empty the trash?"), tr("Everything in it is deleted for good. This cannot be undone."), tr("Empty Trash"));
}

void Operations::consent() {
    const core::OpRequest request = std::exchange(asked_, {});
    if (request.kind != OpKind::Delete && request.kind != OpKind::EmptyTrash) return;
    add(request, askedFrom_, request.sources.size(), request.sources.value(0));
}

void Operations::putBack(Browser* from) {
    const QList<QByteArray> paths = from->selectedPaths();
    if (!paths.isEmpty()) add({OpKind::PutBack, paths, {}, {}}, from, paths.size(), paths[0]);
}

void Operations::rename(Browser* from, const QByteArray& path, const QString& name) {
    add({OpKind::Rename, {path}, name.toUtf8(), {}}, from, 1, path);
}

void Operations::extract(Browser* from, const QString& password) {
    if (from->inTrash() || !from->onlyArchives()) return;
    const QList<QByteArray> paths = from->selectedPaths();
    add({OpKind::Extract, paths, {}, {}, password.toUtf8()}, from, paths.size(), paths[0]);
}

void Operations::extractArchive(const core::OpRequest& request, Browser* origin) {
    add(request, origin, request.members.isEmpty() ? request.sources.size() : request.members.size(),
        request.members.isEmpty() ? request.sources.first() : request.members.first());
}

void Operations::askPassword() {
    if (locked_.isEmpty()) return;
    const auto& paths = locked_.first().request.sources;
    emit passwordWanted(paths.size() == 1 ? nameOf(paths.first()) : tr("%1 archives").arg(paths.size()), locked_.first().again);
}

void Operations::unlock(const QString& password) {
    if (locked_.isEmpty()) return;
    auto item = locked_.first();
    item.request.password = password.toUtf8();
    extractArchive(item.request, item.origin);
}

void Operations::leaveLocked() {
    if (!locked_.isEmpty()) locked_.removeFirst();
    if (!locked_.isEmpty()) QMetaObject::invokeMethod(this, &Operations::askPassword, Qt::QueuedConnection);
}

void Operations::releaseCopies() {
    // Closing an archive while a large member is being prepared must not launch it later.
    for (const auto& job : queue_.jobs())
        if (started_.value(job.id).retry.temporary) queue_.cancel(job.id);
    if (copies_.isEmpty()) return;
    core::ioPool()->start([dirs = std::exchange(copies_, {})]() mutable { dirs.clear(); });
}

void Operations::lookForTools() {
    QtConcurrent::run(core::ioPool(), [] { return std::pair(core::hasSevenZip(), core::hasRar()); }).then(this, [this](std::pair<bool, bool> has) {
        if (has == std::pair(sevenZip_, rar_)) return;
        std::tie(sevenZip_, rar_) = has;
        emit packKindsChanged();
    });
}

QVariantList Operations::packKinds() const {
    const auto kind = [](const char* end, const QString& name, const QString& about, bool locks, bool ready) {
        return QVariantMap{{QStringLiteral("end"), QString::fromLatin1(end)}, {QStringLiteral("name"), name}, {QStringLiteral("about"), about},
                           {QStringLiteral("locks"), locks}, {QStringLiteral("ready"), ready}};
    };
    const auto needs = [](const char* program) { return tr("This needs the program “%1”, which is not installed").arg(QString::fromLatin1(program)); };
    return {kind(".zip", QStringLiteral("ZIP"), tr("Opens everywhere. The names of files can be read without the password."), true, true),
            kind(".7z", QStringLiteral("7z"), sevenZip_ ? tr("Small. A password hides the names of files as well.") : needs("7z"), true, sevenZip_),
            kind(".rar", QStringLiteral("RAR"), rar_ ? tr("For those who ask for it. A password hides the names of files as well.") : needs("rar"), true, rar_),
            kind(".tar.gz", QStringLiteral("TAR.GZ"), tr("For Linux: opens everywhere there."), false, true),
            kind(".tar.xz", QStringLiteral("TAR.XZ"), tr("For Linux: small, but slow to make."), false, true),
            kind(".tar.zst", QStringLiteral("TAR.ZST"), tr("For Linux: the fastest."), false, true)};
}

// Called like the one thing in it, or after the many it is made of.
void Operations::askPack(Browser* from) {
    const QList<QByteArray> paths = from->selectedPaths();
    if (from->inTrash() || paths.isEmpty()) return;
    QByteArray name = tr("Archive").toUtf8();
    if (paths.size() == 1) {
        name = core::baseName(paths[0]);
        const auto dot = name.lastIndexOf('.');
        if (dot > 0 && !from->isFolder(from->selectedRows().value(0, -1))) name.truncate(dot);
    }
    packing_ = paths;
    packTo_ = paths.size() == 1 ? core::parentPath(paths[0]) : from->location();
    packFrom_ = from;
    lookForTools();
    emit packWanted(paths.size() == 1 ? tr("Compress “%1”").arg(nameOf(paths[0])) : tr("Compress %1 items").arg(paths.size()), core::displayName(name));
}

void Operations::pack(const QString& name, const QString& password) {
    const QList<QByteArray> paths = std::exchange(packing_, {});
    if (!paths.isEmpty()) add({OpKind::Compress, paths, core::joinPath(packTo_, QFile::encodeName(name)), {}, password.toUtf8()}, packFrom_, paths.size(), paths[0]);
}

void Operations::newFolder(Browser* in) {
    const QByteArray path = core::joinPath(in->location(), tr("New Folder").toUtf8());
    add({OpKind::NewFolder, {}, path, {}}, in, 1, path);
}

void Operations::undo(Browser* from, int record) {
    const auto it = record ? std::ranges::find_if(records_, [record](const Record& r) { return r.id == record; })
                           : records_.isEmpty() ? records_.end() : records_.end() - 1;
    if (it == records_.end()) return emit notice(tr("There is nothing to undo"));
    const Record r = *it;
    records_.erase(it);
    add({OpKind::Undo, {}, {}, r.changes}, from, r.changes.size(), r.changes[0].to);
}
