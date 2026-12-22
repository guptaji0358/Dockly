#include "softwarescanner.h"
#include "rusttext.h"

#include <atomic>
#include <thread>
#include <vector>

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#endif

namespace {
// set at quit so a scan running on a worker thread stops at its next step instead of holding the exit
std::atomic<bool> gScanCancelled{false};
bool scanCancelled() { return gScanCancelled.load(); }

// One scan reads the version info of the same executable several times (installer check, display name,
// publisher). While a scan runs, each answer is kept per path; the cache is emptied when the last scan ends.
struct VersionCache {
    QMutex mutex;
    int scans = 0;
    QHash<QString, QString> displayName;
    QHash<QString, ExeInfo> info;
};
VersionCache &versionCache()
{
    static VersionCache cache;
    return cache;
}
struct VersionCacheScope {
    VersionCacheScope()
    {
        VersionCache &c = versionCache();
        QMutexLocker lock(&c.mutex);
        ++c.scans;
    }
    ~VersionCacheScope()
    {
        VersionCache &c = versionCache();
        QMutexLocker lock(&c.mutex);
        if (--c.scans == 0) {
            c.displayName.clear();
            c.info.clear();
        }
    }
};

QString squash(QString s)
{
    s = s.toLower().trimmed();
    if (s.endsWith(QLatin1String(".exe")))
        s.chop(4);
    QString out;
    for (const QChar c : s)
        if (c.isLetterOrNumber())
            out += c;
    return out;
}

// "visualStudioCode", "code_helper", "notepad-plus" -> "Visual Studio Code", "Code Helper", "Notepad Plus"
QString prettifyFileName(const QString &base)
{
    QString s;
    for (int i = 0; i < base.size(); ++i) {
        const QChar c = base[i];
        if (c == '_' || c == '-' || c == '.') {
            s += ' ';
            continue;
        }
        if (i > 0 && c.isUpper() && base[i - 1].isLower())
            s += ' ';
        s += c;
    }
    QStringList words = s.simplified().split(' ', Qt::SkipEmptyParts);
    for (QString &w : words)
        if (w == w.toLower() || w == w.toUpper())
            w = w.left(1).toUpper() + w.mid(1).toLower();
    return words.join(' ');
}

// The rules over one string live in native/src/scan.rs and scan_text.rs.
bool rustSays(int32_t (*rule)(const uint16_t *, uint32_t), const QString &text)
{
    const int32_t answer = rule(Rust::units(text), Rust::length(text));
    if (answer < 0)
        qFatal("dockly_native scanner rule failed with status %d", int(answer));
    return answer != 0;
}
} // namespace

bool looksLikeNoise(const QString &name, const QString &target)
{
    return rustSays(dn_noise_name, name)
           || rustSays(dn_noise_target, QFileInfo(target).fileName().toLower());
}

bool looksLikeExecutableName(const QString &name, const QString &exePath)
{
    const QString n = name.trimmed();
    const QString own = squash(n);
    const QString base = squash(QFileInfo(exePath).completeBaseName());
    return dn_exe_name(Rust::units(n), Rust::length(n), Rust::units(own), Rust::length(own), Rust::units(base),
                       Rust::length(base))
           != 0;
}

QString resolveFriendlyName(const QString &candidate, const QString &exePath)
{
    if (!looksLikeExecutableName(candidate, exePath))
        return candidate;
    const QString version = executableDisplayName(exePath);
    if (!version.isEmpty())
        return version;
    // No usable version info: the install folder usually carries the product name.
    QDir dir = QFileInfo(exePath).dir();
    for (int depth = 0; depth < 3 && !dir.isRoot(); ++depth) {
        const QString folder = dir.dirName();
        const QString lower = folder.toLower();
        if (dn_product_folder(Rust::units(lower), Rust::length(lower), !folder.isEmpty() && folder[0].isDigit()) == 1)
            return prettifyFileName(folder);
        if (!dir.cdUp())
            break;
    }
    return prettifyFileName(QFileInfo(exePath).completeBaseName());
}

static QString readExecutableDisplayName(const QString &exePath)
{
#ifdef Q_OS_WIN
    if (!exePath.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        return {};
    const std::wstring path = QDir::toNativeSeparators(exePath).toStdWString();
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (!size)
        return {};
    QByteArray data(int(size), 0);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data()))
        return {};
    struct LangCodepage { WORD lang, codepage; } *tr = nullptr;
    UINT trLen = 0;
    QList<QString> prefixes;
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void **>(&tr), &trLen) && tr) {
        for (UINT i = 0; i < trLen / sizeof(LangCodepage); ++i)
            prefixes << QStringLiteral("%1%2").arg(tr[i].lang, 4, 16, QChar('0')).arg(tr[i].codepage, 4, 16, QChar('0'));
    }
    prefixes << QStringLiteral("040904b0") << QStringLiteral("040904e4");
    // FileDescription is usually the user-facing name; ProductName is often a vendor suite or generic text.
    for (const QString &key : {QStringLiteral("FileDescription"), QStringLiteral("ProductName")}) {
        for (const QString &pre : prefixes) {
            const std::wstring q = QStringLiteral("\\StringFileInfo\\%1\\%2").arg(pre, key).toStdWString();
            wchar_t *val = nullptr;
            UINT len = 0;
            if (VerQueryValueW(data.data(), q.c_str(), reinterpret_cast<void **>(&val), &len) && val && len > 1) {
                const QString v = QString::fromWCharArray(val).trimmed();
                // skip values that just repeat the file name or describe the OS component
                if (!v.isEmpty() && !looksLikeExecutableName(v, exePath)
                    && !v.contains(QLatin1String("operating system"), Qt::CaseInsensitive))
                    return v;
            }
        }
    }
