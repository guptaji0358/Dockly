#include <functional>
#include <memory>
#include "appcore.h"
#include "dockguard.h"
#include "dropdiag.h"
#include "iconimageprovider.h"
#include "itemimageprovider.h"
#include "hotkey.h"
#include "screenimageprovider.h"
#include "itemmodel.h"
#include "soundmanager.h"
#include "tray.h"
#ifdef DOCKLY_NATIVE
#include "nativebridge.h"
#endif

#include <QApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMessageBox>
#include <QMutex>
#include <QThread>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QCommandLineParser>
#include <QAbstractNativeEventFilter>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScreen>
#include <QSGRendererInterface>
#include <QSurfaceFormat>
#include <QTimer>
#include <QtQml>
#include <qpa/qwindowsysteminterface.h>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
QString dataDirPath()
{
    const QString env = qEnvironmentVariable("LH_DATA_DIR");
    return env.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) : env;
}

// Everything Qt / QML prints is also kept in <data folder>/dockly.log, because a GUI .exe has no console.
QFile *g_log = nullptr;
QMutex g_logMutex; // worker threads log too
void logHandler(QtMsgType, const QMessageLogContext &, const QString &msg)
{
    const QMutexLocker lock(&g_logMutex);
    if (g_log && g_log->isOpen()) {
        g_log->write(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss  ").toUtf8() + msg.toUtf8() + '\n');
        g_log->flush();
    }
    fprintf(stderr, "%s\n", msg.toLocal8Bit().constData());
}
// Declared right after the log file, so it runs just before the file is destroyed.
struct LogDetach {
    ~LogDetach()
    {
        const QMutexLocker lock(&g_logMutex);
        g_log = nullptr;
    }
};
// Show the window and really put it in front. Windows refuses to let a freshly started (or tray-hidden)
// program steal focus from the app you are working in, so a plain show() can leave Dockly behind a
// maximised window with only a blinking taskbar button - which looks like "nothing happened".
void grabForeground(QQuickWindow *win)
{
    win->raise();
    win->requestActivate();
#ifdef Q_OS_WIN
    const HWND h = reinterpret_cast<HWND>(win->winId());
    if (IsIconic(h))
        ShowWindow(h, SW_RESTORE);
    // topmost for an instant puts the window above everything without waiting for permission ...
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    // ... and attaching to the foreground thread lets us take keyboard focus as well
    const DWORD fg = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    const DWORD me = GetCurrentThreadId();
    if (fg && fg != me)
        AttachThreadInput(me, fg, TRUE);
    SetForegroundWindow(h);
    BringWindowToTop(h);
    if (fg && fg != me)
        AttachThreadInput(me, fg, FALSE);
#endif
}
void bringToFront(QQuickWindow *win)
{
    win->showNormal();
    grabForeground(win);
    qInfo() << "window brought to front, visible =" << win->isVisible();
}
// Windows broadcasts a settings change to every top-level window; one of them is the "Animation effects" switch.
class SettingChangeFilter : public QAbstractNativeEventFilter
{
public:
    explicit SettingChangeFilter(AppCore *core) : m_core(core) {}
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override
    {
#ifdef Q_OS_WIN
        if (static_cast<MSG *>(message)->message == WM_SETTINGCHANGE)
            m_core->refreshReducedMotion();
#else
        Q_UNUSED(message)
#endif
        return false;
    }

private:
    AppCore *m_core;
};
} // namespace

