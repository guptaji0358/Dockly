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

    TextField {
        id: filter
        visible: !dlg.confirming
        Layout.fillWidth: true
        implicitHeight: 38
        placeholderText: "Filter..."
        color: dlg.th.text
        placeholderTextColor: dlg.th.subtext
        background: Rectangle {
            radius: 8
            color: dlg.th.bg
            border.color: filter.activeFocus ? dlg.th.accent : dlg.th.border
        }
    }
    ListView {
        visible: !dlg.confirming
        Layout.fillWidth: true
        Layout.preferredHeight: 340
        clip: true
        model: dlg.visibleEntries
        ScrollBar.vertical: ScrollBar {}
        delegate: CheckDelegate {
            required property var modelData
            readonly property string st: dlg.stateOf(modelData)
            width: ListView.view.width
            leftPadding: indicator.width + 8 // the checkbox sits on the left; the text starts after it
            rightPadding: 12
            enabled: st !== "grouped"
            checked: dlg.checked[modelData.id] === true
            onToggled: { const c = dlg.checked; c[modelData.id] = checked; dlg.checked = c }
            contentItem: RowLayout {
                spacing: 8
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
                    Layout.preferredWidth: 170
                    horizontalAlignment: Text.AlignRight
                    elide: Text.ElideRight
                    color: dlg.th.subtext
                    font.pixelSize: 11
                    text: st === "here" ? "in this tab"
                        : st === "other" ? "in tab " + dlg.tabNameOf(modelData.tabId)
                        : st === "grouped" ? "site group link: not placeable"
                        : modelData.cat === LH.Browser ? "Browsers" : modelData.cat === LH.Web ? "Web" : "Apps"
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

    // confirmation step for items that leave another tab
    Text {
        visible: dlg.confirming
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        color: dlg.th.text
        font.pixelSize: 14
        text: dlg.changes().toMove.length + " item(s) move from " + dlg.sourceTabs() + " to \"" + dlg.tabName
              + "\". Each item leaves its old tab and nothing is copied."
    }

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
            text: dlg.confirming ? "Move" : "Apply"
            onClicked: dlg.apply()
        }
    }
}
