#include "appcore.h"
#include "rusttext.h"

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>
#include "browserdiscovery.h"
#include "connectors.h"
#include "explorertabs.h"
#include "shellintegration.h"
#include "httpfetch.h"
#include "iconpack.h"
#include "pyhelper.h"
#include "softwarescanner.h"
#include "webcleanup.h"

#include <QApplication>
#include <QBuffer>
#include <QColorDialog>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFileDialog>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QLinearGradient>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include "relocate.h"
#include <QUuid>
#include <QtConcurrent>
#include <QThreadPool>
#include <array>
#include <vector>

#include <QClipboard>
#include <QPixmapCache>
#include <QGuiApplication>
#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#include <malloc.h>
#include <psapi.h>
#endif

namespace {
constexpr int kBackupFormatVersion = 2;
constexpr int kCacheCap = 400;

// What a VS Code card stores: the project's link. A picked folder or workspace file is turned into it.
QString vsCodeLink(const QString &target)
{
    const QString t = target.trimmed();
    if (t.isEmpty() || t.contains(QLatin1String("://")))
        return t;
    return QDir::isAbsolutePath(t) ? QStringLiteral("vscode://file/") + QDir::fromNativeSeparators(t) : QString();
}

QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

QString normalizeUrl(const QString &raw) // native/src/add_item.rs
{
    return Rust::text([&](uint16_t *out, uint32_t capacity, uint32_t *count) {
        return dn_url_complete(Rust::units(raw), Rust::length(raw), out, capacity, count);
    });
}

bool isValidWebUrl(const QString &target)
{
    // Browsers accept spaces, braces, quotes and non-ASCII letters after the host and percent-encode them,
    // but QUrl StrictMode rejects them. Encode only the part after the host, so a bad host still fails.
    QString t = target.trimmed();
    const int schemeEnd = t.indexOf(QLatin1String("://"));
    if (schemeEnd >= 0) {
        int tail = schemeEnd + 3;
        while (tail < t.size() && !QStringLiteral("/?#").contains(t.at(tail)))
            ++tail;
        static const QByteArray unsafe("\"<>\\^`{|}");
        QString encoded;
        for (const unsigned char b : t.mid(tail).toUtf8()) {
            if (b <= 0x20 || b >= 0x7F || unsafe.contains(char(b)))
                encoded += QStringLiteral("%%1").arg(int(b), 2, 16, QLatin1Char('0')).toUpper();
            else
                encoded += QChar(b);
        }
        t = t.left(tail) + encoded;
    }
    const QUrl u(t, QUrl::StrictMode);
    const QString scheme = u.scheme().toLower();
    return u.isValid() && !u.host().isEmpty()
           && (scheme == "http" || scheme == "https" || scheme == "ftp" || scheme == "vscode");
}

// The launcher stub adds resources\\DLLs to this process's DLL search folder, and Windows hands that on
// to every child process. Taken out for the moment of a launch, so other programs never load our DLLs.
class OwnDllDirectoryHidden
{
public:
#ifdef Q_OS_WIN
    OwnDllDirectoryHidden()
    {
        const DWORD n = GetDllDirectoryW(DWORD(std::size(m_dir)), m_dir);
        m_set = n > 0 && n < DWORD(std::size(m_dir));
        if (m_set)
            SetDllDirectoryW(nullptr);
    }
    ~OwnDllDirectoryHidden()
    {
        if (m_set)
            SetDllDirectoryW(m_dir);
    }

private:
    wchar_t m_dir[1024] = {};
    bool m_set = false;
#endif
};

// Starts a program card's target. .exe/.com run as processes (with the shortcut's arguments);
// every other launch target (.bat, .cmd, .msc, .lnk, .url, .jar ...) goes through the shell.
bool launchProgram(const QString &target, const QString &args)
{
    const OwnDllDirectoryHidden hidden;
    const QString suffix = QFileInfo(target).suffix().toLower();
    const QString dir = QFileInfo(target).absolutePath();
    if (suffix == QLatin1String("exe") || suffix == QLatin1String("com")) {
        if (QProcess::startDetached(target, QProcess::splitCommand(args), dir))
            return true;
    }
#ifdef Q_OS_WIN
    const QString path = QDir::toNativeSeparators(target);
    const QString nativeDir = QDir::toNativeSeparators(dir);
    const std::wstring params = args.toStdWString();
    const auto r = reinterpret_cast<quintptr>(ShellExecuteW(nullptr, L"open", reinterpret_cast<LPCWSTR>(path.utf16()),
                                                            params.empty() ? nullptr : params.c_str(),
                                                            reinterpret_cast<LPCWSTR>(nativeDir.utf16()), SW_SHOWNORMAL));
    return r > 32;
#else
    return QDesktopServices::openUrl(QUrl::fromLocalFile(target));
#endif
}

// A share that is slow or gone makes every file check wait for Windows to time out (20 s and more).
// Neither call here touches the target itself.
bool onNetwork(const QString &target)
{
    const QString t = QDir::fromNativeSeparators(target.trimmed());
    if (t.startsWith(QLatin1String("//")))
        return !t.startsWith(QLatin1String("//?/")) && !t.startsWith(QLatin1String("//./"));
#ifdef Q_OS_WIN
    if (t.size() > 2 && t.at(1) == QLatin1Char(':')) {
        const wchar_t root[] = {wchar_t(t.at(0).unicode()), L':', L'\\', 0};
        return GetDriveTypeW(root) == DRIVE_REMOTE;
    }
#endif
    return false;
}

// A folder the user gave an icon of its own in Explorer (desktop.ini), or a whole drive, keeps it.
bool hasOwnFolderIcon(const QString &path)
{
    if (QFileInfo(path).isRoot())
        return true;
#ifdef Q_OS_WIN
    const QString ini = QDir::toNativeSeparators(path + QStringLiteral("/desktop.ini"));
    for (const wchar_t *key : {L"IconResource", L"IconFile"}) {
        wchar_t value[8] = {};
        if (GetPrivateProfileStringW(L".ShellClassInfo", key, L"", value, 8,
                                     reinterpret_cast<LPCWSTR>(ini.utf16())) > 0)
            return true;
    }
#endif
    return false;
}

// Dockly's folder art, in place of the yellow Windows folder.
QPixmap docklyFolder(int size)
{
    return QPixmap(QStringLiteral(":/lh/folder.png"))
        .scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QString autoName(LH::Category c, const QString &target)
{
    if (c == LH::Web) {
        const QString host = QUrl(target).host();
        return Rust::text([&](uint16_t *out, uint32_t capacity, uint32_t *count) {
            return dn_web_name(Rust::units(host), Rust::length(host), Rust::units(target), Rust::length(target), out,
                               capacity, count);
        });
    }
    if (c == LH::VSCode) {
        const QString leaf = QUrl(target).path().section(QLatin1Char('/'), -1, -1, QString::SectionSkipEmpty);
        return leaf.isEmpty() ? target : leaf;
    }
    const QFileInfo fi(target);
    const bool network = onNetwork(target);
    if (!network && fi.isDir() && !fi.isShortcut())
        return fi.fileName(); // "release v2.0" is a folder's whole name, not a name and an extension
    const QString base = fi.completeBaseName();
    if (base.isEmpty())
        return fi.fileName(); // ".gitignore"
    return target.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) && !network
               ? resolveFriendlyName(base, target) : base;
}

// Whether this user may read the file or list the folder. A file another program holds locked counts as
// readable: it is only busy. Nothing is read, so cloud placeholders are not downloaded.
bool canRead(const QFileInfo &fi)
{
#ifdef Q_OS_WIN
    const QString path = QDir::toNativeSeparators(fi.absoluteFilePath());
    const HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), fi.isDir() ? FILE_LIST_DIRECTORY : GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return GetLastError() != ERROR_ACCESS_DENIED;
    CloseHandle(h);
    return true;
#else
    return fi.isReadable();
#endif
}
} // namespace

AppCore *AppCore::instance()
{
    static AppCore *s = new AppCore(qApp);
    return s;
}

AppCore::AppCore(QObject *parent)
    : QObject(parent)
    , m_settings(new AppSettings(this))
    , m_theme(new Theme(m_settings, this))
    , m_connectors(new Connectors(this))
    , m_sites(new Sites(this))
    , m_running(new RunningApps(this))
    , m_gamepad(new Gamepad(this))
    , m_perf(new PerfMonitor(this))
{
    connect(m_perf, &PerfMonitor::liteChanged, this, &AppCore::applyLite);
    m_db.setSiteRules([this](const QString &url) { return m_sites->ruleFor(url); });
    // programs list changes in bursts (every launch touches it): look at it once things settle
    m_runningSync.setSingleShot(true);
    m_runningSync.setInterval(500);
    connect(&m_runningSync, &QTimer::timeout, this, &AppCore::syncRunning);
    connect(m_settings, &AppSettings::changed, this, [this](const QString &k) {
        if (k == QLatin1String("showRunning") || k == QLatin1String("focusRunning")) {
            m_running->setEnabled(m_settings->boolean("showRunning") || m_settings->boolean("focusRunning"));
            emit itemsChanged(); // views re-read the running flag
        } else if (k == QLatin1String("gamepadEnabled")) {
            m_gamepad->setEnabled(m_settings->boolean("gamepadEnabled"));
        } else if (k == QLatin1String("liteMode") || k == QLatin1String("liteAuto") || k == QLatin1String("liteCpu")
                   || k == QLatin1String("liteGpu") || k == QLatin1String("liteRam")) {
            applyPerfSettings();
        }
    });

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, &AppCore::saveNow);
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        setSoftwareScanCancelled(true); // a running software scan stops at its next step, so quit never waits for it
        shutdownGuard();
        saveNow();
        m_closed = true; // no more database access (late signals from watchers etc.)
        m_db.close();
    });

    // idle trim: after N seconds without input, free rebuildable memory (N = setting memoryIdleTrim, 0 = never)
    m_trimTimer.setSingleShot(true);
    connect(&m_trimTimer, &QTimer::timeout, this, &AppCore::trimMemory);
    connect(m_settings, &AppSettings::changed, this, [this](const QString &k) {
        if (k == QLatin1String("memoryIdleTrim"))
            applyIdleTrim();
    });
    qApp->installEventFilter(this);

    m_checkTimer.setInterval(5 * 60 * 1000);
    connect(&m_checkTimer, &QTimer::timeout, this, [this] {
        if (m_settings->boolean("checkMissingOnStartup"))
            checkItems();
    });

    connect(&m_scanWatcher, &QFutureWatcher<ScanReport>::finished, this, [this] {
        m_scanning = false;
        emit scanningChanged();
        if (m_closed)
            return;
        m_lastScan = m_scanWatcher.result();
        const int n = m_db.replaceCatalog(m_lastScan.apps);
        QSaveFile log(m_dataDir + QStringLiteral("/scan-report.txt")); // diagnostics: what was kept, what was rejected and why
        if (log.open(QIODevice::WriteOnly | QIODevice::Text)) {
            log.write(m_lastScan.toText().toUtf8());
            log.commit();
        }
        emit catalogChanged();
        emit message(QStringLiteral("Found %1 installed program(s). Pick the ones you want from \"Add Software\".").arg(n), LH::DoneMessage);
    });
    connect(&m_inspectWatcher, &QFutureWatcher<ProcInspect::Inspection>::finished, this, [this] {
        if (m_closed)
            return;
        const ProcInspect::Inspection r = m_inspectWatcher.result();
        m_lastInsp = r; m_lastInspId = m_inspectId; m_lastInspMs = QDateTime::currentMSecsSinceEpoch();
        QVariantList rows;
        int counts[4] = {0, 0, 0, 0};
        for (const ProcInspect::Verdict &v : r.verdicts) {
            const bool mine = v.cardId == m_inspectId || v.ambiguousCards.contains(item(m_inspectId).name);
            if (v.proc.pid == 0)
                continue; // the idle pseudo-process
            if (v.cardId == m_inspectId)
                ++counts[int(v.cls)];
            rows.append(QVariantMap{
                {"key", v.key()}, {"pid", v.proc.pid}, {"ppid", v.proc.ppid}, {"parentValid", v.parentValid},
                {"parentName", v.parentName}, {"name", v.proc.name}, {"exePath", v.proc.exePath},
                {"created", v.proc.created ? QDateTime::fromMSecsSinceEpoch(qint64(v.proc.created / 10000) - 11644473600000LL)
                                                  .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QString()},
                {"classKey", ProcInspect::classKey(v.cls)}, {"classLabel", ProcInspect::classLabel(v.cls)},
                {"cardId", v.cardId}, {"cardName", v.cardName}, {"mine", v.cardId == m_inspectId},
                {"related", mine}, {"evidence", v.evidence}, {"reason", v.reason}, {"ambiguous", v.ambiguousCards},
            });
        }
        emit processInspection(m_inspectId, QVariantMap{
            {"id", m_inspectId}, {"name", item(m_inspectId).name}, {"error", r.error}, {"elapsedMs", r.elapsedMs},
            {"processCount", r.processCount}, {"rows", annotateRows(m_inspectId, rows)},
            {"closedApp", Guard::closedCardsOf(r, {m_inspectId}).contains(m_inspectId)},
            {"main", counts[0]}, {"essential", counts[1]}, {"candidate", counts[2]},
        });
        if (!m_inspectNext.isEmpty()) {
            const QString next = m_inspectNext;
            m_inspectNext.clear();
            if (next != m_inspectId)
                inspectProcesses(next);
        }
    });
    QTimer::singleShot(3000, this, [this] { // crash recovery, only when a guard database already exists
        if (!m_closed && QFile::exists(QDir(m_dataDir).filePath(QStringLiteral("guard.db"))))
            guardRecover();
    });
    connect(&m_guardWatcher, &QFutureWatcher<QVector<Guard::ActionRecord>>::finished, this, [this] {
        if (!m_closed && m_guardPending)
            finishGuardRun(m_guardWatcher.result());
    });
    connect(&m_checkWatcher, &QFutureWatcher<QHash<QString, int>>::finished, this, [this] {
        m_checking = false;
        if (m_closed)
            return;
        QHash<QString, int> statuses = m_checkWatcher.result();
        for (const Item &now : m_db.checkRows())
            if (statuses.contains(now.id) && m_checkedTargets.value(now.id) != now.target)
                statuses.remove(now.id); // the result describes the old target
        if (m_db.applyStatuses(statuses))
            changed();
        if (m_checkAgain) {
            m_checkAgain = false;
            checkItems();
        }
    });

    connect(m_settings, &AppSettings::changed, this, [this](const QString &key) {
        if (key == "startWithWindows") {
            applyStartWithWindows();
        } else if (key == "explorerMenu") {
            applyExplorerMenu();
        } else if (key == "maxRecent" || key == "recentEnabled") {
            m_db.trimRecents(m_settings->integer("maxRecent"));
            changed();
        } else if (key == "checkMissingOnStartup" && m_settings->boolean(key)) {
            checkItems();
        }
        m_saveTimer.start();
    });
}

