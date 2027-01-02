#pragma once

#include "appsettings.h"
#include "connectors.h"
#include "database.h"
#include "gamepad.h"
#include "guardstartup.h"
#include "item.h"
#include "perfmonitor.h"
#include "procinspect.h"
#include "runningapps.h"
#include "sites.h"
#include "softwarescanner.h"
#include "theme.h"
#include "webcleanup.h"

#include <QCache>
#include <array>
#include <atomic>
#include <QFileIconProvider>
#include <QFutureWatcher>
#include <memory>
#include <QHash>
#include <QMultiHash>
#include <QIcon>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>


// Owns settings, the SQLite databases, launching and validation.
// The QML interface talks to this class and ItemModel. Only a small row cache lives in
// RAM; everything else is queried from SQLite on demand.
class AppCore : public QObject
{
    Q_OBJECT
    Q_PROPERTY(AppSettings *settings READ settings CONSTANT)
    Q_PROPERTY(Theme *theme READ theme CONSTANT)
    Q_PROPERTY(int iconVersion READ iconVersion NOTIFY iconsChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString selectedId READ selectedId NOTIFY selectionChanged)
    Q_PROPERTY(int catalogCount READ catalogCount NOTIFY catalogChanged)
    Q_PROPERTY(Connectors *connectors READ connectors CONSTANT)
    Q_PROPERTY(Sites *sites READ sites CONSTANT)
    Q_PROPERTY(WebCleanup *webCleanup READ webCleanup CONSTANT)
    Q_PROPERTY(RunningApps *running READ running CONSTANT)
    Q_PROPERTY(Gamepad *gamepad READ gamepad CONSTANT)
    Q_PROPERTY(PerfMonitor *perf READ perf CONSTANT)
    Q_PROPERTY(bool reducedMotion READ reducedMotion NOTIFY reducedMotionChanged) // Windows "Animation effects" is off
    Q_PROPERTY(QString launcherShortcut READ launcherShortcut NOTIFY shortcutsChanged)
    Q_PROPERTY(QVariantMap shortcutChecks READ shortcutChecks NOTIFY shortcutChecksChanged) // settings key -> conflict message

public:
    static AppCore *instance();
    static QIcon appIcon();
    static QImage largestImage(QByteArray data); // the biggest picture in an image file (.ico holds several)
    // Root addresses to look a site's icon up at, most likely first: https, then http, each with the
    // card's port when it has a non-default one. Empty when the target has no host.
    static QList<QUrl> faviconSites(const QUrl &target);

    // Loads settings, opens the databases (creating them on first run), starts background checks.
    void init();

    AppSettings *settings() const { return m_settings; }
    Theme *theme() const { return m_theme; }
    Connectors *connectors() const { return m_connectors; }
    Sites *sites() const { return m_sites; }
    WebCleanup *webCleanup() const { return m_webCleanup; }
    // web cards for the link check: [{id, name, url, collections: [names], favorite}]
    QVariantList webLinksForCheck() const;
    // true when id is a web card; *target receives its address
    bool webLinkTarget(const QString &id, QString *target) const;
    RunningApps *running() const { return m_running; }
    Gamepad *gamepad() const { return m_gamepad; }
    PerfMonitor *perf() const { return m_perf; }
    bool lite() const { return m_perf->lite(); }
    bool reducedMotion() const { return m_reducedMotion; }
    void refreshReducedMotion(); // app_main calls it when Windows reports a settings change
    // new web shortcuts are filed into their site's group; importers that pick their own group switch it off
    void setAutoFile(bool on) { m_autoFile = on; }
    bool autoFile() const { return m_autoFile; }
    QString findWeb(const QString &url) const; // id of an existing web shortcut for this link, or empty
    int iconVersion() const { return m_iconVersion; }
    bool scanning() const { return m_scanning; }
    QString version() const;
    QString selectedId() const { return m_selectedId; }
    // The system-wide shortcuts that are really registered, for menu labels (empty = none).
    // app_main, which owns the hotkeys, reports them after every (re)registration.
    QString launcherShortcut() const { return m_launcherShortcut; }
    QVariantMap shortcutChecks() const { return m_shortcutChecks; }
    // Checks the shortcut stored under `key` ("launcherHotkey" or "dockHotkey") for conflicts (hotkey_guard,
    // local check only). Advisory: the setting is not changed. Result -> shortcutChecks[key].
    Q_INVOKABLE void checkShortcut(const QString &key);
    QString dockShortcut() const { return m_dockShortcut; }
    void setActiveShortcuts(const QString &launcher, const QString &dock)
    {
        if (launcher == m_launcherShortcut && dock == m_dockShortcut)
            return;
        m_launcherShortcut = launcher;
        m_dockShortcut = dock;
        emit shortcutsChanged();
    }
    int catalogCount() const { return m_closed ? 0 : m_db.catalogCount(); }