#else
    Q_UNUSED(exePath)
#endif
    return {};
}

QString executableDisplayName(const QString &exePath)
{
    VersionCache &c = versionCache();
    {
        QMutexLocker lock(&c.mutex);
        if (c.scans > 0) {
            const auto hit = c.displayName.constFind(exePath);
            if (hit != c.displayName.constEnd())
                return hit.value();
        }
    }
    const QString name = readExecutableDisplayName(exePath); // read outside the lock; a racing duplicate gives the same text
    QMutexLocker lock(&c.mutex);
    if (c.scans > 0)
        c.displayName.insert(exePath, name);
    return name;
}

QString expandEnvironment(const QString &value, bool *ok)
{
    if (ok)
        *ok = true;
    QString out;
    uint32_t done = 0, start = 0, end = 0;
    while (dn_env_span(Rust::units(value), Rust::length(value), done, &start, &end) == 1) {
        const QByteArray key = value.mid(start + 1, end - start - 1).toUtf8();
        out += value.mid(done, start - done);
        if (qEnvironmentVariableIsSet(key.constData())) {
            out += qEnvironmentVariable(key.constData()); // single pass: the result is never re-expanded
            done = end + 1;
        } else {
            if (ok)
                *ok = false; // undefined variable: the path would be wrong, so the value is unusable
            out += value[start];
            done = start + 1;
        }
    }
    return out + value.mid(done);
}

QString exeFromRegistryValue(const QString &value, QString *args)
{
    if (args)
        args->clear();
    bool ok = true;
    const QString v = expandEnvironment(value.trimmed(), &ok);
    uint32_t at[4] = {};
    if (!ok || dn_registry_command(Rust::units(v), Rust::length(v), at) != 1)
        return {};
    if (args)
        *args = v.mid(at[2], at[3] - at[2]);
    return QDir::cleanPath(v.mid(at[0], at[1] - at[0]));
}

QString exeFromRegistryValue(const QString &value)
{
    return exeFromRegistryValue(value, nullptr);
}

QString stripVersionDecoration(const QString &name)
{
    // Only whole decorations are removed: "(x64)" or a bare trailing "x64", never half of a bracket pair.
    QString s = name.trimmed();
    for (int i = 0; i < 4; ++i) {
        const int32_t keep = dn_undecorated_length(Rust::units(s), Rust::length(s));
        const QString t = s.left(keep).trimmed();
        if (t == s || t.isEmpty())
            break;
        s = t;
    }
    return s;
}

