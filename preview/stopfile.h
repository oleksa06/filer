// Reading files for previews: never blocks on pipes and devices, and a reader
// deep inside a decoder can be stopped from another thread.
#pragma once

#include <QByteArray>
#include <QFile>
#include <atomic>
#include <memory>

namespace preview {

using StopFlag = std::shared_ptr<std::atomic_bool>;
inline StopFlag makeStop() { return std::make_shared<std::atomic_bool>(false); }

// A QFile whose reads fail once the flag is up. The path is bytes, which
// QFile itself could not open when they are not UTF-8.
class StopFile : public QFile {
public:
    StopFile(const QByteArray& path, StopFlag stop);  // isOpen() tells; regular files only
    int error() const { return error_; }              // errno

protected:
    qint64 readData(char* data, qint64 len) override;

private:
    StopFlag stop_;
    int error_ = 0;
};

}  // namespace preview