void AppCore::checkShortcut(const QString &key)
{
    if (key != QLatin1String("launcherHotkey") && key != QLatin1String("dockHotkey"))
        return;
    const int seq = ++m_shortcutCheckSeq[key];
    const auto setMessage = [this, key](const QString &text) {
        if (m_shortcutChecks.value(key).toString() == text)
            return;
        m_shortcutChecks.insert(key, text);
        emit shortcutChecksChanged();
    };
    const QString shortcut = m_settings->text(key).trimmed();
    if (shortcut.isEmpty()) {
        setMessage(QString());
        return;
    }
    if (m_checkedShortcut.value(key) == shortcut && m_shortcutChecks.contains(key))
        return; // settings change often; the same shortcut is not checked again
    m_checkedShortcut.insert(key, shortcut);
    // A shortcut Dockly already holds is not a conflict: the label app_main publishes after registering
    // is what this process owns (the probe in the helper would otherwise find Dockly itself).
    const bool isDock = key == QLatin1String("dockHotkey");
    const auto normal = [](QString label) { return label.replace(QLatin1String("Win+"), QLatin1String("Meta+")); };
    const QString own = normal(isDock ? m_dockShortcut : m_launcherShortcut);
    const QString other = normal(isDock ? m_launcherShortcut : m_dockShortcut);
    if (shortcut == own) {
        setMessage(QStringLiteral("Dockly uses this shortcut now. No conflict."));
        return;
    }
    if (shortcut == other) {
        setMessage(QStringLiteral("Dockly already uses this shortcut for its %1.")
                       .arg(isDock ? QStringLiteral("quick launcher") : QStringLiteral("dock")));
        return;
    }
    setMessage(QStringLiteral("Checking for conflicts..."));
    PyHelper::checkHotkey(this, shortcut, [this, key, seq, setMessage](const PyHelper::HotkeyCheck &r) {
        if (m_shortcutCheckSeq.value(key) != seq)
            return; // a newer check for this key is running
        setMessage(r.ok ? r.message
                        : QStringLiteral("Conflict check unavailable: %1").arg(r.error));
    });
}

QString AppCore::version() const { return QStringLiteral(LH_VERSION); }

QIcon AppCore::appIcon()
{
    QPixmap pm(256, 256);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    QLinearGradient g(0, 0, 256, 256);
    g.setColorAt(0, QColor("#2f7cf6"));
    g.setColorAt(1, QColor("#101a33"));
    p.setBrush(g);
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(QRectF(8, 8, 240, 240), 56, 56);
    p.end();
    // Our own rocket mark (custom SVG), white on the gradient tile.
    QPainter p2(&pm);
    p2.drawPixmap(QRect(48, 48, 160, 160), IconPack::pixmap(QStringLiteral("logo"), 160, Qt::white));
    p2.end();
    return QIcon(pm);
}

// ---------------------------------------------------------------------------
// Startup / persistence
// ---------------------------------------------------------------------------

namespace {
// Before the rename the data lived in <AppData>/LauncherHub/LauncherHub; carry it over once.
void copyDir(const QDir &from, const QDir &to)
{
    QDir().mkpath(to.absolutePath());
    for (const QFileInfo &fi : from.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString dst = to.filePath(fi.fileName());
        if (fi.isDir())
            copyDir(QDir(fi.absoluteFilePath()), QDir(dst));
        else
            QFile::copy(fi.absoluteFilePath(), dst);
    }
}

void migrateLegacyData(const QString &dataDir)
{
    if (QFile::exists(dataDir + "/settings.json") || QFile::exists(dataDir + "/library.db"))
        return;
    const QString legacy = QDir(dataDir).absoluteFilePath("../../LauncherHub/LauncherHub");
    if (QDir(legacy).exists())
        copyDir(QDir(QDir::cleanPath(legacy)), QDir(dataDir));
}
}

QString AppCore::settingsPath() const { return m_dataDir + "/settings.json"; }

void AppCore::init()
{
    // LH_DATA_DIR lets you run against a separate profile (testing / portable use).
    m_dataDir = qEnvironmentVariable("LH_DATA_DIR");
    if (m_dataDir.isEmpty())
        m_dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (qEnvironmentVariableIsEmpty("LH_DATA_DIR"))
        migrateLegacyData(m_dataDir);
    QDir().mkpath(m_dataDir);
    QDir().mkpath(m_dataDir + "/icons");
    QDir().mkpath(m_dataDir + "/backups");

    // a separate profile keeps its icon cache to itself: the cache is cleared at start
    m_pixDir = qEnvironmentVariableIsEmpty("LH_DATA_DIR")
                   ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/pix3" // bump when built-in art changes
                   : m_dataDir + "/cache/pix3";
    if (qEnvironmentVariableIsEmpty("LH_DATA_DIR"))
        for (const char *old : {"/pix", "/pix2"})
            QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QLatin1String(old)).removeRecursively();
    m_pixCache.setMaxCost(4096); // KB
    applyIdleTrim();
    // The disk icon cache is kept across starts; a stale icon is evicted per item when its target changes.

    refreshReducedMotion();
    const bool firstRun = !QFile::exists(settingsPath());
    m_settings->load(settingsPath());
    if (firstRun)
        m_settings->save(settingsPath());

    if (!m_db.open(m_dataDir)) {
        emit message(QStringLiteral("Couldn't open the databases in %1").arg(m_dataDir), LH::FailureMessage);
        return;
    }
    if (m_db.libraryIsNew() && QFile::exists(m_dataDir + "/data.json"))
        migrateLegacyJson();
    // Browsers that were saved as software are moved to the Browsers tab on open: say so once.
    if (const QStringList moved = m_db.movedBrowsers(); !moved.isEmpty())
        emit message(QStringLiteral("%1 browser shortcut(s) removed from the Software tab and moved to the Browsers tab: %2")
                         .arg(moved.size()).arg(moved.join(QStringLiteral(", "))));
    // Catalog rows for programs removed since the last scan must not linger until the next one. Only the hidden
    // catalog cache is pruned (file-system check; packaged apps are re-validated by a scan); cards are untouched.
    m_db.pruneCatalog([](const QString &t) { return isPackagedTarget(t) || onNetwork(t) || QFileInfo::exists(t); });

    m_sites->load(m_dataDir);
    m_webCleanup = new WebCleanup(this, m_dataDir);
    syncRunning();
    m_running->setEnabled(m_settings->boolean("showRunning") || m_settings->boolean("focusRunning"));
    m_gamepad->setEnabled(m_settings->boolean("gamepadEnabled"));
    applyPerfSettings();
    applyStartWithWindows();
    m_connectors->start();
    QTimer::singleShot(0, this, &AppCore::prefetchFavicons);
    if (m_settings->boolean("checkMissingOnStartup"))
        checkItems();
    if (!lite())
        m_checkTimer.start();
    changed();

    // a workspace the user asked for opens a few seconds after start, once the desktop has settled
    if (m_settings->boolean("explorerMenu"))
        applyExplorerMenu(); // Dockly may have been moved since the entries were written
    const QString startup = m_settings->text("startupWorkspace");
    if (!startup.isEmpty() && exists(startup))
        QTimer::singleShot(4000, this, [this, startup] {
            if (!m_closed)
                openWorkspace(startup, true);
        });
}

// Older builds kept everything in data.json and showed every detected program as a card.
// Import the user's own cards and move the auto-detected programs into the hidden catalog.
void AppCore::migrateLegacyJson()
{
    QFile f(m_dataDir + "/data.json");
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject old = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    if (!old["items"].isArray()) {
        qWarning("data.json could not be read; it was left in place");
        return;
    }

    QJsonArray keep;
    // Legacy auto-detected entries are stale discovery results (exe-style names): they are dropped, not copied
    // into the catalog; the next scan rebuilds it from the machine's current state.
    for (const QJsonValue &v : old["items"].toArray()) {
        const QJsonObject o = v.toObject();
        if (!(o["autoDetected"].toBool() && !o["favorite"].toBool()))
            keep.append(o);
    }
    QJsonObject data;
    data["items"] = keep;
    data["recent"] = old["recent"];
    if (!m_db.importAll(data)) {
        qWarning("data.json could not be imported; it was left in place");
        return;
    }
    QFile::rename(m_dataDir + "/data.json", m_dataDir + "/data.json.migrated");
}

void AppCore::saveNow()
{
    if (m_dataDir.isEmpty())
        return;
    m_settings->save(settingsPath());
}

void AppCore::changed()
{
    if (m_closed)
        return;
    m_cache.clear();
    if (m_batching)
        return; // whoever is batching calls changed() once when done
    if (m_running->enabled())
        m_runningSync.start();
    emit itemsChanged();
}

void AppCore::syncRunning()
{
    if (m_closed)
        return;
    QHash<QString, QString> targets;
    for (const Item &it : m_db.checkRows())
        if (it.category == LH::Software)
            targets.insert(it.id, it.target);
    m_running->setTargets(targets);
}

// ---------------------------------------------------------------------------
// Row access
// ---------------------------------------------------------------------------

Item AppCore::item(const QString &id) const
{
    if (id.isEmpty() || m_closed)
        return {};
    if (const auto c = m_cache.constFind(id); c != m_cache.cend())
        return c.value();
    Item it;
    if (!m_db.getItem(id, it))
        return {};
    if (it.category == LH::Collection)
        it.memberCount = m_db.memberCount(id);
    if (m_cache.size() >= kCacheCap)
        m_cache.clear();
    m_cache.insert(id, it);
    return it;
}

QStringList AppCore::queryIds(int mode, int category, const QString &search, const QString &collectionId,
                              const QString &tag, bool hidePlaced) const
{
    if (m_closed)
        return {};
    if (mode == LH::ModeCategory && category >= LH::SiteViewBase && category < LH::DeckTabBase)
        return m_sites->viewIds(category - LH::SiteViewBase, search);
    if (mode == LH::ModeCategory && category >= LH::DeckTabBase) { // a custom Deck tab: its placements only
        const QVariantList tabs = m_db.deckTabs();
        const int n = category - LH::DeckTabBase;
        if (n >= tabs.size())
            return {};
        return m_db.queryIds(LH::ModeDeckTab, LH::AllCategories, search, tabs.at(n).toMap().value("id").toString(),
                             0, tag);
    }
    const int recentCap = m_settings->boolean("recentEnabled") ? m_settings->integer("maxRecent") : 0;
    QStringList ids = m_db.queryIds(mode, category, search, collectionId, recentCap, tag, hidePlaced);
    if (mode == LH::ModeCategory && category == LH::Collection) // site groups live on their site's page
        if (!ids.isEmpty()) {
            const QSet<QString> siteGroups = m_sites->siteGroupIds(); // one pass for the whole list
            ids.removeIf([&](const QString &id) { return siteGroups.contains(id); });
        }
    return ids;
}

void AppCore::select(const QString &id)
{
    if (m_selectedId == id)
        return;
    m_selectedId = id;
    emit selectionChanged();
}

// ---------------------------------------------------------------------------
// Validation
// ---------------------------------------------------------------------------