// The scoring and the choosing live in native/src/naming.rs. Regular expressions and Unicode letter
// classes are Qt's, so this side reports what a name looks like.
int nameQuality(const QString &nameIn, const QString &exePath)
{
    const QString name = nameIn.trimmed();
    if (name.isEmpty())
        return dn_name_quality(DN_NAME_EMPTY, 0);
    uint32_t facts = 0;
    for (const QChar c : name) {
        if (c.isUpper())
            facts |= DN_NAME_HAS_UPPER;
        if (c.isLower())
            facts |= DN_NAME_HAS_LOWER;
    }
    if (name.contains(' '))
        facts |= DN_NAME_HAS_SPACE;
    if (name.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        facts |= DN_NAME_ENDS_EXE;
    if (!exePath.isEmpty() && looksLikeExecutableName(name, exePath))
        facts |= DN_NAME_MATCHES_EXE;
    if (name.contains('\\') || name.contains('/') || name.contains(QLatin1String("://")))
        facts |= DN_NAME_PATHLIKE;
    static const QRegularExpression versionish(QStringLiteral("\\d+\\.\\d+\\.\\d+|\\b(x64|x86|amd64|arm64|64-bit|32-bit)\\b"),
                                               QRegularExpression::CaseInsensitiveOption);
    if (versionish.match(name).hasMatch())
        facts |= DN_NAME_VERSIONISH;
    if (name.contains(QLatin1String("operating system"), Qt::CaseInsensitive))
        facts |= DN_NAME_OS_TEXT;
    static const QRegularExpression guid(QStringLiteral("^\\{?[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-"));
    if (guid.match(name).hasMatch())
        facts |= DN_NAME_GUID;
    return dn_name_quality(facts, Rust::length(name));
}

QString rankNames(const QVector<NameCandidate> &cands, const QString &exePath)
{
    QStringList texts;
    std::vector<int32_t> scores;
    std::vector<uint32_t> lengths;
    QString letters; // every candidate's letters and digits, one after another
    for (const NameCandidate &c : cands) {
        const QString text = c.text.trimmed();
        if (text.isEmpty())
            continue;
        const QString sq = squash(stripVersionDecoration(text));
        texts << text;
        scores.push_back(c.prior + nameQuality(text, exePath));
        lengths.push_back(Rust::length(sq));
        letters += sq;
    }
    int32_t chosen = -1;
    dn_name_pick(scores.data(), lengths.data(), uint32_t(scores.size()), Rust::units(letters), Rust::length(letters),
                 &chosen);
    const QString best = chosen >= 0 ? texts.at(chosen) : QString();
    // A winner that still looks like a file name or OS text is no better than no name at all.
    return nameQuality(best, exePath) <= -50 ? QString() : best;
}

bool looksLikeInstallerExe(const QString &exePath)
{
    const QString base = QFileInfo(exePath).completeBaseName().toLower();
    const QString path = QDir::fromNativeSeparators(exePath).toLower();
    if (dn_installer_file(Rust::units(base), Rust::length(base), Rust::units(path), Rust::length(path)) == 1)
        return true;
    // only now read the file's version info
    return rustSays(dn_installer_description, executableDisplayName(exePath).toLower());
}

QString findMainExeInDir(const QString &dirPath, const QString &displayName, const QString &publisher)
{
    QDir dir(dirPath);
    if (!dir.exists())
        return {};
    QStringList files; // relative to dir
    for (const QString &f : dir.entryList({"*.exe"}, QDir::Files))
        files << f;
    for (const QString &sub : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) { // one level down ("bin", "app-1.2")
        for (const QString &f : QDir(dir.filePath(sub)).entryList({"*.exe"}, QDir::Files))
            files << sub + '/' + f;
    }
    const QString app = squash(displayName);
    const QString pub = squash(publisher);
    QString best;
    int bestScore = 0;
    for (const QString &rel : files) {
        const QString full = dir.filePath(rel);
        if (looksLikeInstallerExe(full))
            continue;
        const QString b = squash(QFileInfo(rel).completeBaseName());
        if (b.isEmpty())
            continue;
        // generic evidence from the file itself: does its version-info description name the same product
        const QString desc = squash(executableDisplayName(full));
        int32_t score = 0;
        dn_exe_score(Rust::units(app), Rust::length(app), Rust::units(pub), Rust::length(pub), Rust::units(b),
                     Rust::length(b), Rust::units(desc), Rust::length(desc), rel.contains('/') ? 1 : 0, &score);
        if (score > bestScore) {
            bestScore = score;
            best = full;
        }
    }
    return best;
}

static ExeInfo readExecutableInfo(const QString &exePath)
{
    ExeInfo info;
#ifdef Q_OS_WIN
    if (!exePath.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        return info;
    const std::wstring path = QDir::toNativeSeparators(exePath).toStdWString();
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (!size)
        return info;
    QByteArray data(int(size), 0);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data()))
        return info;
    struct LangCodepage { WORD lang, codepage; } *tr = nullptr;
    UINT trLen = 0;
    QStringList prefixes;
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void **>(&tr), &trLen) && tr) {
        for (UINT i = 0; i < trLen / sizeof(LangCodepage); ++i)
            prefixes << QStringLiteral("%1%2").arg(tr[i].lang, 4, 16, QChar('0')).arg(tr[i].codepage, 4, 16, QChar('0'));
    }
    prefixes << QStringLiteral("040904b0") << QStringLiteral("040904e4");
    auto read = [&](const QString &key) -> QString {
        for (const QString &pre : prefixes) {
            const std::wstring q = QStringLiteral("\\StringFileInfo\\%1\\%2").arg(pre, key).toStdWString();
            wchar_t *val = nullptr;
            UINT len = 0;
            if (VerQueryValueW(data.data(), q.c_str(), reinterpret_cast<void **>(&val), &len) && val && len > 1) {
                const QString v = QString::fromWCharArray(val).trimmed();
                if (!v.isEmpty())
                    return v;
            }
        }
        return {};
    };
    info.publisher = read(QStringLiteral("CompanyName"));
    info.version = read(QStringLiteral("ProductVersion"));
    if (info.version.isEmpty())
        info.version = read(QStringLiteral("FileVersion"));
#else
    Q_UNUSED(exePath)
#endif
    return info;
}

ExeInfo executableInfo(const QString &exePath)
{
    VersionCache &c = versionCache();
    {
        QMutexLocker lock(&c.mutex);
        if (c.scans > 0) {
            const auto hit = c.info.constFind(exePath);
            if (hit != c.info.constEnd())
                return hit.value();
        }
    }
    const ExeInfo info = readExecutableInfo(exePath);
    QMutexLocker lock(&c.mutex);
    if (c.scans > 0)
        c.info.insert(exePath, info);
    return info;
}

namespace {
QString launchKey(const QString &launch, const QString &args)
{
    QString k = isPackagedTarget(launch) ? launch.trimmed() : QDir::cleanPath(launch);
    if (isPackagedTarget(launch)) {
        k.replace('/', '\\');
    } else {
        // 8.3 short names, symlinks and junctions spell one file several ways: use the canonical path when it exists
        const QString canon = QFileInfo(k).canonicalFilePath();
        if (!canon.isEmpty())
            k = canon;
    }
    k = k.toLower();
    const QString a = args.simplified().toLower();
    return a.isEmpty() ? k : k + QChar(0x1f) + a;
}
} // namespace