    // Row access (cached). Returns an Item with an empty id when it does not exist.
    Item item(const QString &id) const;
    bool exists(const QString &id) const { return !item(id).id.isEmpty(); }
    // hidePlaced: UI listings leave out items placed in a custom Deck tab (internal callers keep all items)
    QStringList queryIds(int mode, int category, const QString &search, const QString &collectionId,
                         const QString &tag = {}, bool hidePlaced = false) const;
    QString subtitleFor(const Item &it) const;
    QPixmap pixmapFor(const QString &id, int size);          // what the card shows (custom icon if set)
    QPixmap pixmapOriginal(const QString &id, int size);     // the automatic icon, ignoring any custom one
    QPixmap pixmapForNew(int category, const QString &target, const QString &name, int size); // add dialog preview
    QPixmap pixmapForFile(const QString &path, int size); // shell icon of any file (catalog entries)

    // --- item management -------------------------------------------------
    Q_INVOKABLE QString addItem(int category, const QString &name, const QString &target);
    Q_INVOKABLE QStringList addFiles(int category, const QStringList &paths);
    Q_INVOKABLE bool setItemIcon(const QString &id, const QString &imagePath); // copies the image in
    Q_INVOKABLE void clearItemIcon(const QString &id);                         // back to the automatic icon
    Q_INVOKABLE QString imageFilter() const;                                   // every readable image type
    Q_INVOKABLE bool updateItem(const QString &id, const QString &name, const QString &target);
    Q_INVOKABLE bool autoRelocate(const QString &id); // searches off the UI thread; true = started, outcome comes via relocateFinished
    Q_INVOKABLE bool relocateTo(const QString &id, const QString &path); // points the card at path and says so
    Q_INVOKABLE void removeItem(const QString &id);
    Q_INVOKABLE void setFavorite(const QString &id, bool favorite);
    // Tags: free labels on any item ("work", "client-a"). Text is split on commas / spaces; a leading # is ignored.
    Q_INVOKABLE void setItemTags(const QString &id, const QString &tagsText);
    Q_INVOKABLE QVariantList tagList(int category = -1) const; // [{tag, count}], most used first
    // Background Process Guard switch of a program card (default on). Stage 1 only stores the choice; nothing is enforced yet.
    Q_INVOKABLE void setGuard(const QString &id, bool on);
    Q_INVOKABLE QVariantMap itemInfo(const QString &id) const; // includes guard (bool) and guardState: none | off | notEnforced
    // Stage 2, read-only: finds the running processes that belong to a program card and classifies them. Async; the
    // result arrives in processInspection(id, result). Never terminates or changes anything.
    Q_INVOKABLE void inspectProcesses(const QString &id);

    // ---- Background Process Guard, Stages 3.2-3.4 / 3.6 (appcore_guard.cpp) ----
    // Nothing runs in the background: enforcement happens only when the user presses a button, on the most
    // recent inspection, and every process is re-verified (pid + creation time + exe) right before acting.
    Q_INVOKABLE QVariantMap guardInfo(const QString &id);
    Q_INVOKABLE void guardSetAllowed(const QString &id, const QString &exePath, const QString &mode, bool on); // mode: closed | open-lower | open-force
    Q_INVOKABLE void guardSetClosedPolicy(const QString &id, int graceMs, bool allowForce);
    Q_INVOKABLE void guardSetOpenPolicy(const QString &id, bool enabled, bool forceAcknowledged);
    Q_INVOKABLE void guardRunClosed(const QString &id);   // user-triggered closed-app enforcement
    Q_INVOKABLE void guardRunOpen(const QString &id);     // user-triggered open-app soft controls
    Q_INVOKABLE QStringList guardRecover();               // crash recovery: planned startup rows + pending soft controls
    Q_INVOKABLE QVariantList startupRows();
    Q_INVOKABLE QVariantMap startupDisable(int source, const QString &name);
    Q_INVOKABLE QVariantMap startupRestore(double entryId);
    Q_INVOKABLE QVariantList startupRestoreAll();
    Q_INVOKABLE QVariantList startupLedger();
    Q_INVOKABLE QStringList startupCheck();
    Q_INVOKABLE void select(const QString &id);

