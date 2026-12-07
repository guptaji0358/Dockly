#pragma once

class AppCore;
class QQuickWindow;
class QString;

// Diagnostics for scripts/Tests/deck_validation.py (--dropscript / --dropreport): replays drags and drops
// into this process's own dock window, the way the Windows platform plugin delivers them to Qt, and writes
// what happened as JSON. Nothing outside this process is touched.
void startDropDiag(AppCore *core, QQuickWindow *mainWin, QQuickWindow *dockWin, const QString &scriptPath,
                   const QString &reportPath);