QVector<ScannedApp> mergeRecords(const QVector<RawRecord> &records, bool fillFromExe, QVector<Rejection> *rejected)
{
    struct Group {
        QVector<NameCandidate> names;
        std::function<QString()> lazy;
        bool alive = true;
    };
    QVector<ScannedApp> result;
    QVector<Group> groups;
    auto reject = [&](const RawRecord &r, const char *why) {
        if (rejected)
            rejected->append({r.source, r.name, r.launch, QString::fromLatin1(why)});
    };
    auto fill = [](QString &dst, const QString &src) {
        if (dst.isEmpty())
            dst = src.trimmed();
    };
    // Which records describe the same program is decided in native/src/scan.rs; this side spells the keys.
    QHash<QString, uint32_t> keyIds;
    auto keyId = [&](const QString &key) {
        const auto it = keyIds.constFind(key);
        if (it != keyIds.constEnd())
            return it.value();
        const uint32_t id = uint32_t(keyIds.size());
        keyIds.insert(key, id);
        return id;
    };
    std::vector<uint32_t> sources, recordFacts, keys, baseKeys;
    for (const RawRecord &r : records) {
        uint32_t facts = r.args.simplified().isEmpty() ? DN_RECORD_NO_ARGS : 0u;
        if (r.launch.trimmed().isEmpty())
            facts |= DN_RECORD_NO_LAUNCH;
        else if (looksLikeNoise(r.name, r.launch))
            facts |= DN_RECORD_NOISE;
        const bool usable = !(facts & (DN_RECORD_NO_LAUNCH | DN_RECORD_NOISE));
        sources.push_back(uint32_t(r.source));
        recordFacts.push_back(facts);
        keys.push_back(usable ? keyId(launchKey(r.launch, r.args)) : 0u);
        baseKeys.push_back(usable ? keyId(launchKey(r.launch, {})) : 0u);
    }
    std::vector<int32_t> groupOf(sources.size(), -1);
    dn_group_plan(sources.data(), recordFacts.data(), keys.data(), baseKeys.data(), uint32_t(sources.size()),
                  groupOf.data());
    std::vector<int> position(sources.size(), -1); // founding record -> position in result/groups
    for (int n = 0; n < records.size(); ++n) {
        const RawRecord &r = records[n];
        const int32_t first = groupOf[size_t(n)];
        if (first == -1) {
            reject(r, "no-launch-target");
            continue;
        }
        if (first == -2) {
            reject(r, looksLikeNoise({}, r.launch) ? "noise-target" : "noise-name");
            continue;
        }
        if (first != n) {
            const int hit = position[size_t(first)];
            ScannedApp &a = result[hit]; // same program, another source: add what was missing
            Group &g = groups[hit];
            a.sources |= 1 << int(r.source);
            fill(a.publisher, r.publisher);
            fill(a.version, r.version);
            fill(a.installDir, r.installDir);
            if (!r.name.trimmed().isEmpty())
                g.names.append({r.name, dn_source_prior(uint32_t(r.source))});
            if (!g.lazy)
                g.lazy = r.resolveName;
            continue;
        }
        ScannedApp a;
        a.target = isPackagedTarget(r.launch) ? r.launch.trimmed() : QDir::toNativeSeparators(QDir::cleanPath(r.launch));
        a.args = r.args.simplified();
        a.publisher = r.publisher.trimmed();
        a.version = r.version.trimmed();
        a.installDir = r.installDir.trimmed();
        a.sources = 1 << int(r.source);
        Group g;
        if (!r.name.trimmed().isEmpty())
            g.names.append({r.name, dn_source_prior(uint32_t(r.source))});
        g.lazy = r.resolveName;
        position[size_t(n)] = result.size();
        result.append(a);
        groups.append(g);
    }
    // Names are decided once every source has been seen, so agreement between sources can count.
    QVector<ScannedApp> kept;
    QHash<int, int> remap;
    for (int i = 0; i < result.size(); ++i) {
        ScannedApp &a = result[i];
        Group &g = groups[i];
        const QString exe = isPackagedTarget(a.target) ? QString() : a.target;
        QString name = rankNames(g.names, exe);
        if ((name.isEmpty() || nameQuality(name, exe) < 0) && g.lazy) {
            const QString viaInfo = g.lazy(); // version info / folder name: only consulted when the names look weak
            if (!viaInfo.trimmed().isEmpty()) {
                QVector<NameCandidate> more = g.names;
                more.append({viaInfo, 39});
                name = rankNames(more, exe);
            }
        }
        const QString clean = stripVersionDecoration(name);
        if (!clean.isEmpty())
            name = clean;
        if (name.isEmpty() || looksLikeNoise(name, a.target)) {
            if (rejected)
                rejected->append({AppSource::StartMenu, g.names.isEmpty() ? QString() : g.names.first().text, a.target,
                                  name.isEmpty() ? QStringLiteral("unresolved-name") : QStringLiteral("noise-name")});
            continue;
        }
        a.name = name;
        kept.append(a);
    }
    result = kept;
    if (fillFromExe) {
        for (ScannedApp &a : result) {
            if ((a.publisher.isEmpty() || a.version.isEmpty()) && a.target.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)) {
                const ExeInfo info = executableInfo(a.target);
                fill(a.publisher, info.publisher);
                fill(a.version, info.version);
            }
            if (a.installDir.isEmpty() && a.target.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
                a.installDir = QDir::toNativeSeparators(QFileInfo(a.target).absolutePath());
        }
    }
    // Final pass: one program can still be reached through unrelated spellings (an AUMID and its exe, a versioned
    // and an unversioned install path). Merge only on strong, generic evidence: same display name and same arguments,
    // plus either a lone AUMID/exe pair or nested install folders. Separate installs never nest.
    auto norm = [](const QString &s) { return s.simplified().toLower(); };
    auto exeDir = [](const ScannedApp &a) {
        return isPackagedTarget(a.target) ? QString() : QFileInfo(a.target).absolutePath().toLower().replace('\\', '/');
    };
    // native/src/naming.rs decides which entry is folded into which.
    QHash<QString, uint32_t> nameIds, argIds;
    auto idOf = [](QHash<QString, uint32_t> &ids, const QString &key) {
        const auto it = ids.constFind(key);
        if (it != ids.constEnd())
            return it.value();
        const uint32_t id = uint32_t(ids.size());
        ids.insert(key, id);
        return id;
    };
    std::vector<uint32_t> names, args, facts, dirLengths;
    QString dirs;
    for (const ScannedApp &a : std::as_const(result)) {
        names.push_back(idOf(nameIds, norm(a.name)));
        args.push_back(idOf(argIds, a.args));
        facts.push_back((isPackagedTarget(a.target) ? DN_MERGE_PACKAGED : 0u) | (a.args.isEmpty() ? DN_MERGE_NO_ARGS : 0u));
        const QString dir = exeDir(a);
        dirLengths.push_back(Rust::length(dir));
        dirs += dir;
    }
    std::vector<int32_t> into(names.size(), -1);
    dn_merge_plan(names.data(), args.data(), facts.data(), dirLengths.data(), uint32_t(names.size()),
                  Rust::units(dirs), Rust::length(dirs), into.data());
    for (int j = 0; j < result.size(); ++j) {
        const int i = into[size_t(j)];
        if (i < 0)
            continue;
        result[i].sources |= result[j].sources;
        fill(result[i].publisher, result[j].publisher);
        fill(result[i].version, result[j].version);
        fill(result[i].installDir, result[j].installDir);
    }
    QVector<ScannedApp> unique;
    for (int i = 0; i < result.size(); ++i)
        if (into[size_t(i)] < 0)
            unique.append(result[i]);
    return unique;
}

