import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LH

// Choose the library resources shown in one custom Deck tab. Each row has one of four states:
//   free      - not in any tab: checking it places it here
//   here      - already in this tab: unchecking it returns it to its built-in category
//   other     - in another tab: checking it moves it here, after confirmation (names the source tab)
//   grouped   - a link of a site group whose site does not allow placing: disabled, labelled
// Links of a site group are listed under one collapsed header per site (name and link count);
// a site whose rule allows placing shows its links as ordinary free/here/other rows.
AppDialog {
    id: dlg
    property string tabId: ""
    property string tabName: ""
    property var entries: []
    property var checked: ({})   // id -> bool
    property var base: ({})      // id -> state when opened
    property bool confirming: false
    readonly property string needle: filter.text.trim().toLowerCase()
    property var expandedSites: ({})  // siteId -> true when the header is open
    // rows of the list: built-in rows as they are, site-group rows under a header per site.
    // While a filter is typed every matching site is open, so the matches are visible.
    readonly property var displayRows: {
        const q = needle
        const top = [], headers = {}
        for (const e of entries) {
            if (q !== "" && e.name.toLowerCase().indexOf(q) < 0) continue
            if (e.siteId) {
                let h = headers[e.siteId]
                if (!h) {
                    h = {kind: "header", siteId: e.siteId, name: e.site, count: 0, open: false, items: []}
                    headers[e.siteId] = h
                    top.push(h)
                }
                h.items.push(e)
                h.count++
            } else {
                top.push(Object.assign({kind: "entry"}, e))
            }
        }
        const rows = []
        for (const r of top) {
            if (r.kind !== "header") { rows.push(r); continue }
            r.open = q !== "" || expandedSites[r.siteId] === true
            rows.push(r)
            if (r.open)
                for (const c of r.items) rows.push(Object.assign({kind: "entry", inSite: true}, c))
        }
        return rows
    }

    title: "Items in " + tabName
    // wide enough for the name, category and state columns to sit on one clean line
    width: Math.min(640, (Overlay.overlay ? Overlay.overlay.width : 640) - 40)

    function tabNameOf(id) {
        const t = core.deckTabs().find(x => x.id === id)
        return t ? t.name : ""
    }
    function stateOf(e) {
        if (e.grouped) return "grouped"
        if (e.tabId === dlg.tabId) return "here"
        if (e.tabId !== "") return "other"
        return "free"
    }
    function openFor(id, name) {
        tabId = id; tabName = name; confirming = false; filter.text = ""
        expandedSites = ({})
        entries = core.placementCandidates()
        const c = {}, b = {}
        for (const e of entries) {
            const s = stateOf(e)
            b[e.id] = s
            c[e.id] = s === "here"
        }
        checked = c; base = b
        open()
    }
    // the rows that change when Apply is pressed
    function changes() {
        const toPlace = [], toMove = [], toReturn = []
        for (const e of entries) {
            const s = base[e.id], on = checked[e.id] === true
            if (s === "grouped") continue
            if (on && s === "free") toPlace.push(e.id)
            if (on && s === "other") toMove.push(e.id)
            if (!on && s === "here") toReturn.push(e.id)
        }
        return {toPlace: toPlace, toMove: toMove, toReturn: toReturn}
    }
    function apply() {
        const ch = changes()
        if (ch.toMove.length > 0 && !confirming) {
            confirming = true // ask first: naming the tabs they leave
            return
        }
        const ids = ch.toPlace.concat(ch.toMove)
        if (ids.length > 0) core.placeItems(ids, tabId)
        for (const id of ch.toReturn) core.unplaceItem(id)
        confirming = false
        close()
    }
    function toggleSite(siteId) {
        const s = Object.assign({}, expandedSites)
        s[siteId] = !(s[siteId] === true)
        expandedSites = s
    }
    function sourceTabs() {
        const names = []
        for (const id of changes().toMove) {
            const n = tabNameOf(entries.find(e => e.id === id).tabId)
            if (n !== "" && names.indexOf(n) < 0) names.push(n)
        }
        return names.join(", ")
    }

    // Section heading: an icon and an uppercase label.
    component Section: RowLayout {
        property string iconName: ""
        property string label: ""
        Layout.fillWidth: true
        spacing: 8
        Icon {
            name: parent.iconName
            color: dlg.th.accent
            size: 16
            Layout.preferredWidth: 16
            Layout.preferredHeight: 16
        }
        Text {
            textFormat: Text.PlainText
            text: parent.label.toUpperCase()
            color: dlg.th.subtext
            font.pixelSize: 11
            font.weight: Font.DemiBold
            font.letterSpacing: 1.5
            Layout.fillWidth: true
        }
    }
    // Icon-plus-label badge for one row state.
    component Chip: Rectangle {
        id: chip
        property string iconName: ""
        property string label: ""
        property color tone: dlg.th.subtext
        implicitHeight: 22
        implicitWidth: chipRow.implicitWidth + 16
        radius: height / 2
        color: Qt.rgba(tone.r, tone.g, tone.b, 0.14)
        border.width: 1
        border.color: Qt.rgba(tone.r, tone.g, tone.b, 0.45)
        RowLayout {
            id: chipRow
            anchors.centerIn: parent
            spacing: 5
            Icon {
                name: chip.iconName
                color: chip.tone
                size: 12
                Layout.preferredWidth: 12
                Layout.preferredHeight: 12
            }
            Text {
                textFormat: Text.PlainText
                text: chip.label
                color: chip.tone
                font.pixelSize: 11
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                Layout.maximumWidth: 90
            }
        }
    }

    // search row
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        visible: !dlg.confirming
        Icon {
            name: "search"
            color: dlg.th.subtext
            size: 16
            Layout.preferredWidth: 16
            Layout.preferredHeight: 16
        }
        TextField {
            id: filter
            Layout.fillWidth: true
            implicitHeight: 38
            placeholderText: "Filter items..."
            color: dlg.th.text
            placeholderTextColor: dlg.th.subtext
            selectByMouse: true
            background: Rectangle {
                radius: 8
                color: dlg.th.bg
                border.color: filter.activeFocus ? dlg.th.accent : dlg.th.border
            }
        }
    }

    // list
    ColumnLayout {
        visible: !dlg.confirming
        Layout.fillWidth: true
        spacing: 6
        Section { iconName: "list"; label: "Items" }
        ListView {
            Layout.fillWidth: true
            Layout.preferredHeight: 340
            clip: true
            model: dlg.displayRows
            ScrollBar.vertical: ScrollBar {}
            delegate: DelegateChooser {
                role: "kind"
                DelegateChoice {
                    roleValue: "header"
                    ItemDelegate {
                        required property var modelData
                        width: ListView.view.width
                        leftPadding: 8
                        rightPadding: 12
                        onClicked: dlg.toggleSite(modelData.siteId)
                        contentItem: RowLayout {
                            spacing: 8
                            Text {
                                textFormat: Text.PlainText
                                text: modelData.open ? "▾" : "▸"
                                color: dlg.th.accent
                                font.pixelSize: 14
                                Layout.preferredWidth: 14
                                horizontalAlignment: Text.AlignHCenter
                            }
                            Text {
                                textFormat: Text.PlainText
                                text: modelData.name
                                color: dlg.th.text
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                verticalAlignment: Text.AlignVCenter
                            }
                            Text {
                                textFormat: Text.PlainText
                                text: modelData.count + (modelData.count === 1 ? " link" : " links")
                                color: dlg.th.subtext
                                font.pixelSize: 11
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                }
                DelegateChoice {
                    roleValue: "entry"
                    ItemDelegate {
                        id: row
                        required property var modelData
                        readonly property string st: dlg.stateOf(modelData)
                        readonly property bool on: dlg.checked[modelData.id] === true
                        width: ListView.view.width
                        height: 46
                        leftPadding: modelData.inSite === true ? 28 : 10
                        rightPadding: 10
                        enabled: st !== "grouped"
                        focusPolicy: Qt.NoFocus
                        highlighted: false   // no default highlight colour: the row shows only its own state
                        // a new object each time, so every row's binding to `checked` re-evaluates
                        function setOn(v) { const c = Object.assign({}, dlg.checked); c[modelData.id] = v; dlg.checked = c }
                        // the whole row is the target: a click anywhere on it checks or unchecks it
                        onClicked: setOn(!on)
                        background: Rectangle {
                            radius: 10
                            color: row.down ? Qt.rgba(dlg.th.accent.r, dlg.th.accent.g, dlg.th.accent.b, 0.16)
                                 : row.hovered && row.enabled ? Qt.rgba(1, 1, 1, 0.06) : "transparent"
                            border.width: row.on ? 1 : 0
                            border.color: Qt.rgba(dlg.th.accent.r, dlg.th.accent.g, dlg.th.accent.b, 0.5)
                        }
                        contentItem: RowLayout {
                            spacing: 12
                            // the tick box: drawn from `on` (not a CheckBox), so it always matches the stored state
                            Rectangle {
                                Layout.preferredWidth: 20
                                Layout.preferredHeight: 20
                                Layout.alignment: Qt.AlignVCenter
                                radius: 6
                                color: row.on ? dlg.th.accent : "transparent"
                                border.width: 1.5
                                border.color: row.on ? dlg.th.accent : dlg.th.subtext
                                opacity: row.enabled ? 1 : 0.4
                                Icon { anchors.centerIn: parent; visible: row.on; name: "check"; size: 12; color: "white" }
                            }
                            // the item's own card icon (the same one the dock shows: app, browser or site favicon)
                            Item {
                                Layout.preferredWidth: 28
                                Layout.preferredHeight: 28
                                Layout.alignment: Qt.AlignVCenter
                                Image {
                                    id: rowIcon
                                    anchors.fill: parent
                                    source: "image://item/" + modelData.id + "?v=" + core.iconVersion
                                    sourceSize: Qt.size(56, 56)
                                    fillMode: Image.PreserveAspectFit
                                    mipmap: true
                                }
                                Icon {   // default while the icon loads or when none exists
                                    anchors.centerIn: parent
                                    visible: rowIcon.status !== Image.Ready
                                    name: modelData.cat === LH.Web ? "web" : modelData.cat === LH.Browser ? "browser" : "software"
                                    size: 22
                                    color: dlg.th.subtext
                                }
                            }
                            Text {
                                textFormat: Text.PlainText
                                text: modelData.name
                                color: st !== "grouped" ? dlg.th.text : dlg.th.subtext
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignVCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                            // fixed-width columns, so the category and state line up in every row
                            Text {
                                textFormat: Text.PlainText
                                Layout.preferredWidth: 70
                                Layout.alignment: Qt.AlignVCenter
                                horizontalAlignment: Text.AlignRight
                                elide: Text.ElideRight
                                color: dlg.th.subtext
                                font.pixelSize: 11
                                verticalAlignment: Text.AlignVCenter
                                text: modelData.cat === LH.Browser ? "Browsers" : modelData.cat === LH.Web ? "Web" : "Apps"
                            }
                            Item {
                                Layout.preferredWidth: 124
                                Layout.preferredHeight: 22
                                Layout.alignment: Qt.AlignVCenter
                                Chip {
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    iconName: st === "here" ? "check" : st === "other" ? "layers"
                                            : st === "grouped" ? "ban" : "add"
                                    tone: st === "here" ? dlg.th.accent : st === "grouped" ? dlg.th.missing : dlg.th.subtext
                                    label: st === "here" ? "This tab"
                                         : st === "other" ? "In " + dlg.tabNameOf(modelData.tabId)
                                         : st === "grouped" ? "Site group"
                                         : "Free"
                                }
                            }
                        }
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: dlg.displayRows.length === 0
                textFormat: Text.PlainText
                text: "No programs, browsers or web links match."
                color: dlg.th.subtext
            }
        }
    }

    // confirmation step for items that leave another tab
    ColumnLayout {
        visible: dlg.confirming
        Layout.fillWidth: true
        spacing: 8
        Section { iconName: "layers"; label: "Confirm move" }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            color: dlg.th.text
            font.pixelSize: 14
            text: dlg.changes().toMove.length + " item(s) move from " + dlg.sourceTabs() + " to \"" + dlg.tabName
                  + "\". Each item leaves its old tab and nothing is copied."
        }
    }

    // footer: one primary action, Cancel and Back as secondary
    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: 6
        spacing: 8
        Item { Layout.fillWidth: true }
        AppButton {
            visible: dlg.confirming
            text: "Back"
            onClicked: dlg.confirming = false
        }
        AppButton { text: "Cancel"; onClicked: dlg.close() }
        AppButton {
            primary: true
            iconName: dlg.confirming ? "layers" : "check"
            text: dlg.confirming ? "Move" : "Apply"
            onClicked: dlg.apply()
        }
    }
}
