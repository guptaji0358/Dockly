#include "dockguard.h"
#include "dockly_native.h"

#include <QCursor>
#include <QLineF>
#include <QGuiApplication>
#include <QScreen>

#include <cmath>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

namespace {
constexpr int kTickMs = 100;   // pointer polling: fast enough for the dwell to feel immediate
constexpr int kFullEvery = 3;  // the (costlier) full-screen check runs on every 3rd tick while nothing is full-screen
constexpr double kWall = 1.5;         // px from the screen boundary that counts as pushing against it
constexpr int kFarHideMs = 500;       // the line tucks away this long after the pointer leaves its area, moving or not
constexpr double kTouchPx = 3;        // pointer movement that counts as touching the mouse or trackpad
constexpr double kNearPx = 90;        // hidden line: it starts to peek out when the pointer is this close
constexpr double kWakePx = 30;        // ... and is fully back (countdown restarts) once the pointer is this close
constexpr double kDragFromPx = 24;    // a press nearer the edge than this is a scroll bar or tab, not something being carried
constexpr int kDragDwellMs = 250;     // a carried thing resting on the edge this long opens the dock
constexpr int kCalmDragDwellMs = 700;

// A window being moved or resized (e.g. snapped against the screen edge) is not something to drop on the dock.
bool movingWindow()
{
#ifdef Q_OS_WIN
    GUITHREADINFO gui = {};
    gui.cbSize = sizeof(gui);
    return GetGUIThreadInfo(0, &gui) && (gui.flags & GUI_INMOVESIZE);
#else
    return false;
#endif
}

// The real button state from Windows: Qt only knows about presses its own windows received, and the
// collapsed dock is click-through, so a press elsewhere (or one that never got its release) can look stuck.
bool buttonHeld()
{
#ifdef Q_OS_WIN
    return (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000;
#else
    return QGuiApplication::mouseButtons() != Qt::NoButton;
#endif
}

double distanceTo(const QRectF &r, const QPointF &p)
{
    const double dx = qMax(qMax(r.left() - p.x(), 0.0), p.x() - r.right());
    const double dy = qMax(qMax(r.top() - p.y(), 0.0), p.y() - r.bottom());
    return std::hypot(dx, dy);
}
}

DockGuard::DockGuard(QObject *parent)
    : QObject(parent)
{
    // editors and creative suites whose timelines, tool shelves and tab strips live on the screen edge
    m_calmApps = {"blender.exe", "filmora.exe", "wondershare filmora.exe", "premiere pro.exe",
                  "afterfx.exe", "resolve.exe", "photoshop.exe", "illustrator.exe", "capcut.exe",
                  "ableton live 12 suite.exe", "unity.exe", "unrealeditor.exe", "maya.exe", "3dsmax.exe",
                  "chrome.exe", "msedge.exe", "firefox.exe", "brave.exe", "opera.exe", "vivaldi.exe", "arc.exe"};
    m_clock.start();
    m_last = QCursor::pos();
    m_idlePos = m_last;
    m_timer.setInterval(kTickMs);
    connect(&m_timer, &QTimer::timeout, this, &DockGuard::tick);
    m_timer.start();
}

void DockGuard::setEnabled(bool on)
{
    if (m_enabled == on)
        return;
    m_enabled = on;
    if (!on)
        update(false, false);
    emit enabledChanged();
}

// The dock is off: stop the 100 ms pointer poll. Turning it back on restarts the poll from the current pointer
// position, so the first tick does not read the time spent off as a fast pointer movement.
void DockGuard::setPolling(bool on)
{
    if (polling() == on)
        return;
    if (on) {
        m_last = QCursor::pos();
        m_idlePos = m_last;
        m_lastMs = m_clock.elapsed();
        m_timer.start();
    } else {
        m_timer.stop();
        update(false, false);
    }
    emit pollingChanged();
}

void DockGuard::setWindow(QWindow *w)
{
    if (m_window == w)
        return;
    m_window = w;
    emit windowChanged();
}

void DockGuard::setWindow2(QWindow *w)
{
    if (m_window2 == w)
        return;
    m_window2 = w;
    emit windowChanged();
}

void DockGuard::setEdgeZone2(const QRectF &r)
{
    if (m_edge2 == r)
        return;
    m_edge2 = r;
    emit zonesChanged();
}

void DockGuard::setDockZone2(const QRectF &r)
{
    if (m_dock2 == r)
        return;
    m_dock2 = r;
    emit zonesChanged();
}

// The zones of both halves count as one dock: the nearest half decides.
double DockGuard::edgeDistance(const QPointF &p) const
{
    const double d = distanceTo(m_edge, p);
    return m_edge2.isEmpty() ? d : qMin(d, distanceTo(m_edge2, p));
}

double DockGuard::dockDistance(const QPointF &p) const
{
    const double d = distanceTo(m_dock, p);
    return m_dock2.isEmpty() ? d : qMin(d, distanceTo(m_dock2, p));
}

bool DockGuard::inEdge(const QPointF &p) const
{
    return m_edge.contains(p) || (!m_edge2.isEmpty() && m_edge2.contains(p));
}

bool DockGuard::inDock(const QPointF &p) const
{
    return m_dock.contains(p) || (!m_dock2.isEmpty() && m_dock2.contains(p));
}

void DockGuard::setEdgeZone(const QRectF &r)
{
    if (m_edge == r)
        return;
    m_edge = r;
    emit zonesChanged();
}

void DockGuard::setDockZone(const QRectF &r)
{
    if (m_dock == r)
        return;
    m_dock = r;
    emit zonesChanged();
}

void DockGuard::update(bool fullscreen, bool revealed)
{
    if (!fullscreen)
        revealed = false;
    const bool before = dockVisible();
    m_fullscreen = fullscreen;
    m_revealed = revealed;
    if (before != dockVisible())
        emit dockVisibleChanged();
}

void DockGuard::setCalmApps(const QStringList &names)
{
    QStringList lower;
    for (const QString &n : names)
        lower << n.trimmed().toLower();
    if (m_calmApps == lower)
        return;
    m_calmApps = lower;
    emit calmAppsChanged();
}

// Is the window a program from the calm list? Matches the executable's file name, case-insensitively.
bool DockGuard::isCalmApp(quintptr hwnd) const
{
#ifdef Q_OS_WIN
    DWORD pid = 0;
    GetWindowThreadProcessId(reinterpret_cast<HWND>(hwnd), &pid);
    const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h)
        return false;
    wchar_t buf[MAX_PATH] = {};
    DWORD len = MAX_PATH;
    const bool ok = QueryFullProcessImageNameW(h, 0, buf, &len);
    CloseHandle(h);
    if (!ok)
        return false;
    const QString exe = QString::fromWCharArray(buf, int(len)).section(QLatin1Char('\\'), -1).toLower();
    return m_calmApps.contains(exe);
#else
    Q_UNUSED(hwnd)
    return false;
#endif
}

