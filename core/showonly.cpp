#include "core/showonly.h"

#include <QHash>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <algorithm>

#include "core/entry.h"

namespace core {

struct OnlyMatcher::Private {
    ShowOnly only;
    QList<QRegularExpression> globs;
    QMimeDatabase db;
    QHash<QString, bool> mimes;  // answers so far

    bool fits(const QString& name) {
        const QMimeType type = db.mimeTypeForName(name);
        return std::ranges::any_of(only.mimes, [&](const QString& m) {
            if (m == QLatin1String("*") || m == QLatin1String("*/*") || m == name) return true;
            if (m.endsWith(QLatin1String("/*"))) return name.startsWith(QStringView(m).chopped(1));
            return type.isValid() && type.inherits(m);
        });
    }
};

OnlyMatcher::OnlyMatcher(const ShowOnly& only) : d_(new Private{only, {}, {}, {}}) {
    for (const QString& g : only.globs)
        d_->globs.append(QRegularExpression(QRegularExpression::wildcardToRegularExpression(g, QRegularExpression::NonPathWildcardConversion),
                                            QRegularExpression::CaseInsensitiveOption));
}
OnlyMatcher::~OnlyMatcher() = default;

bool OnlyMatcher::passes(const Entry& e) {
    if (e.isDir || d_->only.all()) return true;
    if (d_->only.folders) return false;
    if (std::ranges::any_of(d_->globs, [&](const QRegularExpression& g) { return g.match(e.display).hasMatch(); })) return true;
    if (d_->only.mimes.isEmpty()) return false;
    const auto it = d_->mimes.constFind(e.mime);
    return it != d_->mimes.cend() ? *it : *d_->mimes.insert(e.mime, d_->fits(e.mime));
}

}  // namespace core