bool isLaunchableTarget(const QString &path)
{
    static const QSet<QString> ok = {"exe", "com", "bat", "cmd", "msc", "lnk", "url", "jar", "cpl"};
    return ok.contains(QFileInfo(path).suffix().toLower());
}

LinkInfo resolveShortcut(const QString &lnkPath)
{
    LinkInfo info;
#ifdef Q_OS_WIN
    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellLinkW *link = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) && link) {
        IPersistFile *file = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && file) {
            const std::wstring path = QDir::toNativeSeparators(lnkPath).toStdWString();
            if (SUCCEEDED(file->Load(path.c_str(), STGM_READ))) {
                link->Resolve(nullptr, SLR_NO_UI | SLR_NOSEARCH | SLR_NOTRACK | SLR_NOUPDATE);
                wchar_t buf[32768];
                // the expanded path first (env vars resolved), falling back to the raw stored one
                if (SUCCEEDED(link->GetPath(buf, 32768, nullptr, 0)) && buf[0])
                    info.target = QDir::fromNativeSeparators(QString::fromWCharArray(buf));
                if (SUCCEEDED(link->GetArguments(buf, 32768)))
                    info.args = QString::fromWCharArray(buf).trimmed();
                if (SUCCEEDED(link->GetWorkingDirectory(buf, 32768)))
                    info.workDir = QDir::fromNativeSeparators(QString::fromWCharArray(buf));
            }
            file->Release();
        }
        link->Release();
    }
    if (SUCCEEDED(hrInit))
        CoUninitialize();
#endif
    if (info.target.isEmpty()) { // Qt's resolver as a fallback
        const QString t = QFileInfo(lnkPath).symLinkTarget();
        if (!t.isEmpty())
            info.target = t;
    }
    return info;
}

namespace {
void collectStartMenu(QVector<RawRecord> &out, QVector<Rejection> &rej)
{
    QStringList roots = QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation);
#ifdef Q_OS_WIN
    PWSTR common = nullptr; // programs installed for all users
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_CommonPrograms, 0, nullptr, &common))) {
        const QString dir = QDir::fromNativeSeparators(QString::fromWCharArray(common));
        if (!roots.contains(dir, Qt::CaseInsensitive))
            roots << dir;
    }
    CoTaskMemFree(common);
#endif
    for (const QString &root : std::as_const(roots)) {
        QDirIterator it(root, {"*.lnk"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            if (scanCancelled())
                return;
            const QFileInfo link(it.next());
            const QString name = link.completeBaseName();
            const LinkInfo li = resolveShortcut(link.absoluteFilePath());
            auto drop = [&](const char *why) {
                rej.append({AppSource::StartMenu, name, li.target.isEmpty() ? link.absoluteFilePath() : li.target,
                            QString::fromLatin1(why)});
            };
            RawRecord r;
            r.source = AppSource::StartMenu;
            r.name = name;
            if (li.target.isEmpty()) {
                // Store apps and installer-advertised shortcuts have no resolvable target: the shortcut itself
                // is still a valid way to start the program, so it is kept as a shell launch target.
                r.launch = link.absoluteFilePath();
                out.append(std::move(r));
                continue;
            }
            const QString suffix = QFileInfo(li.target).suffix().toLower();
            if (!isLaunchableTarget(li.target)) {
                drop("non-program-target"); // folders, documents, help files
                continue;
            }
            if (!QFileInfo::exists(li.target)) {
                drop("target-missing");
                continue;
            }
            if (suffix == QLatin1String("exe") && looksLikeInstallerExe(li.target)) {
                drop("installer-target");
                continue;
            }
            r.launch = li.target;
            r.args = li.args;
            if (suffix == QLatin1String("exe")) {
                const QString target = li.target;
                r.resolveName = [name, target] { return resolveFriendlyName(name, target); };
            }
            out.append(std::move(r));
        }
    }
}

