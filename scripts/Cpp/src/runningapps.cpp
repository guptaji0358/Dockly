#include "runningapps.h"

#include <iterator>

#include <QDir>
#include <QFileInfo>
#include <QtConcurrent>

#include "softwarescanner.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#include <propsys.h>
#include <shlobj.h>
#endif

RunningApps::RunningApps(QObject *parent)
    : QObject(parent)
{
    m_timer.setInterval(2000);
    connect(&m_timer, &QTimer::timeout, this, &RunningApps::poll);
    connect(&m_pollWatcher, &QFutureWatcher<Match>::finished, this, [this] {
        // Applied only if nothing synchronous changed the state since this poll began.
        if (m_enabled && m_pollGeneration == m_generation)
            applyMatch(m_pollWatcher.result());
    });
}

RunningApps::Match RunningApps::matchWindows(const QHash<QString, QString> &keys, const WindowsOfExe &windowsOfExe)
{
    Match out;
    for (auto it = keys.cbegin(); it != keys.cend(); ++it) {
        const auto w = windowsOfExe.constFind(it.value());
        if (w != windowsOfExe.cend()) {
            out.running.insert(it.key());
            out.windows.insert(it.key(), w.value());
        }
    }
    return out;
}

void RunningApps::applyMatch(const Match &m)
{
    m_windows = m.windows;
    if (m.running != m_running) {
        m_running = m.running;
        emit changed();
    }
}

void RunningApps::setEnabled(bool on)
{
    if (m_enabled == on)
        return;
    m_enabled = on;
    ++m_generation;
    if (on) {
        m_timer.start();
        refreshNow();
    } else {
        m_timer.stop();
        const bool had = !m_running.isEmpty();
        m_running.clear();
        m_windows.clear();
        if (had)
            emit changed();
    }
    emit enabledChanged();
}

QString RunningApps::exeKey(const QString &target)
{
    const auto cached = m_resolved.constFind(target);
    if (cached != m_resolved.cend())
        return cached.value();
    if (isPackagedTarget(target)) { // matched by the window's AppUserModelID, not by exe path
        const QString key = QStringLiteral("aumid:") + packagedAppId(target).toLower();
        m_resolved.insert(target, key);
        return key;
    }
    QString path = target;
    const QFileInfo fi(target);
    if (fi.suffix().compare(QLatin1String("lnk"), Qt::CaseInsensitive) == 0)
        path = fi.symLinkTarget();
    QString key;
    if (path.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        key = QDir::toNativeSeparators(QDir::cleanPath(path)).toLower();
    m_resolved.insert(target, key);
    return key;
}

void RunningApps::setTargets(const QHash<QString, QString> &targets)
{
    m_keys.clear();
    for (auto it = targets.cbegin(); it != targets.cend(); ++it) {
        const QString key = exeKey(it.value());
        if (!key.isEmpty())
            m_keys.insert(it.key(), key);
    }
    if (m_enabled)
        refreshNow();
}

#ifdef Q_OS_WIN
namespace {
struct Scan {
    QHash<DWORD, QString> exeOfPid;
    QHash<QString, QList<quintptr>> windowsOfExe; // lower-case exe path -> windows, top-most first
};

QString imagePath(DWORD pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h)
        return {};
    wchar_t buf[MAX_PATH * 2];
    DWORD len = DWORD(std::size(buf));
    QString out;
    if (QueryFullProcessImageNameW(h, 0, buf, &len))
        out = QDir::toNativeSeparators(QString::fromWCharArray(buf, int(len))).toLower();
    CloseHandle(h);
    return out;
}

// an "Alt+Tab" window: visible, top-level, not a tool window, not hidden by the shell (other virtual desktop / suspended app)
bool isAppWindow(HWND h)
{
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) != nullptr || GetWindowTextLengthW(h) == 0)
        return false;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)
        return false;
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return false;
    return true;
}

