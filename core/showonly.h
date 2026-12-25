// Which files a program that asks for one can use. Folders always pass: the
// way to the file leads through them.
#pragma once

#include <QStringList>
#include <memory>

namespace core {

struct Entry;

struct ShowOnly {
    QStringList globs;  // "*.png", upper and lower case alike
    QStringList mimes;  // "image/png" or "image/*"
    bool folders = false;  // nothing but folders
    bool operator==(const ShowOnly&) const = default;
    bool all() const { return globs.isEmpty() && mimes.isEmpty() && !folders; }
};

// Prepared for many entries; not to be shared between threads.
class OnlyMatcher {
public:
    explicit OnlyMatcher(const ShowOnly& only);
    ~OnlyMatcher();
    bool passes(const Entry& e);

private:
    struct Private;
    const std::unique_ptr<Private> d_;
};

}  // namespace core