void addRegistryExe(QVector<RawRecord> &out, QVector<Rejection> &rej, const QString &name, const QString &exe,
                    AppSource source, const QString &publisher = {}, const QString &version = {},
                    const QString &installDir = {})
{
    if (name.isEmpty() || exe.isEmpty()) {
        rej.append({source, name, exe, QStringLiteral("no-resolvable-exe")});
        return;
    }
    if (!QFileInfo::exists(exe)) {
        rej.append({source, name, exe, QStringLiteral("target-missing")});
        return;
    }
    if (looksLikeInstallerExe(exe)) {
        rej.append({source, name, exe, QStringLiteral("installer-target")});
        return;
    }
    RawRecord r;
    r.source = source;
    r.name = name;
    r.launch = exe;
    r.publisher = publisher;
    r.version = version;
    r.installDir = installDir;
    if (source == AppSource::AppPaths) {
        // App Paths keys are file names; always look for the real product name
        r.resolveName = [exe] {
            const QString friendly = executableDisplayName(exe);
            return friendly.isEmpty() ? resolveFriendlyName(QFileInfo(exe).completeBaseName(), exe) : friendly;
        };
    } else {
        r.resolveName = [name, exe] { return resolveFriendlyName(name, exe); };
    }
    out.append(std::move(r));
}

// Both registry views (64-bit and 32-bit) are read explicitly, instead of relying on the WOW6432Node redirect.
const QSettings::Format kViews[] = {QSettings::Registry64Format, QSettings::Registry32Format};

void collectUninstall(QVector<RawRecord> &out, QVector<Rejection> &rej)
{
    const QStringList roots = {
        "HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
        "HKEY_CURRENT_USER\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
    };
    for (const QSettings::Format view : kViews) {
        for (const QString &root : roots) {
            QSettings reg(root, view);
            for (const QString &sub : reg.childGroups()) {
                if (scanCancelled())
                    return;
                reg.beginGroup(sub);
                const QString display = reg.value("DisplayName").toString().trimmed();
                // Updates and patches are registered as children of the product they update.
                const QString release = reg.value("ReleaseType").toString();
                const bool system = reg.value("SystemComponent").toInt() == 1;
                const bool update = !reg.value("ParentKeyName").toString().isEmpty() || release.contains("Update", Qt::CaseInsensitive)
                                    || release.contains("Hotfix", Qt::CaseInsensitive);
                if (display.isEmpty()) {
                    // key without a display name: not a user-visible product
                } else if (system) {
                    rej.append({AppSource::Uninstall, display, QString(), QStringLiteral("system-component")});
                } else if (update) {
                    rej.append({AppSource::Uninstall, display, QString(), QStringLiteral("update-or-patch")});
                } else {
                    const QString dir = expandEnvironment(reg.value("InstallLocation").toString().trimmed().remove('"'));
                    const bool dirOk = !dir.isEmpty() && QDir(dir).exists();
                    // DisplayIcon often points at the uninstaller (or a .ico/.dll): then look in InstallLocation instead.
                    QString exe = exeFromRegistryValue(reg.value("DisplayIcon").toString());
                    if (exe.isEmpty() || looksLikeInstallerExe(exe))
                        exe = dirOk ? findMainExeInDir(dir, display, reg.value("Publisher").toString()) : QString();
                    addRegistryExe(out, rej, display, exe, AppSource::Uninstall, reg.value("Publisher").toString(),
                                   reg.value("DisplayVersion").toString(),
                                   dirOk ? QDir::toNativeSeparators(QDir::cleanPath(dir)) : QString());
                }
                reg.endGroup();
            }
        }
    }
}

void collectAppPaths(QVector<RawRecord> &out, QVector<Rejection> &rej)
{
    const QStringList roots = {
        "HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths",
        "HKEY_CURRENT_USER\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths",
    };
    for (const QSettings::Format view : kViews) {
        for (const QString &root : roots) {
            QSettings reg(root, view);
            for (const QString &sub : reg.childGroups()) {
                if (scanCancelled())
                    return;
                reg.beginGroup(sub);
                addRegistryExe(out, rej, QFileInfo(sub).completeBaseName(), exeFromRegistryValue(reg.value("Default").toString()),
                               AppSource::AppPaths);
                reg.endGroup();
            }
        }
    }
}
} // namespace

// ---------------------------------------------------------------------------
// Packaged (Store / MSIX) apps, through the shell's "Apps" folder
// ---------------------------------------------------------------------------

namespace {
const QLatin1String kPackagedPrefix("shell:AppsFolder\\");
}

bool isPackagedTarget(const QString &target)
{
    return rustSays(dn_packaged_target, target.trimmed());
}

QString packagedAppId(const QString &target)
{
    return isPackagedTarget(target) ? target.trimmed().mid(kPackagedPrefix.size()) : QString();
}

#ifdef Q_OS_WIN
#include <shobjidl.h>
#include <shlobj.h>

