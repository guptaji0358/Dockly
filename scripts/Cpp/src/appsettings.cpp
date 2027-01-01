#include "appsettings.h"

#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QSaveFile>

AppSettings::AppSettings(QObject *parent)
    : QObject(parent), m_values(defaults())
{
}

QVariantMap AppSettings::defaults()
{
    return {
        {"startWithWindows", false},
        {"minimizeToTray", false},
        {"theme", "dark"},        // light | dark | system
        {"style", "neon"},        // neon | playful | editorial
        {"accent", ""},           // empty = the skin's own accent
        {"palette", "default"},   // default | ocean | forest | sunset | rose | violet | graphite : colour theme layered on the skin
        {"launcherEnabled", true}, // quick launcher: a type-to-launch box opened from anywhere
        {"launcherHotkey", "Alt+Space"}, // system-wide shortcut that opens it; empty = none
        {"launcherPos", ""},     // where the box opens, "x,y" as fractions of the work area (set by dragging it); empty = top centre
        {"workspaceDelay", 400},  // ms between the items of a collection launched together; 0 = all at once
        {"startupWorkspace", ""}, // id of a collection launched when Dockly starts; empty = none
        {"folderTabs", true},     // folders of a collection open as tabs of one File Explorer window
        {"dailyCollection", ""},  // id of the collection that dailyHotkey opens
        {"dailyHotkey", ""},      // system-wide shortcut for it; empty = none
        {"explorerMenu", false},  // "Add to Dockly" in File Explorer's right-click and Send to menus
        {"recentEnabled", true},
        {"maxRecent", 12},
        {"confirmDelete", true},
        {"checkMissingOnStartup", true},
        {"defaultTab", "home"},   // home | software | custom
        {"cardSize", "medium"},   // small | medium | large
        {"viewStyle", "grid"},    // grid | list | compact
        {"animations", true},
        {"floatingTiles", true},  // tiles gently float and tilt toward the cursor
        {"layoutMode", "hex"},    // hex | orbit | grid
        {"gpuLevel", "balanced"}, // low | balanced | high : how much the GPU is used for effects
        {"graphicsApi", "software"}, // opengl | d3d11 | software (applies after restart)
        {"bridgeEnabled", false},  // browser connector: loopback endpoint for the Chrome / Edge extension
        {"bridgePort", 47821},
        {"pauseWhenInactive", true}, // stop animated effects while the window is in the background
        {"language", "English"},
        {"memoryIdleTrim", 30},   // seconds without input before caches are freed and memory is trimmed; 0 = never
        {"dockEnabled", true},    // launch from a slim edge dock instead of opening the main window
        {"dockMode", "categories"}, // categories (hover a category for a grid of its apps) | favorites (a strip of pinned icons)
        {"dockEdge", "right"},    // left | right | top
        {"dockEdge2", ""},        // second edge of an L-shaped dock (top | left | right); empty = a single straight strip
        {"dockSplit", ""},        // how many icons stay on the main edge of an L-shaped dock; empty = not bent
        {"dockPos", ""},         // where along its edge the dock sits, as a fraction of the screen (set by dragging the grip); empty = centred
        {"dockHotkey", "Ctrl+Alt+D"}, // system-wide shortcut that opens the dock; empty = none
        {"dockAutoHide", true},   // slide away after launching / when the pointer leaves; hover the edge to bring it back
        {"dockHideFullscreen", true}, // get out of the way of full-screen apps; rest the pointer on the edge to bring it back
        {"dockCollapseDelay", 100}, // ms the pointer may stay off the open dock before it collapses
        {"dockIdleHide", 30},   // seconds (min 2) without touching the mouse or trackpad before the collapsed line hides; 0 = never
        {"dockCalmApps", "blender.exe, filmora.exe, wondershare filmora.exe, premiere pro.exe, afterfx.exe, resolve.exe, "
                         "photoshop.exe, illustrator.exe, capcut.exe, unity.exe, unrealeditor.exe, maya.exe, 3dsmax.exe, "
                         "chrome.exe, msedge.exe, firefox.exe, brave.exe, opera.exe, vivaldi.exe, arc.exe"},
                                  // maximised programs where the dock stays away and needs a longer rest on the edge; comma-separated exe names
        {"dockOpacity", 40},   // dock background opacity in percent; 0 = fully see-through
        {"showRunning", true},   // mark programs that are open with a dot
        {"focusRunning", true},  // opening a program that is already open brings its window forward instead of starting another
        {"startupManagement", false}, // separate opt-in: lets Dockly disable (and later restore) per-user startup entries of programs
        {"guardEnabled", true},   // Background Process Guard master switch; per-card switches are stored on each program card
        {"guardEnforce", false},  // reserved: stays false until enforcement exists (nothing acts on it yet)
        {"gamepadEnabled", true}, // a game controller can drive the radial ring (only while Dockly's own window is in front)
        {"motionGraphics", true},  // accent effects that report an outcome (components/EdgeSweep, LaunchPulse, StatusMark)
        {"soundEnabled", true},    // short sound cues for outcomes
        {"soundVolume", 35},       // percent
        {"soundInteractions", false}, // also a quiet tick on launching and pinning
        {"liteMode", false},      // Lite mode switched on by hand: no animations / glow, cheaper icons, Dockly's background work slowed down
        {"liteAuto", true},       // switch Lite mode on by itself while CPU, RAM or GPU stays high
        {"liteCpu", 50},          // percent of CPU that counts as "high" for the automatic switch
        {"liteGpu", 60},          // same for the GPU
        {"liteRam", 85},          // same for memory
        {"defaultBrowser", ""},  // empty = the system default; otherwise the browser's exe path
        {"knownBrowsers", ""},   // comma-separated exe paths of the browsers the user has already been shown
        {"pluginsEnabled", false}, // user plugins (Python files in <data>/plugins) run with full user rights: off until the user turns this on
    };
}