    // --- launching -------------------------------------------------------
    Q_INVOKABLE int launch(const QString &id); // returns LH::LaunchResult; an open program is brought forward (setting focusRunning)
    Q_INVOKABLE int launchNew(const QString &id); // always starts a fresh instance of a program
    Q_INVOKABLE int launchAll(const QString &collectionId);
    Q_INVOKABLE void showInFolder(const QString &id);
    // quick actions on one item
    Q_INVOKABLE bool launchAsAdmin(const QString &id);                      // programs only (UAC prompt)
    Q_INVOKABLE bool launchWithArgs(const QString &id, const QString &args); // programs only, one-off arguments
    Q_INVOKABLE void copyPath(const QString &id);                           // path or URL to the clipboard

    // --- quick launcher -----------------------------------------------------
    // Best matches first (name prefix, word prefix, name contains, path contains; favourites win ties).
    // An empty query lists recents, then favourites. Each row: {id, name, subtitle, category, categoryName, iconSource}.
    // "#" alone, or "#so" (no space yet), lists the filters instead of items: categories, then tags. Those rows have
    // filter = true and a `token` ("#software ") to put in the box; "#software " then lists that category's items.
    Q_INVOKABLE QVariantList quickSearch(const QString &query, int limit = 8) const;
    Q_INVOKABLE void showLauncher() { emit launcherRequested(); } // for menus, buttons and the tray (no shortcut needed)
    Q_INVOKABLE QVariantList browserCards() const; // Browser cards the user added: [{id, name, target, browserType}]

    // --- drag & drop ------------------------------------------------------
    // Files, folders or URLs (as paths or url strings) dropped on the window; each goes to the
    // matching hub. hintCategory is used for files with an unknown type (-1 = documents).
    Q_INVOKABLE int addDropped(const QStringList &items, int hintCategory = -1, bool favorite = false);
    Q_INVOKABLE void moveMember(const QString &collectionId, const QString &itemId, int toRow);
    // Same, but everything dropped is also put into that collection (even when it was already in the library).
    Q_INVOKABLE int addDroppedTo(const QString &collectionId, const QStringList &items);

    // --- collections -----------------------------------------------------
    Q_INVOKABLE QString createCollection(const QString &name);
    Q_INVOKABLE void addToCollection(const QString &collectionId, const QStringList &itemIds);
    Q_INVOKABLE void removeFromCollection(const QString &collectionId, const QString &itemId);
    Q_INVOKABLE QVariantList collectionsList() const;
    QVariantList membershipRows() const; // every collection member at once, for Sites: [{collection, id, name, target}]
    QStringList placedItemIds() const;   // every id placed in a Deck tab
    Q_INVOKABLE QVariantList addableItems(const QString &collectionId) const;
    // custom Deck tabs: placements only; the resources themselves are never changed, copied or deleted
    Q_INVOKABLE QVariantList deckTabs() const;                                       // [{id,name,icon,pos,types}]
    Q_INVOKABLE QString createDeckTab(const QString &name, const QString &icon, int types);
    Q_INVOKABLE bool updateDeckTab(const QString &id, const QString &name, const QString &icon, int types);
    Q_INVOKABLE void reorderDeckTabs(const QStringList &order);
    Q_INVOKABLE void deleteDeckTab(const QString &id);                               // resources return to their categories
    Q_INVOKABLE QStringList iconNames() const;                                       // built-in icon names, sorted
    Q_INVOKABLE QStringList deckIconLibrary() const;                                 // uploaded Deck tab icon files
    Q_INVOKABLE QString importDeckIcon(const QString &imagePath);                    // copies an upload into customicons
    Q_INVOKABLE QVariantMap placeItems(const QStringList &itemIds, const QString &tabId); // {placed, skipped}
    Q_INVOKABLE void unplaceItem(const QString &itemId);
    Q_INVOKABLE QString placementTab(const QString &itemId) const;                    // tab id or ""
    Q_INVOKABLE QStringList placedIn(const QString &tabId) const;                     // item ids in tab order
    Q_INVOKABLE bool isPlaceable(const QString &itemId) const;                        // site-grouped links only if their site allows it
    Q_INVOKABLE QVariantList placementCandidates() const;                             // picker rows, see Database