// The AppUserModelID the shell associates with a window (empty when it has none).
QString windowAppUserModelId(HWND h)
{
    IPropertyStore *store = nullptr;
    if (FAILED(SHGetPropertyStoreForWindow(h, IID_PPV_ARGS(&store))) || !store)
        return {};
    // PKEY_AppUserModel_ID {9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3}, 5
    const PROPERTYKEY key = {{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};
    PROPVARIANT pv;
    PropVariantInit(&pv);
    QString out;
    if (SUCCEEDED(store->GetValue(key, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal)
        out = QString::fromWCharArray(pv.pwszVal);
    PropVariantClear(&pv);
    store->Release();
    return out;
}

BOOL CALLBACK collect(HWND h, LPARAM lp)
{
    auto *scan = reinterpret_cast<Scan *>(lp);
    if (!isAppWindow(h))
        return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid)
        return TRUE;
    auto it = scan->exeOfPid.find(pid);
    if (it == scan->exeOfPid.end())
        it = scan->exeOfPid.insert(pid, imagePath(pid));
    if (!it.value().isEmpty())
        scan->windowsOfExe[it.value()].append(reinterpret_cast<quintptr>(h));
    // Store/UWP windows are hosted (ApplicationFrameHost) or live under WindowsApps: identify them by AUMID
    if (it.value().endsWith(QLatin1String("\\applicationframehost.exe")) || it.value().contains(QLatin1String("\\windowsapps\\"))) {
        const QString id = windowAppUserModelId(h);
        if (!id.isEmpty())
            scan->windowsOfExe[QStringLiteral("aumid:") + id.toLower()].append(reinterpret_cast<quintptr>(h));
    }
    return TRUE;
}
} // namespace
#endif

// The window scan itself (EnumWindows and the shell lookups); safe on any thread.
static RunningApps::WindowsOfExe scanWindows()
{
#ifdef Q_OS_WIN
    Scan scan;
    EnumWindows(collect, reinterpret_cast<LPARAM>(&scan)); // front-to-back
    return scan.windowsOfExe;
#else
    return {};
#endif
}

void RunningApps::refreshNow()
{
    if (!m_enabled)
        return;
    ++m_generation; // a background poll started earlier must not overwrite this result
    applyMatch(matchWindows(m_keys, scanWindows()));
}

void RunningApps::refresh()
{
    refreshNow();
}

// Timer tick: the scan runs on a worker thread so the UI never waits on EnumWindows. The result is applied
// when it arrives, one tick later at most, unless a synchronous refresh replaced it meanwhile.
void RunningApps::poll()
{
    if (!m_enabled || m_pollWatcher.isRunning())
        return;
    m_pollGeneration = m_generation;
    m_pollWatcher.setFuture(QtConcurrent::run([keys = m_keys] { return matchWindows(keys, scanWindows()); }));
}

bool RunningApps::focus(const QString &id)
{
    if (!m_enabled)
        return false;
    refreshNow(); // the list may be up to two seconds old
#ifdef Q_OS_WIN
    const QList<quintptr> wins = m_windows.value(id);
    if (wins.isEmpty())
        return false;
    // already in front with other windows of the same program behind it: go to the next one
    const HWND fg = GetForegroundWindow();
    int pick = 0;
    const int at = wins.indexOf(reinterpret_cast<quintptr>(fg));
    if (at >= 0 && wins.size() > 1)
        pick = (at + 1) % wins.size();
    const HWND h = reinterpret_cast<HWND>(wins.at(pick));
    if (!IsWindow(h))
        return false;
    // never wait on another program's message loop: a hung one would freeze Dockly with it
    if (IsIconic(h))
        ShowWindowAsync(h, SW_RESTORE);
    // Windows only lets the foreground thread hand out focus: attach to it for the moment
    const DWORD fgThread = GetWindowThreadProcessId(fg, nullptr);
    const DWORD me = GetCurrentThreadId();
    const bool attach = fgThread && fgThread != me && !IsHungAppWindow(fg) && !IsHungAppWindow(h);
    if (attach)
        AttachThreadInput(me, fgThread, TRUE);
    SetForegroundWindow(h);
    if (!IsHungAppWindow(h))
        BringWindowToTop(h);
    if (attach)
        AttachThreadInput(me, fgThread, FALSE);
    if (GetForegroundWindow() != h)
        FlashWindow(h, TRUE); // refused (e.g. an elevated program): at least make its taskbar button blink
    return true;
#else
    Q_UNUSED(id)
    return false;
#endif
}
