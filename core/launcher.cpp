// The only file that sees GIO: its headers use `signals` as a name, so they
// come before any Qt header.
#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>

#include "core/launcher.h"

#include <sys/stat.h>

#include <QCoreApplication>
#include <QtConcurrentRun>
#include <algorithm>
#include <cerrno>

#include "core/dirreader.h"
#include "core/entry.h"
#include "core/filetypes.h"

namespace core {

namespace {

struct Unref {
    void operator()(gpointer p) const { g_object_unref(p); }
    void operator()(GError* e) const { g_error_free(e); }
};
template <typename T>
using Ref = std::unique_ptr<T, Unref>;

QString tr(const char* s) { return QCoreApplication::translate("core", s); }

QByteArray mimeOf(const QByteArray& path) { return sniffMime(path).toLatin1(); }

App describe(GAppInfo* info) {
    App a;
    a.id = QString::fromUtf8(g_app_info_get_id(info));
    a.name = QString::fromUtf8(g_app_info_get_display_name(info));
    if (GIcon* icon = g_app_info_get_icon(info)) {
        if (G_IS_THEMED_ICON(icon)) {
            QStringList names;
            for (const char* const* n = g_themed_icon_get_names(G_THEMED_ICON(icon)); *n; ++n)
                names << QString::fromUtf8(*n);
            a.iconName = names.join(u',');
        }
    }
    return a;
}

// GIO only knows a fixed list of terminals and kitty is not on it.
QByteArray findTerminal() {
    for (const char* name : {g_getenv("TERMINAL"), "xdg-terminal-exec", "kitty", "foot", "ghostty", "alacritty",
                             "wezterm", "konsole", "xterm"}) {
        if (!name || !*name) continue;
        if (g_autofree char* full = g_find_program_in_path(name)) return full;
    }
    return {};
}

QString launchInTerminal(GAppInfo* info, const QByteArray& path) {
    const QByteArray terminal = findTerminal();
    if (terminal.isEmpty()) return tr("No terminal was found to run this application");
    QList<QByteArray> args{terminal};
    if (!terminal.endsWith("/xdg-terminal-exec")) args << "-e";
    args += expandExec(g_app_info_get_commandline(info), path, g_app_info_get_name(info));
    std::vector<char*> argv;
    for (QByteArray& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    GError* error = nullptr;
    if (g_spawn_async(parentPath(path).constData(), argv.data(), nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr,
                      &error))
        return {};
    const Ref<GError> hold(error);
    return QString::fromUtf8(error->message);
}

QString launch(GAppInfo* info, const QList<QByteArray>& paths) {
    if (G_IS_DESKTOP_APP_INFO(info) && g_desktop_app_info_get_boolean(G_DESKTOP_APP_INFO(info), "Terminal"))
    {
        QString error;
        for (const QByteArray& path : paths)
            if (const QString e = launchInTerminal(info, path); !e.isEmpty()) error = e;
        return error;
    }
    GList* files = nullptr;
    for (const QByteArray& path : paths) files = g_list_prepend(files, g_file_new_for_path(path.constData()));
    files = g_list_reverse(files);
    GError* error = nullptr;
    const bool started = g_app_info_launch(info, files, nullptr, &error);
    g_list_free_full(files, g_object_unref);
    if (started) return {};
    const Ref<GError> hold(error);
    return QString::fromUtf8(error->message);
}

// The application for one file, or why there is none.
Ref<GAppInfo> choose(const QByteArray& path, const QString& appId, OpenResult& problem) {
    struct stat st;
    if (stat(path.constData(), &st) != 0) {
        const bool link = lstat(path.constData(), &st) == 0 && S_ISLNK(st.st_mode);
        return problem = {.error = link ? tr("The file this link points to is missing") : tr("The file no longer exists")}, nullptr;
    }
    if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) return problem = {.error = tr("Pipes, sockets and devices cannot be opened")}, nullptr;
    Ref<GAppInfo> app;
    if (appId.isEmpty()) {
        app.reset(g_app_info_get_default_for_type(mimeOf(path).constData(), FALSE));
        if (!app) return problem = {.error = tr("No application is set up for this type of file"), .noDefault = true}, nullptr;
    } else {
        app.reset(G_APP_INFO(g_desktop_app_info_new(appId.toUtf8().constData())));
        if (!app) return problem = {.error = tr("This application is no longer installed")}, nullptr;
    }
    return app;
}

OpenResult open(const QList<QByteArray>& paths, const QString& appId) {
    struct Group {
        Ref<GAppInfo> app;
        QList<QByteArray> paths;
    };
    std::vector<Group> groups;
    OpenResult result;
    for (const QByteArray& path : paths) {
        Ref<GAppInfo> app = choose(path, appId, result);
        if (!app) continue;
        const auto same = std::ranges::find_if(groups, [&](const Group& g) { return g_app_info_equal(g.app.get(), app.get()); });
        if (same != groups.end()) same->paths.append(path);
        else groups.push_back({std::move(app), {path}});
    }
    for (const Group& g : groups)
        if (const QString e = launch(g.app.get(), g.paths); !e.isEmpty()) result.error = e;
    return result;
}

QList<App> listApps(const QByteArray& path) {
    const QByteArray mime = mimeOf(path);
    QList<App> out;
    const Ref<GAppInfo> def(g_app_info_get_default_for_type(mime.constData(), FALSE));
    if (def) {
        out.append(describe(def.get()));
        out.last().isDefault = true;
    }
    GList* all = g_app_info_get_all_for_type(mime.constData());
    for (GList* l = all; l; l = l->next) {
        auto* info = G_APP_INFO(l->data);
        if (g_app_info_should_show(info) && !(def && g_app_info_equal(info, def.get()))) out.append(describe(info));
    }
    g_list_free_full(all, g_object_unref);
    return out;
}

}  // namespace

QList<QByteArray> expandExec(const QByteArray& exec, const QByteArray& path, const QByteArray& name) {
    QList<QByteArray> out;
    g_auto(GStrv) argv = nullptr;
    if (!g_shell_parse_argv(exec.constData(), nullptr, &argv, nullptr)) return out;
    bool used = false;
    const auto uri = [&] {
        g_autofree char* u = g_filename_to_uri(path.constData(), nullptr, nullptr);
        return QByteArray(u);
    };
    for (char** a = argv; *a; ++a) {
        const QByteArray in(*a);
        if (in == "%i" || in == "%k") continue;
        QByteArray arg;
        for (qsizetype i = 0; i < in.size(); ++i) {
            if (in[i] != '%' || i + 1 == in.size()) {
                arg += in[i];
                continue;
            }
            switch (in[++i]) {
                case 'f':
                case 'F': arg += path, used = true; break;
                case 'u':
                case 'U': arg += uri(), used = true; break;
                case 'c': arg += name; break;
                case '%': arg += '%'; break;
                default: break;  // deprecated codes stand for nothing
            }
        }
        out.append(arg);
    }
    if (!used) out.append(path);
    return out;
}

QFuture<QList<App>> appsFor(const QByteArray& path) {
    return QtConcurrent::run(ioPool(), [path] { return listApps(path); });
}

QFuture<OpenResult> openFile(const QByteArray& path, const QString& appId) {
    return QtConcurrent::run(ioPool(), [path, appId] { return open({path}, appId); });
}

QFuture<OpenResult> openFiles(const QList<QByteArray>& paths, const QString& appId) {
    return QtConcurrent::run(ioPool(), [paths, appId] { return open(paths, appId); });
}

}  // namespace core
