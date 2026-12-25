// Runs another program for a piece of work and waits for it. The kernel lets it
// write into one folder only (Landlock), whatever it is fed with.
#pragma once

#include <QByteArray>
#include <QByteArrayList>
#include <functional>

namespace core {

struct Helper {
    QByteArray program;    // full path
    QByteArrayList args;   // bytes, unlike with QProcess
    int folder = -1;       // where it works, and all it may change; -1: nothing at all
    QByteArray input;      // passwords go here: arguments can be read by everyone
};

constexpr int kNotStarted = -1, kHalted = -2, kCrashed = -3;

// Its exit code, or one of the above. `said` gets what it prints, as it comes;
// `halted` is asked often, and true kills it.
int runHelper(const Helper& helper, const std::function<bool()>& halted, const std::function<void(QByteArrayView text, bool error)>& said);

QByteArray findHelper(const char* name);  // empty: not installed

}  // namespace core
