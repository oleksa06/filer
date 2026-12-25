#include "setup.h"

#include <QFont>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QSettings>
#include <QStandardPaths>
#include <QSurfaceFormat>

#include "appinfo.h"
#include "keyfilter.h"
#include "prefs.h"
#include "providers.h"

using namespace Qt::StringLiterals;

void setupSurface() {
    // Left to itself, EGL may pick a 16-bit RGB565 surface, which tints dark greys green.
    QSurfaceFormat f = QSurfaceFormat::defaultFormat();
    f.setRedBufferSize(8);
    f.setGreenBufferSize(8);
    f.setBlueBufferSize(8);
    QSurfaceFormat::setDefaultFormat(f);
}

void setupApplication() {
    QGuiApplication::setApplicationName(QStringLiteral(APP_NAME));
    QGuiApplication::setApplicationDisplayName(QStringLiteral(APP_DISPLAY_NAME));
    QGuiApplication::setApplicationVersion(QStringLiteral(APP_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral(APP_ID));

    // Not every platform plugin fills these in.
    QStringList paths = QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, u"icons"_s,
                                                  QStandardPaths::LocateDirectory);
    for (const QString& p : QIcon::themeSearchPaths())
        if (!paths.contains(p)) paths.append(p);
    QIcon::setThemeSearchPaths(paths);

    // Without a desktop platform theme Qt does not know the icon theme; GTK's setting is the shared one here.
    const QSettings gtk(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
                            u"/gtk-3.0/settings.ini"_s,
                        QSettings::IniFormat);
    const QString theme = gtk.value(u"Settings/gtk-icon-theme-name"_s).toString();
    if (!theme.isEmpty()) QIcon::setThemeName(theme);
    QQuickStyle::setStyle(u"Basic"_s);
    qApp->installEventFilter(new KeyFilter(qApp));
}

void setupEngine(QQmlEngine& engine) {
    Prefs::load();
    preview::addImageProviders(engine);
}