void DockGuard::setIdleAfter(int ms)
{
    ms = qMax(ms, 0);
    if (m_idleAfter == ms)
        return;
    m_idleAfter = ms;
    emit idleAfterChanged();
}

// Idle = the pointer has not moved (or been clicked) for idleAfter ms. Any touch ends it at once.
void DockGuard::trackIdle(const QPointF &p)
{
    const qint64 now = m_clock.elapsed();
    // Once the line has hidden, moving the pointer around the screen leaves it hidden: only reaching for the
    // edge (or a click) brings it back. Before that, any movement counts and restarts the countdown.
    const double d = edgeDistance(p);
    const bool closeEnough = d <= (m_idle ? kWakePx : kNearPx);
    if ((QLineF(m_idlePos, p).length() > kTouchPx || buttonHeld()) && closeEnough) {
        m_idlePos = p;
        m_touchedMs = now;
    } else if (QLineF(m_idlePos, p).length() > kTouchPx) {
        m_idlePos = p; // moved elsewhere while hidden: not a touch, but track from here
    }
    // pointer away from the line: tuck it in after a moment even while the mouse keeps moving
    if (d <= kNearPx)
        m_farSince = -1;
    else if (m_farSince < 0)
        m_farSince = now;
    const bool away = m_farSince >= 0 && now - m_farSince >= kFarHideMs;
    if (away && m_idleAfter > 0)
        m_touchedMs = qMin(m_touchedMs, now - m_idleAfter); // stays hidden until the pointer returns close
    const bool idle = m_idleAfter > 0 && (now - m_touchedMs >= m_idleAfter || away);
    // while hidden, the line peeks out in proportion to how close the pointer is (0 = far, 1 = at the wake distance)
    const double prox = idle ? qBound(0.0, (kNearPx - d) / (kNearPx - kWakePx), 1.0) : 0.0;
    if (std::abs(prox - m_proximity) > 0.01) {
        m_proximity = prox;
        emit proximityChanged();
    }
    if (m_idle != idle) {
        m_idle = idle;
        emit idleChanged();
    }
}

// Pointer speed and heading, smoothed over a couple of ticks.
void DockGuard::track(const QPointF &p)
{
    const qint64 now = m_clock.elapsed();
    const double dt = qMax<qint64>(now - m_lastMs, 1) / 1000.0;
    m_speed = m_speed * 0.5 + QLineF(m_last, p).length() / dt * 0.5;
    const double d = dockDistance(p);
    m_approaching = d < m_lastDist - 1;
    m_lastDist = d;
    m_last = p;
    m_lastMs = now;
}

