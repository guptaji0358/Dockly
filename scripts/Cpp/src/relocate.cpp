#include "relocate.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

constexpr int kMaxDepth = 6, kMaxHits = 5;

bool isShellTarget(const QString &t) { return t.startsWith(QLatin1String("shell:"), Qt::CaseInsensitive); }

// "Microsoft OneDrive", "OneDrive (x64) 26.1" -> "onedrive": vendor, version and bitness say nothing
// about which program it is.
QString nameKey(const QString &name)
{
    static const QRegularExpression noise(
        QStringLiteral("\\([^)]*\\)|\\b(v?\\d+(\\.\\d+)*|build|x64|x86|64-bit|32-bit)\\b|^(microsoft|google|adobe)\\s+"));
    static const QRegularExpression other(QStringLiteral("[^\\p{L}\\p{N}]+"));
    QString n = name.toLower().trimmed();
    QString k = QString(n).remove(noise).remove(other);
    return k.isEmpty() ? n.remove(other) : k;
}

bool isInstaller(const QString &path)
{
    static const QRegularExpression re(
        QStringLiteral("^(unins\\d*|uninstall.*|.*setup|.*installer|.*updater?)\\.(exe|msi)$"),
        QRegularExpression::CaseInsensitiveOption);
    return re.match(QFileInfo(path).fileName()).hasMatch();
}

QString slashed(const QString &p) { return QDir::fromNativeSeparators(p).toLower(); }

bool inside(const QString &path, const QString &dir)
{
    const QString d = slashed(dir);
    // a drive or a top folder such as C:/Program Files holds unrelated programs: it proves nothing
    return d.count(QLatin1Char('/')) >= 2 && slashed(path).startsWith(d + QLatin1Char('/'));
}

struct Scored {
    QString path, key;
    int score = 0;
};

QVector<Scored> fromApps(const Relocate::Request &r)
{
    QVector<Relocate::App> apps = r.apps;
    const QString wantName = nameKey(r.name);
    for (const QString &dir : r.shortcutDirs) {
        QDirIterator it(dir, {QStringLiteral("*.lnk")}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo lnk(it.next());
            if (nameKey(lnk.completeBaseName()) != wantName)
                continue; // resolving a shortcut is slow, so only the card's namesakes are read
            const QString target = lnk.symLinkTarget();
            if (target.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
                apps.append({lnk.completeBaseName(), target, QFileInfo(target).absolutePath()});
        }
    }

    const QString wantFile = QFileInfo(slashed(r.oldTarget)).fileName();
    QVector<Scored> out;
    QSet<QString> seen;
    for (const Relocate::App &a : std::as_const(apps)) {
        const bool shell = isShellTarget(a.target);
        if (a.target.isEmpty() || slashed(a.target) == slashed(r.oldTarget) || (!shell && !QFileInfo(a.target).isFile()))
            continue;
        const QString key = nameKey(a.name);
        const bool byName = !wantName.isEmpty() && key == wantName;
        const bool byFile = !shell && !wantFile.isEmpty() && QFileInfo(slashed(a.target)).fileName() == wantFile;
        if (!byName && !byFile)
            continue;
        const QString here = shell ? a.installDir : a.target;
        const bool related = (!a.installDir.isEmpty() && inside(r.oldTarget, a.installDir))
                             || (!here.isEmpty() && inside(here, QFileInfo(QDir::fromNativeSeparators(r.oldTarget)).path()));
        int score = (byName ? 4 : 0) + (byFile ? 3 : 0) + (related ? 2 : 0) - (!shell && isInstaller(a.target) ? 5 : 0);
        const QString path = shell ? a.target : QDir::fromNativeSeparators(a.target);
        if (seen.contains(path.toLower()))
            continue;
        seen.insert(path.toLower());
        out.append({path, key, score});
    }
    // A program file is better than the packaged id of the same program.
    QSet<QString> haveFile;
    for (const Scored &s : std::as_const(out))
        if (!isShellTarget(s.path))
            haveFile.insert(s.key);
    out.removeIf([&](const Scored &s) { return isShellTarget(s.path) && haveFile.contains(s.key); });
    std::stable_sort(out.begin(), out.end(), [](const Scored &a, const Scored &b) { return a.score > b.score; });
    return out;
}

// Level by level across all roots, so a huge first root cannot use up the whole budget.
QStringList fromDisk(const Relocate::Request &r, const QStringList &roots, bool *complete)
{
    const QString wanted = QFileInfo(QDir::fromNativeSeparators(r.oldTarget)).fileName();
    *complete = true;
    if (wanted.isEmpty() || isShellTarget(r.oldTarget))
        return {};
    static const QSet<QString> skip{QStringLiteral("node_modules"), QStringLiteral(".git"), QStringLiteral("windows"),
                                    QStringLiteral("winsxs"), QStringLiteral("$recycle.bin"),
                                    QStringLiteral("system volume information")};
    QElapsedTimer clock;
    clock.start();
    QStringList hits, level, next;
    QSet<QString> seen;
    for (const QString &root : roots)
        if (!root.isEmpty())
            level << root;
    for (int depth = 0; depth <= kMaxDepth && !level.isEmpty(); ++depth, level = next, next.clear()) {
        for (const QString &dir : std::as_const(level)) {
            if (clock.elapsed() > r.budgetMs) {
                *complete = false;
                return hits;
            }
            const QString key = slashed(QDir::cleanPath(dir));
            if (seen.contains(key))
                continue;
            seen.insert(key);
            const QFileInfoList entries = QDir(dir).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
            for (const QFileInfo &e : entries) {
                if (e.isDir() == r.folder && e.fileName().compare(wanted, Qt::CaseInsensitive) == 0
                    && !hits.contains(e.absoluteFilePath(), Qt::CaseInsensitive)) {
                    hits << e.absoluteFilePath();
                    if (hits.size() >= kMaxHits) {
                        *complete = false;
                        return hits;
                    }
                }
                if (e.isDir() && !e.isSymLink() && !e.isJunction() && !e.isHidden() && !skip.contains(e.fileName().toLower()))
                    next << e.absoluteFilePath();
            }
        }
        if (!hits.isEmpty() && !next.isEmpty()) { // found at this depth: deeper copies are not worth the wait
            *complete = false;
            break;
        }
    }
    return hits;
}

} // namespace