LH::Status AppCore::computeStatus(const Item &it)
{
    switch (it.category) {
    case LH::Web:
    case LH::VSCode:
        return isValidWebUrl(it.target) ? LH::Normal : LH::Warning;
    case LH::Collection:
        return LH::Normal;
    default:
        if (isPackagedTarget(it.target))
            return packagedAppExists(it.target) ? LH::Normal : LH::Missing;
        return QFileInfo::exists(it.target) ? LH::Normal : LH::Missing;
    }
}

bool AppCore::isNetworkTarget(const QString &target) { return onNetwork(target); }

// For the interface thread: a network target keeps what the last background check found.
LH::Status AppCore::quickStatus(const Item &it)
{
    if (it.category != LH::Web && it.category != LH::VSCode && it.category != LH::Collection && onNetwork(it.target))
        return it.status;
    return computeStatus(it);
}

QVariantList AppCore::webLinksForCheck() const
{
    QHash<QString, QStringList> where; // item id -> names of the collections holding it
    for (const QVariant &c : m_db.collections()) {
        const QVariantMap cm = c.toMap();
        for (const QString &member : m_db.members(cm.value("id").toString()))
            where[member].append(cm.value("name").toString());
    }
    QVariantList out;
    for (const QString &id : m_db.queryIds(LH::ModeCategory, LH::Web, {}, {}, 0)) {
        Item it;
        if (!m_db.getItem(id, it) || it.category != LH::Web)
            continue;
        out.append(QVariantMap{{"id", it.id}, {"name", it.name}, {"url", it.target},
                               {"collections", where.value(it.id)}, {"favorite", it.favorite}});
    }
    return out;
}

bool AppCore::webLinkTarget(const QString &id, QString *target) const
{
    Item it;
    if (!m_db.getItem(id, it) || it.category != LH::Web)
        return false;
    if (target)
        *target = it.target;
    return true;
}

void AppCore::checkItems()
{
    if (m_checking) {
        m_checkAgain = true;
        return;
    }
    m_checking = true;
    const QVector<Item> rows = m_db.checkRows();
    m_checkedTargets.clear();
    for (const Item &it : rows)
        m_checkedTargets.insert(it.id, it.target);
    m_checkWatcher.setFuture(QtConcurrent::run([rows] {
        // Each item is checked on one of a few threads, so a slow share only holds up its own item.
        // The result is keyed by id, so the order of the checks does not matter.
        std::vector<int> statuses(rows.size());
        std::atomic<qsizetype> next{0};
        auto worker = [&] {
            for (qsizetype i = next++; i < rows.size(); i = next++)
                statuses[size_t(i)] = int(computeStatus(rows[i]));
        };
        const int threads = int(std::min<qsizetype>(rows.size(), 8));
        std::vector<std::thread> pool;
        for (int t = 1; t < threads; ++t)
            pool.emplace_back(worker);
        worker(); // the calling thread takes part too
        for (std::thread &th : pool)
            th.join();
        QHash<QString, int> out;
        for (qsizetype i = 0; i < rows.size(); ++i)
            out.insert(rows[i].id, statuses[size_t(i)]);
        return out;
    }));
}

// ---------------------------------------------------------------------------
// Item management
// ---------------------------------------------------------------------------

QString AppCore::addItem(int category, const QString &nameIn, const QString &targetIn)
{
    return addItemWithArgs(category, nameIn, targetIn, {});
}

QString AppCore::addItemWithArgs(int category, const QString &nameIn, const QString &targetIn, const QString &args,
                                 const QString &installDir)
{
    auto cat = LH::Category(category);
    QString target = cat == LH::Web ? normalizeUrl(targetIn)
                     : cat == LH::VSCode ? vsCodeLink(targetIn)
                                         : QDir::toNativeSeparators(targetIn.trimmed());
    if (cat == LH::Web && target.startsWith(QLatin1String("vscode://file/")))
        cat = LH::VSCode; // VS Code projects have a tab of their own
    if (cat == LH::Document && !onNetwork(target)) {
        const QFileInfo fi(target);
        if (fi.isDir() && !fi.isShortcut())
            cat = LH::Folder;
    }
    if (cat == LH::Collection)
        target.clear();
    else if (target.isEmpty())
        return {};

    if (cat != LH::Collection) {
        const QString existing = m_db.findByNorm(cat, Item::normalizedLaunch(target, cat == LH::Software ? args : QString()));
        if (!existing.isEmpty())
            return existing;
    }
    // A browser already saved as software is already in the Browsers list: do not add it twice.
    if (cat == LH::Browser) {
        const QString asSoftware = m_db.findByNorm(LH::Software, Item::normalizedLaunch(target, {}));
        Item softwareRow;
        if (!asSoftware.isEmpty() && m_db.getItem(asSoftware, softwareRow) && !softwareRow.browserType.isEmpty())
            return asSoftware;
    }

    Item it;
    it.id = newId();
    if (cat == LH::Software)
        it.args = args.simplified();
    it.category = cat;
    it.target = target;
    if (cat == LH::Browser)
        it.args = args.simplified();
    // Browser entries (Browser cards and browser programs) carry their engine, which keeps them out of the Software list.
    if (cat == LH::Browser || cat == LH::Software) {
        const QString engine = BrowserDiscovery::engineFor(target, installDir);
        if (cat == LH::Browser || engine != QLatin1String("other"))
            it.browserType = engine;
    }
    it.name = nameIn.trimmed().isEmpty() ? autoName(cat, target) : nameIn.trimmed();
    if (it.name.isEmpty())
        it.name = cat == LH::Collection ? QStringLiteral("New Collection") : target;
    it.status = quickStatus(it);
    it.ownList = cat == LH::Collection;
    if (!m_db.insertItem(it))
        return {};
    changed();
    if (cat != LH::Web && cat != LH::VSCode && cat != LH::Collection && onNetwork(it.target))
        checkItems(); // verified on a worker thread
    if (cat == LH::Web && m_autoFile)
        m_sites->autoFile(it.id); // files it into its site's group when a site matches
    return it.id;
}

QString AppCore::findWeb(const QString &url) const
{
    const QString link = normalizeUrl(url);
    const auto cat = link.startsWith(QLatin1String("vscode://file/")) ? LH::VSCode : LH::Web;
    return m_db.findByNorm(cat, Item::normalizedTarget(link));
}

QStringList AppCore::addFiles(int category, const QStringList &paths)
{
    QStringList ids;
    {
        const QScopedValueRollback<bool> batch(m_batching, true);
        for (const QString &p : paths) {
            const QString id = addItem(category, {}, p);
            if (!id.isEmpty())
                ids << id;
        }
    }
    changed();
    return ids;
}

int AppCore::addSoftware(const QVariantList &entries, int category)
{
    const auto cat = category == LH::Browser ? LH::Browser : LH::Software;
    int added = 0;
    for (const QVariant &e : entries) {
        const QVariantMap m = e.toMap();
        const QString target = m["target"].toString();
        if (target.isEmpty())
            continue;
        const QString args = m["args"].toString().simplified();
        const QString norm = Item::normalizedLaunch(QDir::toNativeSeparators(target), args);
        const bool had = !m_db.findByNorm(cat, norm).isEmpty()
                         || (cat == LH::Browser && !m_db.findByNorm(LH::Software, norm).isEmpty());
        if (!addItemWithArgs(cat, m["name"].toString(), target, args, m["installDir"].toString()).isEmpty() && !had)
            ++added;
    }
    if (added)
        emit message(cat == LH::Browser ? QStringLiteral("Added %1 browser(s).").arg(added)
                                        : QStringLiteral("Added %1 program(s).").arg(added),
                     LH::SuccessMessage);
    return added;
}

bool AppCore::updateItem(const QString &id, const QString &name, const QString &target)
{
    Item it = item(id);
    if (it.id.isEmpty())
        return false;
    QString t = it.category == LH::Web ? normalizeUrl(target)
                : it.category == LH::VSCode ? vsCodeLink(target)
                                            : QDir::toNativeSeparators(target.trimmed());
    if (it.category == LH::Collection)
        t.clear();
    else if (t.isEmpty())
        return false;
    if (it.target != t)
        it.status = LH::Normal; // the old result described the old target
    it.target = t;
    it.name = name.trimmed().isEmpty() ? autoName(it.category, t) : name.trimmed();
    it.status = quickStatus(it);
    if (!m_db.updateItem(it))
        return false;
    if (it.category != LH::Web && it.category != LH::VSCode && it.category != LH::Collection && onNetwork(it.target))
        checkItems();
    evictIcon(id, true); // only this item's icons: the target may have changed
    ++m_iconVersion;
    changed(); // drop the cached row first, or views reload the icon from the old row
    emit iconsChanged();
    return true;
}

bool AppCore::autoRelocate(const QString &id)
{
    const Item it = item(id);
    if (it.id.isEmpty() || it.category == LH::Web || it.category == LH::VSCode || it.category == LH::Collection
        || it.target.isEmpty())
        return false;
    if (m_relocating.contains(id))
        return true; // already searching: the one outcome serves both callers

    Relocate::Request req;
    req.name = it.name;
    req.oldTarget = it.target;
    req.folder = it.category == LH::Folder;
    req.program = it.category == LH::Software || it.category == LH::Browser;
    if (req.program) {
        // the database belongs to this thread, so the catalog is copied before the worker starts
        const QVariantList rows = m_db.catalog({}, 100000);
        for (const QVariant &v : rows) {
            const QVariantMap m = v.toMap();
            req.apps.append({m.value("name").toString(), m.value("target").toString(), m.value("installDir").toString()});
        }
        for (const char *root : {"APPDATA", "ProgramData"}) {
            const QString base = qEnvironmentVariable(root);
            if (!base.isEmpty())
                req.shortcutDirs << base + QStringLiteral("/Microsoft/Windows/Start Menu/Programs");
        }
    }

    m_relocating.insert(id);
    emit message(QStringLiteral("Looking for \"%1\"...").arg(it.name), LH::InfoMessage);
    auto *watcher = new QFutureWatcher<Relocate::Result>(this);
    connect(watcher, &QFutureWatcher<Relocate::Result>::finished, this,
            [this, watcher, id, oldTarget = it.target] {
                const Relocate::Result res = watcher->result();
                watcher->deleteLater();
                m_relocating.remove(id);
                if (m_closed || item(id).target != oldTarget) // removed or edited while searching
                    return;
                const bool ok = res.certain && relocateTo(id, res.paths.first());
                QStringList choices;
                if (!ok)
                    for (const QString &p : res.paths)
                        choices << QDir::toNativeSeparators(p);
                emit relocateFinished(id, ok, choices);
            });
    watcher->setFuture(QtConcurrent::run(Relocate::find, req));
    return true; // the search has started; the outcome comes via relocateFinished
}

bool AppCore::relocateTo(const QString &id, const QString &path)
{
    const QString name = item(id).name;
    if (!updateItem(id, name, path))
        return false;
    emit message(QStringLiteral("\"%1\" now opens from %2").arg(name, QDir::toNativeSeparators(path)), LH::SuccessMessage);
    return true;
}

// Deletes a replaced custom icon, but only Dockly's own copy: the stored path comes from the database,
// which a restored backup or old data can point anywhere.
void AppCore::removeOwnIcon(const QString &path) const
{
    if (path.isEmpty())
        return;
    const QString own = QDir::cleanPath(QFileInfo(m_dataDir + "/customicons").absoluteFilePath()) + '/';
    const QString full = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    if (full.startsWith(own, Qt::CaseInsensitive))
        QFile::remove(full);
}

bool AppCore::setItemIcon(const QString &id, const QString &imagePath)
{
    const Item it = item(id);
    if (it.id.isEmpty() || !QImageReader(imagePath).canRead())
        return false;
    const QString dir = m_dataDir + "/customicons";
    QDir().mkpath(dir);
    // a fresh file name per change, so the icon cache never serves the previous image. The millisecond
    // alone is not unique (two changes can land in one), and QFile::copy refuses to overwrite, so a
    // counter goes in too and any name already on disk is skipped.
    static std::atomic<quint64> changeSeq{0};
    const QString ext = QFileInfo(imagePath).suffix().toLower();
    QString dest;
    do {
        dest = QStringLiteral("%1/%2_%3_%4.%5")
                   .arg(dir, id)
                   .arg(QDateTime::currentMSecsSinceEpoch())
                   .arg(++changeSeq)
                   .arg(ext);
    } while (QFile::exists(dest));
    if (!QFile::copy(imagePath, dest))
        return false;
    removeOwnIcon(it.icon);
    m_db.setIcon(id, dest);
    evictIcon(id, false);
    ++m_iconVersion;
    changed(); // drop the cached row first, or views reload the icon from the old row
    emit iconsChanged();
    return true;
}

void AppCore::clearItemIcon(const QString &id)
{
    const Item it = item(id);
    if (it.id.isEmpty() || it.icon.isEmpty())
        return;
    removeOwnIcon(it.icon);
    m_db.setIcon(id, {});
    evictIcon(id, false);
    ++m_iconVersion;
    changed();
    emit iconsChanged();
}