namespace {
// Shell COM calls need COM on the calling thread (scan, status checks and icons run on pool threads).
struct ComScope {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComScope()
    {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
};

// {1E87508D-89C2-42F0-8A7E-645A0F50CA58}
const GUID kAppsFolder = {0x1e87508d, 0x89c2, 0x42f0, {0x8a, 0x7e, 0x64, 0x5a, 0x0f, 0x50, 0xca, 0x58}};
// BHID_EnumItems {94F60519-2850-4924-AA5A-D15E84868039}
const GUID kEnumItems = {0x94f60519, 0x2850, 0x4924, {0xaa, 0x5a, 0xd1, 0x5e, 0x84, 0x86, 0x80, 0x39}};

QString takeString(PWSTR s)
{
    const QString out = s ? QString::fromWCharArray(s) : QString();
    CoTaskMemFree(s);
    return out;
}

// An AUMID ("<PackageFamilyName>!<AppId>" for packaged apps, a plain dotted id for some desktop apps) has no
// path or URL characters. The package *family* name is stable across updates, unlike the versioned full name.
// The rules are in native/src/scan.rs.
QString normalizeAumid(const QString &id)
{
    const QString s = id.trimmed();
    return s.mid(dn_aumid_start(Rust::units(s), Rust::length(s)));
}

// "{FOLDERID-GUID}\sub\path.exe" is how the Apps folder spells desktop programs: expand the known folder.
QString expandKnownFolderPath(const QString &parsing)
{
    static const QRegularExpression lead(QStringLiteral("^\\{([0-9A-Fa-f\\-]{36})\\}[\\\\/]?(.*)$"));
    const auto m = lead.match(parsing);
    if (!m.hasMatch())
        return parsing;
    GUID g{};
    const std::wstring w = (QStringLiteral("{") + m.captured(1) + QStringLiteral("}")).toStdWString();
    if (FAILED(CLSIDFromString(w.c_str(), &g)))
        return {};
    PWSTR folder = nullptr;
    if (FAILED(SHGetKnownFolderPath(g, KF_FLAG_DEFAULT, nullptr, &folder)) || !folder)
        return {};
    const QString base = QDir::fromNativeSeparators(takeString(folder));
    return QDir::cleanPath(base + '/' + QDir::fromNativeSeparators(m.captured(2)));
}

// Primary discovery source: the shell's Apps folder is the same list Start shows, with Windows' own display names.
void collectAppsFolder(QVector<RawRecord> &out, QVector<Rejection> &rej, int &entries)
{
    ComScope com;
    IShellItem *folder = nullptr;
    if (FAILED(SHGetKnownFolderItem(kAppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder))) || !folder)
        return;
    IEnumShellItems *items = nullptr;
    if (SUCCEEDED(folder->BindToHandler(nullptr, kEnumItems, IID_PPV_ARGS(&items))) && items) {
        IShellItem *item = nullptr;
        ULONG got = 0;
        while (!scanCancelled() && items->Next(1, &item, &got) == S_OK && item) {
            PWSTR name = nullptr, parse = nullptr;
            item->GetDisplayName(SIGDN_NORMALDISPLAY, &name);
            item->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &parse);
            const QString display = takeString(name).trimmed();
            const QString parsing = takeString(parse).trimmed();
            item->Release();
            item = nullptr;
            ++entries;
            if (display.isEmpty() || parsing.isEmpty()) {
                rej.append({AppSource::AppsFolder, display, parsing, QStringLiteral("empty-entry")});
                continue;
            }
            RawRecord r;
            r.source = AppSource::AppsFolder;
            r.name = display;
            const QString id = normalizeAumid(parsing);
            if (rustSays(dn_aumid_like, id)) {
                // packaged apps (and any app known only by AUMID): started through the shell, no .exe needed
                r.launch = kPackagedPrefix + id;
                out.append(std::move(r));
                continue;
            }
            if (parsing.startsWith(QLatin1String("http"), Qt::CaseInsensitive)) {
                rej.append({AppSource::AppsFolder, display, parsing, QStringLiteral("web-link")});
                continue;
            }
            QString path = expandKnownFolderPath(QDir::fromNativeSeparators(parsing));
            if (path.isEmpty()) {
                rej.append({AppSource::AppsFolder, display, parsing, QStringLiteral("unresolved-known-folder")});
                continue;
            }
            QString args;
            if (path.endsWith(QLatin1String(".lnk"), Qt::CaseInsensitive)) {
                const LinkInfo li = resolveShortcut(path);
                if (!li.target.isEmpty()) {
                    path = li.target;
                    args = li.args;
                }
            }
            if (!isLaunchableTarget(path)) {
                rej.append({AppSource::AppsFolder, display, path, QStringLiteral("non-program-target")});
                continue;
            }
            if (!QFileInfo::exists(path)) {
                rej.append({AppSource::AppsFolder, display, path, QStringLiteral("target-missing")});
                continue;
            }
            if (path.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) && looksLikeInstallerExe(path)) {
                rej.append({AppSource::AppsFolder, display, path, QStringLiteral("installer-target")});
                continue;
            }
            r.launch = path;
            r.args = args;
            out.append(std::move(r));
        }
        items->Release();
    }
    folder->Release();
}
} // namespace

bool packagedAppExists(const QString &target)
{
    if (!isPackagedTarget(target))
        return false;
    ComScope com;
    const std::wstring path = QDir::toNativeSeparators(target.trimmed()).toStdWString();
    IShellItem *item = nullptr;
    const bool ok = SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) && item;
    if (item)
        item->Release();
    return ok;
}

bool launchPackagedApp(const QString &target)
{
    if (!isPackagedTarget(target))
        return false;
    const std::wstring path = QDir::toNativeSeparators(target.trimmed()).toStdWString();
    const auto r = reinterpret_cast<quintptr>(ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    return r > 32;
}

QString packagedAppExe(const QString &target)
{
    if (!isPackagedTarget(target))
        return {};
    ComScope com;
    const std::wstring path = QDir::toNativeSeparators(target.trimmed()).toStdWString();
    IShellItem2 *item = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) || !item)
        return {};
    // PKEY_Link_TargetParsingPath
    const PROPERTYKEY key = {{0xb9b4b3fc, 0x2b51, 0x4a42, {0xb5, 0xd8, 0x32, 0x41, 0x46, 0xaf, 0xcf, 0x25}}, 2};
    PWSTR value = nullptr;
    const bool ok = SUCCEEDED(item->GetString(key, &value));
    item->Release();
    const QString exe = ok ? takeString(value) : QString();
    return exe.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) && QFileInfo::exists(exe) ? exe : QString();
}