// A hand-edited or restored file must not overflow a timer or pick an impossible port.
static QVariant inRange(const QString &key, const QVariant &value)
{
    static const QHash<QString, QPair<int, int>> ranges = {
        {"maxRecent", {0, 500}},          {"workspaceDelay", {0, 60000}}, {"memoryIdleTrim", {0, 86400}},
        {"bridgePort", {0, 65535}},       {"dockCollapseDelay", {0, 60000}}, {"dockIdleHide", {0, 86400}},
        {"dockOpacity", {0, 100}},        {"liteCpu", {1, 100}},          {"liteGpu", {1, 100}},
        {"liteRam", {1, 100}},        {"soundVolume", {0, 100}},
    };
    const auto r = ranges.constFind(key);
    return r == ranges.cend() ? value : QVariant(qBound(r->first, value.toInt(), r->second));
}

void AppSettings::set(const QString &key, const QVariant &value)
{
    const QVariantMap defs = defaults();
    if (!defs.contains(key))
        return;
    QVariant v = value;
    if (!v.convert(defs.value(key).metaType()))
        return;
    v = inRange(key, v);
    if (m_values.value(key) == v)
        return;
    m_values[key] = v;
    emit changed(key);
    emit valuesChanged();
}

void AppSettings::resetToDefaults()
{
    m_values = defaults();
    emit valuesChanged();
    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it)
        emit changed(it.key());
}

QJsonObject AppSettings::toJson() const
{
    return QJsonObject::fromVariantMap(m_values);
}

void AppSettings::fromJson(const QJsonObject &o)
{
    const QVariantMap defs = defaults();
    QVariantMap next = defs;
    for (auto it = defs.cbegin(); it != defs.cend(); ++it) {
        if (!o.contains(it.key()))
            continue;
        QVariant v = o.value(it.key()).toVariant();
        if (v.convert(it.value().metaType()))
            next[it.key()] = inRange(it.key(), v);
    }
    m_values = next;
    emit valuesChanged();
    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it)
        emit changed(it.key());
}

bool AppSettings::load(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        QFile::remove(path + QStringLiteral(".bad"));
        QFile::copy(path, path + QStringLiteral(".bad"));
        qWarning("settings.json could not be read; defaults are used and a copy was kept as settings.json.bad");
        return false;
    }
    fromJson(doc.object());
    return true;
}

bool AppSettings::save(const QString &path) const
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(toJson()).toJson(QJsonDocument::Indented));
    return f.commit();
}