// Pushing against the screen boundary the dock lives on (the pointer cannot go further).
bool DockGuard::atWall(const QPointF &p) const
{
    const QRectF &zone = !m_edge2.isEmpty() && m_edge2.contains(p) ? m_edge2 : m_edge;
    const QScreen *s = QGuiApplication::screenAt(zone.center().toPoint());
    if (!s)
        return false;
    const QRectF g = s->geometry();
    const QPointF c = zone.center();
    const double l = std::abs(c.x() - g.left()), r = std::abs(g.right() - c.x());
    const double t = std::abs(c.y() - g.top()), b = std::abs(g.bottom() - c.y());
    const double m = qMin(qMin(l, r), qMin(t, b));
    if (m == l) return p.x() <= g.left() + kWall;
    if (m == r) return p.x() >= g.right() - kWall;
    if (m == t) return p.y() <= g.top() + kWall;
    return p.y() >= g.bottom() - kWall;
}

// Does the pointer's behaviour on the edge say "I want the dock"? Every tick adds or removes evidence:
//  - resting on the edge builds it steadily; pushing against the screen boundary builds it twice as fast;
//  - working along the edge (slow scroll-bar or tab-strip use) builds it slowly;
//  - sweeping past, or holding a mouse button (dragging a scroll bar or window), builds none and drains it;
//  - leaving the edge drains it quickly rather than wiping it, so a jittery hand does not lose its progress.
bool DockGuard::wantsOpen(const QPointF &p)
{
    uint32_t facts = 0;
    if (inEdge(p)) {
        facts |= DN_DOCK_IN_EDGE;
        if (buttonHeld())
            facts |= DN_DOCK_BUTTON_HELD;
        if (atWall(p))
            facts |= DN_DOCK_AT_WALL;
        if (m_calm)
            facts |= DN_DOCK_CALM_APP;
    }
    return dn_dock_intent(m_score, m_speed, facts, &m_score) == 1;
}

// wantsOpen() ignores the edge while a button is held, and the collapsed dock is click-through, so a file
// dragged from Explorer could never reach it. This is the separate rule for that: something picked up away
// from the dock and brought to rest on the edge opens it.
bool DockGuard::trackDrag(const QPointF &p)
{
    const bool held = buttonHeld();
    if (!held)
        m_pressSeen = false;
    else if (!m_pressSeen) {
        m_pressSeen = true;
        m_pressAway = edgeDistance(p) > kDragFromPx && (m_clickThrough || !inDock(p));
    }
    const bool active = held && m_pressAway && !movingWindow();
    if (m_dragActive != active) {
        m_dragActive = active;
        emit dragActiveChanged();
    }
    if (!active || !inEdge(p)) {
        m_dragSince = -1;
        return false;
    }
    const qint64 now = m_clock.elapsed();
    if (m_dragSince < 0)
        m_dragSince = now;
    return now - m_dragSince >= (m_calm ? kCalmDragDwellMs : kDragDwellMs);
}

void DockGuard::tick()
{
    applyClickThrough();
    const QPointF p = QCursor::pos();
    track(p);
    trackIdle(p);
    const bool dragged = trackDrag(p);
    const bool intent = wantsOpen(p) || dragged;
    // while the dock is collapsed it is click-through, so the pointer resting on it is what opens it
    if (m_clickThrough && !m_fullscreen && intent)
        emit edgeDwelled();
    if (!m_enabled)
        return;
    const bool full = (m_fullscreen || ++m_ticks % kFullEvery == 0) ? foregroundIsFullscreen() : m_fullscreen;
    bool revealed = m_revealed;
    if (full) {
        if (!revealed) {
            if (intent)
                revealed = true;
            m_away.invalidate();
        } else {
            // revealed: stay while the pointer is on the dock, or heading for it; go sooner when it clearly left
            m_score = 0;
            const double dist = dockDistance(p);
            // a button held while the pointer is away (dragging something elsewhere) never keeps the dock up
            uint32_t facts = 0;
            if (inDock(p))
                facts |= DN_DOCK_IN_DOCK;
            if (inEdge(p))
                facts |= DN_DOCK_IN_EDGE;
            if (buttonHeld())
                facts |= DN_DOCK_BUTTON_HELD;
            if (m_approaching)
                facts |= DN_DOCK_APPROACHING;
            const int verdict = dn_dock_leave(facts, dist, m_speed, m_away.isValid() ? m_away.elapsed() : -1);
            if (verdict == DN_LEAVE_STAY)
                m_away.invalidate();
            else if (verdict == DN_LEAVE_HIDE)
                revealed = false;
            else if (!m_away.isValid())
                m_away.start();
        }
    } else {
        m_away.invalidate();
    }
    update(full, revealed);
    if (!full)
        liftWindow();
}

