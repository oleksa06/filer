#include "chooser.h"

#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QtConcurrentRun>
#include <algorithm>
#include <cerrno>

#include "core/dirreader.h"
#include "core/entry.h"
#include "core/trash.h"
#include "prefs.h"

using namespace Qt::StringLiterals;

Chooser::Request Chooser::request_;
QByteArray Chooser::answer;

static QStringList strings(const QJsonValue& v) {
    QStringList out;
    for (const QJsonValue& s : v.toArray())
        if (s.isString() && !s.toString().isEmpty()) out << s.toString();
    return out;
}

static QByteArray pathOf(const QJsonValue& v) {
    const QByteArray path = QByteArray::fromPercentEncoding(v.toString().toUtf8());
    return path.startsWith('/') && !path.contains('\0') ? core::cleanPath(path) : QByteArray();
}

bool Chooser::parse(const QByteArray& json, Request& out) {
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isObject()) return false;
    const QString mode = doc[u"mode"_s].toString();
    if (mode == "open"_L1) out.mode = Open;
    else if (mode == "folder"_L1) out.mode = Folder;
    else if (mode == "save"_L1) out.mode = Save;
    else return false;
    out.active = true;
    out.multiple = out.mode != Save && doc[u"multiple"_s].toBool();
    out.title = doc[u"title"_s].toString().simplified();
    out.accept = doc[u"accept"_s].toString().simplified();
    out.name = doc[u"name"_s].toString();
    out.name.replace(u'/', u'_').remove(QChar(u'\0'));  // a suggestion may not lead out of the folder
    out.folder = pathOf(doc[u"folder"_s]);
    out.file = pathOf(doc[u"file"_s]);
    if (out.mode != Folder)
        for (const QJsonValue& f : doc[u"filters"_s].toArray()) {
            out.filterNames << f[u"name"_s].toString().simplified();
            out.filters.append({strings(f[u"globs"_s]), strings(f[u"mimes"_s]), false});
        }
    out.filter = std::clamp<int>(doc[u"filter"_s].toInt(), 0, std::max<int>(0, int(out.filters.size()) - 1));
    return true;
}

void Chooser::begin(const Request& request) {
    request_ = request;
    answer.clear();
    Browser::choosing = request.active;
    Browser::showOnly = request.mode == Folder && request.active ? core::ShowOnly{{}, {}, true} : request.filters.value(request.filter);
}

QString Chooser::title() const {
    if (!request_.title.isEmpty()) return request_.title;
    switch (request_.mode) {
        case Open: return request_.multiple ? tr("Open Files") : tr("Open a File");
        case Folder: return tr("Choose a Folder");
        case Save: return tr("Save a File");
    }
    return {};
}

QString Chooser::accept() const {
    // Programs mark a letter for the keyboard: "_Open".
    if (!request_.accept.isEmpty()) return QString(request_.accept).remove(u'_');
    return request_.mode == Open ? tr("Open") : request_.mode == Folder ? tr("Choose") : tr("Save");
}

void Chooser::setFilter(int index) {
    if (index == request_.filter || index < 0 || index >= request_.filters.size()) return;
    request_.filter = index;
    Browser::showOnly = request_.filters[index];
    emit filterChanged();
}

static bool isName(const QString& name) {
    return !name.trimmed().isEmpty() && name != "."_L1 && name != ".."_L1 && !name.contains(u'/') && !name.contains(QChar(u'\0')) && name.toUtf8().size() <= NAME_MAX;
}

bool Chooser::ready(Browser* browser, const QString& name, int) const {
    if (!browser) return false;
    if (request_.mode == Save) return isName(name);
    const QList<int> rows = browser->selectedRows();
    if (request_.mode == Folder) return request_.multiple || rows.size() < 2;
    return !rows.isEmpty() && (rows.size() == 1 || (request_.multiple && std::ranges::none_of(rows, [&](int r) { return browser->isFolder(r); })));
}

QString Chooser::nameOf(Browser* browser, int row) const {
    const core::Entry* e = browser ? browser->model()->entry(row) : nullptr;
    if (!e || e->isDir) return {};
    const QByteArray raw = core::baseName(e->name);
    const QString name = QString::fromUtf8(raw);
    return name.toUtf8() == raw ? name : QString();  // one that text cannot express
}

void Chooser::submit(Browser* browser, const QString& name) {
    if (!ready(browser, name, 0)) return;
    const QList<int> rows = browser->selectedRows();
    if (request_.mode == Open) {
        if (rows.size() == 1 && browser->isFolder(rows[0])) return browser->openRow(rows[0]);
        return finish(browser->selectedPaths());
    }
    if (request_.mode == Folder) return finish(rows.isEmpty() ? QList<QByteArray>{browser->location()} : browser->selectedPaths());

    if (browser->inTrash()) return emit refused(tr("Files cannot be saved to the trash"));
    const QByteArray folder = browser->location(), path = core::joinPath(folder, name.toUtf8());
    struct Found {
        mode_t type;
        int error;
    };
    QtConcurrent::run(core::ioPool(), [folder, path] {
        struct stat st;
        if (stat(path.constData(), &st) == 0) return Found{mode_t(st.st_mode & S_IFMT), access(path.constData(), W_OK) == 0 ? 0 : errno};
        return Found{0, access(folder.constData(), W_OK | X_OK) == 0 ? 0 : errno};
    }).then(this, [this, browser = QPointer(browser), path](Found f) {
        if (f.type == S_IFDIR) {
            if (browser) browser->open(path);
            return;
        }
        if (f.type && f.type != S_IFREG) return emit refused(tr("This name belongs to something that is not a file"));
        if (f.error) return emit refused(tr("Nothing can be saved here: %1").arg(core::errnoText(f.error)));
        if (!f.type) return finish({path});
        asked_ = path;
        emit wantsReplace(core::displayName(core::baseName(path)), core::displayName(core::baseName(core::parentPath(path))));
    });
}

void Chooser::replace() {
    if (!asked_.isEmpty()) finish({std::exchange(asked_, {})});
}

void Chooser::finish(const QList<QByteArray>& paths) {
    if (paths.isEmpty() || !answer.isEmpty()) return;
    QJsonArray uris;
    for (const QByteArray& p : paths) uris.append(QString::fromLatin1("file://" + p.toPercentEncoding("/")));
    QJsonObject out{{u"uris"_s, uris}};
    if (!request_.filters.isEmpty()) out.insert(u"filter"_s, request_.filter);
    answer = QJsonDocument(out).toJson(QJsonDocument::Compact) + '\n';
    Prefs::chooserFolder = request_.mode == Folder ? paths[0] : core::parentPath(paths[0]);
    emit finished();
}
