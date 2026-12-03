#pragma once

// The scanner and browser rules as Qt did them before native/src/scan.rs and scan_text.rs. Test
// reference only: core_test compares the Rust answers with these.

#include <functional>

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QVector>

#include "softwarescanner.h"

namespace Ref10 {

inline bool noiseName(const QString &name)
{
    static const QRegularExpression noise(
        QStringLiteral("\\b(uninstall\\w*|uninst\\w*|readme|release notes|documentation|manual|help|website|license|"
                       "changelog|what's new|repair|setup)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return noise.match(name).hasMatch();
}

inline bool installerBase(const QString &base)
{
    static const QRegularExpression byName(
        QStringLiteral("^(unins[\\w.]*|uninst[\\w.]*|uninstall[\\w.]*|setup[\\w.]*|install[\\w.]*|vc_?redist[\\w.]*|vcredist[\\w.]*|msiexec|"
                       "dxsetup|dotnet-?\\w*|windowsdesktop-runtime\\w*|.*[-_ ](setup|installer)([-_ ].*)?)$"));
    return byName.match(base).hasMatch();
}

inline bool installerDescription(const QString &desc)
{
    return desc.contains(QLatin1String("uninstall")) || desc.endsWith(QLatin1String(" installer"))
           || (desc.contains(QLatin1String("setup")) && desc.contains(QLatin1String("install")));
}

inline QString stripVersionDecoration(const QString &name)
{
    static const QRegularExpression arch(
        QStringLiteral(R"(\s*(?:[(\[]\s*(?:x64|x86|64-bit|32-bit|amd64|arm64)\s*[)\]]|-?\s*(?:x64|x86|64-bit|32-bit|amd64|arm64))\s*$)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tail(
        QStringLiteral(R"(\s*(?:[(\[]\s*v?\d+(?:\.\d+)+[\w.\-]*\s*[)\]]|v(?:ersion)?\s*\d+(?:\.\d+)*[\w.\-]*|\d+(?:\.\d+)+[\w.\-]*)\s*$)"),
        QRegularExpression::CaseInsensitiveOption);
    QString s = name.trimmed();
    for (int i = 0; i < 4; ++i) {
        QString t = s;
        t.remove(arch);
        t.remove(tail);
        t = t.trimmed();
        if (t == s || t.isEmpty())
            break;
        s = t;
    }
    return s;
}

inline QString expandEnvironment(const QString &value, bool *ok)
{
    if (ok)
        *ok = true;
    QString out;
    int i = 0;
    while (i < value.size()) {
        if (value[i] == '%') {
            const int end = value.indexOf('%', i + 1);
            if (end > i + 1) {
                const QByteArray k = value.mid(i + 1, end - i - 1).toUtf8();
                if (qEnvironmentVariableIsSet(k.constData())) {
                    out += qEnvironmentVariable(k.constData());
                    i = end + 1;
                    continue;
                }
                if (ok)
                    *ok = false;
            }
        }
        out += value[i++];
    }
    return out;
}

inline QString exeFromRegistryValue(const QString &value, QString *args)
{
    args->clear();
    bool ok = true;
    const QString v = Ref10::expandEnvironment(value.trimmed(), &ok);
    if (!ok || v.isEmpty())
        return {};
    QString exe, rest;
    if (v.startsWith('"')) {
        const int close = v.indexOf('"', 1);
        exe = close < 0 ? v.mid(1) : v.mid(1, close - 1);
        rest = close < 0 ? QString() : v.mid(close + 1);
    } else {
        static const QRegularExpression end(QStringLiteral("\\.exe(?=$|[\\s,])"), QRegularExpression::CaseInsensitiveOption);
        const auto m = end.match(v);
        if (!m.hasMatch())
            return {};
        exe = v.left(m.capturedEnd());
        rest = v.mid(m.capturedEnd());
    }
    rest = rest.trimmed();
    if (rest.startsWith(','))
        rest.clear();
    if (!exe.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        return {};
    *args = rest;
    return QDir::cleanPath(exe);
}

inline bool isPackagedTarget(const QString &target)
{
    const QString t = target.trimmed();
    return t.size() > 17 && t.startsWith(QLatin1String("shell:AppsFolder"), Qt::CaseInsensitive)
           && (t[16] == '\\' || t[16] == '/');
}

inline bool looksLikeAumid(const QString &id)
{
    return !id.isEmpty() && !id.contains('\\') && !id.contains('/') && !id.contains(':') && !id.startsWith('{');
}

inline QString normalizeAumid(const QString &id)
{
    QString s = id.trimmed();
    while (s.startsWith('\\') || s.startsWith('/'))
        s.remove(0, 1);
    return s;
}

inline bool productFolder(const QString &folder)
{
    static const QSet<QString> generic = {"bin", "app", "application", "program files", "program files (x86)", "programs",
                                          "x64", "x86", "win32", "win64", "release", "system32", "windows", "users",
                                          "appdata", "local", "roaming", "current", "latest"};
    const bool versionLike = !folder.isEmpty() && folder[0].isDigit();
    return !folder.isEmpty() && !folder.contains(':') && !versionLike && !generic.contains(folder.toLower())
           && !folder.startsWith(QLatin1String("app-"), Qt::CaseInsensitive);
}

inline int sourcePrior(AppSource s)
{
    switch (s) {
    case AppSource::AppsFolder:
    case AppSource::Packaged: return 60;
    case AppSource::StartMenu: return 50;
    case AppSource::Uninstall: return 48;
    case AppSource::AppPaths: return 20;
    }
    return 0;
}

// The first pass of mergeRecords: -1 no launch target, -2 noise, else the founding record.
struct Raw {
    AppSource source;
    bool noLaunch, noise;
    QString base, args; // launch path without arguments, and the arguments
};

inline QVector<int> groupPlan(const QVector<Raw> &records)
{
    QVector<int> into;
    QHash<QString, int> index, exeIndex;
    for (int i = 0; i < records.size(); ++i) {
        const Raw &r = records[i];
        if (r.noLaunch) {
            into << -1;
            continue;
        }
        if (r.noise) {
            into << -2;
            continue;
        }
        const QString key = r.args.isEmpty() ? r.base : r.base + QChar(0x1f) + r.args;
        int hit = index.value(key, -1);
        if (hit < 0 && r.args.isEmpty() && (r.source == AppSource::Uninstall || r.source == AppSource::AppPaths))
            hit = exeIndex.value(r.base, -1);
        if (hit >= 0) {
            into << hit;
            continue;
        }
        index.insert(key, i);
        if (!exeIndex.contains(r.base))
            exeIndex.insert(r.base, i);
        into << i;
    }
    return into;
}

inline QString browserTypeFor(const QString &exe)
{
    static const QStringList chromium = {"chrome.exe", "msedge.exe", "brave.exe", "opera.exe", "vivaldi.exe", "arc.exe"};
    static const QStringList gecko = {"firefox.exe", "librewolf.exe", "waterfox.exe", "floorp.exe"};
    const QString file = QFileInfo(exe).fileName().toLower();
    if (chromium.contains(file))
        return QStringLiteral("chromium");
    if (gecko.contains(file))
        return QStringLiteral("gecko");
    return QStringLiteral("other");
}

} // namespace Ref10
