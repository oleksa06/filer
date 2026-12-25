#include "prefs.h"

#include <QSettings>
#include <QStandardPaths>

#include "appinfo.h"

using namespace Qt::StringLiterals;

QString Prefs::file_;
core::ViewOptions Prefs::folderOptions;
QByteArray Prefs::chooserFolder;

void Prefs::setFile(const QString& file) { file_ = file; }

void Prefs::load() {
    if (file_.isEmpty())
        file_ = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
                u"/" APP_NAME "/" APP_NAME ".conf"_s;
    const QSettings s(file_, QSettings::IniFormat);
    folderOptions = {{core::SortKey(std::clamp(s.value("folder/sort"_L1, 0).toInt(), 0, 3)),
                      s.value("folder/descending"_L1, false).toBool()},
                     s.value("folder/hidden"_L1, false).toBool(), {}, {}};
    chooserFolder = QByteArray::fromPercentEncoding(s.value("chooser/folder"_L1).toByteArray());
}

Prefs::Prefs(QObject* parent) : QObject(parent) {
    if (file_.isEmpty()) load();
    const QSettings s(file_, QSettings::IniFormat);
    viewMode_ = std::clamp(s.value("view/mode"_L1, 0).toInt(), 0, 2);
    archiveKind_ = s.value("archive/kind"_L1).toString();
    iconSize_ = std::clamp(s.value("view/iconSize"_L1, 0).toInt(), 0, 256);
}

Prefs::~Prefs() {
    QSettings s(file_, QSettings::IniFormat);
    s.setValue("view/mode"_L1, viewMode_);
    s.setValue("archive/kind"_L1, archiveKind_);
    s.setValue("view/iconSize"_L1, iconSize_);
    s.setValue("folder/sort"_L1, int(folderOptions.order.key));
    s.setValue("folder/descending"_L1, folderOptions.order.descending);
    s.setValue("folder/hidden"_L1, folderOptions.showHidden);
    if (!chooserFolder.isEmpty()) s.setValue("chooser/folder"_L1, chooserFolder.toPercentEncoding("/"));
}