    // --- software catalog (hidden backend; never shown unless the user picks) ---
    Q_INVOKABLE void refreshSoftware();                               // on-demand Start Menu scan
    // category = LH::Browser keeps only catalog entries whose exe is a known browser.
    Q_INVOKABLE QVariantList catalogSearch(const QString &search, int limit = 200, int category = LH::Software) const;
    // [{name, target}] added as cards of `category` (Software or Browser), returns added
    Q_INVOKABLE int addSoftware(const QVariantList &entries, int category = LH::Software);

    // --- validation --------------------------------------------------------
    Q_INVOKABLE void checkItems();

    // --- data & settings actions ----------------------------------------
    Q_INVOKABLE QString defaultBackupPath() const;
    Q_INVOKABLE bool backupTo(const QString &path);
    Q_INVOKABLE bool restoreFrom(const QString &path);
    Q_INVOKABLE void resetSettings();
    Q_INVOKABLE void openBackupFolder();
    Q_INVOKABLE void clearCache();
    Q_INVOKABLE void trimMemory();          // drop every rebuildable cache and hand free pages back to Windows
    Q_INVOKABLE double memoryUsageMB() const; // private bytes of this process, in MB
    Q_INVOKABLE QString checkForUpdates() const;
    Q_INVOKABLE QString aboutText() const;
    Q_INVOKABLE QString dataFolder() const { return m_dataDir; }
    Q_INVOKABLE QStringList restoreWarnings(const QString &path) const;
    bool databaseOk() const { return m_db.isOpen(); }

    // --- native dialogs (used by QML)
    Q_INVOKABLE QString fileFilter(int category) const;
    Q_INVOKABLE QStringList pickFiles(const QString &title, const QString &filter, bool multiple);
    Q_INVOKABLE QString pickFolder(const QString &title); // empty when cancelled
    Q_INVOKABLE QString pickSaveFile(const QString &title, const QString &path, const QString &filter);
    Q_INVOKABLE QString pickColor(const QString &initial);

    static LH::Status computeStatus(const Item &it);
    void notifyItemsChanged() { changed(); } // for Sites: a rule removal changes what the collections are
    QString createSiteGroup(const QString &name);       // a collection Dockly manages for a site
    static LH::Status quickStatus(const Item &it);      // never waits on a network share
    static bool isNetworkTarget(const QString &target); // UNC path or mapped network drive

public slots:
    void saveNow();

signals:
    void processInspection(const QString &id, const QVariantMap &result);
    void guardActions(const QString &id, const QVariantList &records); // outcomes of a user-triggered run
    void itemsChanged();
    void iconsChanged();
    // found: the card was fixed. Otherwise `choices` holds the likely places (may be empty) for the user to pick.
    void relocateFinished(const QString &id, bool found, const QStringList &choices);
    void scanningChanged();
    void catalogChanged();
    void selectionChanged();
    void launcherRequested();
    void shortcutsChanged();
    void shortcutChecksChanged();
    void message(const QString &text, int kind = LH::InfoMessage); // kind: LH::MessageKind
    // one card was started (or was not): result is LH::LaunchResult; inWorkspace = part of a collection run
    void launchResult(const QString &id, int result, bool inWorkspace);
    void favorited(const QString &id); // the user pinned an item
    void reducedMotionChanged();
    void memoryTrimmed(); // QML: unload pages and images nobody is looking at

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

public:
    const ScanReport &lastScanReport() const { return m_lastScan; }
private:
    QString addItemWithArgs(int category, const QString &name, const QString &target, const QString &args,
                            const QString &installDir = {});
    explicit AppCore(QObject *parent = nullptr);

    QString settingsPath() const;
    void changed();
    // id of the library item for one dropped path / link (empty when it isn't usable); *isNew tells if it was just created
    QString addDroppedItem(const QString &raw, int hintCategory, bool *isNew);
    void migrateLegacyJson();
    void applyStartWithWindows();
    void requestFavicon(const QUrl &site); // site: the card's target address (scheme and port kept)
    void requestFaviconFor(const Item &it); // only when the card's site icon is missing or small
    void prefetchFavicons();                // every web card, so a page is ready before it is opened
    QString faviconPath(const QString &host) const;
    QPixmap originalPixmap(const Item &it, int size);
    QPixmap letterTile(const QString &seed, const QString &label, int size) const;
    void fetchFavicon(const QUrl &site, const QList<QUrl> &sites, int index);
    void tryIcon(const QUrl &site, const QList<QUrl> &candidates, const QImage &best = {});
    void storeIcon(const QString &host, const QImage &img);
    bool retryFavicon(const QUrl &site); // false once the host has had all its tries

