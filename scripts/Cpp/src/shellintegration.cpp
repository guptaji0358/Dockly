#include "shellintegration.h"

#include <QDir>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>

bool ShellIntegration::apply(bool on, const QString &exe, const QString &classesKey, const QString &sendToDir)
{
#ifdef Q_OS_WIN
    const QString classes = classesKey.isEmpty() ? QStringLiteral("HKEY_CURRENT_USER\\Software\\Classes") : classesKey;
    const QString sendTo = sendToDir.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/../Roaming/Microsoft/Windows/SendTo"
        : sendToDir;
    const QString program = QDir::toNativeSeparators(exe);
    bool ok = true;
    for (const char *type : {"*", "Directory"}) {
        QSettings shell(classes + '\\' + QLatin1String(type) + "\\shell", QSettings::NativeFormat);
        if (on) {
            shell.setValue("Dockly/MUIVerb", QStringLiteral("Add to Dockly"));
            shell.setValue("Dockly/Icon", program);
            shell.setValue("Dockly/MultiSelectModel", QStringLiteral("Player")); // keep it for up to 100 items
            shell.setValue("Dockly/command/.", QStringLiteral("\"%1\" \"%2\"").arg(program, QStringLiteral("%1")));
        } else {
            shell.remove("Dockly");
        }
        shell.sync();
        ok = ok && shell.status() == QSettings::NoError;
    }
    // Send to passes the selected paths to the shortcut's program, so the shortcut needs no arguments
    const QString link = QDir::cleanPath(sendTo) + "/Dockly.lnk";
    QFile::remove(link);
    if (on)
        ok = QFile::link(exe, link) && ok;
    return ok;
#else
    Q_UNUSED(on) Q_UNUSED(exe) Q_UNUSED(classesKey) Q_UNUSED(sendToDir)
    return false;
#endif
}