QString AppCore::imageFilter() const
{
    QStringList exts;
    for (const QByteArray &f : QImageReader::supportedImageFormats())
        exts << QStringLiteral("*.") + QString::fromLatin1(f).toLower();
    for (const char *extra : {"*.ico", "*.svg", "*.jfif", "*.jpe", "*.tif"})
        if (!exts.contains(QLatin1String(extra)))
            exts << QLatin1String(extra);
    return QStringLiteral("Images (%1);;All files (*.*)").arg(exts.join(' '));
}

void AppCore::removeItem(const QString &id)
{
    const Item gone = item(id);
    if (gone.id.isEmpty())
        return;
    removeOwnIcon(gone.icon);
    m_db.deleteItem(id);
    evictIcon(id, true);
    if (m_selectedId == id)
        select({});
    changed();
}

void AppCore::setFavorite(const QString &id, bool favorite)
{
    if (!exists(id))
        return;
    const bool pinned = favorite && !item(id).favorite;
    m_db.setFavorite(id, favorite);
    changed();
    if (pinned)
        emit favorited(id);
}

void AppCore::setItemTags(const QString &id, const QString &tagsText)
{
    if (!exists(id))
        return;
    m_db.setTags(id, Item::parseTags(tagsText));
    changed();
}

void AppCore::setGuard(const QString &id, bool on)
{
    const Item it = item(id);
    if (it.id.isEmpty() || it.category != LH::Software || it.guard == on)
        return;
    m_db.setGuard(id, on);
    changed();
}

QVector<std::array<QString, 3>> AppCore::softwareCardsRaw() const
{
    QVector<std::array<QString, 3>> raw; // id, name, target
    for (const QString &cid : queryIds(LH::ModeCategory, LH::Software, {}, {})) {
        const Item it = item(cid);
        raw.append({it.id, it.name, it.target});
    }
    return raw;
}

void AppCore::inspectProcesses(const QString &id)
{
    if (m_closed || item(id).category != LH::Software)
        return;
    if (m_inspectWatcher.isRunning()) {
        m_inspectNext = id;
        return;
    }
    m_inspectId = id;
    const auto raw = softwareCardsRaw(); // version info is read on the worker thread
    m_inspectWatcher.setFuture(QtConcurrent::run([raw] {
        QVector<ProcInspect::CardRef> cards;
        for (const auto &r : raw)
            cards << ProcInspect::makeCardRef(r[0], r[1], r[2]);
        return ProcInspect::inspectNow(cards);
    }));
}

QVariantList AppCore::tagList(int category) const
{
    return m_closed ? QVariantList() : m_db.tagCounts(category);
}

QVariantMap AppCore::itemInfo(const QString &id) const
{
    const Item it = item(id);
    if (it.id.isEmpty())
        return {};
    return {
        {"tags", it.tags},
        {"tagsText", it.tags.join(QStringLiteral(", "))},
        {"running", m_running->isRunning(it.id)},
        {"id", it.id},
        {"name", it.name},
        {"target", it.target},
        {"icon", it.icon},
        {"category", int(it.category)},
        {"categoryName", Item::categoryLabel(it.category)},
        {"favorite", it.favorite},
        {"status", int(it.status)},
        {"memberCount", it.memberCount},
        {"guard", it.guard},
        // never claims protection: with the switch on it says "notEnforced" until enforcement exists and is verified
        {"guardState", it.category != LH::Software ? QStringLiteral("none")
                       : (!it.guard || !m_settings->boolean("guardEnabled")) ? QStringLiteral("off")
                                                                              : QStringLiteral("notEnforced")},
    };
}

QString AppCore::subtitleFor(const Item &it) const
{
    if (it.status == LH::Missing)
        return QStringLiteral("Missing");
    if (it.status == LH::Warning)
        return QStringLiteral("Invalid URL");
    switch (it.category) {
    case LH::Web: {
        QString host = QUrl(it.target).host();
        if (host.startsWith(QLatin1String("www.")))
            host.remove(0, 4);
        return host;
    }
    case LH::Collection:
        return QStringLiteral("%1 item(s)").arg(it.memberCount);
    case LH::VSCode:
        return QStringLiteral("VS Code");
    case LH::Software:
        return QStringLiteral("Application");
    case LH::Folder:
        return QStringLiteral("Folder");
    default: {
        const QFileInfo fi(it.target);
        return fi.suffix().isEmpty() ? QStringLiteral("File") : fi.suffix().toUpper();
    }
    }
}

// ---------------------------------------------------------------------------
// Launching
// ---------------------------------------------------------------------------

namespace {
// VS Code's program, taken from its registered link handler; empty when it is not installed.
QString vsCodeExe()
{
#ifdef Q_OS_WIN
    const QSettings handler(QStringLiteral("HKEY_CLASSES_ROOT\\vscode\\shell\\open\\command"), QSettings::NativeFormat);
    const QString exe = QProcess::splitCommand(handler.value(QStringLiteral(".")).toString()).value(0);
    if (QFileInfo(exe).isFile())
        return exe;
#endif
    return {};
}

// A pinned VS Code project (vscode://file/<path>) is handed to VS Code itself as a path: going through the
// link would make VS Code ask for confirmation every time.
bool openVsCodeProject(const QUrl &url)
{
#ifdef Q_OS_WIN
    const QString exe = vsCodeExe();
    QString path = url.path();
    if (path.size() > 2 && path.at(0) == QLatin1Char('/') && path.at(2) == QLatin1Char(':'))
        path.remove(0, 1); // "/c:/..." -> "c:/..."
    // a project that is gone would make VS Code open an empty file under its name
    if (!exe.isEmpty())
        return QFileInfo(path).isAbsolute() && QFileInfo::exists(path)
               && QProcess::startDetached(exe, {QDir::toNativeSeparators(path)});
#endif
    return QDesktopServices::openUrl(url);
}

// Opens a URL in the chosen browser (a browser card's target: an exe path or an Apps-folder entry),
// falling back to the system default. `fellBack` says the chosen browser could not be used.
bool openWeb(const QString &url, const QString &browser, bool *fellBack)
{
    // only web pages belong in a browser; other links go to the program that handles them
    const QUrl link(url);
    if (link.scheme() == QLatin1String("vscode") && link.host() == QLatin1String("file"))
        return openVsCodeProject(link);
    if (link.scheme() != QLatin1String("http") && link.scheme() != QLatin1String("https"))
        return QDesktopServices::openUrl(link);
    const QString exe = isPackagedTarget(browser) ? packagedAppExe(browser) : browser;
    if (!exe.isEmpty() && QFileInfo::exists(exe) && QProcess::startDetached(exe, {url}))
        return true;
    *fellBack = !browser.isEmpty();
    return QDesktopServices::openUrl(QUrl(url));
}
} // namespace

QVariantList AppCore::browserCards() const
{
    QVariantList out;
    for (const QString &id : queryIds(LH::ModeCategory, LH::Browser, {}, {})) {
        const Item it = item(id);
        if (it.id.isEmpty())
            continue;
        out.append(QVariantMap{{"id", it.id}, {"name", it.name}, {"target", it.target}, {"browserType", it.browserType}});
    }
    return out;
}

int AppCore::launch(const QString &id) { return launchImpl(id, true); }
int AppCore::launchNew(const QString &id) { return launchImpl(id, false); }

int AppCore::launchImpl(const QString &id, bool focusIfRunning)
{
    const int result = openItem(id, focusIfRunning);
    const Item it = item(id);
    if (!it.id.isEmpty() && it.category != LH::Collection) // a collection reports its members one by one
        emit launchResult(id, result, m_inWorkspace);
    return result;
}

void AppCore::refreshReducedMotion()
{
    bool reduced = false;
#ifdef Q_OS_WIN
    BOOL animate = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0))
        reduced = !animate;
#endif
    if (reduced == m_reducedMotion)
        return;
    m_reducedMotion = reduced;
    emit reducedMotionChanged();
}

int AppCore::openItem(const QString &id, bool focusIfRunning)
{
    Item it = item(id);
    qInfo() << "launch" << it.name << it.target;
    if (it.id.isEmpty())
        return LH::LaunchFailed;
    if (it.category == LH::Collection) {
        launchAll(id);
        return LH::Launched;
    }

    // Validation check before opening (Item Exists?).
    const LH::Status st = quickStatus(it);
    if (st != LH::Normal && onNetwork(it.target))
        checkItems(); // it may be back: look again for the next try
    if (st != it.status) {
        m_db.applyStatuses({{id, int(st)}});
        changed();
    }
    if (st != LH::Normal)
        return LH::TargetMissing;

    const OwnDllDirectoryHidden hidden;
    bool ok = false;
    switch (it.category) {
    case LH::VSCode:
    case LH::Web: {
        bool fellBack = false;
        ok = openWeb(it.target, m_settings->text("defaultBrowser"), &fellBack);
        if (ok && fellBack)
            emit message(QStringLiteral("Couldn't use your chosen browser, so the Windows default opened the link."),
                         LH::AttentionMessage);
        break;
    }
    case LH::Software:
        if (focusIfRunning && m_settings->boolean("focusRunning") && m_running->focus(id)) {
            ok = true; // already open: its window came forward
            break;
        }
        if (isPackagedTarget(it.target)) {
            ok = launchPackagedApp(it.target);
            break;
        }
        ok = launchProgram(it.target, it.args);
        break;
    case LH::Browser:
        ok = launchProgram(it.target, it.args);
        break;
    default:
        ok = QDesktopServices::openUrl(QUrl::fromLocalFile(it.target));
        break;
    }
    if (!ok) {
        emit message(QStringLiteral("Couldn't open \"%1\".").arg(it.name), LH::FailureMessage);
        return LH::LaunchFailed;
    }
    m_db.setLastOpened(id);
    if (m_settings->boolean("recentEnabled")) {
        m_db.touchRecent(id);
        m_db.trimRecents(m_settings->integer("maxRecent"));
    }
    changed();
    return LH::Launched;
}

// Two or more folders go into one File Explorer window as tabs; they are taken out of the queue.
int AppCore::openFoldersAsTabs(QStringList *queue)
{
    if (!m_settings->boolean("folderTabs"))
        return 0;
    QStringList ids;
    std::vector<std::wstring> folders;
    for (const QString &id : std::as_const(*queue)) {
        const Item it = item(id);
        if (it.category == LH::Web || it.category == LH::VSCode || it.category == LH::Software
            || it.category == LH::Browser)
            continue;
        const QFileInfo fi(it.target);
        if (!fi.isDir() || fi.isShortcut())
            continue;
        ids << id;
        folders.push_back(QDir::toNativeSeparators(fi.absoluteFilePath()).toStdWString());
    }
    if (ids.size() < 2)
        return 0;
    ExplorerTabs::open(std::move(folders));
    for (const QString &id : std::as_const(ids)) {
        queue->removeOne(id);
        m_db.setLastOpened(id);
        if (m_settings->boolean("recentEnabled"))
            m_db.touchRecent(id);
    }
    m_db.trimRecents(m_settings->integer("maxRecent"));
    changed();
    return ids.size();
}

void AppCore::applyExplorerMenu()
{
    // like autostart: a separate profile (LH_DATA_DIR) does not own the user's Explorer entries
    if (!qEnvironmentVariableIsEmpty("LH_DATA_DIR"))
        return;
    if (!ShellIntegration::apply(m_settings->boolean("explorerMenu"), QCoreApplication::applicationFilePath()))
        emit message(QStringLiteral("Couldn't update the File Explorer entries."), LH::FailureMessage);
}

// A collection works as a workspace: everything in it opens in order, spaced by the "workspaceDelay"
// setting so a dozen programs don't fight for the disk and the foreground at once.
// Returns how many items were queued (the first one opens right away).
int AppCore::launchAll(const QString &collectionId) { return openWorkspace(collectionId, false); }

int AppCore::openWorkspace(const QString &collectionId, bool quiet)
{
    const Item c = item(collectionId);
    if (c.category != LH::Collection || c.id.isEmpty())
        return 0;
    QStringList queue;
    int skipped = 0;
    for (const QString &m : m_db.members(collectionId)) {
        const Item it = item(m);
        if (it.id.isEmpty() || it.category == LH::Collection || quickStatus(it) != LH::Normal)
            ++skipped;
        else
            queue << m;
    }
    const int delay = qMax(0, m_settings->integer("workspaceDelay"));
    int ok = openFoldersAsTabs(&queue);
    for (int i = 0; i < queue.size(); ++i) {
        const QString id = queue.at(i);
        if (i == 0 || delay == 0) {
            const QScopedValueRollback<bool> workspace(m_inWorkspace, true);
            if (launch(id) == LH::Launched)
                ++ok;
            else
                ++skipped;
        } else {
            QTimer::singleShot(i * delay, this, [this, id] {
                if (m_closed)
                    return;
                const QScopedValueRollback<bool> workspace(m_inWorkspace, true);
                launch(id);
            });
            ++ok;
        }
    }
    emit message(skipped ? QStringLiteral("Opening \"%1\": %2 item(s), %3 couldn't be opened.").arg(c.name).arg(ok).arg(skipped)
                         : QStringLiteral("Opening \"%1\": %2 item(s).").arg(c.name).arg(ok),
                 skipped && !quiet ? LH::AttentionMessage : LH::InfoMessage);
    return ok;
}