extern "C" __declspec(dllexport) int dockly_main(int argc, char *argv[])
{
    // The graphics API is a user setting (Settings > Performance); it has to be known before the
    // first window exists, so read it straight from settings.json. LH_NO_GL=1 forces Qt's default.
    QCoreApplication::setOrganizationName("Robin Gupta Studios");
    QCoreApplication::setApplicationName("Dockly");
    if (qEnvironmentVariableIsEmpty("LH_NO_GL")) {
        QFile f(dataDirPath() + "/settings.json");
        QString api = QStringLiteral("software");
        if (f.open(QIODevice::ReadOnly)) {
            const QString v = QJsonDocument::fromJson(f.readAll()).object().value("graphicsApi").toString();
            if (!v.isEmpty())
                api = v;
        }
        if (api == "software") {
            QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
        } else if (api == "d3d11") {
            QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
        } else {
            QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
            QSurfaceFormat fmt;
            fmt.setSamples(4);
            QSurfaceFormat::setDefaultFormat(fmt);
        }
    }

    QApplication app(argc, argv);
    QApplication::setOrganizationName("Robin Gupta Studios");
    QApplication::setApplicationName("Dockly");
    QApplication::setApplicationVersion(LH_VERSION);
    QApplication::setQuitOnLastWindowClosed(false); // the tray keeps the app alive
    QQuickStyle::setStyle("Basic");

    QCommandLineParser cli;
    QCommandLineOption minimized("minimized", "Start hidden in the system tray.");
    QCommandLineOption shot("screenshot", "Save a screenshot of the window and exit (diagnostics).", "file");
    QCommandLineOption page("page", "Open this tab index first (diagnostics).", "index");
    QCommandLineOption ring("ring", "Open the radial menu at startup (diagnostics).");
    QCommandLineOption demo("demo", "Fill an empty library with sample cards (diagnostics).");
    QCommandLineOption dialog("dialog", "Open a dialog at startup: software (diagnostics).", "name");
    QCommandLineOption dbl("dblclick", "Send a double-click at x,y (window coordinates) after startup (diagnostics).", "x,y");
    QCommandLineOption window("window", "Open the main window even when the edge dock is enabled.");
    QCommandLineOption dockShot("dockshot", "Save a screenshot of the opened dock and exit (diagnostics).", "file");
    QCommandLineOption launcherShot("launchershot", "Save a screenshot of the quick launcher (searching for the given text) and exit (diagnostics).", "file");
    QCommandLineOption launcherQuery("launcherquery", "Text typed into the quick launcher for --launchershot (diagnostics).", "text");
    QCommandLineOption uiScript("uiscript", "Diagnostics only: steps separated by ';' (click:x,y right:x,y wait:ms shot:file quit) injected into Dockly's own main window; nothing outside it is touched.", "steps");
    QCommandLineOption dropScript("dropscript", "Diagnostics only: drags and drops (JSON) replayed into Dockly's own dock window, then exit.", "file");
    QCommandLineOption dropReport("dropreport", "Where --dropscript writes its results (diagnostics).", "file");
    cli.addOptions({uiScript, minimized, shot, page, ring, demo, dialog, dbl, window, dockShot, launcherShot, launcherQuery,
                    dropScript, dropReport});
#ifdef DOCKLY_NATIVE
    QCommandLineOption nativeReport("native-report", "Write hardware and memory information as JSON to this file and exit (diagnostics; includes device ids).", "file");
    cli.addOption(nativeReport);
#endif
    cli.addPositionalArgument("paths", "Files, folders or links to add to Dockly (File Explorer sends these).", "[paths...]");
    cli.process(app);

    // made absolute here: the Dockly that receives them has another working folder
    QStringList incoming;
    for (const QString &arg : cli.positionalArguments())
        incoming << (arg.contains(QLatin1String("://")) ? arg : QFileInfo(arg).absoluteFilePath());

#ifdef DOCKLY_NATIVE
    // answered before the single-instance check: it only reads the machine and touches no profile
    if (cli.isSet(nativeReport)) {
        const NativeBridge bridge;
        const QByteArray json = QJsonDocument(bridge.report()).toJson();
        QFile out(cli.value(nativeReport));
        if (!out.open(QIODevice::WriteOnly) || out.write(json) != json.size()) {
            fprintf(stderr, "cannot write %s\n", qPrintable(out.fileName()));
            return 1;
        }
        return bridge.isAvailable() ? 0 : 2;
    }
#endif

    // One Dockly per data folder: starting it again brings the running one to the front instead of
    // opening a second copy (which is easy to mistake for "nothing happened" when it lives in the tray).
    const QString dir = dataDirPath();
    QDir().mkpath(dir);
    const QString instanceKey = "Dockly-" + QString::fromLatin1(QCryptographicHash::hash(dir.toUtf8(), QCryptographicHash::Md5).toHex().left(12));
    QLockFile instanceLock(dir + "/dockly.lock");
    instanceLock.setStaleLockTime(0); // only a lock whose process is gone counts as stale
    if (!cli.isSet(shot) && !cli.isSet(uiScript)) {
        // if the folder cannot hold a lock file at all, start anyway
        const bool taken = !instanceLock.tryLock(100) && instanceLock.error() == QLockFile::LockFailedError;
        QElapsedTimer waited;
        waited.start();
        do { // the lock holder may still be starting and not listening yet
            QLocalSocket probe;
            probe.connectToServer(instanceKey);
            if (probe.waitForConnected(250)) { // someone is there: never open a second copy
                // "add <base64 path>" lines closed by "go", or just "show"
                for (const QString &path : incoming)
                    probe.write("add " + path.toUtf8().toBase64() + '\n');
                if (!incoming.isEmpty() || !cli.isSet(minimized)) {
                    probe.write(incoming.isEmpty() ? "show\n" : "go\n");
                    probe.waitForBytesWritten(500);
                    // the running copy may still be loading: paths are worth a longer wait
                    probe.waitForReadyRead(incoming.isEmpty() ? 5000 : 30000);
                }
                return 0;
            }
            if (taken)
                QThread::msleep(100);
        } while (taken && waited.elapsed() < 5000);
        if (taken)
            return 0;
    }
    QLocalServer instanceServer;
    QLocalServer::removeServer(instanceKey);
    instanceServer.listen(instanceKey);

    QFile logFile(dir + "/dockly.log");
    const LogDetach logDetach;
    if (logFile.size() > 512 * 1024)
        logFile.remove();
    if (logFile.open(QIODevice::Append | QIODevice::Text)) {
        g_log = &logFile;
        qInstallMessageHandler(logHandler);
    }
    qInfo() << "Dockly" << LH_VERSION << "starting, data folder" << dir;
#ifdef DOCKLY_NATIVE
    qInfo().noquote() << NativeBridge().summary(); // log only: nothing in the UI uses the native layer yet
#endif

    AppCore *core = AppCore::instance();
    core->init();
    if (!core->databaseOk() && !cli.isSet(shot))
        QMessageBox::warning(nullptr, "Dockly",
                             "Dockly couldn't open its library database, so your cards are not shown and nothing can be saved.\n\n"
                             "The file was left as it is:\n" + QDir::toNativeSeparators(dir + "/library.db"));
    if (cli.isSet(demo) && core->queryIds(LH::ModeCategory, LH::AllCategories, QString(), QString()).isEmpty()) {
        const QString win = qEnvironmentVariable("windir", "C:/Windows");
        const QList<QPair<QString, QString>> soft = {
            {"Notepad", win + "/System32/notepad.exe"}, {"Calculator", win + "/System32/calc.exe"},
            {"Paint", win + "/System32/mspaint.exe"}, {"Command Prompt", win + "/System32/cmd.exe"},
            {"Task Manager", win + "/System32/Taskmgr.exe"}, {"Explorer", win + "/explorer.exe"}};
        for (const auto &s : soft)
            core->addItem(LH::Software, s.first, s.second);
        // diagnostics only: LH_DEMO_PACKAGED="Name=AUMID;Name=AUMID" adds packaged-app cards for process-inspection testing
        for (const QString &pair : qEnvironmentVariable("LH_DEMO_PACKAGED").split(';', Qt::SkipEmptyParts))
            core->addItem(LH::Software, pair.section('=', 0, 0), "shell:AppsFolder\\" + pair.section('=', 1));
        const QList<QPair<QString, QString>> web = {
            {"GitHub", "https://github.com"}, {"Qt Docs", "https://doc.qt.io"}, {"YouTube", "https://youtube.com"},
            {"Wikipedia", "https://wikipedia.org"}, {"Claude", "https://claude.ai"}};
        for (const auto &w : web)
            core->addItem(LH::Web, w.first, w.second);
        const QStringList softIds = core->queryIds(LH::ModeCategory, LH::Software, QString(), QString());
        for (const QString &id : softIds.mid(0, 4))
            core->setFavorite(id, true);
        const QString dev = core->createCollection("Dev Tools");
        core->addToCollection(dev, softIds.mid(0, 4));
        core->createCollection("Morning");
    }
    SettingChangeFilter settingChanges(core);
    app.installNativeEventFilter(&settingChanges);
    SoundManager sound(core->settings());
    sound.setMuted(cli.isSet(shot) || cli.isSet(uiScript) || cli.isSet(dockShot) || cli.isSet(launcherShot)
                   || cli.isSet(dropScript));
    TrayController tray(core);
    QObject::connect(&tray, &TrayController::quitRequested, &app, &QApplication::quit);

    qmlRegisterUncreatableMetaObject(LH::staticMetaObject, "LH", 1, 0, "LH", "Enums only");
    qmlRegisterType<ItemModel>("LH", 1, 0, "ItemModel");

    DockGuard dockGuard; // declared before the engine so it outlives the bindings that read it
    QQmlApplicationEngine engine;
    engine.addImageProvider("item", new ItemImageProvider);
    engine.addImageProvider("icon", new IconImageProvider);
    engine.addImageProvider("screen", new ScreenImageProvider);
    engine.rootContext()->setContextProperty("core", core);
    engine.rootContext()->setContextProperty("tray", &tray);
    engine.rootContext()->setContextProperty("sound", &sound);
    engine.rootContext()->setContextProperty("startRing", cli.isSet(ring));
    engine.rootContext()->setContextProperty("startDialog", cli.value(dialog));
    engine.rootContext()->setContextProperty("startPage", cli.isSet(page) ? cli.value(page).toInt() : -1);
    // the dock is a frameless window of its own; it is not created for the window screenshot diagnostics
    const bool dockWanted = core->settings()->boolean("dockEnabled") && !cli.isSet(shot);
    // the dock lives on the primary screen, inside the area the taskbar leaves free
    QScreen *primary = QGuiApplication::primaryScreen();
    engine.rootContext()->setContextProperty("workArea", QRectF(primary->availableGeometry()));
    engine.rootContext()->setContextProperty("screenRect", QRectF(primary->geometry()));
    // keep both rectangles current: resolution, scaling, taskbar and which screen is primary can all change
    const auto publishScreen = [&engine] {
        if (const QScreen *s = QGuiApplication::primaryScreen()) {
            engine.rootContext()->setContextProperty("workArea", QRectF(s->availableGeometry()));
            engine.rootContext()->setContextProperty("screenRect", QRectF(s->geometry()));
        }
    };
    const auto watchScreen = [&engine, publishScreen](QScreen *s) {
        if (!s)
            return;
        QObject::connect(s, &QScreen::availableGeometryChanged, &engine, publishScreen);
        QObject::connect(s, &QScreen::geometryChanged, &engine, publishScreen);
    };
    watchScreen(primary);
    QObject::connect(qApp, &QGuiApplication::primaryScreenChanged, &engine, [publishScreen, watchScreen](QScreen *s) {
        watchScreen(s);
        publishScreen();
    });
    engine.rootContext()->setContextProperty("dockGuard", &dockGuard);
    engine.rootContext()->setContextProperty("dockAllowed", !cli.isSet(shot));
    engine.rootContext()->setContextProperty("dockPinned", cli.isSet(dockShot));
    engine.loadFromModule("DocklyUI", "Main");
    if (!engine.rootObjects().isEmpty())
        engine.loadFromModule("DocklyUI", "DockWindow");
    if (engine.rootObjects().size() == 2)
        engine.loadFromModule("DocklyUI", "QuickLauncher");
    if (engine.rootObjects().size() < 3) {
        qCritical() << "The interface failed to load.";
        QMessageBox::critical(nullptr, "Dockly",
                              "Dockly couldn't load its interface.\n\nDetails were written to:\n"
                              + QDir::toNativeSeparators(dir + "/dockly.log"));
        return 1;
    }

    // The launcher stub pointed Qt at our own plugins and QML modules through the environment. Everything is
    // set up now: take it out again so programs started from Dockly do not inherit it.
    for (const char *name : {"QT_PLUGIN_PATH", "QML2_IMPORT_PATH"})
        if (QDir::cleanPath(qEnvironmentVariable(name))
                .startsWith(QCoreApplication::applicationDirPath() + QStringLiteral("/resources"), Qt::CaseInsensitive))
            qunsetenv(name);

    auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    win->setIcon(AppCore::appIcon());
    // rarely shown windows give their scene graph and GPU resources back as soon as they are hidden
    win->setPersistentSceneGraph(false);
    win->setPersistentGraphics(false);
    auto *dockWin = qobject_cast<QQuickWindow *>(engine.rootObjects().at(1));
    auto revealDock = [dockWin] { QMetaObject::invokeMethod(dockWin, "reveal"); };
    QObject::connect(&tray, &TrayController::showRequested, win, [win] { bringToFront(win); });
    QObject::connect(&tray, &TrayController::dockRequested, dockWin, revealDock);
    // memory trim: sweep the QML engine once the pages have been unloaded
    QObject::connect(core, &AppCore::memoryTrimmed, &engine, [&engine] {
        QTimer::singleShot(250, &engine, [&engine] {
            engine.trimComponentCache();
            engine.collectGarbage();
        });
    });
    GlobalHotkey hotkey;
    GlobalHotkey launcherHotkey(0x514C); // "QL"
    // menus label their rows with what is really registered
    auto publishShortcuts = [&hotkey, &launcherHotkey, core] {
        core->setActiveShortcuts(launcherHotkey.label(), hotkey.label());
    };
    auto applyHotkey = [&hotkey, publishShortcuts, core] {
        hotkey.setSequence(core->settings()->boolean("dockEnabled") ? core->settings()->text("dockHotkey") : QString());
        publishShortcuts();
    };
    QObject::connect(&hotkey, &GlobalHotkey::triggered, dockWin, [dockWin] { QMetaObject::invokeMethod(dockWin, "toggle"); });
    QObject::connect(core->settings(), &AppSettings::changed, &app, [applyHotkey, revealDock, core](const QString &k) {
        if (k == QLatin1String("dockHotkey") || k == QLatin1String("dockEnabled"))
            applyHotkey();
        if (k == QLatin1String("dockEnabled") && core->settings()->boolean("dockEnabled"))
            revealDock(); // switched ON: dock it right away
    });
    applyHotkey();

    // the daily group: one shortcut opens everything in the chosen collection
    GlobalHotkey dailyHotkey(0x4447); // "DG"
    auto applyDailyHotkey = [&dailyHotkey, core] {
        const QString seq = core->settings()->text("dailyHotkey");
        if (!dailyHotkey.setSequence(seq))
            core->message(QStringLiteral("The daily group shortcut %1 is taken by another program. Change it in Settings.").arg(seq),
                          LH::AttentionMessage);
    };
    QObject::connect(&dailyHotkey, &GlobalHotkey::triggered, core, [core] {
        if (core->launchAll(core->settings()->text("dailyCollection")) == 0)
            core->message(QStringLiteral("No daily group to open. Right-click a collection and choose \"Daily group\"."),
                          LH::AttentionMessage);
    });
    QObject::connect(core->settings(), &AppSettings::changed, &app, [applyDailyHotkey](const QString &k) {
        if (k == QLatin1String("dailyHotkey"))
            applyDailyHotkey();
    });
    applyDailyHotkey();

    // the quick launcher: a type-to-launch box over whatever you are doing, opened by its own system-wide shortcut
    auto *launcherWin = qobject_cast<QQuickWindow *>(engine.rootObjects().at(2));
    launcherWin->setPersistentSceneGraph(false);
    launcherWin->setPersistentGraphics(false);
    auto showLauncher = [launcherWin] {
        QMetaObject::invokeMethod(launcherWin, "toggle");
        if (launcherWin->isVisible())
            grabForeground(launcherWin);
    };
    auto applyLauncherHotkey = [&launcherHotkey, publishShortcuts, core] {
        const QString seq = core->settings()->boolean("launcherEnabled") ? core->settings()->text("launcherHotkey") : QString();
        if (!launcherHotkey.setSequence(seq))
            core->message(QStringLiteral("The quick launcher shortcut %1 is taken by another program. Change it in Settings.").arg(seq),
                          LH::AttentionMessage);
        publishShortcuts();
    };
    QObject::connect(&launcherHotkey, &GlobalHotkey::triggered, launcherWin, showLauncher);
    QObject::connect(core, &AppCore::launcherRequested, launcherWin, showLauncher);
    QObject::connect(core->settings(), &AppSettings::changed, &app, [applyLauncherHotkey](const QString &k) {
        if (k == QLatin1String("launcherHotkey") || k == QLatin1String("launcherEnabled"))
            applyLauncherHotkey();
    });
    applyLauncherHotkey();
    QObject::connect(&tray, &TrayController::openMainRequested, win, [win](const QString &id) {
        bringToFront(win);
        if (!id.isEmpty())
            QMetaObject::invokeMethod(win, "launch", Q_ARG(QVariant, id));
    });

    const auto addIncoming = [core, revealDock](const QStringList &paths) {
        if (paths.isEmpty())
            return;
        core->addDropped(paths);
        if (core->settings()->boolean("dockEnabled"))
            revealDock();
    };
    const auto readInstance = [core, revealDock, addIncoming](QLocalSocket *c) {
        while (c->canReadLine()) {
            const QByteArray line = c->readLine().trimmed();
            QStringList paths = c->property("paths").toStringList();
            if (line.startsWith("add ")) {
                paths << QString::fromUtf8(QByteArray::fromBase64(line.mid(4)));
                c->setProperty("paths", paths);
                continue;
            }
            c->setProperty("paths", QStringList());
            if (line == "go")
                addIncoming(paths);
            else if (line == "show" && core->settings()->boolean("dockEnabled"))
                revealDock(); // OFF: do nothing
            c->write("ok\n");
            c->flush();
            c->disconnectFromServer();
        }
    };
    const auto answerInstances = [&instanceServer, readInstance, addIncoming, win] {
        while (QLocalSocket *c = instanceServer.nextPendingConnection()) {
            QObject::connect(c, &QLocalSocket::readyRead, win, [c, readInstance] { readInstance(c); });
            // a sender that gave up waiting has still delivered its paths
            QObject::connect(c, &QLocalSocket::disconnected, win, [c, readInstance, addIncoming] {
                readInstance(c);
                addIncoming(c->property("paths").toStringList());
                c->deleteLater();
            });
            readInstance(c);
            if (c->state() == QLocalSocket::UnconnectedState) {
                addIncoming(c->property("paths").toStringList());
                c->setProperty("paths", QStringList());
                c->deleteLater();
            }
        }
    };
    QObject::connect(&instanceServer, &QLocalServer::newConnection, win, answerInstances);
    // connections made during loading were signalled before anyone listened: serve them now
    QTimer::singleShot(0, win, answerInstances);
    QTimer::singleShot(0, win, [addIncoming, incoming] { addIncoming(incoming); });

    const bool diagnostics = cli.isSet(page) || cli.isSet(ring) || cli.isSet(dialog) || cli.isSet(window) || cli.isSet(uiScript);
    if (cli.isSet(dockShot)) {
        const QString path = cli.value(dockShot);
        QTimer::singleShot(2000, &app, [dockWin, path, &app] {
            dockWin->grabWindow().save(path);
            app.quit();
        });
    } else if (dockWanted && !diagnostics)
        ; // slim dock only; the tray icon or the dock's gear opens the full window
    else if (cli.isSet(minimized) && tray.isActive())
        ; // stay hidden; the tray icon brings the window back
    else if (cli.isSet(shot))
        win->show();
    else
        bringToFront(win);

    if (cli.isSet(launcherShot)) {
        const QString path = cli.value(launcherShot);
        QMetaObject::invokeMethod(launcherWin, "openWith", Q_ARG(QVariant, cli.value(launcherQuery)));
        QTimer::singleShot(2000, &app, [launcherWin, path, &app] {
            launcherWin->grabWindow().save(path);
            app.quit();
        });
    }

    if (cli.isSet(dbl)) {
        const QStringList xy = cli.value(dbl).split(',');
        const QPointF pos(xy.value(0).toDouble(), xy.value(1).toDouble());
        QTimer::singleShot(1500, &app, [win, pos] {
            // goes through the same path as real input, including Qt's own double-click detection
            QWindowSystemInterface::setSynchronousWindowSystemEvents(true);
            // the window system interface works in native (device) pixels
            const qreal dpr = win->devicePixelRatio();
            const QPointF local = pos * dpr;
            const QPointF global = QPointF(win->mapToGlobal(pos.toPoint())) * dpr;
            auto mouse = [&](QEvent::Type t, Qt::MouseButtons state, Qt::MouseButton b) {
                QWindowSystemInterface::handleMouseEvent(win, local, global, state, b, t);
            };
            mouse(QEvent::MouseMove, Qt::NoButton, Qt::NoButton);
            for (int i = 0; i < 2; ++i) {
                mouse(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
                mouse(QEvent::MouseButtonRelease, Qt::NoButton, Qt::LeftButton);
            }
        });
    }

    if (cli.isSet(uiScript)) {
        // Test utility: replays clicks into this process's own window and saves its own screenshots.
        const QStringList steps = cli.value(uiScript).split(';', Qt::SkipEmptyParts);
        auto idx = std::make_shared<int>(0);
        auto run = std::make_shared<std::function<void()>>();
        *run = [win, steps, idx, run, &app] {
            if (*idx >= steps.size()) { app.quit(); return; }
            const QString st = steps[(*idx)++].trimmed();
            const QString cmd = st.section(':', 0, 0), arg = st.section(':', 1);
            int delay = 400;
            if (cmd == "wait") {
                delay = arg.toInt();
            } else if (cmd == "shot") {
                win->grabWindow().save(arg);
            } else if (cmd == "shotall") { // every visible top-level window of THIS process (popup menus are windows)
                int n = 0;
                for (QWindow *w : QGuiApplication::topLevelWindows())
                    if (w->isVisible())
                        if (auto *q = qobject_cast<QQuickWindow *>(w))
                            q->grabWindow().save(QStringLiteral("%1_%2.png").arg(arg).arg(n++));
            } else if (cmd == "scroll") { // scroll:x,y,dy (dy in wheel pixels, negative = down)
                const QStringList a = arg.split(',');
                const QPointF pos(a.value(0).toDouble(), a.value(1).toDouble());
                QWindowSystemInterface::setSynchronousWindowSystemEvents(true);
                QWindowSystemInterface::handleWheelEvent(win, pos, QPointF(win->mapToGlobal(pos.toPoint())),
                                                         QPoint(0, 0), QPoint(0, a.value(2).toInt()));
            } else if (cmd == "click" || cmd == "right") {
                const QStringList xy = arg.split(',');
                const QPointF pos(xy.value(0).toDouble(), xy.value(1).toDouble());
                QWindowSystemInterface::setSynchronousWindowSystemEvents(true);
                const QPointF local = pos; // device-independent, like Qt's own input path
                const QPointF global = QPointF(win->mapToGlobal(pos.toPoint()));
                const Qt::MouseButton b = cmd == "right" ? Qt::RightButton : Qt::LeftButton;
                QWindowSystemInterface::handleMouseEvent(win, local, global, Qt::NoButton, Qt::NoButton, QEvent::MouseMove);
                QWindowSystemInterface::handleMouseEvent(win, local, global, b, b, QEvent::MouseButtonPress);
                QWindowSystemInterface::handleMouseEvent(win, local, global, Qt::NoButton, b, QEvent::MouseButtonRelease);
            } else if (cmd == "quit") {
                app.quit();
                return;
            }
            QTimer::singleShot(delay, &app, [run] { (*run)(); });
        };
        QTimer::singleShot(2500, &app, [run] { (*run)(); });
    }

    if (cli.isSet(shot)) {
        const QString path = cli.value(shot);
        QTimer::singleShot(2500, &app, [win, path, &app] {
            win->grabWindow().save(path);
            app.quit();
        });
    }
    if (cli.isSet(dropScript))
        startDropDiag(core, win, dockWin, cli.value(dropScript), cli.value(dropReport));
    sound.attach(core); // only now: what is reported while starting up makes no sound
    return app.exec();
}
