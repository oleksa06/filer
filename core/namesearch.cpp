#include "core/namesearch.h"

#include <unistd.h>

#include <QProcess>
#include <QStandardPaths>
#include <QtConcurrentRun>
#include <cerrno>

#include "core/dirreader.h"

namespace core {

// The first results come soon, the rest in larger portions.
constexpr int kFirstFlushMs = 20;
constexpr int kFlushMs = 120;

QString NameSearch::program = QStringLiteral("fd");

QStringList queryWords(const QString& query) { return query.simplified().split(u' ', Qt::SkipEmptyParts); }

bool matches(const QString& name, const QStringList& words) {
    return std::all_of(words.begin(), words.end(), [&](const QString& w) { return name.contains(w, Qt::CaseInsensitive); });
}

int matchRank(const QString& name, const QStringList& words) {
    if (words.isEmpty() || name.startsWith(words[0], Qt::CaseInsensitive)) return 0;
    for (qsizetype i = 0; (i = name.indexOf(words[0], i, Qt::CaseInsensitive)) >= 0; ++i)
        if (i > 0 && !name[i - 1].isLetterOrNumber()) return 1;
    return 2;
}

NameSearch::NameSearch(QObject* parent) : QObject(parent) {
    flushTimer_.setSingleShot(true);
    connect(&flushTimer_, &QTimer::timeout, this, &NameSearch::flush);
}

NameSearch::~NameSearch() { stop(); }

void NameSearch::stop() {
    ++run_;
    flushTimer_.stop();
    names_.clear();
    rest_.clear();
    jobs_ = seen_ = 0;
    error_.clear();
    if (!process_) return;
    // Never waited for: on a dead disk even a killed process can hang around.
    QProcess* p = std::exchange(process_, nullptr);
    p->disconnect(this);
    p->setParent(nullptr);
    if (p->state() == QProcess::NotRunning) return p->deleteLater();
    connect(p, &QProcess::finished, p, &QObject::deleteLater);
    connect(p, &QProcess::errorOccurred, p, [p](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) p->deleteLater();
    });
    p->kill();
}

void NameSearch::start(const QByteArray& dir, const QStringList& words, bool hidden) {
    stop();
    if (words.isEmpty()) return;
    dir_ = dir;
    words_ = words;
    QStringList args{QStringLiteral("--no-ignore"),    QStringLiteral("--print0"),
                     QStringLiteral("--color=never"),  QStringLiteral("--ignore-case"),
                     QStringLiteral("--fixed-strings"), QStringLiteral("--strip-cwd-prefix=always"),
                     QStringLiteral("--min-depth=2"),  // the folder itself is on screen already
                     QStringLiteral("--max-results=%1").arg(kMost)};
    if (hidden) args << QStringLiteral("--hidden");
    if (dir == "/")
        for (const char* d : {"/proc", "/sys", "/dev"}) args << QStringLiteral("--exclude=%1").arg(QLatin1String(d));
    for (qsizetype i = 1; i < words.size(); ++i) args << QStringLiteral("--and=") + words[i];
    args << QStringLiteral("--") << words[0];

    process_ = new QProcess(this);
    process_->setProgram(program);
    process_->setArguments(args);
    process_->setStandardInputFile(QProcess::nullDevice());
    process_->setStandardErrorFile(QProcess::nullDevice());  // folders we may not read
    // QProcess takes the working folder as text; a path is bytes. A slow disk
    // holds up the child here, not us.
    QProcess* p = process_;
    process_->setChildProcessModifier([p, dir] {
        if (chdir(dir.constData()) != 0) p->failChildProcessModifier("chdir", errno);
    });
    connect(process_, &QProcess::readyReadStandardOutput, this, &NameSearch::read);
    connect(process_, &QProcess::finished, this, [this] {
        read();
        process_->deleteLater();
        process_ = nullptr;
        flush();
        finishIfDone();
    });
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;  // the others are followed by finished()
        process_->deleteLater();
        process_ = nullptr;
        if (QStandardPaths::findExecutable(program).isEmpty())
            error_ = tr("Only this folder was searched: the program “%1” is not installed").arg(program);
        finishIfDone();
    });
    process_->start(QIODevice::ReadOnly);
}

void NameSearch::read() {
    rest_ += process_->readAllStandardOutput();
    qsizetype from = 0;
    for (qsizetype end; (end = rest_.indexOf('\0', from)) >= 0; from = end + 1) {
        QByteArray name = rest_.sliced(from, end - from);
        if (name.endsWith('/')) name.chop(1);  // how fd marks folders
        names_.append(name);
        ++seen_;
    }
    rest_.remove(0, from);
    if (!names_.isEmpty() && !flushTimer_.isActive()) flushTimer_.start(seen_ == names_.size() ? kFirstFlushMs : kFlushMs);
}

void NameSearch::flush() {
    flushTimer_.stop();
    if (names_.isEmpty()) return;
    ++jobs_;
    QtConcurrent::run(ioPool(), [dir = dir_, words = words_, names = std::exchange(names_, {})] {
        return readEntries(dir, names, words);
    }).then(this, [this, run = run_](const EntryList& entries) {
        if (run != run_) return;
        --jobs_;
        emit found(entries);
        finishIfDone();
    });
}

void NameSearch::finishIfDone() {
    if (!running()) emit finished();
}

}  // namespace core
