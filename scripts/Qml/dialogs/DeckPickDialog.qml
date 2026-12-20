import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LH

// Choose the library resources shown in one custom Deck tab. Each row has one of four states:
//   free      - not in any tab: checking it places it here
//   here      - already in this tab: unchecking it returns it to its built-in category
//   other     - in another tab: checking it moves it here, after confirmation (names the source tab)
//   grouped   - a link of a site group: cannot be placed (disabled, labelled)
AppDialog {
    id: dlg
    property string tabId: ""
    property string tabName: ""
    property var entries: []
    property var checked: ({})   // id -> bool
    property var base: ({})      // id -> state when opened
    property bool confirming: false
    readonly property var visibleEntries: {
        const q = filter.text.trim().toLowerCase()
        return q === "" ? entries : entries.filter(e => e.name.toLowerCase().indexOf(q) >= 0)
    }

    title: "Items in " + tabName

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
                Layout.maximumWidth: 150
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
            model: dlg.visibleEntries
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                required property var modelData
                readonly property string st: dlg.stateOf(modelData)
                width: ListView.view.width
                leftPadding: 8
                rightPadding: 12
                enabled: st !== "grouped"
                function setOn(v) { const c = dlg.checked; c[modelData.id] = v; dlg.checked = c }
                onClicked: if (enabled) setOn(dlg.checked[modelData.id] !== true)
                contentItem: RowLayout {
                    spacing: 10
                    CheckBox {   // first in the row, so it sits on the left edge
                        Layout.alignment: Qt.AlignVCenter
                        focusPolicy: Qt.NoFocus
                        enabled: st !== "grouped"
                        checked: dlg.checked[modelData.id] === true
                        onToggled: setOn(checked)
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: modelData.name
                        color: st !== "grouped" ? dlg.th.text : dlg.th.subtext
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                        verticalAlignment: Text.AlignVCenter
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.maximumWidth: 90
                        elide: Text.ElideRight
                        color: dlg.th.subtext
                        font.pixelSize: 11
                        verticalAlignment: Text.AlignVCenter
                        text: modelData.cat === LH.Browser ? "Browsers" : modelData.cat === LH.Web ? "Web" : "Apps"
                    }
                    Chip {
                        Layout.alignment: Qt.AlignVCenter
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
            Text {
                anchors.centerIn: parent
                visible: dlg.visibleEntries.length === 0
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
