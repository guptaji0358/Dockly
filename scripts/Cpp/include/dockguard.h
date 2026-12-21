#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QStringList>
#include <QTimer>
#include <QWindow>

// Keeps the edge dock out of the way of heavy software, the way the macOS dock behaves:
//  - while a full-screen app (game, video, presentation, F11 browser) is in front, the dock is gone
//    completely - no edge line to block scroll bars or buttons;
//  - the pointer's behaviour on the edge (resting, pushing, sweeping past, dragging, heading away) decides
//    whether the dock slides over the app and how soon it goes away again;
//  - the dock window is lifted back above other top-most windows whenever the foreground app changes.
class DockGuard : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    // false while the dock is off: the pointer poll timer is stopped and nothing is tracked
    Q_PROPERTY(bool polling READ polling WRITE setPolling NOTIFY pollingChanged)
    Q_PROPERTY(QWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    Q_PROPERTY(QRectF edgeZone READ edgeZone WRITE setEdgeZone NOTIFY zonesChanged)
    Q_PROPERTY(QRectF dockZone READ dockZone WRITE setDockZone NOTIFY zonesChanged)
    // a dock split across two separate edges (left + right) has a second window and second zones; null = none
    Q_PROPERTY(QWindow *window2 READ window2 WRITE setWindow2 NOTIFY windowChanged)
    Q_PROPERTY(QRectF edgeZone2 READ edgeZone2 WRITE setEdgeZone2 NOTIFY zonesChanged)
    Q_PROPERTY(QRectF dockZone2 READ dockZone2 WRITE setDockZone2 NOTIFY zonesChanged)
    // while true the dock window lets every click and hover through to the program underneath
    Q_PROPERTY(bool clickThrough READ clickThrough WRITE setClickThrough NOTIFY clickThroughChanged)
    // ms the pointer must stay untouched before `idle` turns true; 0 = never
    Q_PROPERTY(int idleAfter READ idleAfter WRITE setIdleAfter NOTIFY idleAfterChanged)
    Q_PROPERTY(bool idle READ idle NOTIFY idleChanged)
    // 0..1: how far a hidden line should peek out because the pointer is approaching it
    Q_PROPERTY(double proximity READ proximity NOTIFY proximityChanged)
    // program names (e.g. "blender.exe") that get the calm treatment when maximised: the dock stays away
    // and needs a longer, deliberate rest on the edge, since their timelines and panels sit at the screen edge
    Q_PROPERTY(QStringList calmApps READ calmApps WRITE setCalmApps NOTIFY calmAppsChanged)
    // true while the dock should be on screen: no full-screen app, or the pointer asked for it
    Q_PROPERTY(bool dockVisible READ dockVisible NOTIFY dockVisibleChanged)
    // true while a button is held on something picked up away from the dock (a file being dragged over, say)
    Q_PROPERTY(bool dragActive READ dragActive NOTIFY dragActiveChanged)
public:
    explicit DockGuard(QObject *parent = nullptr);

    // The dock never takes the keyboard, except while one of its menus is open (for the menu's Alt+keys):
    // note who has it before a menu
    // opens (Qt activates a popup as it appears, so asking later is too late), and give it back afterwards.
    Q_INVOKABLE void rememberKeyboardOwner();
    Q_INVOKABLE void takeKeyboard(QWindow *menu);
    // restore = false after an action that opens something, which must keep the foreground
    Q_INVOKABLE void releaseKeyboard(bool restore);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    bool polling() const { return m_timer.isActive(); }
    void setPolling(bool on);
    QWindow *window() const { return m_window; }
    void setWindow(QWindow *w);
    QRectF edgeZone() const { return m_edge; }
    void setEdgeZone(const QRectF &r);
    QRectF dockZone() const { return m_dock; }
    void setDockZone(const QRectF &r);
    QWindow *window2() const { return m_window2; }
    void setWindow2(QWindow *w);
    QRectF edgeZone2() const { return m_edge2; }
    void setEdgeZone2(const QRectF &r);
    QRectF dockZone2() const { return m_dock2; }
    void setDockZone2(const QRectF &r);
    bool clickThrough() const { return m_clickThrough; }
    void setClickThrough(bool on);
    int idleAfter() const { return m_idleAfter; }
    void setIdleAfter(int ms);
    bool idle() const { return m_idle; }
    double proximity() const { return m_proximity; }
    QStringList calmApps() const { return m_calmApps; }
    void setCalmApps(const QStringList &names);
    bool dockVisible() const { return !m_fullscreen || m_revealed; }
    bool dragActive() const { return m_dragActive; }

signals:
    void enabledChanged();
    void pollingChanged();
    void windowChanged();
    void zonesChanged();
    void clickThroughChanged();
    // the pointer rested on the collapsed dock long enough: open it
    void edgeDwelled();
    void idleAfterChanged();
    void idleChanged();
    void proximityChanged();
    void calmAppsChanged();
    void dockVisibleChanged();
    void dragActiveChanged();

private:
    void tick();
    bool trackDrag(const QPointF &p);
    void track(const QPointF &p);
    void trackIdle(const QPointF &p);
    bool wantsOpen(const QPointF &p);
    bool atWall(const QPointF &p) const;
    double edgeDistance(const QPointF &p) const;
    double dockDistance(const QPointF &p) const;
    bool inEdge(const QPointF &p) const;
    bool inDock(const QPointF &p) const;
    void clickThroughOf(QWindow *w) const;
    void liftOf(QWindow *w) const;
    bool foregroundIsFullscreen();
    bool isCalmApp(quintptr hwnd) const;
    void liftWindow();
    void applyClickThrough();
    void update(bool fullscreen, bool revealed);

    bool m_enabled = true;
    QPointer<QWindow> m_window;
    QPointer<QWindow> m_window2;
    QRectF m_edge, m_dock;
    QRectF m_edge2, m_dock2;   // the second half of a dock split across two edges (null otherwise)
    bool m_clickThrough = false;
    int m_ticks = 0;
    QStringList m_calmApps;
    bool m_calm = false;       // the app in front is one of the calm apps
    bool m_fullscreen = false;
    bool m_revealed = false;
    QTimer m_timer;
    QElapsedTimer m_clock;
    QPointF m_last;            // pointer intent: where it was, how fast it moves, whether it nears the dock
    qint64 m_lastMs = 0;
    double m_speed = 0;
    double m_lastDist = 0;
    bool m_approaching = false;
    double m_score = 0;        // accumulated evidence that the pointer wants the dock open
    QElapsedTimer m_away;      // how long the pointer has been off the open dock
    quintptr m_lastForeground = 0;
    quintptr m_keyboardOwner = 0; // who had the keyboard before a dock menu took it; 0 = not taken
    int m_idleAfter = 0;
    bool m_idle = false;
    double m_proximity = 0;
    QPointF m_idlePos;         // where the pointer last was when it counted as "touched"
    qint64 m_touchedMs = 0;
    qint64 m_farSince = -1;    // when the pointer left the line's area (-1 = it is there)
    bool m_pressSeen = false;  // a mouse button is down ...
    bool m_pressAway = false;  // ... and went down away from the dock
    bool m_dragActive = false;
    qint64 m_dragSince = -1;   // when that drag came to the edge (-1 = it is not there)
};