// ---------------------------------------------------------------------------
// Quick actions
// ---------------------------------------------------------------------------

bool AppCore::launchAsAdmin(const QString &id)
{
    const Item it = item(id);
    if (it.id.isEmpty())
        return false;
    // refused cases say why, so a click never fails silently
    if (it.category != LH::Software) {
        emit message(QStringLiteral("\"%1\" can't be run as administrator (only programs can).").arg(it.name), LH::AttentionMessage);
        return false;
    }
    if (isPackagedTarget(it.target)) {
        emit message(QStringLiteral("\"%1\" wasn't started as administrator.").arg(it.name), LH::AttentionMessage);
        return false;
    }
    if (computeStatus(it) != LH::Normal) {
        emit message(QStringLiteral("\"%1\" can't be run as administrator (its file is missing or needs attention).").arg(it.name), LH::AttentionMessage);
        return false;
    }
#ifdef Q_OS_WIN
    const QString path = QDir::toNativeSeparators(it.target);
    const QString dir = QDir::toNativeSeparators(QFileInfo(it.target).absolutePath());
    // "runas" shows the UAC prompt; a result above 32 means Windows accepted it (declining the prompt is an error)
    const OwnDllDirectoryHidden hidden;
    const auto r = reinterpret_cast<quintptr>(ShellExecuteW(nullptr, L"runas", reinterpret_cast<LPCWSTR>(path.utf16()),
                                                            it.args.isEmpty() ? nullptr : reinterpret_cast<LPCWSTR>(it.args.utf16()),
                                                            reinterpret_cast<LPCWSTR>(dir.utf16()), SW_SHOWNORMAL));
    if (r <= 32) {
        emit message(QStringLiteral("\"%1\" wasn't started as administrator.").arg(it.name), LH::AttentionMessage);
        return false;
    }
    m_db.setLastOpened(id);
    changed();
    emit launchResult(id, LH::Launched, false);
    return true;
#else
    return false;
#endif
}

bool AppCore::launchWithArgs(const QString &id, const QString &args)
{
    const Item it = item(id);
    if (it.id.isEmpty() || it.category != LH::Software || isPackagedTarget(it.target) || computeStatus(it) != LH::Normal)
        return false;
    const bool ok = launchProgram(it.target, args);
    if (!ok) {
        emit message(QStringLiteral("Couldn't start \"%1\" with those arguments.").arg(it.name), LH::FailureMessage);
        emit launchResult(id, LH::LaunchFailed, false);
        return false;
    }
    m_db.setLastOpened(id);
    changed();
    emit launchResult(id, LH::Launched, false);
    return true;
}

void AppCore::copyPath(const QString &id)
{
    const Item it = item(id);
    if (it.id.isEmpty() || it.category == LH::Collection)
        return;
    QGuiApplication::clipboard()->setText(it.category == LH::Web || it.category == LH::VSCode ? it.target : QDir::toNativeSeparators(it.target));
    emit message(it.category == LH::Web || it.category == LH::VSCode ? QStringLiteral("Link copied.") : QStringLiteral("Path copied."));
}

QVariantList AppCore::quickSearch(const QString &query, int limit) const
{
    if (m_closed)
        return {};
    QString needle = query.trimmed();
    // "#" starts a filter. While the word is still being typed ("#", "#so") the answer is the list of filters
    // (categories, then tags) - not the items. Once a space follows, "#web github" = Web items matching "github"
    // and "#web " = all Web items; "#work" works the same for a tag.
    bool tagged = false;
    int cat = LH::AllCategories;
    QString tag;
    if (needle.startsWith(QLatin1Char('#'))) {
        tagged = true;
        struct Cat { const char *key, *alias, *hint; int cat; };
        static const Cat cats[] = {{"software", "apps", "Installed programs", LH::Software},
                                   {"documents", "docs", "Files", LH::Document},
                                   {"folders", "folder", "Folders", LH::Folder},
                                   {"entertainment", "media", "Music, video, games", LH::Entertainment},
                                   {"web", "links", "Websites and shortcuts", LH::Web},
                                   {"vscode", "code", "VS Code projects", LH::VSCode},
                                   {"collections", "workspaces", "Groups of items", LH::Collection}};
        // the trailing space matters: "#web" is still being typed, "#web " has picked the filter
        uint32_t picked = 0, needleStart = 0, needleLength = 0;
        const QString word = Rust::text([&](uint16_t *out, uint32_t capacity, uint32_t *count) { // native/src/filter.rs
            return dn_filter_parse(Rust::units(query), Rust::length(query), &picked, &needleStart, &needleLength, out,
                                   capacity, count);
        });
        const auto offered = [&](const QString &name, const QString &alias) {
            return dn_filter_offers(Rust::units(word), Rust::length(word), Rust::units(name), Rust::length(name),
                                    Rust::units(alias), Rust::length(alias)) == 1;
        };
        const QVariantList tagCounts = m_db.tagCounts(LH::AllCategories);

        if (!picked) { // still typing the filter word: offer the matching filters
            QVariantList out;
            for (const Cat &c : cats) {
                if (!offered(QLatin1String(c.key), QLatin1String(c.alias)))
                    continue;
                out.append(QVariantMap{
                    {"filter", true},
                    {"id", QString()},
                    {"name", QStringLiteral("#") + QLatin1String(c.key)},
                    {"subtitle", QStringLiteral("%1  ·  %2").arg(QLatin1String(c.hint)).arg(queryIds(LH::ModeCategory, c.cat, {}, {}, {}, true).size())},
                    {"token", QStringLiteral("#") + QLatin1String(c.key) + QLatin1Char(' ')},
                    {"category", c.cat},
                    {"categoryName", QStringLiteral("Category")},
                    {"iconName", QLatin1String(c.key)},
                });
            }
            for (const QVariant &v : tagCounts) {
                const QVariantMap m = v.toMap();
                const QString t = m.value("tag").toString();
                if (!offered(t, t))
                    continue;
                out.append(QVariantMap{
                    {"filter", true},
                    {"id", QString()},
                    {"name", QStringLiteral("#") + t},
                    {"subtitle", QStringLiteral("Tag  ·  %1 item(s)").arg(m.value("count").toInt())},
                    {"token", QStringLiteral("#") + t + QLatin1Char(' ')},
                    {"category", -1},
                    {"categoryName", QStringLiteral("Tag")},
                    {"iconName", QString()},
                });
            }
            return out.mid(0, limit);
        }

        needle = query.mid(needleStart, needleLength);
        QString names;
        std::vector<uint32_t> lengths;
        const auto add = [&](const QString &name) {
            names += name;
            lengths.push_back(Rust::length(name));
        };
        for (const Cat &c : cats) {
            add(QLatin1String(c.key));
            add(QLatin1String(c.alias));
        }
        for (const QVariant &v : tagCounts)
            add(v.toMap().value("tag").toString());
        int32_t chosen = -1;
        const int categories = int(std::size(cats));
        if (dn_filter_choose(Rust::units(word), Rust::length(word), uint32_t(categories), uint32_t(tagCounts.size()),
                             lengths.data(), Rust::units(names), Rust::length(names), &chosen) != DN_OK
            || chosen < 0)
            return {};
        if (chosen < categories)
            cat = cats[chosen].cat;
        else
            tag = tagCounts.at(chosen - categories).toMap().value("tag").toString();
    }
    QStringList ids;
    if (needle.isEmpty() && tagged) {
        ids = queryIds(LH::ModeCategory, cat, {}, {}, tag, true);
    } else if (needle.isEmpty()) {
        ids = queryIds(LH::ModeRecent, LH::AllCategories, {}, {});
        for (const QString &f : queryIds(LH::ModeFavorites, LH::AllCategories, {}, {}))
            if (!ids.contains(f))
                ids << f;
    } else {
        ids = queryIds(LH::ModeCategory, cat, needle, {}, tag);
        auto rank = [&](const Item &it) { // native/src/search.rs
            return dn_search_rank(Rust::units(it.name), Rust::length(it.name), Rust::units(needle),
                                  Rust::length(needle), it.favorite ? 1 : 0);
        };
        QHash<QString, int> score;
        for (const QString &id : ids)
            score.insert(id, rank(item(id)));
        std::stable_sort(ids.begin(), ids.end(), [&](const QString &a, const QString &b) { return score.value(a) < score.value(b); });
    }
    QVariantList out;
    QSet<QString> siteGroups; // filled once, and only when a collection is among the hits
    bool siteGroupsKnown = false;
    for (const QString &id : ids) {
        const Item it = item(id);
        if (it.id.isEmpty())
            continue;
        if (it.category == LH::Collection && !siteGroupsKnown) {
            siteGroups = m_sites->siteGroupIds();
            siteGroupsKnown = true;
        }
        if (siteGroups.contains(id))
            continue;
        out.append(QVariantMap{
            {"id", it.id},
            {"name", it.name},
            {"subtitle", subtitleFor(it)},
            {"category", int(it.category)},
            {"categoryName", it.category == LH::Collection ? QStringLiteral("Workspace") : Item::categoryLabel(it.category)},
            {"iconSource", QStringLiteral("image://item/%1?v=%2").arg(it.id).arg(m_iconVersion)},
        });
        if (out.size() >= limit)
            break;
    }
    return out;
}

void AppCore::showInFolder(const QString &id)
{
    const Item it = item(id);
    if (it.id.isEmpty() || it.category == LH::Web || it.category == LH::VSCode || it.category == LH::Collection)
        return;
#ifdef Q_OS_WIN
    const OwnDllDirectoryHidden hidden;
    QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(it.target)});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(it.target).absolutePath()));
#endif
}

// ---------------------------------------------------------------------------
// Drag & drop
// ---------------------------------------------------------------------------

QString AppCore::addDroppedItem(const QString &raw, int hintCategory, bool *isNew)
{
    *isNew = false;
    const QString s = raw.trimmed();
    if (s.isEmpty())
        return {};
    const QUrl url(s);
    LH::Category cat = LH::Web;
    QString norm;
    if (url.scheme() == "http" || url.scheme() == "https") {
        norm = Item::normalizedTarget(normalizeUrl(s));
    } else {
        const QString path = url.isLocalFile() ? url.toLocalFile() : s;
        const QFileInfo fi(path);
        // any type is welcome, but it must be a full path to something this user can open: a bare word in
        // dropped text must not match a file that happens to sit in Dockly's own working folder
        if (!fi.isAbsolute() || !(fi.isFile() || fi.isDir()) || !canRead(fi))
            return {};
        // a folder called "songs.mp3" is still a folder
        const QString ext = fi.isDir() && !fi.isShortcut() ? QString() : fi.suffix().toLower();
        cat = LH::Category(dn_drop_category(Rust::units(ext), Rust::length(ext), hintCategory));
        if (cat == LH::Document && fi.isDir() && !fi.isShortcut())
            cat = LH::Folder; // folders have a tab of their own
        norm = Item::normalizedTarget(QDir::toNativeSeparators(path));
    }
    *isNew = m_db.findByNorm(cat, norm).isEmpty();
    return addItem(cat, {}, url.isLocalFile() ? url.toLocalFile() : s); // an existing item comes back as itself
}

int AppCore::addDropped(const QStringList &dropped, int hintCategory, bool favorite)
{
    int added = 0, pinned = 0, known = 0, unusable = 0;
    QString lastAdded;
    // views are refreshed once for the whole drop: refreshing per file froze the interface on large drops
    auto batch = std::make_unique<QScopedValueRollback<bool>>(m_batching, true);
    for (const QString &raw : dropped) {
        bool isNew = false;
        const QString id = addDroppedItem(raw, hintCategory, &isNew);
        if (id.isEmpty()) {
            ++unusable;
            continue;
        }
        // dropped on the dock: it should show up there, even when the library already had it
        const bool pin = favorite && !item(id).favorite;
        if (pin)
            setFavorite(id, true);
        if (isNew) {
            ++added;
            lastAdded = id;
        } else if (pin) {
            ++pinned;
        } else {
            ++known;
        }
    }
    batch.reset();
    if (added || pinned)
        changed();
    QStringList parts;
    if (added == 1) {
        const Item it = item(lastAdded);
        parts << QStringLiteral("Added \"%1\" to %2.").arg(it.name, Item::categoryLabel(it.category));
    } else if (added) {
        parts << QStringLiteral("Added %1 items.").arg(added);
    }
    if (pinned)
        parts << QStringLiteral("Pinned %1 already in the library.").arg(pinned);
    if (known && !added && !pinned)
        parts << (favorite ? QStringLiteral("Already on the dock.") : QStringLiteral("Nothing new to add from that drop."));
    if (unusable)
        parts << QStringLiteral("Couldn't add %1: not a readable file, folder or web link.").arg(unusable);
    if (parts.isEmpty())
        parts << QStringLiteral("Nothing usable in that drop.");
    emit message(parts.join(QLatin1Char(' ')),
                 unusable || dropped.isEmpty() ? LH::AttentionMessage
                 : added || pinned             ? LH::SuccessMessage
                                               : LH::InfoMessage);
    return added;
}

