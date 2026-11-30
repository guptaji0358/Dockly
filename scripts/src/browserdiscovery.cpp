#include "browserdiscovery.h"

#include <QDir>
#include <QFileInfo>
#include <QStringList>

namespace {
const QStringList &chromiumExes()
{
    static const QStringList v = {"chrome.exe", "msedge.exe", "brave.exe", "opera.exe", "vivaldi.exe", "arc.exe"};
    return v;
}
const QStringList &geckoExes()
{
    static const QStringList v = {"firefox.exe", "librewolf.exe", "waterfox.exe", "floorp.exe"};
    return v;
}
}

bool BrowserDiscovery::isKnownExe(const QString &exe)
{
    return browserTypeFor(exe) != QLatin1String("other");
}

QString BrowserDiscovery::browserTypeFor(const QString &exe)
{
    const QString file = QFileInfo(exe).fileName().toLower();
    if (chromiumExes().contains(file))
        return QStringLiteral("chromium");
    if (geckoExes().contains(file))
        return QStringLiteral("gecko");
    return QStringLiteral("other");
}

QString BrowserDiscovery::engineFor(const QString &target, const QString &installDir)
{
    const QString fromTarget = browserTypeFor(target);
    if (fromTarget != QLatin1String("other"))
        return fromTarget;
    if (installDir.isEmpty())
        return QStringLiteral("other");
    // Shell-entry targets have no exe name: look for a known browser executable next to the app.
    const QDir dir(installDir);
    for (const QString &exe : chromiumExes())
        if (QFileInfo::exists(dir.filePath(exe)))
            return QStringLiteral("chromium");
    for (const QString &exe : geckoExes())
        if (QFileInfo::exists(dir.filePath(exe)))
            return QStringLiteral("gecko");
    return QStringLiteral("other");
}

bool BrowserDiscovery::isKnownEntry(const QString &target, const QString &installDir)
{
    return engineFor(target, installDir) != QLatin1String("other");
}