namespace Relocate {

QStringList searchRoots(const QString &oldTarget, bool program)
{
    QStringList roots;
    QDir up = QFileInfo(QDir::fromNativeSeparators(oldTarget)).dir();
    while (!up.exists() && up.cdUp()) {}
    if (up.exists() && !up.isRoot())
        roots << up.absolutePath();
    for (auto loc : {QStandardPaths::DesktopLocation, QStandardPaths::DocumentsLocation,
                     QStandardPaths::DownloadLocation, QStandardPaths::MusicLocation,
                     QStandardPaths::MoviesLocation, QStandardPaths::PicturesLocation})
        roots << QStandardPaths::writableLocation(loc);
    if (program) // AppData is hidden, so it is only reached by naming it
        roots << qEnvironmentVariable("LOCALAPPDATA") << qEnvironmentVariable("APPDATA")
              << qEnvironmentVariable("ProgramFiles") << qEnvironmentVariable("ProgramFiles(x86)");
    roots << QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
#ifdef Q_OS_WIN
    for (const QFileInfo &d : QDir::drives()) {
        const std::wstring root = QDir::toNativeSeparators(d.absoluteFilePath()).toStdWString();
        const UINT type = GetDriveTypeW(root.c_str());
        if (type == DRIVE_FIXED || type == DRIVE_REMOVABLE)
            roots << d.absoluteFilePath();
    }
#endif
    return roots;
}

Result find(const Request &r)
{
    Result out;
    const QVector<Scored> apps = r.program ? fromApps(r) : QVector<Scored>();
    const bool oldInstaller = isInstaller(r.oldTarget);
    // One clear winner among installed programs: no need to walk the disk.
    if (!apps.isEmpty() && apps.first().score >= 4 && !oldInstaller && !isInstaller(apps.first().path)
        && (apps.size() == 1 || apps.first().score - apps.at(1).score >= 2)) {
        out.paths << apps.first().path;
        out.certain = true;
        return out;
    }
    for (const Scored &s : apps)
        out.paths << s.path;

    bool complete = true;
    const QStringList roots = r.roots.isEmpty() ? searchRoots(r.oldTarget, r.program) : r.roots;
    const QStringList hits = fromDisk(r, roots, &complete);
    for (const QString &h : hits)
        if (!out.paths.contains(h, Qt::CaseInsensitive))
            out.paths << h;
    // A single disk hit is trusted when the whole search ran, or when it stayed inside the old folder tree.
    out.certain = apps.isEmpty() && hits.size() == 1 && !oldInstaller && !isInstaller(hits.first())
                  && (complete || (!roots.isEmpty() && inside(hits.first(), roots.first())
                                   && inside(r.oldTarget, roots.first())));
    out.paths = out.paths.mid(0, kMaxHits);
    return out;
}

} // namespace Relocate