QImage packagedAppIcon(const QString &target, int size)
{
    if (!isPackagedTarget(target) || size <= 0)
        return {};
    ComScope com;
    const std::wstring path = QDir::toNativeSeparators(target.trimmed()).toStdWString();
    IShellItemImageFactory *factory = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory))) || !factory)
        return {};
    HBITMAP bmp = nullptr;
    const SIZE sz = {size, size};
    QImage img;
    if (SUCCEEDED(factory->GetImage(sz, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bmp)) && bmp) {
        BITMAP info{};
        if (GetObject(bmp, sizeof(info), &info) && info.bmWidth > 0 && info.bmHeight > 0) {
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = info.bmWidth;
            bi.bmiHeader.biHeight = -info.bmHeight; // top-down
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            QImage tmp(info.bmWidth, info.bmHeight, QImage::Format_ARGB32_Premultiplied);
            HDC dc = GetDC(nullptr);
            if (GetDIBits(dc, bmp, 0, UINT(info.bmHeight), tmp.bits(), &bi, DIB_RGB_COLORS))
                img = tmp;
            ReleaseDC(nullptr, dc);
        }
        DeleteObject(bmp);
    }
    factory->Release();
    return img;
}
#else
namespace {
void collectAppsFolder(QVector<RawRecord> &, QVector<Rejection> &, int &) {}
}
bool packagedAppExists(const QString &) { return false; }
bool launchPackagedApp(const QString &) { return false; }
QString packagedAppExe(const QString &) { return {}; }
QImage packagedAppIcon(const QString &, int) { return {}; }
#endif

QString ScanReport::toText() const
{
    static const char *names[] = {"StartMenu", "Uninstall", "AppPaths", "Packaged", "AppsFolder"};
    QString t;
    t += QStringLiteral("apps kept: %1, rejected: %2, shell Apps-folder entries: %3 (kept %4), %5 ms\n")
             .arg(apps.size()).arg(rejected.size()).arg(shellEntries).arg(shellEntriesKept).arg(elapsedMs);
    for (int i = 0; i < 5; ++i)
        t += QStringLiteral("  source %1: raw %2, in catalog %3\n").arg(QLatin1String(names[i])).arg(seenBySource.value(i)).arg(keptBySource.value(i));
    QHash<QString, int> byReason;
    for (const Rejection &r : rejected)
        byReason[r.reason]++;
    t += QStringLiteral("rejections by reason:\n");
    for (auto it = byReason.constBegin(); it != byReason.constEnd(); ++it)
        t += QStringLiteral("  %1: %2\n").arg(it.key()).arg(it.value());
    t += QStringLiteral("rejected entries:\n");
    for (const Rejection &r : rejected)
        t += QStringLiteral("  [%1] %2 | %3 | %4\n").arg(QLatin1String(names[int(r.source)]), r.reason, r.name, r.launch);
    return t;
}

void setSoftwareScanCancelled(bool cancelled)
{
    gScanCancelled.store(cancelled);
}

ScanReport scanInstalledSoftwareReport()
{
    QElapsedTimer timer;
    timer.start();
    ScanReport rep;
    VersionCacheScope versions;
    // The four collectors are independent: each writes only its own records and rejections, on its own thread.
    // They are joined below in the original order (Apps folder, Start Menu, Uninstall, App Paths), so the first
    // record for a program still keeps its place and the report lists the same entries as before.
    constexpr int kCollectors = 4;
    const AppSource sources[kCollectors] = {AppSource::AppsFolder, AppSource::StartMenu, AppSource::Uninstall,
                                            AppSource::AppPaths};
    QVector<RawRecord> found[kCollectors];
    QVector<Rejection> rejects[kCollectors];
    int shellEntries = 0;
    if (!scanCancelled()) {
        std::thread threads[kCollectors];
        threads[0] = std::thread([&] { collectAppsFolder(found[0], rejects[0], shellEntries); });
        threads[1] = std::thread([&] { collectStartMenu(found[1], rejects[1]); });
        threads[2] = std::thread([&] { collectUninstall(found[2], rejects[2]); });
        threads[3] = std::thread([&] { collectAppPaths(found[3], rejects[3]); });
        for (std::thread &t : threads)
            t.join();
    }
    rep.shellEntries = shellEntries;
    QVector<RawRecord> records;
    if (scanCancelled()) { // quitting: the partial result is discarded by the caller
        rep.elapsedMs = timer.elapsed();
        return rep;
    }
    for (int i = 0; i < kCollectors; ++i) {
        rep.seenBySource[int(sources[i])] += found[i].size();
        records += found[i];
        rep.rejected += rejects[i];
    }
    rep.apps = mergeRecords(records, true, &rep.rejected);
    for (const ScannedApp &a : rep.apps) {
        for (int i = 0; i < 5; ++i)
            if (a.sources & (1 << i))
                rep.keptBySource[i]++;
        if (a.sources & (1 << int(AppSource::AppsFolder)))
            rep.shellEntriesKept++;
    }
    rep.elapsedMs = timer.elapsed();
    return rep;
}
