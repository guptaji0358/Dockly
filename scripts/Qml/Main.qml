import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import LH

ApplicationWindow {
    id: win
    width: 1240
    height: 780
    minimumWidth: 900
    minimumHeight: 560
    title: "Dockly"
    flags: Qt.Window | Qt.FramelessWindowHint
    color: th.bg
    font.family: "Segoe UI"
    font.pixelSize: 14

    readonly property var th: core.theme
    property int tab: 0
    readonly property string query: search.text
    property var visited: [0]
    function keep(i) { return visible && (tab === i || visited.indexOf(i) >= 0) }
    Connections {
        target: core
        function onMemoryTrimmed() { win.visited = [win.tab] }
    }
    onVisibleChanged: if (!visible) visited = [tab]
    Binding { target: Fx; property: "windowActive"; value: win.active }
    property var ctx: ({})
    property string ctxCollection: ""
    property var ctxCollections: []
    property string pendingAddItem: ""
    signal collectionCreated(string id)
    ItemModel { id: diagModel; category: LH.Software }   // used by the --dialog panel diagnostic

    palette {
        window: th.bg
        windowText: th.text
        base: th.surface
        text: th.text
        button: th.surface
        buttonText: th.text
        highlight: th.accent
        highlightedText: "white"
        placeholderText: th.subtext
        mid: th.border
        dark: th.surface
        light: th.cardHover
    }

    readonly property var tabs: [
        {icon: "home", name: "Home", full: "Home"},
        {icon: "software", name: "Software", full: "Software Hub"},
        {icon: "web", name: "Browsers", full: "Browsers"},
        {icon: "documents", name: "Documents", full: "Documents Hub"},
        {icon: "qrc:/lh/folder-small.png", name: "Folders", full: "Folders Hub"},
        {icon: "entertainment", name: "Entertainment", full: "Entertainment Hub"},
        {icon: "web", name: "Web", full: "Web Shortcuts"},
        {icon: "qrc:/lh/vscode.png", name: "VS Code", full: "VS Code Projects"},
        {icon: "collections", name: "Collections", full: "Collections"},
        {icon: "layers", name: "Deck Tabs", full: "Deck Tabs"},
        {icon: "sites", name: "Sites", full: "Sites"},
        {icon: "connector", name: "Connectors", full: "Connectors"},
        {icon: "settings", name: "Settings", full: "Settings"}
    ]

    // "#tag" filters in the search box; alias is an extra spelling (#docs, #media, #links)
    readonly property var searchTags: [
        {key: "software", alias: "apps", cat: LH.Software, hint: "Installed programs"},
        {key: "browsers", alias: "browser", cat: LH.Browser, hint: "Installed web browsers"},
        {key: "documents", alias: "docs", cat: LH.Document, hint: "Files"},
        {key: "folders", alias: "folder", cat: LH.Folder, hint: "Folders"},
        {key: "entertainment", alias: "media", cat: LH.Entertainment, hint: "Music, video, games"},
        {key: "web", alias: "links", cat: LH.Web, hint: "Websites and shortcuts"},
        {key: "vscode", alias: "code", cat: LH.VSCode, hint: "VS Code projects"},
        {key: "collections", alias: "workspaces", cat: LH.Collection, hint: "Groups of cards"}
    ]

    // the user's own tags join the categories in the "#" list (#work, #client-a)
    property var userTags: core.tagList(-1)
    Connections {
        target: core
        function onItemsChanged() { win.userTags = core.tagList(-1) }
    }
    readonly property var allSearchTags: searchTags.concat(
        userTags.filter(t => !searchTags.some(c => c.key === t.tag || c.alias === t.tag))
                .map(t => ({key: t.tag, alias: "", cat: -1, tag: true, hint: "Tag  ·  " + t.count + " item(s)"})))

    // Ctrl+1..9 -> tab index. Ctrl+1..8 keep their old pages; Ctrl+9 is the Browsers tab.
    readonly property var shortcutTabs: [0, 1, 3, 5, 6, 8, 10, 11, 2]

    // ---- actions shared by every page ---------------------------------

    function launch(id) {
        if (core.launch(id) !== LH.TargetMissing)
            return
        // Item exists? -> No: warn and offer the recovery actions.
        const i = core.itemInfo(id)
        const isWeb = i.category === LH.Web || i.category === LH.VSCode
        const labels = isWeb ? ["Edit URL", "Delete", "Cancel"] : ["Locate Again", "Edit Path", "Delete", "Cancel"]
        const text = isWeb ? "The URL looks invalid:\n" + i.target : "Nothing was found at:\n" + i.target
        choice.ask(isWeb ? "Invalid link" : "Item missing", "\"" + i.name + "\" can't be opened.\n\n" + text, labels, k => {
            const a = labels[k]
            if (a === "Locate Again") {
                locateAgain(id, i.name, i.category)
            } else if (a === "Edit Path" || a === "Edit URL") {
                edit(id)
            } else if (a === "Delete") {
                remove(id)
            }
        }, labels.indexOf("Delete"))
    }

    function edit(id) { itemDialog.openEdit(id) }

    // "Locate Again": the search runs off the UI thread. A sure match is applied by the core, likely
    // ones are offered one at a time, and the picker opens only when there is nothing to offer.
    property var relocating: ({})
    function locateAgain(id, name, category) {
        relocating[id] = {name: name, category: category}
        if (!core.autoRelocate(id)) {
            delete relocating[id]
            pickLocation(id, name, category)
        }
    }
    function pickLocation(id, name, category) {
        let path = ""
        if (category === LH.Folder) {
            path = core.pickFolder("Locate " + name)
        } else {
            const f = core.pickFiles("Locate " + name, core.fileFilter(category), false)
            if (f.length > 0)
                path = f[0]
        }
        if (path !== "")
            core.relocateTo(id, path)
    }
    function offerLocation(id, r, choices, k) {
        const more = choices.length > 1
        const labels = more ? ["Use this", "Next", "Browse", "Cancel"] : ["Use this", "Browse", "Cancel"]
        const count = more ? " (" + (k + 1) + " of " + choices.length + ")" : ""
        choice.ask("Is this it?" + count, "\"" + r.name + "\" may now be here:\n\n" + choices[k], labels, b => {
            if (labels[b] === "Use this")
                core.relocateTo(id, choices[k])
            else if (labels[b] === "Next")
                Qt.callLater(offerLocation, id, r, choices, (k + 1) % choices.length)
            else if (labels[b] === "Browse")
                pickLocation(id, r.name, r.category)
        })
    }
    Connections {
        target: core
        function onRelocateFinished(id, found, choices) {
            const r = win.relocating[id]
            if (!r)
                return
            delete win.relocating[id]
            if (found)
                return
            if (choices.length > 0)
                win.offerLocation(id, r, choices, 0)
            else
                win.pickLocation(id, r.name, r.category)
        }
    }

    function remove(id) {
        const i = core.itemInfo(id)
        if (i.name === undefined)
            return
        if (!core.settings.values.confirmDelete) {
            core.removeItem(id)
            return
        }
        let note = ""
        if (i.category === LH.Collection)
            note = "\n\nThe items inside the collection are not deleted."
        else if (i.category === LH.Software)
            note = "\n\nOnly the card is removed; the program stays installed and in the catalog."
        choice.ask("Delete card", "Delete \"" + i.name + "\"?" + note, ["Delete", "Cancel"],
                   k => { if (k === 0) core.removeItem(id) }, 0)
    }

    function showMenu(id, collectionId) {
        ctx = core.itemInfo(id)
        ctxCollection = collectionId
        ctxCollections = core.collectionsList()
        ctxMenu.popup()
    }

    function addFiles(category) {
        const files = core.pickFiles(category === LH.Document ? "Add Document" : "Add Media",
                                     core.fileFilter(category), true)
        if (files.length === 1)
            itemDialog.openAddTarget(category, files[0], "") // one file: offer name + icon first
        else if (files.length > 1)
            core.addFiles(category, files) // several: added directly, icons via Edit
    }
    function addFolder() {
        const dir = core.pickFolder("Add Folder")
        if (dir !== "")
            itemDialog.openAddTarget(LH.Folder, dir, "")
    }
    function addSoftware() { softwareDialog.openPicker(LH.Software) }
    function addBrowsers() { softwareDialog.openPicker(LH.Browser) }
    function addProject() {
        const dir = core.pickFolder("Add VS Code Project")
        if (dir !== "")
            itemDialog.openAddTarget(LH.VSCode, dir, "")
    }
    function addUrl() { itemDialog.openAdd(LH.Web) }
    function addCollection() { itemDialog.openAdd(LH.Collection) }
    function pickExisting(collectionId) { pickDialog.openFor(collectionId) }
    function ask(title, text, labels, callback, dangerIndex, icons) { choice.ask(title, text, labels, callback, dangerIndex, icons) }

    // ---- window behaviour -----------------------------------------------

    onClosing: close => {
        if (tray.active) {
            close.accepted = false
            hide()
        } else {
            Qt.quit()
        }
    }
    onVisibilityChanged: v => {
        if (v === Window.Minimized && tray.active)
            Qt.callLater(hide)
    }
    onTabChanged: {
        if (visited.indexOf(tab) < 0)
            visited = visited.concat(tab)
        if (Fx.animated)
            fade.restart()
    }

    Component.onCompleted: {
        if (startRing)
            ring.opened = true
        if (startDialog === "panel")
            core.select(diagModel.idAt(0))
        if (startDialog.indexOf("menu:") === 0) {   // diagnostic: open a card's context menu (use with --uiscript shotall)
            const want = startDialog.substring(5)
            if (want.charAt(0) === "#") { diagMenu.id = want.substring(1); diagMenu.start() }   // menu:#<card id>: any category
            else for (let i = 0; i < diagModel.count; ++i)
                if (core.itemInfo(diagModel.idAt(i)).name === want) { diagMenu.id = diagModel.idAt(i); diagMenu.start(); break }
        }
        if (startDialog.indexOf("inspect") === 0) {   // diagnostic: inspect[-all][:Card name] (default card: first program)
            const want = startDialog.indexOf(":") > 0 ? startDialog.substring(startDialog.indexOf(":") + 1) : ""
            let id = diagModel.idAt(0)
            for (let i = 0; i < diagModel.count; ++i)
                if (core.itemInfo(diagModel.idAt(i)).name === want) id = diagModel.idAt(i)
            inspectDialog.showOthers = startDialog.indexOf("inspect-all") === 0
            inspectDialog.openFor(id, core.itemInfo(id).name)
        }
        if (startDialog === "software") {
            core.refreshSoftware()
            softwareDialog.openPicker(LH.Software)
        }
        if (startPage >= 0) {
            tab = startPage
        } else {
            const d = core.settings.values.defaultTab
            tab = d === "software" ? 1 : (d === "custom" ? 8 : 0)
        }
    }

    Timer {   // diagnostic only (--dialog menu:<Card>): opens the card menu once the window has laid out
        id: diagMenu
        property string id
        interval: 900
        onTriggered: { ctxMenu.popupType = Popup.Item; win.showMenu(id, "") }
    }

    Connections {
        target: core
        function onMessage(text, kind) {
            toast.kind = kind
            toast.text = text
            toastTimer.restart()
            if (Fx.effects) {
                toastMark.replay()
                toastDrain.restart()
            }
        }
    }

    // ---- layout -----------------------------------------------------------

    Nebula { id: nebula; anchors.fill: parent }
    HexLattice { anchors.fill: parent; z: -3 }   // faint static echo of the tile shapes (M9)
    ScanLine { id: scanLine; scanning: core.scanning; y: 0; z: 60 } // travels down the top edge during a scan (M6)

    // pointer position feeds the star-field parallax
    HoverHandler {
        enabled: Fx.parallax
        onPointChanged: {
            nebula.px = point.position.x / Math.max(1, win.width)
            nebula.py = point.position.y / Math.max(1, win.height)
        }
    }

    // ---- custom title bar (replaces the native Windows one) ------------------
    Item {
        id: titleBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: 34
        z: 40

        readonly property bool maxed: win.visibility === Window.Maximized

        // drag to move, double-click to maximize / restore
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton
            // start the OS move on first drag, not on press, so double-click still arrives
            onPositionChanged: if (pressed) win.startSystemMove()
            onDoubleClicked: titleBar.maxed ? win.showNormal() : win.showMaximized()
        }

        Row {
            anchors.left: parent.left
            anchors.leftMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8
            Icon { name: "logo"; size: 16; color: win.th.accent; anchors.verticalCenter: parent.verticalCenter }
            Text {
                textFormat: Text.PlainText
                text: win.title
                color: win.th.subtext
                font.pixelSize: 12
                anchors.verticalCenter: parent.verticalCenter
            }
        }

        Row {
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            Repeater {
                model: [
                    {glyph: "", act: 0},
                    {glyph: "", act: 1},
                    {glyph: "", act: 2}
                ]
                delegate: Rectangle {
                    id: cap
                    required property var modelData
                    width: 46
                    height: titleBar.height
                    color: capMouse.containsMouse
                           ? (modelData.act === 2 ? "#e81123" : Qt.rgba(1, 1, 1, 0.12))
                           : "transparent"
                    Text {
                        textFormat: Text.PlainText
                        anchors.centerIn: parent
                        text: cap.modelData.act === 1 && titleBar.maxed ? "" : cap.modelData.glyph
                        font.family: "Segoe MDL2 Assets"
                        font.pixelSize: 10
                        color: capMouse.containsMouse && cap.modelData.act === 2 ? "white" : win.th.text
                    }
                    MouseArea {
                        id: capMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: {
                            if (cap.modelData.act === 0)
                                win.showMinimized()
                            else if (cap.modelData.act === 1)
                                titleBar.maxed ? win.showNormal() : win.showMaximized()
                            else
                                win.close()
                        }
                    }
                }
            }
        }
    }

    // ---- edge / corner resize handles (frameless windows have none) ------------
    Repeater {
        model: [
            {e: Qt.LeftEdge, cur: Qt.SizeHorCursor},
            {e: Qt.RightEdge, cur: Qt.SizeHorCursor},
            {e: Qt.TopEdge, cur: Qt.SizeVerCursor},
            {e: Qt.BottomEdge, cur: Qt.SizeVerCursor},
            {e: Qt.LeftEdge | Qt.TopEdge, cur: Qt.SizeFDiagCursor},
            {e: Qt.RightEdge | Qt.BottomEdge, cur: Qt.SizeFDiagCursor},
            {e: Qt.RightEdge | Qt.TopEdge, cur: Qt.SizeBDiagCursor},
            {e: Qt.LeftEdge | Qt.BottomEdge, cur: Qt.SizeBDiagCursor}
        ]
        delegate: MouseArea {
            required property var modelData
            readonly property bool l: (modelData.e & Qt.LeftEdge) !== 0
            readonly property bool r: (modelData.e & Qt.RightEdge) !== 0
            readonly property bool t: (modelData.e & Qt.TopEdge) !== 0
            readonly property bool b: (modelData.e & Qt.BottomEdge) !== 0
            readonly property bool corner: (l || r) && (t || b)
            enabled: !titleBar.maxed
            z: 50
            x: l ? 0 : (r ? win.width - width : 8)
            y: t ? 0 : (b ? win.height - height : 8)
            width: (l || r) ? (corner ? 10 : 5) : win.width - 16
            height: (t || b) ? (corner ? 10 : 5) : win.height - 16
            cursorShape: modelData.cur
            onPressed: win.startSystemResize(modelData.e)
        }
    }

    // ---- HUD: top bar ---------------------------------------------------------
    Item {
        id: top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: titleBar.bottom
        anchors.margins: 20
        anchors.topMargin: 8
        height: 46
        z: 45   // the "#" suggestion list hangs below this bar, over the pages

        Row {
            id: brand
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10
            Icon { name: "logo"; size: 28; color: win.th.accent; anchors.verticalCenter: parent.verticalCenter }
            Column {
                anchors.verticalCenter: parent.verticalCenter
                Text {
                    textFormat: Text.PlainText
                    text: "DOCKLY"
                    color: win.th.text
                    font.pixelSize: 16
                    font.weight: Font.Bold
                    font.letterSpacing: 5
                }
                Text {
                    textFormat: Text.PlainText
                    text: win.tabs[win.tab].full.toUpperCase()
                    color: win.th.accent
                    font.pixelSize: 10
                    font.letterSpacing: 3
                }
            }
        }

        Glass {
            id: searchBox
            anchors.centerIn: parent
            // centred, so keep the same room on both sides: the brand on the left and the tools on the right
            width: Math.max(180, Math.min(560, parent.width - 2 * (Math.max(brand.width, tools.width) + 24)))
            height: 42
            radius: 21
            tint: 0.5
            Icon { x: 16; anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 18; color: win.th.subtext }
            TextField {
                id: search
                anchors.fill: parent
                leftPadding: 46
                rightPadding: 16
                placeholderText: "Search everything…   ( / )"
                color: win.th.text
                placeholderTextColor: win.th.subtext
                selectByMouse: true
                verticalAlignment: TextInput.AlignVCenter
                background: null
                onTextChanged: {
                    tagList.cur = 0
                    // any text jumps Home and searches every hub
                    if (text.trim() !== "" && win.tab !== 0)
                        win.tab = 0
                }
                Keys.onEscapePressed: { text = ""; focus = false }
                Keys.onPressed: event => {
                    if (!tagList.shown)
                        return
                    const n = tagList.matches.length
                    if (event.key === Qt.Key_Down) {
                        tagList.cur = (tagList.cur + 1) % n
                        event.accepted = true
                    } else if (event.key === Qt.Key_Up) {
                        tagList.cur = (tagList.cur + n - 1) % n
                        event.accepted = true
                    } else if (event.key === Qt.Key_Tab || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        tagList.pick(tagList.matches[tagList.cur])
                        event.accepted = true
                    }
                }
            }
            Shortcut { sequences: [StandardKey.Find, "/"]; onActivated: { search.forceActiveFocus(); search.selectAll() } }
        }

        // "#" suggestions: every category while typing the tag, hidden once a space follows it
        Rectangle {
            id: tagList
            readonly property string word: search.text.charAt(0) === "#" && search.text.indexOf(" ") < 0
                                           ? search.text.slice(1).toLowerCase() : ""
            readonly property var matches: {
                if (search.text.charAt(0) !== "#" || search.text.indexOf(" ") >= 0)
                    return []
                return win.allSearchTags.filter(t => t.key.indexOf(word) === 0 || (t.alias !== "" && t.alias.indexOf(word) === 0))
            }
            readonly property bool shown: search.activeFocus && matches.length > 0
            property int cur: 0
            function pick(t) {
                search.text = "#" + t.key + " "
                search.cursorPosition = search.text.length
            }

            visible: shown
            z: 60
            x: searchBox.x
            y: searchBox.y + searchBox.height + 6
            width: searchBox.width
            height: col.height + 12
            color: win.th.surface
            radius: win.th.radius === 0 ? 0 : 12

            Column {
                id: col
                x: 6; y: 6
                width: parent.width - 12
                Repeater {
                    model: tagList.matches
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        required property int index
                        width: col.width
                        height: 38
                        radius: win.th.radius === 0 ? 0 : 8
                        color: row.index === tagList.cur || rowMouse.containsMouse ? win.th.cardHover : "transparent"
                        Text {
                            textFormat: Text.PlainText
                            x: 12
                            anchors.verticalCenter: parent.verticalCenter
                            text: "#" + row.modelData.key
                            color: win.th.accent
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                        }
                        Text {
                            textFormat: Text.PlainText
                            anchors.right: parent.right
                            anchors.rightMargin: 12
                            anchors.verticalCenter: parent.verticalCenter
                            text: row.modelData.hint
                            color: win.th.subtext
                            font.pixelSize: 12
                        }
                        MouseArea {
                            id: rowMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: { tagList.pick(row.modelData); search.forceActiveFocus() }
                        }
                    }
                }
            }
        }

        Row {
            id: tools
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10

            ViewToolbar { visible: core.settings.values.layoutMode === "grid"; anchors.verticalCenter: parent.verticalCenter }

            Glass {
                id: layoutSwitch
                height: 42
                width: 3 * 42 + 8
                radius: 21
                tint: 0.5
                Row {
                    anchors.centerIn: parent
                    spacing: 0
                    Repeater {
                        model: [{k: "hex", tip: "Honeycomb"}, {k: "orbit", tip: "Orbit"}, {k: "grid", tip: "Classic grid"}]
                        delegate: Item {
                            id: seg
                            required property var modelData
                            readonly property bool on: core.settings.values.layoutMode === modelData.k
                            width: 42; height: 42
                            Rectangle {
                                anchors.centerIn: parent
                                width: 34; height: 34; radius: 17
                                color: seg.on ? win.th.accent : (segMouse.containsMouse ? Qt.rgba(1, 1, 1, 0.10) : "transparent")
                                Behavior on color { enabled: Fx.animated; ColorAnimation { duration: 120 } }
                            }
                            Icon { anchors.centerIn: parent; name: seg.modelData.k; size: 20; color: seg.on ? "white" : win.th.text }
                            MouseArea {
                                id: segMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: core.settings.set("layoutMode", seg.modelData.k)
                            }
                            ToolTip.visible: segMouse.containsMouse
                            ToolTip.delay: 400
                            ToolTip.text: seg.modelData.tip
                        }
                    }
                }
            }

            Glass {
                height: 42
                width: clock.implicitWidth + 28
                radius: 21
                tint: 0.5
                Text {
                    textFormat: Text.PlainText
                    id: clock
                    anchors.centerIn: parent
                    color: win.th.text
                    font.pixelSize: 14
                    font.letterSpacing: 2
                    text: Qt.formatTime(new Date(), "hh:mm")
                    Timer {
                        interval: 15000; running: win.visible; repeat: true; triggeredOnStart: true
                        onTriggered: clock.text = Qt.formatTime(new Date(), "hh:mm")
                    }
                }
            }
        }
    }

    // ---- pages ---------------------------------------------------------------------
    StackLayout {
        id: stack
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: top.bottom
        anchors.bottom: parent.bottom
        anchors.leftMargin: 24
        anchors.rightMargin: panel.shown ? 352 : 24   // pages make room for the inspector
        Behavior on anchors.rightMargin { enabled: Fx.animated; NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
        anchors.topMargin: 10
        anchors.bottomMargin: 96
        currentIndex: win.tab

        // A page exists only while the window is shown and it has been visited since the last memory trim,
        // so hidden pages (and their images and delegates) do not sit in RAM.
        Loader { active: win.keep(0); sourceComponent: HomePage { host: win; search: win.query } }
        Loader { active: win.keep(1); sourceComponent: CategoryPage { host: win; category: LH.Software } }
        Loader { active: win.keep(2); sourceComponent: CategoryPage { host: win; category: LH.Browser } }
        Loader { active: win.keep(3); sourceComponent: CategoryPage { host: win; category: LH.Document } }
        Loader { active: win.keep(4); sourceComponent: CategoryPage { host: win; category: LH.Folder } }
        Loader { active: win.keep(5); sourceComponent: CategoryPage { host: win; category: LH.Entertainment } }
        Loader { active: win.keep(6); sourceComponent: CategoryPage { host: win; category: LH.Web } }
        Loader { active: win.keep(7); sourceComponent: CategoryPage { host: win; category: LH.VSCode } }
        Loader { active: win.keep(8); sourceComponent: CollectionsPage { host: win } }
        Loader { active: win.keep(9); sourceComponent: DeckTabsPage { host: win } }
        Loader { active: win.keep(10); sourceComponent: SitesPage { host: win } }
        Loader { active: win.keep(11); sourceComponent: ConnectorsPage { host: win } }
        Loader { active: win.keep(12); sourceComponent: SettingsPage { host: win } }
    }

    // ---- floating detail panel ---------------------------------------------------------
    Item {
        id: panelHost
        anchors.right: parent.right
        anchors.top: top.bottom
        anchors.bottom: parent.bottom
        anchors.topMargin: 14
        anchors.bottomMargin: 96
        anchors.rightMargin: 20
        width: 318
        visible: panel.shown || panel.x < 330
        DetailPanel {
            id: panel
            host: win
            width: 300
            height: parent.height
            x: shown ? 0 : 340
            opacity: shown ? 1 : 0
            Behavior on x { enabled: Fx.animated; NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
            Behavior on opacity { enabled: Fx.animated; NumberAnimation { duration: 200 } }
        }
    }

    // ---- orb: opens the radial ring --------------------------------------------------------
    Item {
        id: orb
        width: 66; height: 66
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 22
        z: 20
        scale: orbMouse.pressed ? 0.92 : (orbMouse.containsMouse ? 1.08 : 1)
        Behavior on scale { enabled: Fx.animated; NumberAnimation { duration: 120 } }

        Rectangle {   // pulsing aura
            anchors.centerIn: parent
            width: 66; height: 66; radius: 33
            color: win.th.accent
            opacity: 0.18
            visible: Fx.glow
            SequentialAnimation on scale {
                running: Fx.ambient && Fx.glow
                loops: Animation.Infinite
                NumberAnimation { to: 1.55; duration: 1800; easing.type: Easing.InOutSine }
                NumberAnimation { to: 1.0; duration: 1800; easing.type: Easing.InOutSine }
            }
        }
        Rectangle {
            anchors.fill: parent
            radius: 33
            gradient: Gradient {
                GradientStop { position: 0; color: Qt.lighter(win.th.accent, 1.35) }
                GradientStop { position: 1; color: Qt.darker(win.th.accent, 1.3) }
            }
        }
        Icon { anchors.centerIn: parent; name: "logo"; size: 32; color: "white" }
        MouseArea {
            id: orbMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            acceptedButtons: Qt.LeftButton
            onClicked: ring.opened = !ring.opened
        }
        ToolTip.visible: orbMouse.containsMouse && !ring.opened
        ToolTip.delay: 500
        ToolTip.text: "Open the ring   (Ctrl+Space)"
    }

    // status line: a mark for the kind of message, and a hairline that runs out as the message does
    Item {
        id: toast
        property string text: ""
        property int kind: LH.InfoMessage
        anchors.left: parent.left
        anchors.leftMargin: 28
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 30
        width: parent.width / 2 - 120
        height: toastText.implicitHeight
        visible: text !== ""

        StatusMark {
            id: toastMark
            visible: Fx.effects
            kind: toast.kind
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            textFormat: Text.PlainText
            id: toastText
            x: toastMark.visible ? toastMark.width + 8 : 0
            width: parent.width - x
            text: toast.text
            color: win.th.subtext
            elide: Text.ElideRight
        }
        DrainLine {
            id: toastDrain
            x: toastText.x
            y: toast.height + 4
            length: Math.min(toastText.implicitWidth, toastText.width)
            tone: toastMark.color
            duration: toastTimer.interval
        }
        Timer { id: toastTimer; interval: 5000; onTriggered: toast.text = "" }
    }

    Ring {
        id: ring
        anchors.fill: parent
        anchors.topMargin: titleBar.height // the window buttons stay usable
        z: 48                              // above the search bar, which would cut through the outer circle
        tabs: win.tabs
        current: win.tab
        host: win
        onPicked: i => win.tab = i
    }

    Shortcut { sequences: ["Ctrl+Space", "F2"]; onActivated: ring.opened = !ring.opened }
    // middle click anywhere toggles the ring too
    MouseArea {
        anchors.fill: parent
        z: -2
        acceptedButtons: Qt.MiddleButton
        onClicked: ring.opened = !ring.opened
    }

    // ---- drag & drop of files / folders / links onto the window ---------------------
    DropArea {
        id: windowDrop
        anchors.fill: parent
        z: -1
        onEntered: drag => {
            if (!drag.hasUrls && !(drag.hasText && drag.text.indexOf("http") === 0))
                drag.accepted = false
        }
        onDropped: drop => {
            const items = []
            if (drop.hasUrls) {
                for (let i = 0; i < drop.urls.length; ++i)
                    items.push(drop.urls[i].toString())
            } else if (drop.hasText) {
                items.push(drop.text.trim())
            }
            // the tab you're on hints where files of an unknown type go
            const hints = [-1, LH.Software, -1, LH.Document, -1, LH.Entertainment, LH.Web, -1, -1, -1, -1, -1, -1]
            core.addDropped(items, hints[win.tab])
        }
    }
    DropBrackets {
        anchors.fill: parent
        anchors.margins: 12
        z: 100
        active: windowDrop.containsDrag
    }
    Rectangle {
        anchors.fill: parent
        anchors.margins: 12
        z: 100
        visible: opacity > 0.01
        opacity: windowDrop.containsDrag ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 140 } }
        radius: win.th.radius === 0 ? 0 : 18
        color: Qt.rgba(win.th.accent.r, win.th.accent.g, win.th.accent.b, 0.14)
        border.width: 3
        border.color: win.th.accent
        Text {
            textFormat: Text.PlainText
            anchors.centerIn: parent
            text: "Drop files, folders or links to add them"
            color: win.th.accent
            font.pixelSize: 24
            font.weight: Font.DemiBold
        }
    }

    NumberAnimation { id: fade; target: stack; property: "opacity"; from: 0; to: 1; duration: 180 }

    Repeater {
        model: 9
        delegate: Item {
            required property int index
            Shortcut { sequence: "Ctrl+" + (index + 1); onActivated: win.tab = win.shortcutTabs[index] }
        }
    }

    // ---- context menu -----------------------------------------------------

    // menu rows drawn by hand so the text is always readable in every skin (the stock rows follow the OS palette)
    component Entry: MenuItem {
        id: e
        property string key: subMenu ? subMenu.key : "" // Alt+key while its menu is open; empty = none
        implicitWidth: 480 // wide enough for the longest row (the Process Guard state)
        implicitHeight: 36
        leftPadding: 16
        rightPadding: 16
        contentItem: Item {
            Text {
                anchors.fill: parent
                anchors.rightMargin: keyText.visible ? keyText.implicitWidth + 16 + (e.subMenu ? 18 : 0) : 0
                textFormat: Text.PlainText
                text: e.text
                color: e.enabled ? win.th.text : win.th.subtext
                font.pixelSize: 14
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }
            Text {
                id: keyText
                anchors.right: parent.right
                anchors.rightMargin: e.subMenu ? 18 : 0 // left of the submenu arrow
                anchors.verticalCenter: parent.verticalCenter
                visible: e.key !== ""
                textFormat: Text.PlainText
                text: "Alt+" + e.key
                color: win.th.subtext
                opacity: e.enabled ? 1 : 0.6
                font.pixelSize: 12
            }
        }
        background: Rectangle {
            color: e.highlighted ? win.th.cardHover : "transparent"
            radius: win.th.radius === 0 ? 0 : 6
        }
    }
    component Sep: MenuSeparator {
        contentItem: Rectangle {
            implicitHeight: 1
            color: win.th.border
        }
    }

    component Styled: Menu {
        id: styled
        property string key // on a submenu: the key of the row that opens it
        contentItem: MenuList { menu: styled }
        padding: 6
        // explicit width: the width derived from the custom rows collapsed to just the padding, hiding every entry
        implicitWidth: 480 + leftPadding + rightPadding
        delegate: Entry { arrow: Text { x: parent.width - width - 14; y: (parent.height - height) / 2; text: "\u203a"; color: win.th.subtext; font.pixelSize: 18 } }
        background: Rectangle {
            color: win.th.surface
            radius: win.th.radius === 0 ? 0 : 8
        }
    }

    Styled {
        id: ctxMenu
        Entry {
            text: win.ctx.category === LH.Collection ? "Launch All" : "Open"
            key: "O"
            onTriggered: win.launch(win.ctx.id)
        }
        Entry {
            text: win.ctx.favorite ? "Remove from Favorites" : "Add to Favorites"
            key: "F"
            onTriggered: core.setFavorite(win.ctx.id, !win.ctx.favorite)
        }
        Entry {
            readonly property bool applies: win.ctx.category === LH.Collection
            readonly property bool on: core.settings.values.startupWorkspace === win.ctx.id
            // not checkable: a checkable item stops following the setting after its first click
            text: on ? "✓  Open at startup" : "Open at startup"
            key: "U"
            visible: applies
            height: applies ? implicitHeight : 0
            onTriggered: core.settings.set("startupWorkspace", on ? "" : win.ctx.id)
        }
        Entry {
            readonly property bool applies: win.ctx.category === LH.Collection
            readonly property bool on: core.settings.values.dailyCollection === win.ctx.id
            text: on ? "✓  Daily group" : "Daily group"
            key: "G"
            visible: applies
            height: applies ? implicitHeight : 0
            onTriggered: core.settings.set("dailyCollection", on ? "" : win.ctx.id)
        }
        Sep {}
        Entry {
            readonly property bool applies: win.ctx.category === LH.Software && win.ctx.running === true
            text: "Open New Window"
            key: "W"
            visible: applies
            height: applies ? implicitHeight : 0
            onTriggered: core.launchNew(win.ctx.id)
        }
        Entry {
            readonly property bool applies: win.ctx.category === LH.Software
            text: "Run as Administrator"
            key: "A"
            visible: applies
            height: applies ? implicitHeight : 0
            onTriggered: core.launchAsAdmin(win.ctx.id)
        }
        Entry {
            readonly property bool applies: win.ctx.category === LH.Software
            readonly property bool on: win.ctx.guard !== false
            // not checkable (see "Open at startup"); the state text never claims continuous protection: actions run only on request
            text: on ? "✓  Background Process Guard: ON (runs only when you ask)" : "Background Process Guard: OFF"
            key: "B"
            visible: applies
            height: applies ? implicitHeight : 0
            onTriggered: core.setGuard(win.ctx.id, !on)
        }
        Entry {
            readonly property bool applies: win.ctx.category === LH.Software
            text: "Inspect Processes..."
            key: "I"
            visible: applies
            height: applies ? implicitHeight : 0
            onTriggered: inspectDialog.openFor(win.ctx.id, win.ctx.name)
        }
        Entry {
            readonly property bool applies: win.ctx.category === LH.Software
            text: "Run with Arguments..."
            key: "R"
            visible: applies
            height: applies ? implicitHeight : 0
            onTriggered: argsDialog.openFor(win.ctx.id, win.ctx.name)
        }
        Entry {
            readonly property bool applies: win.ctx.category !== LH.Collection
            text: win.ctx.category === LH.Web || win.ctx.category === LH.VSCode ? "Copy Link" : "Copy Path"
            key: "C"
            visible: applies
            height: applies ? implicitHeight : 0
            onTriggered: core.copyPath(win.ctx.id)
        }
        Sep {}
        Entry {
            text: win.ctx.category === LH.Collection ? "Rename..." : "Edit..."
            key: "E"
            onTriggered: win.edit(win.ctx.id)
        }
        Entry {
            text: "Change Icon..."
            key: "H"
            onTriggered: win.edit(win.ctx.id)
        }
        Entry {
            readonly property bool applies: win.ctx.status !== 0 && win.ctx.category !== LH.Web && win.ctx.category !== LH.VSCode
                                            && win.ctx.category !== LH.Collection
            text: "Locate Again..."
            key: "L"
            visible: applies
            height: applies ? implicitHeight : 0
            onTriggered: {
                locateAgain(win.ctx.id, win.ctx.name, win.ctx.category)
            }
        }
        Entry {
            readonly property bool applies: win.ctx.category !== LH.Web && win.ctx.category !== LH.VSCode
                                            && win.ctx.category !== LH.Collection
            text: "Show in Folder"
            key: "S"
            visible: applies
            height: applies ? implicitHeight : 0
            onTriggered: core.showInFolder(win.ctx.id)
        }
        Styled {
            id: colMenu
            title: "Add to Collection"
            key: "T"
            enabled: win.ctx.category !== LH.Collection
            Instantiator {
                model: win.ctxCollections
                delegate: Entry {
                    required property var modelData
                    required property int index
                    key: index < 9 ? String(index + 1) : "" // the first nine collections
                    text: modelData.name
                    onTriggered: core.addToCollection(modelData.id, [win.ctx.id])
                }
                onObjectAdded: (index, object) => colMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => colMenu.removeItem(object)
            }
            Entry {
                text: "New Collection..."
                key: "N"
                onTriggered: {
                    win.pendingAddItem = win.ctx.id
                    win.addCollection()
                }
            }
        }
        Entry {
            readonly property bool applies: win.ctxCollection !== ""
            text: "Remove from this Collection"
            key: "M"
            visible: applies
            height: applies ? implicitHeight : 0
            onTriggered: core.removeFromCollection(win.ctxCollection, win.ctx.id)
        }
        Sep {}
        Entry {
            text: "Delete"
            key: "D"
            onTriggered: win.remove(win.ctx.id)
        }
    }

    // ---- dialogs ------------------------------------------------------------

    ItemDialog {
        id: itemDialog
        onCreated: id => {
            if (category === LH.Collection) {
                if (win.pendingAddItem !== "")
                    core.addToCollection(id, [win.pendingAddItem])
                win.collectionCreated(id)
            }
            win.pendingAddItem = ""
        }
        onClosed: win.pendingAddItem = ""
    }
    PickDialog { id: pickDialog }
    PickSoftwareDialog {
        id: softwareDialog
        onCustomize: (target, name) => itemDialog.openAddTarget(softwareDialog.category, target, name)
    }
    ChoiceDialog { id: choice }
    WebCleanupDialog { id: webCleanupDialog }
    // Background link check: first 20 s after start, then every 6 h. Cached answers keep it light.
    Timer {
        running: true
        interval: 20000
        onTriggered: {
            interval = 6 * 3600 * 1000
            core.webCleanup.scan()
        }
    }
    Connections {
        target: core.webCleanup
        function onScanFinished(rep) {
            if (rep.ok && rep.cleanable > 0 && !webCleanupDialog.opened)
                webCleanupDialog.review(rep)
        }
    }
    ArgsDialog { id: argsDialog }
    InspectDialog { id: inspectDialog }
}
