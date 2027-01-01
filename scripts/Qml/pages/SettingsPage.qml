import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Every option from the Settings tab of the flowchart.
Item {
    id: page
    property var host
    readonly property var th: core.theme

    // "System default", then the browser cards the user added on the Browsers hub
    function browserOptions() {
        const out = [{text: "System default", value: "", icon: "monitor"}]
        core.browserCards().forEach(c => out.push({text: c.name, value: c.target, icon: "browser"}))
        return out
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        Row {
            spacing: 12
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: "settings"
                color: page.th.accent
                size: 26
            }
            Text {
                textFormat: Text.PlainText
                text: "Settings"
                color: page.th.text
                font.pixelSize: 26
                font.weight: Font.DemiBold
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 18

        // scrolls by itself when the window is too short for every section name
        Flickable {
            Layout.preferredWidth: 170
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: nav.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds

        ColumnLayout {
            id: nav
            width: parent.width
            spacing: 4
            Repeater {
                model: [{name: "General", icon: "settings"}, {name: "Dock", icon: "dock"}, {name: "Appearance", icon: "palette"},
                        {name: "Items", icon: "grid"}, {name: "Startup", icon: "rocket"}, {name: "Lite mode", icon: "feather"},
                        {name: "Sound & motion", icon: "volume"},
                        {name: "Performance", icon: "gauge"}, {name: "Memory", icon: "ram"}, {name: "Data & About", icon: "database"}]
                delegate: Rectangle {
                    required property int index
                    required property var modelData
                    readonly property bool current: stack.currentIndex === index
                    Layout.fillWidth: true
                    implicitHeight: 38
                    radius: 8
                    color: current ? page.th.accent : (hover.hovered ? page.th.surface : "transparent")
                    Icon {
                        id: navIcon
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        name: parent.modelData.icon
                        color: parent.current ? "white" : page.th.subtext
                        size: 18
                    }
                    Text {
                        textFormat: Text.PlainText
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: navIcon.right
                        anchors.leftMargin: 10
                        text: parent.modelData.name
                        color: parent.current ? "white" : page.th.text
                        font.pixelSize: 14
                        font.weight: parent.current ? Font.DemiBold : Font.Normal
                    }
                    HoverHandler { id: hover }
                    TapHandler { onTapped: stack.currentIndex = parent.index }
                }
            }
        }
        }

        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            contentHeight: stack.height
            Component.onCompleted: contentItem.boundsBehavior = Flickable.StopAtBounds

            StackLayout {
                id: stack
                // only as tall as the section shown (not the tallest one), and not wider than is comfortable to read
                readonly property Item section: children[currentIndex] ?? null
                width: Math.min(scroll.availableWidth - 14, 820)
                height: section ? section.implicitHeight : 0
                onCurrentIndexChanged: scroll.contentItem.contentY = 0

                SettingGroup {
                    title: "General"
                    iconName: "settings"
                    SettingCheck { key: "startWithWindows"; iconName: "power"; text: "Start with Windows" }
                    SettingCheck { key: "minimizeToTray"; iconName: "tray"; text: "Minimize to system tray" }
                    SettingCheck { key: "explorerMenu"; iconName: "open"; text: "File Explorer: \"Add to Dockly\" in right-click and Send to" }
                    SettingCheck { key: "folderTabs"; iconName: "columns"; text: "Open a collection's folders as tabs of one window" }
                    SettingCombo {
                        key: "dailyHotkey"; iconName: "keyboard"; label: "Daily group shortcut"
                        options: [{text: "None", value: ""}, {text: "Ctrl + Alt + O", value: "Ctrl+Alt+O"},
                                  {text: "Ctrl + Alt + W", value: "Ctrl+Alt+W"}, {text: "Ctrl + Shift + O", value: "Ctrl+Shift+O"}]
                    }
                    SettingHint {
                        text: "To choose the daily group, right-click a collection and pick \"Daily group\"."
                    }
                    SettingCombo {
                        key: "defaultTab"; iconName: "home"; label: "Default tab"
                        options: [{text: "Home", value: "home", icon: "home"}, {text: "Software", value: "software", icon: "software"},
                                  {text: "Custom (Collections)", value: "custom", icon: "collections"}]
                    }
                    SettingCombo {
                        key: "defaultBrowser"; iconName: "browser"; label: "Default browser"
                        options: page.browserOptions()
                    }
                    SettingCombo {
                        key: "language"; iconName: "language"; label: "Language"
                        options: [{text: "English", value: "English"}]
                    }
                    SettingCheck { key: "launcherEnabled"; iconName: "zap"; text: "Quick launcher: type-to-launch box from anywhere" }
                    SettingCombo {
                        key: "launcherHotkey"; iconName: "keyboard"; label: "Quick launcher shortcut"
                        options: [{text: "Alt + Space", value: "Alt+Space"}, {text: "Ctrl + Space", value: "Ctrl+Space"},
                                  {text: "Ctrl + Alt + Space", value: "Ctrl+Alt+Space"}, {text: "Ctrl + Shift + Space", value: "Ctrl+Shift+Space"},
                                  {text: "Win + Space", value: "Meta+Space"}, {text: "None", value: ""}]
                    }
                    SettingHint {
                        visible: text !== ""
                        iconName: "keyboard"
                        text: core.shortcutChecks.launcherHotkey || ""
                    }
                }

                Connections {
                    target: core.settings
                    function onValuesChanged() {
                        core.checkShortcut("launcherHotkey")
                        core.checkShortcut("dockHotkey")
                    }
                }
                Component.onCompleted: {
                    core.checkShortcut("launcherHotkey")
                    core.checkShortcut("dockHotkey")
                }

                SettingGroup {
                    title: "Dock"
                    iconName: "dock"
                    SettingCheck { key: "dockEnabled"; iconName: "dock"; text: "Dock Dockly to the screen edge on launch" }
                    SettingCombo {
                        key: "dockMode"; iconName: "grid"; label: "Mode"
                        options: [{text: "Categories", value: "categories", icon: "grid"}, {text: "Favourites", value: "favorites", icon: "star"}]
                    }
                    SettingCombo {
                        key: "dockEdge"; iconName: "panel-right"; label: "Position"
                        options: [{text: "Right", value: "right", icon: "panel-right"}, {text: "Left", value: "left", icon: "panel-left"},
                                  {text: "Top", value: "top", icon: "panel-top"}]
                    }
                    SettingCombo {
                        key: "dockEdge2"; iconName: "columns"; label: "Second edge"
                        options: [{text: "None (one strip)", value: "", icon: "ban"}, {text: "Left", value: "left", icon: "panel-left"},
                                  {text: "Right", value: "right", icon: "panel-right"}, {text: "Top", value: "top", icon: "panel-top"},
                                  {text: "Bottom (above the taskbar)", value: "bottom", icon: "panel-bottom"}]
                    }
                    SettingHint {
                        text: "With two edges, drag the dots to move the dock (into a corner to bend it) and the bars at the free end of a strip to decide how many icons sit on each edge. The bottom edge works only as one half of a two-edge dock."
                    }
                    SettingCombo {
                        key: "dockHotkey"; iconName: "keyboard"; label: "Shortcut"
                        options: [{text: "Ctrl + Alt + D", value: "Ctrl+Alt+D"}, {text: "Ctrl + Alt + Space", value: "Ctrl+Alt+Space"},
                                  {text: "Ctrl + Shift + Space", value: "Ctrl+Shift+Space"}, {text: "Win + Shift + D", value: "Meta+Shift+D"},
                                  {text: "None", value: ""}]
                    }
                    SettingHint {
                        visible: text !== ""
                        iconName: "keyboard"
                        text: core.shortcutChecks.dockHotkey || ""
                    }
                    SettingCombo {
                        key: "dockOpacity"; iconName: "droplet"; label: "Background"
                        options: [{text: "Transparent", value: 0}, {text: "Very light", value: 20}, {text: "Light", value: 40},
                                  {text: "Medium", value: 70}, {text: "Solid", value: 100}]
                    }
                    SettingCombo {
                        key: "dockCollapseDelay"; iconName: "timer"; label: "Collapse delay"
                        customMin: 300; customMax: 10000; customDefault: 1000; customSuffix: " ms"
                        options: [{text: "Instant", value: 0}, {text: "Quick (0.1 s)", value: 100}, {text: "Normal (0.2 s)", value: 200},
                                  {text: "Relaxed (0.4 s)", value: 400}, {text: "Slow (0.8 s)", value: 800},
                                  {text: "Custom…", value: -1}]
                    }
                    SettingCombo {
                        key: "dockIdleHide"; iconName: "eye-off"; label: "Hide the line when idle"
                        customMin: 2; customDefault: 120; customSuffix: " seconds"
                        options: [{text: "Never", value: 0}, {text: "After 3 seconds", value: 3}, {text: "After 10 seconds", value: 10},
                                  {text: "After 30 seconds", value: 30}, {text: "After 1 minute", value: 60},
                                  {text: "After 5 minutes", value: 300}, {text: "Custom…", value: -1}]
                    }
                    SettingCheck { key: "dockAutoHide"; iconName: "eye-off"; text: "Auto-hide after launching an app" }
                    SettingCheck { key: "dockHideFullscreen"; iconName: "fullscreen"; text: "Hide in full-screen apps (rest the pointer on the edge to show)" }
                    SettingHint {
                        text: "Calm apps: maximised programs (editors, creative suites) where the dock stays hidden and needs a longer rest on the edge. Comma-separated program names."
                    }
                    HudField {
                        id: calmField
                        Layout.fillWidth: true
                        text: core.settings.values.dockCalmApps
                        placeholderText: "blender.exe, filmora.exe"
                        onEditingFinished: core.settings.set("dockCalmApps", text)
                        Connections {
                            target: core.settings
                            function onValuesChanged() {
                                if (!calmField.activeFocus)
                                    calmField.text = core.settings.values.dockCalmApps
                            }
                        }
                    }
                    SettingHint {
                        text: "With the dock off, open the full window from the tray icon."
                    }
                }

                SettingGroup {
                    title: "Appearance"
                    iconName: "palette"
                    SettingCombo {
                        key: "style"; iconName: "brush"; label: "Skin"
                        options: [{text: "Neon", value: "neon", icon: "zap"}, {text: "Playful", value: "playful", icon: "smile"},
                                  {text: "Editorial", value: "editorial", icon: "type"}]
                    }
                    SettingRow {
                        label: "Colour theme"
                        iconName: "palette"
                        Repeater {
                            model: page.th.palettes()
                            delegate: Item {
                                id: sw
                                required property var modelData
                                readonly property bool on: core.settings.values.palette === modelData.key
                                implicitWidth: 52
                                implicitHeight: 62
                                Rectangle {
                                    id: dot
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    width: 34; height: 34; radius: 17
                                    // "Skin default" shows the skin's own accent
                                    color: sw.modelData.accent !== "" ? sw.modelData.accent : page.th.accent
                                    border.width: sw.on ? 3 : 0
                                    border.color: sw.on ? page.th.text : page.th.border
                                    scale: swMouse.containsMouse ? 1.1 : 1
                                    Behavior on scale { NumberAnimation { duration: 90 } }
                                    Icon {
                                        anchors.centerIn: parent
                                        name: sw.on ? "check" : (sw.modelData.accent === "" ? "brush" : "")
                                        color: "white"
                                        size: 18
                                    }
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    anchors.top: dot.bottom
                                    anchors.topMargin: 4
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    text: sw.modelData.label
                                    color: sw.on ? page.th.text : page.th.subtext
                                    font.pixelSize: 11
                                    font.weight: sw.on ? Font.DemiBold : Font.Normal
                                }
                                MouseArea {
                                    id: swMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: core.settings.set("palette", sw.modelData.key)
                                }
                            }
                        }
                    }
                    SettingCombo {
                        key: "layoutMode"; iconName: "hex"; label: "Layout"
                        options: [{text: "Honeycomb", value: "hex", icon: "hex"}, {text: "Orbit", value: "orbit", icon: "orbit"},
                                  {text: "Classic grid", value: "grid", icon: "grid"}]
                    }
                    SettingCombo {
                        key: "theme"; iconName: "moon"; label: "Theme"
                        options: [{text: "System", value: "system", icon: "monitor"}, {text: "Light", value: "light", icon: "sun"},
                                  {text: "Dark", value: "dark", icon: "moon"}]
                    }
                    SettingRow {
                        label: "Accent colour"
                        iconName: "pipette"
                        AppButton {
                            width: Math.min(240, parent.width)
                            primary: true
                            text: page.th.accent.toString()
                            iconName: "pipette"
                            onClicked: {
                                const c = core.pickColor(page.th.accent.toString())
                                if (c !== "")
                                    core.settings.set("accent", c)
                            }
                        }
                        AppButton {
                            text: "Theme default"
                            iconName: "reset"
                            enabled: core.settings.values.accent !== ""
                            onClicked: core.settings.set("accent", "")
                        }
                    }
                }

                SettingGroup {
                    title: "Items"
                    iconName: "grid"
                    SettingCheck { key: "recentEnabled"; iconName: "history"; text: "Recent items" }
                    SettingRow {
                        label: "Max recent items"
                        iconName: "hash"
                        SettingSpin {
                            id: maxRecent
                            from: 1
                            to: 100
                            value: core.settings.values.maxRecent
                            onValueModified: core.settings.set("maxRecent", value)
                            Connections {
                                target: core.settings
                                function onValuesChanged() { maxRecent.value = core.settings.values.maxRecent }
                            }
                        }
                    }
                    SettingCombo {
                        key: "workspaceDelay"; iconName: "timer"; label: "Workspace launch spacing"
                        customMin: 50; customMax: 10000; customDefault: 1000; customSuffix: " ms"
                        options: [{text: "All at once", value: 0}, {text: "Quick (0.2 s)", value: 200}, {text: "Normal (0.4 s)", value: 400},
                                  {text: "Relaxed (1 s)", value: 1000}, {text: "Slow (2 s)", value: 2000}, {text: "Custom…", value: -1}]
                    }
                    SettingCheck { key: "showRunning"; iconName: "running"; text: "Mark programs that are open with a dot" }
                    SettingCheck { key: "focusRunning"; iconName: "window-front"; text: "Opening a program that is already open brings its window forward" }
                    SettingCheck { key: "guardEnabled"; iconName: "shield"; text: "Background Process Guard master switch (actions run only when you press a button in Inspect Processes)" }
                    SettingCheck { key: "gamepadEnabled"; iconName: "gamepad"; text: "Game controller can drive the ring (left stick / d-pad, A open, B back, LB + RB toggles it)" }
                    SettingCheck { key: "confirmDelete"; iconName: "confirm"; text: "Confirm before delete" }
                    SettingCheck { key: "checkMissingOnStartup"; iconName: "search"; text: "Check for missing items on startup" }
                }

                SettingGroup {
                    title: "Startup management (optional)"
                    iconName: "rocket"
                    id: startupGroup
                    property var entries: []   // not "rows": that is SettingGroup's slot for its children
                    property var ledger: []
                    property string note: ""
                    function reload() { entries = core.startupRows(); ledger = core.startupLedger() }
                    Component.onCompleted: if (core.settings.values.startupManagement) reload()
                    SettingHint {
                        color: page.th.warning
                        iconName: "warning"
                        text: "Off by default and separate from the process guard. When enabled, Dockly can disable a program's per-user startup entry "
                              + "(HKCU Run or your Startup folder) and keeps its original value, encrypted for your Windows account only, so it can be restored. "
                              + "The value may contain launch arguments; Dockly never displays or logs it. Machine-wide entries, scheduled tasks, services and "
                              + "Store apps are never touched (manage those in Windows Settings > Apps > Startup). If you or another program changes an entry "
                              + "after Dockly disabled it, restore reports a conflict and keeps your newer state."
                    }
                    SettingCheck { key: "startupManagement"; iconName: "shield-check"; text: "I understand, allow Dockly to manage per-user startup entries" }
                    Connections { target: core.settings; function onValuesChanged() { if (core.settings.values.startupManagement) startupGroup.reload() } }
                    SettingHint { visible: startupGroup.note !== ""; color: page.th.accent; font.pixelSize: 14; text: startupGroup.note }
                    Repeater {
                        model: core.settings.values.startupManagement ? startupGroup.entries : []
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true; spacing: 10
                            Icon { name: "rocket"; color: page.th.subtext; size: 16; Layout.preferredWidth: 16; Layout.preferredHeight: 16 }
                            Text { textFormat: Text.PlainText; Layout.preferredWidth: 220; Layout.maximumWidth: 220; Layout.fillWidth: true; elide: Text.ElideRight; color: page.th.text; text: modelData.name + " (" + modelData.sourceLabel + ")" }
                            Text { textFormat: Text.PlainText; Layout.fillWidth: true; elide: Text.ElideRight; color: page.th.subtext
                                   text: modelData.status === "available" ? "Belongs to " + modelData.cardName : modelData.why }
                            AppButton {
                                Layout.preferredWidth: 100
                                text: "Disable"; iconName: "ban"; enabled: modelData.status === "available"
                                onClicked: { const r = core.startupDisable(modelData.source, modelData.name); startupGroup.note = r.message; startupGroup.reload() }
                            }
                        }
                    }
                    RowLayout {
                        visible: core.settings.values.startupManagement; Layout.topMargin: 6; spacing: 8
                        Icon { name: "ban"; color: page.th.text; size: 16; Layout.preferredWidth: 16; Layout.preferredHeight: 16 }
                        Text { textFormat: Text.PlainText; color: page.th.text; font.weight: Font.DemiBold; text: "Disabled by Dockly:" }
                    }
                    Repeater {
                        model: core.settings.values.startupManagement ? startupGroup.ledger : []
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true; spacing: 10
                            Icon { name: "ban"; color: page.th.subtext; size: 16; Layout.preferredWidth: 16; Layout.preferredHeight: 16 }
                            Text { textFormat: Text.PlainText; Layout.preferredWidth: 220; Layout.maximumWidth: 220; Layout.fillWidth: true; elide: Text.ElideRight; color: page.th.text; text: modelData.name + " (" + modelData.card + ")" }
                            Text { textFormat: Text.PlainText; Layout.fillWidth: true; elide: Text.ElideRight; color: page.th.subtext; text: modelData.state }
                            AppButton {
                                Layout.preferredWidth: 100
                                text: "Restore"; iconName: "reset"; visible: modelData.state === "applied"
                                onClicked: { const r = core.startupRestore(modelData.id); startupGroup.note = (r.conflict ? "CONFLICT: " : "") + r.message; startupGroup.reload() }
                            }
                        }
                    }
                    Flow {
                        Layout.fillWidth: true
                        visible: core.settings.values.startupManagement; spacing: 8
                        AppButton { text: "Restore all"; iconName: "reset"; width: 180; onClicked: { const r = core.startupRestoreAll(); let ok = 0, c = 0; for (const x of r) { if (x.ok) ok++; else if (x.conflict) c++ }
                                 startupGroup.note = ok + " restored, " + c + " conflict(s) kept as you left them."; startupGroup.reload() } }
                        AppButton { text: "Check consistency"; iconName: "shield-check"; width: 200; onClicked: { const p = core.startupCheck(); startupGroup.note = p.length ? p.join(" | ") : "Ledger is consistent."
                                 } }
                    }
                }

                SettingGroup {
                    title: "Lite mode"
                    iconName: "feather"
                    SettingCheck { key: "liteMode"; iconName: "feather"; text: "Lite mode: no animations or glow, smaller icons, Dockly's background work slowed down" }
                    SettingCheck { key: "liteAuto"; iconName: "activity"; text: "Switch Lite mode on by itself when CPU, RAM or GPU is high" }
                    Repeater {
                        model: [ { key: "liteCpu", label: "CPU is high at", icon: "cpu" },
                                 { key: "liteGpu", label: "GPU is high at", icon: "gpu" },
                                 { key: "liteRam", label: "RAM is high at", icon: "ram" } ]
                        delegate: SettingRow {
                            id: limit
                            required property var modelData
                            label: modelData.label
                            iconName: modelData.icon
                            enabled: core.settings.values.liteAuto
                            opacity: enabled ? 1 : 0.5
                            Slider {
                                id: thr
                                width: Math.min(300, parent.width - percent.width - parent.spacing)
                                height: 32
                                from: 30; to: 100; stepSize: 5
                                value: core.settings.values[limit.modelData.key]
                                onMoved: core.settings.set(limit.modelData.key, value)
                            }
                            Text {
                                id: percent
                                textFormat: Text.PlainText
                                text: Math.round(thr.value) + "%"
                                color: page.th.text
                                width: 40; height: 32
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                    SettingHint {
                        readonly property var p: core.perf
                        iconName: "activity"
                        text: (p.lite ? (p.autoTriggered ? "Lite mode is ON (usage was high)" : "Lite mode is ON") : "Lite mode is off")
                              + (core.settings.values.liteAuto
                                 ? "  -  CPU " + p.cpu + "%   RAM " + p.ram + "%   GPU " + (p.gpu < 0 ? "n/a" : p.gpu + "%")
                                 : "")
                    }
                    SettingHint {
                        text: "Lite mode only lightens Dockly itself. It never closes or slows your other programs."
                    }
                }

                SettingGroup {
                    title: "Sound and motion"
                    iconName: "volume"
                    SettingCheck { key: "motionGraphics"; iconName: "sparkles"; text: "Show an accent effect when something succeeds or fails" }
                    SettingCheck { key: "soundEnabled"; iconName: "volume"; text: "Play a short sound for results and warnings" }
                    SettingCheck { key: "soundInteractions"; iconName: "zap"; text: "Also tick when an item is opened or pinned"; enabled: core.settings.values.soundEnabled }
                    SettingRow {
                        iconName: "volume"
                        label: "Volume"
                        enabled: core.settings.values.soundEnabled
                        opacity: enabled ? 1 : 0.5
                        Slider {
                            id: loudness
                            width: Math.min(300, parent.width - loudnessText.width - parent.spacing)
                            height: 32
                            from: 0; to: 100; stepSize: 5
                            value: core.settings.values.soundVolume
                            onMoved: core.settings.set("soundVolume", value)
                        }
                        Text {
                            id: loudnessText
                            textFormat: Text.PlainText
                            text: Math.round(loudness.value) + "%"
                            color: page.th.text
                            width: 40; height: 32
                            verticalAlignment: Text.AlignVCenter
                        }
                        AppButton { text: "Test sound"; iconName: "play"; onClicked: sound.test() }
                    }
                    SettingHint {
                        text: "Silent in full-screen apps and presentations. Windows' \"Animation effects\" switch stops the effects from moving."
                    }
                }

                SettingGroup {
                    title: "Performance"
                    iconName: "gauge"
                    SettingCombo {
                        key: "gpuLevel"; iconName: "sparkles"; label: "Effects level"
                        options: [{text: "Low", value: "low", icon: "level-low"},
                                  {text: "Balanced", value: "balanced", icon: "level-mid"},
                                  {text: "High", value: "high", icon: "level-high"}]
                    }
                    SettingCombo {
                        key: "graphicsApi"; iconName: "layers"; label: "Graphics backend"
                        options: [{text: "OpenGL", value: "opengl", icon: "gpu"}, {text: "Direct3D 11", value: "d3d11", icon: "gpu"},
                                  {text: "Software (no GPU)", value: "software", icon: "cpu"}]
                    }
                    SettingHint {
                        text: "Graphics backend applies after a restart."
                    }
                    SettingCheck { key: "animations"; iconName: "play"; text: "Animations" }
                    SettingCheck { key: "floatingTiles"; iconName: "float"; text: "Floating tiles" }
                    SettingCheck { key: "pauseWhenInactive"; iconName: "pause"; text: "Pause effects in the background" }
                }

                SettingGroup {
                    title: "Memory"
                    iconName: "ram"
                    SettingCombo {
                        key: "memoryIdleTrim"; iconName: "clock"; label: "Free memory when idle"
                        customMin: 5; customDefault: 60; customSuffix: " seconds"
                        options: [{text: "Never", value: 0}, {text: "After 15 seconds", value: 15}, {text: "After 30 seconds", value: 30},
                                  {text: "After 1 minute", value: 60}, {text: "After 5 minutes", value: 300},
                                  {text: "Custom…", value: -1}]
                    }
                    SettingRow {
                        id: memRow
                        iconName: "activity"
                        function usage() { return "In use: " + core.memoryUsageMB().toFixed(0) + " MB" }
                        label: usage()
                        Timer {
                            interval: 1500; repeat: true; running: page.visible
                            onTriggered: memRow.label = memRow.usage()
                        }
                        AppButton {
                            text: "Free memory now"
                            iconName: "eraser"
                            onClicked: {
                                core.trimMemory()
                                memRefresh.restart()
                            }
                        }
                        Timer {
                            id: memRefresh
                            interval: 1200
                            onTriggered: memRow.label = memRow.usage()
                        }
                    }
                    SettingHint {
                        text: "Icons are kept on disk, so freeing memory does not slow anything down: pages and images reload the moment you use them."
                    }
                }

                SettingGroup {
                    title: "Data & About"
                    iconName: "database"
                    RowLayout {
                        Layout.topMargin: 4; spacing: 6
                        Icon { name: "database"; color: page.th.subtext; size: 14; Layout.preferredWidth: 14; Layout.preferredHeight: 14 }
                        Text { textFormat: Text.PlainText; color: page.th.subtext; font.pixelSize: 12; font.weight: Font.DemiBold; text: "Backup" }
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8
                        AppButton {
                            width: Math.min(230, parent.width)
                            primary: true
                            text: "Backup Data (Export JSON)"
                            iconName: "download"
                            onClicked: {
                                const p = core.pickSaveFile("Backup data", core.defaultBackupPath(), "JSON (*.json)")
                                if (p !== "")
                                    core.backupTo(p)
                            }
                        }
                        AppButton {
                            width: Math.min(230, parent.width)
                            text: "Restore Data (Import JSON)"
                            iconName: "upload"
                            onClicked: {
                                const f = core.pickFiles("Restore data", "JSON (*.json)", false)
                                if (f.length === 0)
                                    return
                                const risky = core.restoreWarnings(f[0])
                                let text = "This replaces all current items and settings with the backup. Continue?"
                                if (risky.length > 0)
                                    text = "These programs in the backup start with extra arguments. Restore only a file you trust.\n\n"
                                           + risky.slice(0, 8).join("\n")
                                           + (risky.length > 8 ? "\n... and " + (risky.length - 8) + " more" : "")
                                           + "\n\n" + text
                                page.host.ask("Restore data", text,
                                              ["Restore", "Cancel"], i => { if (i === 0) core.restoreFrom(f[0]) },
                                              -1, ["upload", "close"])
                            }
                        }
                        AppButton { width: Math.min(230, parent.width); text: "Open Backup Folder"; iconName: "folder-open"; onClicked: core.openBackupFolder() }
                    }
                    RowLayout {
                        Layout.topMargin: 4; spacing: 6
                        Icon { name: "wrench"; color: page.th.subtext; size: 14; Layout.preferredWidth: 14; Layout.preferredHeight: 14 }
                        Text { textFormat: Text.PlainText; color: page.th.subtext; font.pixelSize: 12; font.weight: Font.DemiBold; text: "Maintenance" }
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8
                        AppButton { width: Math.min(230, parent.width); text: "Clear Cache"; iconName: "eraser"; onClicked: core.clearCache() }
                    }
                    RowLayout {
                        Layout.topMargin: 4; spacing: 6
                        Icon { name: "info"; color: page.th.subtext; size: 14; Layout.preferredWidth: 14; Layout.preferredHeight: 14 }
                        Text { textFormat: Text.PlainText; color: page.th.subtext; font.pixelSize: 12; font.weight: Font.DemiBold; text: "About" }
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8
                        AppButton { width: Math.min(230, parent.width); text: "About"; iconName: "info"; onClicked: page.host.ask("About Dockly", core.aboutText(), ["OK"], null, -1, ["check"]) }
                        AppButton { width: Math.min(230, parent.width); text: "Check for Updates"; iconName: "refresh"; onClicked: page.host.ask("Check for Updates", core.checkForUpdates(), ["OK"], null, -1, ["check"]) }
                    }
                    // the destructive action sits apart from everything else
                    Rectangle { Layout.fillWidth: true; Layout.topMargin: 8; implicitHeight: 1; color: page.th.border }
                    RowLayout {
                        Layout.topMargin: 4; spacing: 6
                        Icon { name: "reset"; color: page.th.subtext; size: 14; Layout.preferredWidth: 14; Layout.preferredHeight: 14 }
                        Text { textFormat: Text.PlainText; color: page.th.subtext; font.pixelSize: 12; font.weight: Font.DemiBold; text: "Reset" }
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8
                        AppButton {
                            width: Math.min(230, parent.width)
                            text: "Reset All Settings"
                            iconName: "reset"
                            danger: true
                            onClicked: page.host.ask("Reset settings", "Restore every setting to its default?",
                                                     ["Reset", "Cancel"], i => { if (i === 0) core.resetSettings() }, 0, ["reset", "close"])
                        }
                    }
                }
            }
        }
        }
    }
}