    AppSettings *m_settings;
    Theme *m_theme;
    Connectors *m_connectors = nullptr;
    Sites *m_sites = nullptr;
    WebCleanup *m_webCleanup = nullptr;
    RunningApps *m_running = nullptr;
    Gamepad *m_gamepad = nullptr;
    PerfMonitor *m_perf = nullptr;
    void applyPerfSettings();  // hands the Lite settings to the monitor
    void applyLite();          // Lite mode just turned on / off: slow Dockly's own background work, lighten icons
    QTimer m_runningSync;
    void syncRunning();                                       // tells RunningApps which programs to look for
    int launchImpl(const QString &id, bool focusIfRunning);
    int openItem(const QString &id, bool focusIfRunning);
    int openFoldersAsTabs(QStringList *queue);
    void applyExplorerMenu();
    int openWorkspace(const QString &collectionId, bool quiet); // quiet: the one run at startup
    bool m_inWorkspace = false;
    bool m_batching = false; // several items are being added: changed() waits
    bool m_reducedMotion = false;
    bool m_autoFile = true;
    Database m_db;
    mutable QHash<QString, Item> m_cache;
    QString m_selectedId;
    QString m_launcherShortcut;
    QString m_dockShortcut;
    QVariantMap m_shortcutChecks;
    QHash<QString, int> m_shortcutCheckSeq; // latest check per key; older answers are dropped
    QHash<QString, QString> m_checkedShortcut; // the shortcut last checked per key
    QString m_dataDir;
    QTimer m_saveTimer;
    QTimer m_checkTimer;
    int m_iconVersion = 0;
    bool m_scanning = false;
    bool m_checking = false;
    QSet<QString> m_relocating; // cards with a search under way
    bool m_closed = false;

    QFileIconProvider m_iconProvider;
    // Small RAM tier (a few MB) in front of a PNG-per-icon disk tier, so rendered icons live
    // on disk instead of piling up in memory.
    QCache<QString, QPixmap> m_pixCache;
    QString m_pixDir;
    QPixmap cachedPixmap(const QString &key);
    void storePixmap(const QString &key, const QPixmap &pm);
    void clearPixCache();
    void evictIcon(const QString &id, bool includeOriginal); // forget one item's icons (RAM + disk)
    void applyIdleTrim();
    QMultiHash<QString, QString> m_pixIndex; // owner (item id / file path) -> cache keys
    QTimer m_trimTimer;
    qint64 m_lastInput = 0;
    QSet<QString> m_faviconRequested;
    QHash<QString, int> m_faviconFailures; // host -> lookups that ended without any icon

    QFutureWatcher<ScanReport> m_scanWatcher;
    ScanReport m_lastScan;
    QFutureWatcher<QHash<QString, int>> m_checkWatcher;
    QFutureWatcher<ProcInspect::Inspection> m_inspectWatcher;
    QString m_inspectId;
    QString m_inspectNext;   // requested while an inspection was still running
    QHash<QString, QString> m_checkedTargets; // id -> target the running status check looked at
    bool m_checkAgain = false;
    ProcInspect::Inspection m_lastInsp;      // most recent inspection, kept in memory only
    QString m_lastInspId;
    qint64 m_lastInspMs = 0;
    Guard::GuardStore m_gstore;
    std::unique_ptr<Guard::StartupBackend> m_sbe;
    QFutureWatcher<QVector<Guard::ActionRecord>> m_guardWatcher;
    QString m_guardRunId;
    bool ensureGuardStore();
    QVector<ProcInspect::CardRef> softwareCardRefs() const;
    Guard::Policy buildGuardPolicy() const;
    QHash<QString, Guard::OpenPolicy> buildOpenPolicies() const;
    QHash<QString, Guard::ClosedPolicy> buildClosedPolicies() const;
    QVariantList annotateRows(const QString &cardId, const QVariantList &rows);
    void finishGuardRun(const QVector<Guard::ActionRecord> &r);
    void removeOwnIcon(const QString &path) const;
    QString newCollection(const QString &name, bool own);
    QJsonObject iconsOf(const QJsonObject &data) const;
    void unpackIcons(const QJsonObject &icons, QJsonObject *data) const;
    void shutdownGuard();
    QVector<std::array<QString, 3>> softwareCardsRaw() const;
    std::atomic_bool m_guardCancel{false};
    bool m_guardPending = false; // a run was started and its records are not stored yet
};