int AppCore::addDroppedTo(const QString &collectionId, const QStringList &dropped)
{
    if (item(collectionId).category != LH::Collection)
        return 0;
    QStringList ids;
    {
        const QScopedValueRollback<bool> batch(m_batching, true);
        for (const QString &raw : dropped) {
            bool isNew = false;
            const QString id = addDroppedItem(raw, -1, &isNew);
            if (!id.isEmpty())
                ids << id;
        }
    }
    changed();
    addToCollection(collectionId, ids);
    emit message(ids.isEmpty() ? QStringLiteral("Nothing usable in that drop.")
                               : QStringLiteral("Put %1 item(s) into \"%2\".").arg(ids.size()).arg(item(collectionId).name),
                 ids.isEmpty() ? LH::AttentionMessage : LH::SuccessMessage);
    return ids.size();
}

void AppCore::moveMember(const QString &collectionId, const QString &itemId, int toRow)
{
    m_db.moveMember(collectionId, itemId, toRow);
    changed();
}

// ---------------------------------------------------------------------------
// Collections
// ---------------------------------------------------------------------------

QString AppCore::createCollection(const QString &name)
{
    return newCollection(name, true);
}

QString AppCore::createSiteGroup(const QString &name)
{
    return newCollection(name, false);
}

QString AppCore::newCollection(const QString &name, bool own)
{
    Item it;
    it.id = newId();
    it.category = LH::Collection;
    it.name = name.trimmed().isEmpty() ? QStringLiteral("New Collection") : name.trimmed();
    it.ownList = own;
    if (!m_db.insertItem(it))
        return {};
    changed();
    return it.id;
}

void AppCore::addToCollection(const QString &collectionId, const QStringList &itemIds)
{
    if (item(collectionId).category != LH::Collection)
        return;
    bool any = false;
    for (const QString &id : itemIds) {
        const Item it = item(id);
        if (it.id.isEmpty() || it.category == LH::Collection)
            continue;
        any = m_db.addMember(collectionId, id) || any;
    }
    if (any)
        changed();
}

void AppCore::removeFromCollection(const QString &collectionId, const QString &itemId)
{
    m_db.removeMember(collectionId, itemId);
    changed();
}

QVariantList AppCore::collectionsList() const { return m_closed ? QVariantList() : m_db.collections(); }

QVariantList AppCore::membershipRows() const { return m_closed ? QVariantList() : m_db.allMembers(); }

QStringList AppCore::placedItemIds() const { return m_closed ? QStringList() : m_db.placedItemIds(); }

QVariantList AppCore::addableItems(const QString &collectionId) const
{
    if (m_closed)
        return {};
    return m_db.addable(collectionId, 1000);
}

// ---------------------------------------------------------------------------
// Custom Deck tabs
// ---------------------------------------------------------------------------

QVariantList AppCore::deckTabs() const
{
    if (m_closed)
        return {};
    QVariantList tabs = m_db.deckTabs();
    for (int i = 0; i < tabs.size(); ++i) { // "cat": the category number that lists this tab (see DeckTabBase)
        QVariantMap t = tabs[i].toMap();
        t.insert("cat", LH::DeckTabBase + i);
        tabs[i] = t;
    }
    return tabs;
}

QString AppCore::createDeckTab(const QString &name, const QString &icon, int types)
{
    if (m_closed || name.trimmed().isEmpty())
        return {};
    const QString id = m_db.addDeckTab(name.trimmed(), icon, types);
    if (!id.isEmpty())
        changed();
    return id;
}

bool AppCore::updateDeckTab(const QString &id, const QString &name, const QString &icon, int types)
{
    if (m_closed || name.trimmed().isEmpty())
        return false;
    const bool ok = m_db.updateDeckTab(id, name.trimmed(), icon, types);
    if (ok)
        changed();
    return ok;
}

void AppCore::reorderDeckTabs(const QStringList &order)
{
    if (!m_closed && m_db.reorderDeckTabs(order))
        changed();
}

void AppCore::deleteDeckTab(const QString &id)
{
    if (m_closed)
        return;
    m_db.deleteDeckTab(id);
    changed();
}

// The built-in icon names for the Deck tab icon dropdown, sorted.
QStringList AppCore::iconNames() const
{
    QStringList names = IconPack::names();
    names.sort();
    return names;
}

// Own uploaded Deck tab icons (customicons/deckicon_*), newest last. Each is a file path that a tab
// can use as its icon, the same way a card keeps its custom picture.
QStringList AppCore::deckIconLibrary() const
{
    QStringList out;
    const QDir dir(m_dataDir + "/customicons");
    for (const QFileInfo &e : dir.entryInfoList({QStringLiteral("deckicon_*")}, QDir::Files, QDir::Time | QDir::Reversed))
        out << e.absoluteFilePath();
    return out;
}

// Copies an uploaded picture into Dockly's own customicons folder, the same place card icons live,
// and returns the stored path ("" when the file is not a readable image).
QString AppCore::importDeckIcon(const QString &imagePath)
{
    if (m_closed || !QImageReader(imagePath).canRead())
        return {};
    const QString dir = m_dataDir + "/customicons";
    QDir().mkpath(dir);
    const QString dest = QStringLiteral("%1/deckicon_%2.%3")
                             .arg(dir)
                             .arg(QDateTime::currentMSecsSinceEpoch())
                             .arg(QFileInfo(imagePath).suffix().toLower());
    return QFile::copy(imagePath, dest) ? dest : QString();
}

QVariantMap AppCore::placeItems(const QStringList &itemIds, const QString &tabId)
{
    int placed = 0, skipped = 0;
    if (!m_closed && !tabId.isEmpty()) {
        for (const QString &id : itemIds) {
            if (m_db.placeItem(id, tabId)) // one transaction per item: move or assign
                ++placed;
            else
                ++skipped;
        }
    }
    if (placed > 0)
        changed();
    return QVariantMap{{"placed", placed}, {"skipped", skipped}};
}

void AppCore::unplaceItem(const QString &itemId)
{
    if (m_closed)
        return;
    m_db.unplaceItem(itemId);
    changed();
}

QString AppCore::placementTab(const QString &itemId) const { return m_closed ? QString() : m_db.placementTab(itemId); }

QStringList AppCore::placedIn(const QString &tabId) const { return m_closed ? QStringList() : m_db.placedIn(tabId); }

bool AppCore::isPlaceable(const QString &itemId) const { return !m_closed && m_db.isPlaceable(itemId); }

QVariantList AppCore::placementCandidates() const { return m_closed ? QVariantList() : m_db.placementCandidates(); }

// ---------------------------------------------------------------------------
// Software catalog
// ---------------------------------------------------------------------------

void AppCore::refreshSoftware()
{
    if (m_scanning)
        return;
    m_scanning = true;
    emit scanningChanged();
    m_scanWatcher.setFuture(QtConcurrent::run(&scanInstalledSoftwareReport));
}

QVariantList AppCore::catalogSearch(const QString &search, int limit, int category) const
{
    if (m_closed)
        return {};
    // Browsers and software come from the same catalog and are split here: the Browsers picker gets only
    // known browser executables, the Software picker gets everything else.
    const bool wantBrowsers = category == LH::Browser;
    QVariantList out;
    for (const QVariant &v : m_db.catalog(search, 5000)) {
        if (out.size() >= limit)
            break;
        const QVariantMap row = v.toMap();
        const bool isBrowser = BrowserDiscovery::isKnownEntry(row.value("target").toString(), row.value("installDir").toString());
        if (isBrowser == wantBrowsers)
            out.append(v);
    }
    return out;
}

// ---------------------------------------------------------------------------
// Icons
// ---------------------------------------------------------------------------

QString AppCore::faviconPath(const QString &host) const
{
    QString safe = host;
    safe.replace(QRegularExpression("[^A-Za-z0-9._-]"), "_");
    return m_dataDir + "/icons/" + safe + ".png";
}

namespace {
// A lookup that ends empty (offline, slow site) is made again a little later.
constexpr int kFaviconRetryMs = 15000;
constexpr int kFaviconTries = 3;

} // namespace

// The largest picture in an icon file: an .ico usually holds several sizes, smallest first.
QImage AppCore::largestImage(QByteArray data)
{
    QBuffer buffer(&data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    if (reader.format() == "svg") { // drawn at its own tiny size unless asked otherwise
        const QSize s = reader.size();
        if (s.isValid())
            reader.setScaledSize(s.scaled(256, 256, Qt::KeepAspectRatio));
        return reader.read();
    }
    QImage best = reader.read();
    for (int i = 1; i < reader.imageCount() && reader.jumpToImage(i); ++i) {
        const QImage img = reader.read();
        if (img.width() > best.width() || (img.width() == best.width() && img.depth() > best.depth()))
            best = img;
    }
    return best;
}

void AppCore::requestFaviconFor(const Item &it)
{
    const QUrl url(it.target);
    if (it.category != LH::Web || !url.scheme().startsWith("http"))
        return;
    const QString path = faviconPath(url.host());
    // a small cached icon (from before larger icons were preferred) is fetched again
    if (!QFile::exists(path) || QImageReader(path).size().width() < 64)
        requestFavicon(url);
}

QList<QUrl> AppCore::faviconSites(const QUrl &target)
{
    QList<QUrl> out;
    if (target.host().isEmpty())
        return out;
    // Only a port other than the two web defaults is the card's own; 80 and 443 mean "no port".
    const int port = target.port();
    const bool customPort = port > 0 && port != 80 && port != 443;
    for (const char *scheme : {"https", "http"}) {
        QUrl site;
        site.setScheme(QLatin1String(scheme));
        site.setHost(target.host());
        if (customPort)
            site.setPort(port);
        site.setPath(QStringLiteral("/"));
        out << site;
    }
    return out;
}

void AppCore::prefetchFavicons()
{
    if (m_closed)
        return;
    const QStringList ids = queryIds(LH::ModeCategory, LH::Web, {}, {}, {});
    for (const QString &id : ids)
        requestFaviconFor(item(id));
}

// Looks up a site's real icon: the page's own <link rel="icon"> / apple-touch-icon first,
// then /favicon.ico. The result is cached on disk; until then (or if the site has none) the
// card shows a coloured letter tile.
void AppCore::requestFavicon(const QUrl &site)
{
    const QString host = site.host();
    if (host.isEmpty() || m_faviconRequested.contains(host))
        return;
    m_faviconRequested.insert(host);
    fetchFavicon(site, faviconSites(site), 0);
}

// Asks sites[index] for its page. A site that gives no answer at all is asked at the next address
// (the other scheme); only when every address is silent is the lookup tried again later.
void AppCore::fetchFavicon(const QUrl &site, const QList<QUrl> &sites, int index)
{
    const QUrl pageUrl = sites.at(index);
    httpGet(pageUrl, QStringLiteral("Dockly/%1").arg(version()), this, [this, site, sites, index, pageUrl](const HttpResult &page) {
        const QString host = site.host();
        if (page.status == 0 && index + 1 < sites.size()) {
            fetchFavicon(site, sites, index + 1);
            return;
        }
        // No answer at all (network down, connection dropped): ask for the page again rather than
        // settle for the small /favicon.ico. After the last try the usual addresses are still tried.
        if (page.status == 0) {
            qWarning("icon lookup: no answer from %s (Windows error %lu)", qPrintable(host), page.error);
            if (retryFavicon(site))
                return;
        }
        QList<QUrl> candidates;
        if (page.ok()) { // a page cut off by the size cap still has its <head>
            const QString html = QString::fromUtf8(page.body.left(256 * 1024));
            const QUrl base = page.url.isValid() ? page.url : pageUrl;
            static const QRegularExpression linkTag("<link\\b[^>]*>", QRegularExpression::CaseInsensitiveOption);
            // attribute values may be quoted either way, or not at all (minified pages)
            static const QRegularExpression relAttr("\\brel\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s\"'>]+))",
                                                    QRegularExpression::CaseInsensitiveOption);
            static const QRegularExpression hrefAttr("\\bhref\\s*=\\s*(?:\"([^\"]+)\"|'([^']+)'|([^\\s\"'>]+))",
                                                     QRegularExpression::CaseInsensitiveOption);
            QList<QUrl> touch, plain;
            auto it = linkTag.globalMatch(html);
            while (it.hasNext()) {
                const QString tag = it.next().captured(0);
                const auto rel = relAttr.match(tag);
                const auto href = hrefAttr.match(tag);
                if (!rel.hasMatch() || !href.hasMatch())
                    continue;
                const QString r = rel.captured(rel.lastCapturedIndex()).toLower();
                const QUrl u = base.resolved(QUrl(href.captured(href.lastCapturedIndex()).trimmed()));
                // web addresses only (never less secure than the page): a page must not make Dockly
                // open local or network files
                if (!u.isValid() || (u.scheme() != QLatin1String("https") && u.scheme() != base.scheme())
                    || (u.scheme() != QLatin1String("https") && u.scheme() != QLatin1String("http")))
                    continue;
                if (r.contains("apple-touch-icon"))
                    touch << u;
                else if (r.contains("icon") && !r.contains("mask-icon")) // mask-icon is a one-colour shape
                    plain << u;
            }
            candidates = touch + plain;
        }
        QUrl touch = pageUrl, ico = pageUrl; // same scheme and port as the address that answered
        touch.setPath(QStringLiteral("/apple-touch-icon.png"));
        ico.setPath(QStringLiteral("/favicon.ico"));
        candidates << touch << ico;
        tryIcon(site, candidates);
    });
}

// Looks the site up again a little later, up to kFaviconTries lookups in all. The host stays in
// m_faviconRequested until then, so repaints do not start a second one.
bool AppCore::retryFavicon(const QUrl &site)
{
    const QString host = site.host();
    if (++m_faviconFailures[host] >= kFaviconTries)
        return false;
    QTimer::singleShot(kFaviconRetryMs, this, [this, site] {
        m_faviconRequested.remove(site.host());
        requestFavicon(site);
    });
    return true;
}

// Tries the candidates in order and keeps the first one that is at least 64px, since a 16px or
// 32px favicon turns soft when it is scaled up to a card. If none is that large, the biggest one
// seen is kept.
void AppCore::tryIcon(const QUrl &site, const QList<QUrl> &candidates, const QImage &best)
{
    const QString host = site.host();
    if (candidates.isEmpty()) {
        if (!best.isNull())
            storeIcon(host, best);
        else
            retryFavicon(site);
        return; // without an icon the card keeps the letter tile
    }
    httpGet(candidates.first(), QStringLiteral("Dockly/%1").arg(version()), this,
            [this, site, candidates, best](const HttpResult &r) {
        QImage img;
        if (r.ok() && !r.truncated)
            img = largestImage(r.body);
        if (img.width() >= 64) {
            storeIcon(site.host(), img);
            return;
        }
        const bool bigger = !img.isNull() && (best.isNull() || img.width() > best.width());
        tryIcon(site, candidates.mid(1), bigger ? img : best);
    });
}

void AppCore::storeIcon(const QString &host, const QImage &img)
{
    // The compare-and-write touches the disk, so it runs on a worker with a copy of the picture (QImage
    // is safe to pass across threads). Only the cache eviction and the redraw run here, on the UI thread.
    const QString path = faviconPath(host);
    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, host] {
        const bool saved = watcher->result();
        watcher->deleteLater();
        if (!saved || m_closed)
            return; // a repeat lookup that brings nothing better changes nothing
        // Redraw only this site's cards: emptying the whole cache redrew every icon on the UI thread.
        const QStringList ids = m_db.queryIds(LH::ModeCategory, LH::Web, {}, {}, 0);
        for (const QString &id : ids) {
            const Item it = item(id);
            if (it.category == LH::Web && QUrl(it.target).host() == host)
                evictIcon(id, true);
        }
        ++m_iconVersion;
        emit iconsChanged();
    });
    watcher->setFuture(QtConcurrent::run([path, img] {
        // A repeat lookup that brings nothing better must not make every icon load again.
        const QImage old(path);
        if (!old.isNull() && (img.width() < old.width()
                              || img.convertToFormat(QImage::Format_ARGB32) == old.convertToFormat(QImage::Format_ARGB32)))
            return false;
        return img.save(path, "PNG");
    }));
}

