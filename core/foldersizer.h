// Total size of folders, counted in the background: only for the folders that
// are asked for, and a count nobody wants any more is stopped.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <atomic>
#include <memory>
#include <optional>

namespace core {

// Bytes in everything below `path`: links inside are not followed (`path` itself may
// be one), other file systems
// are not entered, a hard-linked file counts once. Empty when stopped, when the
// folder cannot be read, or on /proc and the like, where sizes are fiction.
struct FolderTotals {
    qint64 bytes = 0;
    qint64 items = 0;  // files and folders at any depth
};
std::optional<FolderTotals> folderTotals(const QByteArray& path, const std::atomic_bool& stop);
std::optional<qint64> folderSize(const QByteArray& path, const std::atomic_bool& stop);

class FolderSizer : public QObject {
    Q_OBJECT
public:
    explicit FolderSizer(QObject* parent = nullptr) : QObject(parent) {}
    ~FolderSizer() override;

    // Replaces the previous wish list, first path first.
    void want(const QList<QByteArray>& paths);

signals:
    void counted(const QByteArray& path, qint64 bytes);  // -1: cannot be counted

private:
    void next();

    QList<QByteArray> queue_;
    QHash<QByteArray, std::shared_ptr<std::atomic_bool>> running_;
};

}  // namespace core
