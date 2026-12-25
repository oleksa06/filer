// Search by name inside a folder: the words of a query, and fd for everything
// below the folder itself.
#pragma once

#include <QObject>
#include <QStringList>
#include <QTimer>

#include "core/entry.h"

class QProcess;

namespace core {

// Every word has to be somewhere in the name, in any order and letter case.
QStringList queryWords(const QString& query);
bool matches(const QString& name, const QStringList& words);
// 0: the name starts with the query, 1: a word in it does, 2: anything else.
int matchRank(const QString& name, const QStringList& words);

class NameSearch : public QObject {
    Q_OBJECT

public:
    static constexpr int kMost = 10000;

    explicit NameSearch(QObject* parent = nullptr);
    ~NameSearch() override;

    void start(const QByteArray& dir, const QStringList& words, bool hidden);
    void stop();
    bool running() const { return process_ || jobs_ > 0; }
    bool truncated() const { return seen_ >= kMost; }
    QString errorText() const { return error_; }

    static QString program;  // "fd"; tests replace it

signals:
    void found(const core::EntryList& entries);  // names are relative to the folder
    void finished();

private:
    void read();
    void flush();
    void finishIfDone();

    QProcess* process_ = nullptr;
    QByteArray dir_, rest_;
    QStringList words_;
    QList<QByteArray> names_;  // waiting to be looked at
    QTimer flushTimer_;
    int jobs_ = 0, seen_ = 0;
    quint64 run_ = 0;  // answers of earlier runs are dropped
    QString error_;
};

}  // namespace core