// Stand-in icon for sites without a (fetched) icon: rounded tile in a colour derived from the
// site name, with its first letter.
QPixmap AppCore::letterTile(const QString &seed, const QString &label, int size) const
{
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    const uint h = qHash(seed.toLower(), 0x9e3779b9);
    const QColor base = QColor::fromHsl(int(h % 360), 150, 120);
    QLinearGradient g(0, 0, size, size);
    g.setColorAt(0, base.lighter(125));
    g.setColorAt(1, base.darker(115));
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawRoundedRect(QRectF(size * 0.06, size * 0.06, size * 0.88, size * 0.88), size * 0.24, size * 0.24);
    QString letter = label.trimmed();
    if (letter.startsWith(QLatin1String("www.")))
        letter.remove(0, 4);
    letter = letter.left(1).toUpper();
    QFont f(QStringLiteral("Segoe UI"));
    f.setBold(true);
    f.setPixelSize(int(size * 0.5));
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, letter);
    return pm;
}

namespace {
QString pixOwnerName(const QString &owner)
{
    return QString::fromLatin1(QCryptographicHash::hash(owner.toUtf8(), QCryptographicHash::Sha1).toHex());
}

// "<owner>|<size>" -> "<hash of owner>-<size>.png"
QString pixFileName(const QString &key)
{
    const qsizetype bar = key.lastIndexOf(QLatin1Char('|'));
    return pixOwnerName(key.left(bar)) + QLatin1Char('-') + key.mid(bar + 1) + QStringLiteral(".png");
}
} // namespace

QPixmap AppCore::cachedPixmap(const QString &key)
{
    if (const QPixmap *p = m_pixCache.object(key))
        return *p;
    QPixmap pm;
    if (!m_pixDir.isEmpty() && pm.load(m_pixDir + QLatin1Char('/') + pixFileName(key), "PNG")) {
        m_pixCache.insert(key, new QPixmap(pm), qMax(1, pm.width() * pm.height() * 4 / 1024));
        return pm;
    }
    return {};
}

void AppCore::storePixmap(const QString &key, const QPixmap &pm)
{
    if (pm.isNull())
        return;
    m_pixCache.insert(key, new QPixmap(pm), qMax(1, pm.width() * pm.height() * 4 / 1024));
    QString owner = key.left(key.lastIndexOf(QLatin1Char('|')));
    m_pixIndex.insert(owner, key);
    if (m_pixDir.isEmpty())
        return;
    // QPixmap is GUI-bound: convert here, write the PNG on a worker.
    const QString file = m_pixDir + QLatin1Char('/') + pixFileName(key);
    const QString dir = m_pixDir;
    QThreadPool::globalInstance()->start([dir, file, image = pm.toImage()] {
        QDir().mkpath(dir);
        image.save(file, "PNG");
    });
}

void AppCore::evictIcon(const QString &id, bool includeOriginal)
{
    QStringList owners{id};
    if (includeOriginal)
        owners << QStringLiteral("o:") + id;
    for (const QString &owner : std::as_const(owners)) {
        const QStringList keys = m_pixIndex.values(owner);
        for (const QString &key : keys)
            m_pixCache.remove(key);
        m_pixIndex.remove(owner);
        if (m_pixDir.isEmpty())
            continue;
        // the disk holds sizes from earlier runs too, which the index of this run knows nothing about
        QDir dir(m_pixDir);
        const QStringList files = dir.entryList({pixOwnerName(owner) + QStringLiteral("-*.png")}, QDir::Files);
        for (const QString &file : files) {
            m_pixCache.remove(owner + QLatin1Char('|') + file.section(QLatin1Char('-'), 1).chopped(4));
            dir.remove(file);
        }
    }
}

void AppCore::clearPixCache()
{
    m_pixIndex.clear();
    m_pixCache.clear();
    if (!m_pixDir.isEmpty())
        QDir(m_pixDir).removeRecursively();
}

QPixmap AppCore::pixmapForFile(const QString &path, int size)
{
    if (path.isEmpty() || size <= 0)
        return {};
    const QString key = QStringLiteral("file:") + path + QLatin1Char('|') + QString::number(size);
    if (const QPixmap c = cachedPixmap(key); !c.isNull())
        return c;
    QPixmap pm;
    if (isPackagedTarget(path))
        pm = QPixmap::fromImage(packagedAppIcon(path, size));
    else if (!onNetwork(path))
        pm = m_iconProvider.icon(QFileInfo(path)).pixmap(size);
    if (pm.isNull())
        pm = m_iconProvider.icon(QFileIconProvider::File).pixmap(size);
    storePixmap(key, pm);
    return pm;
}

QPixmap AppCore::pixmapFor(const QString &id, int size)
{
    const Item it = item(id);
    if (it.id.isEmpty() || size <= 0)
        return {};
    if (it.icon.isEmpty())
        return pixmapOriginal(id, size);
    const QString key = id + QLatin1Char('|') + QString::number(size);
    if (const QPixmap c = cachedPixmap(key); !c.isNull())
        return c;

    QPixmap pm;
    QImageReader reader(it.icon);
    reader.setAutoTransform(true);
    const QSize s = reader.size();
    if (s.isValid())
        reader.setScaledSize(s.scaled(size, size, Qt::KeepAspectRatio));
    const QImage img = reader.read();
    if (!img.isNull())
        pm = QPixmap::fromImage(img);
    else
        pm = pixmapOriginal(id, size); // custom file went missing or unreadable
    storePixmap(key, pm);
    return pm;
}

QPixmap AppCore::pixmapOriginal(const QString &id, int size)
{
    const Item it = item(id);
    if (it.id.isEmpty() || size <= 0)
        return {};
    const QString key = QStringLiteral("o:") + id + QLatin1Char('|') + QString::number(size);
    if (const QPixmap c = cachedPixmap(key); !c.isNull())
        return c;
    const QPixmap pm = originalPixmap(it, size);
    // the stand-in for a file that is gone must not outlive it: it may come back under the same path
    const bool standIn = it.category != LH::Web && it.category != LH::VSCode && it.category != LH::Collection && !isPackagedTarget(it.target)
                         && !onNetwork(it.target) && !QFileInfo::exists(it.target);
    if (!standIn)
        storePixmap(key, pm);
    return pm;
}

QPixmap AppCore::pixmapForNew(int category, const QString &target, const QString &name, int size)
{
    Item it;
    it.category = LH::Category(category);
    it.name = name;
    it.target = it.category == LH::Web ? normalizeUrl(target)
                : it.category == LH::VSCode ? vsCodeLink(target)
                                            : QDir::toNativeSeparators(target.trimmed());
    if (size <= 0 || (it.target.isEmpty() && it.category != LH::Collection))
        return {};
    return originalPixmap(it, size);
}

QPixmap AppCore::originalPixmap(const Item &it, int size)
{
    QPixmap pm;
    switch (it.category) {
    case LH::Web: {
        const QString host = QUrl(it.target).host();
        const QString path = faviconPath(host);
        const bool cached = QFile::exists(path);
        if (cached)
            pm = QPixmap(path).scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        requestFaviconFor(it);
        if (pm.isNull())
            pm = letterTile(QUrl(it.target).host(), it.name, size);
        break;
    }
    case LH::VSCode: {
        const QString exe = vsCodeExe();
        if (!exe.isEmpty())
            pm = m_iconProvider.icon(QFileInfo(exe)).pixmap(size);
        if (pm.isNull())
            pm = letterTile(it.name, it.name, size);
        break;
    }
    case LH::Collection:
        pm = docklyFolder(size);
        break;
    default: {
        // the network check comes first: reading desktop.ini on a dead share would hang
        if (it.category == LH::Folder && (onNetwork(it.target) || !hasOwnFolderIcon(it.target)))
            return docklyFolder(size);
        if (onNetwork(it.target)) // the shell icon would have to read the share
            return m_iconProvider.icon(QFileIconProvider::File).pixmap(size);
        const QFileInfo fi(it.target);
        static const QSet<QString> thumbs = {"png", "jpg", "jpeg", "bmp", "gif", "webp"};
        if (it.category == LH::Entertainment && fi.exists() && thumbs.contains(fi.suffix().toLower())) {
            QImageReader reader(it.target);
            reader.setAutoTransform(true);
            const QSize s = reader.size();
            if (s.isValid())
                reader.setScaledSize(s.scaled(size, size, Qt::KeepAspectRatio));
            const QImage img = reader.read();
            if (!img.isNull())
                pm = QPixmap::fromImage(img);
        }
        if (pm.isNull() && (it.category == LH::Software || it.category == LH::Browser) && isPackagedTarget(it.target))
            pm = QPixmap::fromImage(packagedAppIcon(it.target, size));
        if (pm.isNull()) {
            pm = m_iconProvider.icon(fi).pixmap(size);
            if (pm.isNull())
                pm = m_iconProvider.icon(QFileIconProvider::File).pixmap(size);
        }
        break;
    }
    }
    return pm;
}

// ---------------------------------------------------------------------------
// Settings & data actions
// ---------------------------------------------------------------------------

