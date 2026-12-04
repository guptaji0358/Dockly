#include "browserdiscovery.h"

#include <QDir>
#include <QFileInfo>

#include "rusttext.h"

// Which executables are browsers, and of which engine, is native/src/scan.rs.
namespace {
QString engineName(int32_t engine)
{
    if (engine == DN_ENGINE_CHROMIUM)
        return QStringLiteral("chromium");
    if (engine == DN_ENGINE_GECKO)
        return QStringLiteral("gecko");
    return QStringLiteral("other");
}
}

bool BrowserDiscovery::isKnownExe(const QString &exe)
{
    return browserTypeFor(exe) != QLatin1String("other");
}

QString BrowserDiscovery::browserTypeFor(const QString &exe)
{
    const QString file = QFileInfo(exe).fileName().toLower();
    return engineName(dn_browser_engine(Rust::units(file), Rust::length(file)));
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
    uint16_t name[64];
    uint32_t count = 0;
    int32_t engine = DN_ENGINE_OTHER;
    for (uint32_t i = 0; dn_browser_exe(i, &engine, name, 64, &count) == DN_OK; ++i)
        if (QFileInfo::exists(dir.filePath(QString::fromUtf16(reinterpret_cast<const char16_t *>(name), count))))
            return engineName(engine);
    return QStringLiteral("other");
}

bool BrowserDiscovery::isKnownEntry(const QString &target, const QString &installDir)
{
    return engineFor(target, installDir) != QLatin1String("other");
}