bool DockGuard::foregroundIsFullscreen()
{
#ifdef Q_OS_WIN
    m_calm = false;
    const HWND fg = GetForegroundWindow();
    if (!fg)
        return false;

    // Direct3D exclusive full screen or presentation mode: Windows tells us directly.
    QUERY_USER_NOTIFICATION_STATE state;
    if (SUCCEEDED(SHQueryUserNotificationState(&state))
        && (state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE))
        return true;

    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId())
        return false; // never hide the dock because of Dockly's own windows
    if (!IsWindowVisible(fg) || IsIconic(fg))
        return false;

    wchar_t cls[64] = {};
    GetClassNameW(fg, cls, 64);
    const QString name = QString::fromWCharArray(cls);
    if (name == QLatin1String("Progman") || name == QLatin1String("WorkerW")
        || name == QLatin1String("Shell_TrayWnd") || name == QLatin1String("Shell_SecondaryTrayWnd"))
        return false; // the desktop and the taskbar always span the screen

    // only a full-screen app on the screen the dock lives on matters
    const HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST) != primary)
        return false;
    MONITORINFO mi = {sizeof(mi)};
    RECT r;
    if (!GetMonitorInfoW(primary, &mi) || !GetWindowRect(fg, &r))
        return false;
    const bool covers = r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top
                        && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
    if (!covers)
        return false;
    // a maximised calm app (title bar or not) is treated like full screen: no edge line over its panels
    if (isCalmApp(reinterpret_cast<quintptr>(fg))) {
        m_calm = true;
        return true;
    }
    // an ordinary maximised window (with a title bar) is not full screen, even with an auto-hidden taskbar
    const LONG style = GetWindowLongW(fg, GWL_STYLE);
    return (style & WS_CAPTION) != WS_CAPTION;
#else
    return false;
#endif
}

void DockGuard::setClickThrough(bool on)
{
    if (m_clickThrough == on)
        return;
    m_clickThrough = on;
    m_score = 0;
    applyClickThrough();
    emit clickThroughChanged();
}

// WS_EX_TRANSPARENT makes Windows route mouse input to whatever is beneath the window.
void DockGuard::applyClickThrough()
{
    clickThroughOf(m_window);
    clickThroughOf(m_window2);
}

void DockGuard::clickThroughOf(QWindow *w) const
{
#ifndef Q_OS_WIN
    Q_UNUSED(w)
#else
    if (!w || !w->isVisible())
        return;
    const HWND h = reinterpret_cast<HWND>(w->winId());
    const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    const LONG_PTR want = m_clickThrough ? (ex | WS_EX_TRANSPARENT | WS_EX_LAYERED) : (ex & ~LONG_PTR(WS_EX_TRANSPARENT));
    if (want != ex)
        SetWindowLongPtrW(h, GWL_EXSTYLE, want);
#endif
}

// A program that went top-most after the dock can sit above it; put the dock back on top when the
// foreground app changes. SWP_NOACTIVATE keeps focus where the user is working.
void DockGuard::liftWindow()
{
#ifdef Q_OS_WIN
    const HWND fg = GetForegroundWindow();
    if (reinterpret_cast<quintptr>(fg) == m_lastForeground)
        return;
    m_lastForeground = reinterpret_cast<quintptr>(fg);
    liftOf(m_window);
    liftOf(m_window2);
#endif
}

void DockGuard::liftOf(QWindow *w) const
{
#ifdef Q_OS_WIN
    if (!w || !w->isVisible())
        return;
    SetWindowPos(reinterpret_cast<HWND>(w->winId()), HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#else
    Q_UNUSED(w)
#endif
}

void DockGuard::rememberKeyboardOwner()
{
#ifdef Q_OS_WIN
    if (!m_keyboardOwner) // a menu replacing another one keeps the first owner
        m_keyboardOwner = quintptr(GetForegroundWindow());
#endif
}

void DockGuard::takeKeyboard(QWindow *menu)
{
    if (!menu)
        return;
#ifdef Q_OS_WIN
    // allowed without tricks: the menu is opened by a click on one of our own windows
    SetForegroundWindow(reinterpret_cast<HWND>(menu->winId()));
#endif
    menu->requestActivate();
}

void DockGuard::releaseKeyboard(bool restore)
{
    const quintptr owner = m_keyboardOwner;
    m_keyboardOwner = 0;
#ifdef Q_OS_WIN
    if (!restore || !owner || !IsWindow(reinterpret_cast<HWND>(owner)))
        return;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid == GetCurrentProcessId()) // the user may have moved on to another program: leave that alone
        SetForegroundWindow(reinterpret_cast<HWND>(owner));
#else
    Q_UNUSED(restore)
    Q_UNUSED(owner)
#endif
}