void AppCore::applyStartWithWindows()
{
#ifdef Q_OS_WIN
    // a separate profile (LH_DATA_DIR: tests, portable use) does not own the user's autostart entry
    if (!qEnvironmentVariableIsEmpty("LH_DATA_DIR"))
        return;
    QSettings run(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    const QString name = QStringLiteral("Dockly");
    run.remove(QStringLiteral("LauncherHub")); // entry written by pre-rename builds
    if (m_settings->boolean("startWithWindows"))
        run.setValue(name, QStringLiteral("\"%1\" --minimized")
                               .arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
    else
        run.remove(name);
#endif
}

namespace {
constexpr qint64 kMaxBackupIcon = 4 * 1024 * 1024;
}

// {item id: {type, data}} for every card whose custom picture is Dockly's own copy.
QJsonObject AppCore::iconsOf(const QJsonObject &data) const
{
    QJsonObject out;
    const QString own = QDir::cleanPath(QFileInfo(m_dataDir + "/customicons").absoluteFilePath()) + '/';
    for (const QJsonValue &v : data["items"].toArray()) {
        const QString path = v.toObject()["icon"].toString();
        if (path.isEmpty() || !QDir::cleanPath(QFileInfo(path).absoluteFilePath()).startsWith(own, Qt::CaseInsensitive))
            continue;
        QFile f(path);
        if (f.size() > kMaxBackupIcon || !f.open(QIODevice::ReadOnly))
            continue;
        out[v.toObject()["id"].toString()] = QJsonObject{{"type", QFileInfo(path).suffix().toLower()},
                                                         {"data", QString::fromLatin1(f.readAll().toBase64())}};
    }
    return out;
}

// Writes the pictures stored in a backup into customicons and points the cards at them.
void AppCore::unpackIcons(const QJsonObject &icons, QJsonObject *data) const
{
    static const QRegularExpression plainId(QStringLiteral("^[A-Za-z0-9_{}-]{1,64}$"));
    static const QRegularExpression plainType(QStringLiteral("^[a-z0-9]{1,5}$"));
    const QString dir = m_dataDir + "/customicons";
    QJsonArray items = (*data)["items"].toArray();
    for (int i = 0; i < items.size(); ++i) {
        QJsonObject item = items[i].toObject();
        const QString id = item["id"].toString();
        const QJsonObject icon = icons[id].toObject();
        const QString type = icon["type"].toString();
        if (icon.isEmpty() || !plainId.match(id).hasMatch() || !plainType.match(type).hasMatch())
            continue;
        const QByteArray bytes = QByteArray::fromBase64(icon["data"].toString().toLatin1());
        if (bytes.isEmpty() || bytes.size() > kMaxBackupIcon)
            continue;
        QDir().mkpath(dir);
        // a new name each time: an existing picture is never written over
        const QString dest = QStringLiteral("%1/%2_%3r.%4").arg(dir, id).arg(QDateTime::currentMSecsSinceEpoch()).arg(type);
        QSaveFile f(dest);
        if (f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit()) {
            item["icon"] = dest;
            items[i] = item;
        }
    }
    (*data)["items"] = items;
}

// Program cards of a backup that start with extra arguments: shown to the user before a restore,
// because a card can look like one program and run something else.
QStringList AppCore::restoreWarnings(const QString &path) const
{
    QStringList out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return out;
    const QJsonObject data = QJsonDocument::fromJson(f.readAll()).object()["data"].toObject();
    for (const QJsonValue &v : data["items"].toArray()) {
        const QJsonObject o = v.toObject();
        const QString args = o["args"].toString().simplified();
        if (!args.isEmpty() && o["category"].toString() == Item::categoryKey(LH::Software))
            out << QStringLiteral("%1:  %2 %3").arg(o["name"].toString(), o["target"].toString(), args);
    }
    return out;
}

QString AppCore::defaultBackupPath() const
{
    return m_dataDir + "/backups/Dockly-"
           + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + ".json";
}

bool AppCore::backupTo(const QString &path)
{
    if (!m_db.isOpen()) { // otherwise an empty "backup" would be written and reported as saved
        emit message(QStringLiteral("No backup written: the library database could not be opened."), LH::FailureMessage);
        return false;
    }
    QJsonObject o;
    o["app"] = QStringLiteral("Dockly");
    o["version"] = kBackupFormatVersion;
    o["settings"] = m_settings->toJson();
    o["data"] = m_db.exportAll();
    o["icons"] = iconsOf(o["data"].toObject());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        emit message(QStringLiteral("Couldn't write the backup file."), LH::FailureMessage);
        return false;
    }
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        emit message(QStringLiteral("Couldn't write the backup file."), LH::FailureMessage);
        return false;
    }
    emit message(QStringLiteral("Backup saved to %1").arg(QDir::toNativeSeparators(path)), LH::SuccessMessage);
    return true;
}

bool AppCore::restoreFrom(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        emit message(QStringLiteral("Couldn't open the backup file."), LH::FailureMessage);
        return false;
    }
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    const QString appTag = o["app"].toString();
    // Backups made before the rename carry the old "LauncherHub" tag.
    if ((appTag != QLatin1String("Dockly") && appTag != QLatin1String("LauncherHub"))
        || !o["data"].toObject()["items"].isArray()) { // without an item list there is nothing to restore from
        emit message(QStringLiteral("That file isn't a Dockly backup."), LH::FailureMessage);
        return false;
    }
    if (o["version"].toInt() > kBackupFormatVersion) {
        emit message(QStringLiteral("That backup was made by a newer Dockly and can't be restored here."), LH::FailureMessage);
        return false;
    }
    // Older (v1) backups flagged detected programs as autoDetected: keep those out of the cards.
    QJsonObject data = o["data"].toObject();
    QJsonArray keep;
    for (const QJsonValue &v : data["items"].toArray()) {
        const QJsonObject io = v.toObject();
        if (!(io["autoDetected"].toBool() && !io["favorite"].toBool()))
            keep.append(io);
    }
    data["items"] = keep;
    // the library about to be replaced is kept, so a wrong file can be undone
    QDir().mkpath(m_dataDir + "/backups");
    QSaveFile safety(m_dataDir + "/backups/before-restore-"
                     + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz") + ".json");
    const QJsonObject current{{"app", QStringLiteral("Dockly")}, {"version", kBackupFormatVersion},
                              {"settings", m_settings->toJson()}, {"data", m_db.exportAll()}};
    QJsonObject whole = current;
    whole["icons"] = iconsOf(current["data"].toObject());
    if (!safety.open(QIODevice::WriteOnly) || safety.write(QJsonDocument(whole).toJson()) < 0 || !safety.commit()) {
        emit message(QStringLiteral("Restore stopped: the current data could not be saved first."), LH::FailureMessage);
        return false;
    }
    unpackIcons(o["icons"].toObject(), &data);
    if (!m_db.importAll(data)) {
        emit message(QStringLiteral("Restore failed; your data was left unchanged."), LH::FailureMessage);
        return false;
    }
    // A backup file may come from someone else: settings that decide what runs or what may reach this
    // PC keep their current values.
    QJsonObject incoming = o["settings"].toObject();
    const QJsonObject mine = m_settings->toJson();
    for (const char *key : {"startWithWindows", "startupWorkspace", "defaultBrowser", "bridgeEnabled", "bridgePort",
                            "startupManagement", "guardEnabled", "explorerMenu", "dailyCollection", "dailyHotkey"})
        incoming[QLatin1String(key)] = mine.value(QLatin1String(key));
    if (o["settings"].isObject())
        m_settings->fromJson(incoming);
    select({});
    clearPixCache();
    ++m_iconVersion;
    emit iconsChanged();
    changed();
    saveNow();
    checkItems();
    emit message(QStringLiteral("Data restored from backup. Startup, browser and connector settings were left as they were."), LH::SuccessMessage);
    return true;
}

void AppCore::resetSettings()
{
    m_settings->resetToDefaults();
    saveNow();
    emit message(QStringLiteral("Settings restored to defaults."));
}

void AppCore::openBackupFolder()
{
    QDir().mkpath(m_dataDir + "/backups");
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_dataDir + "/backups"));
}

void AppCore::applyPerfSettings()
{
    m_perf->setManual(m_settings->boolean("liteMode"));
    m_perf->configure(m_settings->boolean("liteAuto"), m_settings->integer("liteCpu"),
                      m_settings->integer("liteGpu"), m_settings->integer("liteRam"));
}

// Lite mode only ever lightens Dockly itself: it never closes or slows other programs.
void AppCore::applyLite()
{
    const bool on = m_perf->lite();
    m_running->setPollInterval(on ? 10000 : 2000);   // which programs are open: look less often
    if (on)
        m_checkTimer.stop();                         // no periodic disk checks for missing items
    else if (!m_closed)
        m_checkTimer.start();
#ifdef Q_OS_WIN
    SetPriorityClass(GetCurrentProcess(), on ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
#endif
    if (on)
        trimMemory();                                // drop caches now, they refill with the smaller icons
    ++m_iconVersion;                                 // icons are re-requested at the new size
    emit iconsChanged();
}

void AppCore::applyIdleTrim()
{
    const int secs = m_settings->integer("memoryIdleTrim");
    if (secs <= 0) {
        m_trimTimer.stop();
        return;
    }
    m_trimTimer.setInterval(qMax(5, secs) * 1000);
    m_trimTimer.start();
}

bool AppCore::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::MouseMove:
    case QEvent::MouseButtonPress:
    case QEvent::KeyPress:
    case QEvent::Wheel:
    case QEvent::TouchBegin: {
        // restart at most once a second: cheap enough for every mouse move
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - m_lastInput > 1000 && m_trimTimer.interval() > 0 && m_settings->integer("memoryIdleTrim") > 0) {
            m_lastInput = now;
            m_trimTimer.start();
        }
        break;
    }
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void AppCore::trimMemory()
{
    if (m_closed)
        return;
    m_cache.clear();
    m_pixCache.clear(); // RAM tier only; the PNGs stay on disk and reload on demand
    QPixmapCache::clear();
    emit memoryTrimmed(); // QML unloads idle pages; the engine sweeps itself (app_main)
#ifdef Q_OS_WIN
    // let the unloaded objects actually be deleted first, then give the freed pages back
    QTimer::singleShot(700, this, [] {
        _heapmin();
        EmptyWorkingSet(GetCurrentProcess()); // pages return from the standby list when touched
    });
#endif
}

double AppCore::memoryUsageMB() const
{
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&pmc), sizeof(pmc)))
        return double(pmc.PrivateUsage) / (1024.0 * 1024.0);
#endif
    return 0;
}

void AppCore::clearCache()
{
    QDir icons(m_dataDir + "/icons");
    const QStringList files = icons.entryList(QDir::Files);
    for (const QString &f : files)
        icons.remove(f);
    clearPixCache();
    m_cache.clear();
    m_faviconRequested.clear();
    m_faviconFailures.clear();
    ++m_iconVersion;
    emit iconsChanged();
    emit message(QStringLiteral("Cache cleared (%1 file(s)).").arg(files.size()));
}

QString AppCore::checkForUpdates() const
{
    return QStringLiteral("You're running Dockly %1.\nNo update server is configured for this build.")
        .arg(version());
}

QString AppCore::aboutText() const
{
    return QStringLiteral("Dockly %1\nA launcher / hub / shortcut plate built with C++ and Qt %2.\n\n"
                          "Robin Gupta Studios (RGS™)\nAuthor: Robin Gupta\n"
                          "Copyright © Robin Gupta\n\n"
                          "Data folder:\n%3")
        .arg(version(), QString::fromLatin1(qVersion()), QDir::toNativeSeparators(m_dataDir));
}

// ---------------------------------------------------------------------------
// Native dialogs
// ---------------------------------------------------------------------------

QString AppCore::fileFilter(int category) const
{
    switch (category) {
    case LH::Software:
        return QStringLiteral("Programs (*.exe *.lnk *.bat *.cmd);;All files (*.*)");
    case LH::Document:
        // a document card can point at any file, so nothing is hidden unless the user asks for it
        return QStringLiteral("All files (*.*);;Documents (*.pdf *.doc *.docx *.xls *.xlsx *.ppt *.pptx *.txt *.md *.rtf *.csv *.odt)");
    case LH::Entertainment:
        return QStringLiteral("Media (*.mp4 *.mkv *.avi *.mov *.webm *.mp3 *.wav *.flac *.png *.jpg *.jpeg *.gif *.bmp *.webp);;All files (*.*)");
    default:
        return QStringLiteral("All files (*.*)");
    }
}

QStringList AppCore::pickFiles(const QString &title, const QString &filter, bool multiple)
{
    if (multiple)
        return QFileDialog::getOpenFileNames(nullptr, title, {}, filter);
    const QString f = QFileDialog::getOpenFileName(nullptr, title, {}, filter);
    return f.isEmpty() ? QStringList() : QStringList{f};
}

QString AppCore::pickFolder(const QString &title)
{
    return QFileDialog::getExistingDirectory(nullptr, title);
}

QString AppCore::pickSaveFile(const QString &title, const QString &path, const QString &filter)
{
    return QFileDialog::getSaveFileName(nullptr, title, path, filter);
}

QString AppCore::pickColor(const QString &initial)
{
    const QColor c = QColorDialog::getColor(QColor(initial), nullptr, QStringLiteral("Accent colour"));
    return c.isValid() ? c.name() : QString();
}
