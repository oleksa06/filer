// The only file that sees GIO: its headers use `signals` as a name, so they
// come before any Qt header.
#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>

#include "core/launcher.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QMimeDatabase>
#include <QMimeType>
#include <QtConcurrentRun>
#include <cerrno>

#include "core/dirreader.h"
#include "core/entry.h"

namespace core {

namespace {

struct Unref {
    void operator()(gpointer p) const { g_object_unref(p); }
    void operator()(GError* e) const { g_error_free(e); }
};
template <typename T>
using Ref = std::unique_ptr<T, Unref>;

QString tr(const char* s) { return QCoreApplication::translate("core", s); }

// By name, and by the first bytes when the name says little.
QByteArray mimeOf(const QByteArray& path) {
    struct stat st;
    if (stat(path.constData(), &st) == 0 && S_ISDIR(st.st_mode)) return "inode/directory";
    QByteArray head;
    // Never opens a pipe or a device: that could block or have side effects.
    if (S_ISREG(st.st_mode)) {
        const int fd = open(path.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (fd >= 0) {
            head.resize(16384);
            head.resize(std::max<ssize_t>(0, read(fd, head.data(), size_t(head.size()))));
            close(fd);
        }
    }
    return QMimeDatabase().mimeTypeForFileNameAndData(displayName(baseName(path)), head).name().toLatin1();
}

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

QString launch(GAppInfo* info, const QByteArray& path) {
    if (G_IS_DESKTOP_APP_INFO(info) && g_desktop_app_info_get_boolean(G_DESKTOP_APP_INFO(info), "Terminal"))
        return launchInTerminal(info, path);
    const Ref<GFile> file(g_file_new_for_path(path.constData()));
    GList files{file.get(), nullptr, nullptr};
    GError* error = nullptr;
    if (g_app_info_launch(info, &files, nullptr, &error)) return {};
    const Ref<GError> hold(error);
    return QString::fromUtf8(error->message);
}

OpenResult open(const QByteArray& path, const QString& appId) {
    struct stat st;
    if (stat(path.constData(), &st) != 0) {
        const bool link = lstat(path.constData(), &st) == 0 && S_ISLNK(st.st_mode);
        return {.error = link ? tr("The file this link points to is missing") : tr("The file no longer exists")};
    }
    if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) return {.error = tr("Pipes, sockets and devices cannot be opened")};
    Ref<GAppInfo> app;
    if (appId.isEmpty()) {
        app.reset(g_app_info_get_default_for_type(mimeOf(path).constData(), FALSE));
        if (!app) return {.error = tr("No application is set up for this type of file"), .noDefault = true};
    } else {
        app.reset(G_APP_INFO(g_desktop_app_info_new(appId.toUtf8().constData())));
        if (!app) return {.error = tr("This application is no longer installed")};
    }
    return {.error = launch(app.get(), path)};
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
    return QtConcurrent::run(ioPool(), [path, appId] { return open(path, appId); });
}

}  // namespace core
