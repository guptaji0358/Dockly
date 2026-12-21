import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Create, rename or delete a custom Deck tab. Deleting only removes the tab and its placements:
// every resource it held returns to its built-in category, and no resource is deleted.
AppDialog {
    id: dlg
    property string mode: "create" // create | rename | delete
    property string tabId: ""
    property string tabName: ""
    property int placedCount: 0
    signal finished(string id) // "" when the tab was deleted

    title: mode === "create" ? "New Deck Tab" : mode === "rename" ? "Rename Deck Tab" : "Delete Deck Tab"

    // The icon dropdown: "" (the default), the built-in icons, then uploaded pictures; a value that is
    // in none of those (an old or missing file) is still listed so that it is not lost on save.
    function setIcon(v) {
        const list = [""].concat(core.iconNames(), core.deckIconLibrary())
        if (v !== "" && list.indexOf(v) < 0) list.push(v)
        iconPick.model = list
        iconPick.currentIndex = list.indexOf(v)
    }
    function selectedIcon() {
        return iconPick.currentIndex >= 0 ? iconPick.model[iconPick.currentIndex] : ""
    }
    function labelFor(v) {
        if (v === "") return "Default icon"
        if (v.indexOf("/") >= 0 || v.indexOf("\\") >= 0) return "Own icon: " + v.split(/[\\\/]/).pop()
        return v
    }
    // Uploading copies the picture into the app's own icon folder at once, so it is in the list.
    function uploadIcon() {
        const f = core.pickFiles("Choose icon image", core.imageFilter(), false)
        if (f.length === 0) return
        const stored = core.importDeckIcon(f[0])
        if (stored !== "") setIcon(stored)
    }

    function openCreate() {
        mode = "create"; tabId = ""; tabName = ""; nameField.text = ""; setIcon("")
        open()
    }
    function openRename(id, name, icon) {
        mode = "rename"; tabId = id; tabName = name; nameField.text = name; setIcon(icon)
        open()
    }
    function openDelete(id, name, count) {
        mode = "delete"; tabId = id; tabName = name; placedCount = count
        open()
    }

    function save() {
        const name = nameField.text.trim()
        if (name === "") return
        if (mode === "create") {
            const id = core.createDeckTab(name, selectedIcon(), 0)
            if (id !== "") finished(id)
        } else if (core.updateDeckTab(tabId, name, selectedIcon(), 0)) {
            finished(tabId)
        }
        close()
    }
    function remove() {
        core.deleteDeckTab(tabId)
        finished("")
        close()
    }

    // Section heading: an icon and an uppercase label, so each part of the form reads as a group.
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
    // Same field look as ItemDialog's Field.
    component Field: TextField {
        Layout.fillWidth: true
        implicitHeight: 38
        color: dlg.th.text
        placeholderTextColor: dlg.th.subtext
        selectByMouse: true
        background: Rectangle {
            radius: 8
            color: dlg.th.bg
            border.color: parent.activeFocus ? dlg.th.accent : dlg.th.border
        }
    }

    // edit form (create / rename)
    ColumnLayout {
        visible: dlg.mode !== "delete"
        Layout.fillWidth: true
        spacing: 6
        Section { iconName: "edit"; label: "Name" }
        Field {
            id: nameField
            maximumLength: 40
            placeholderText: "e.g. Work, Music, Client A"
            onAccepted: dlg.save()
        }
    }
    ColumnLayout {
        visible: dlg.mode !== "delete"
        Layout.fillWidth: true
        spacing: 6
        Section { iconName: "palette"; label: "Icon (optional)" }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            ComboBox {
                id: iconPick
                Layout.fillWidth: true
                implicitHeight: 38
                model: []
                background: Rectangle {
                    radius: 8
                    color: dlg.th.bg
                    border.color: iconPick.activeFocus ? dlg.th.accent : dlg.th.border
                }
                contentItem: RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 30
                    spacing: 10
                    Icon {
                        Layout.preferredWidth: 18
                        Layout.preferredHeight: 18
                        Layout.alignment: Qt.AlignVCenter
                        name: iconPick.currentIndex >= 0 && iconPick.model[iconPick.currentIndex] !== ""
                              ? iconPick.model[iconPick.currentIndex] : "collections"
                        color: dlg.th.text
                        size: 18
                    }
                    Text {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignVCenter
                        textFormat: Text.PlainText
                        text: dlg.labelFor(dlg.selectedIcon())
                        color: dlg.th.text
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                    }
                }
                delegate: ItemDelegate {
                    required property string modelData
                    required property int index
                    width: iconPick.width
                    highlighted: iconPick.highlightedIndex === index
                    contentItem: RowLayout {
                        anchors.fill: parent
                        spacing: 10
                        Icon {
                            Layout.preferredWidth: 18
                            Layout.preferredHeight: 18
                            Layout.alignment: Qt.AlignVCenter
                            name: modelData !== "" ? modelData : "collections"
                            color: dlg.th.text
                            size: 18
                        }
                        Text {
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignVCenter
                            textFormat: Text.PlainText
                            text: dlg.labelFor(modelData)
                            color: dlg.th.text
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }
            AppButton {
                text: "Upload..."
                iconName: "upload"
                onClicked: dlg.uploadIcon()
            }
        }
        Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: "Pick one of the app's icons, or upload your own picture. Uploaded icons stay in this list."
            color: dlg.th.subtext
            font.pixelSize: 11
        }
    }

    // confirmation (delete)
    ColumnLayout {
        visible: dlg.mode === "delete"
        Layout.fillWidth: true
        spacing: 8
        Section { iconName: "trash"; label: "Delete tab" }
        Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: dlg.th.text
            font.pixelSize: 14
            text: "Delete the tab \"" + dlg.tabName + "\"?\n"
                  + (dlg.placedCount > 0 ? dlg.placedCount + " item(s) return to their original categories. " : "")
                  + "No item is deleted."
        }
    }

    // footer: one primary action, Cancel as the secondary
    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: 6
        spacing: 8
        Item { Layout.fillWidth: true }
        AppButton { text: "Cancel"; onClicked: dlg.close() }
        AppButton {
            visible: dlg.mode !== "delete"
            primary: true
            iconName: dlg.mode === "create" ? "add" : "check"
            text: dlg.mode === "create" ? "Create" : "Save"
            enabled: nameField.text.trim() !== ""
            onClicked: dlg.save()
        }
        AppButton {
            visible: dlg.mode === "delete"
            danger: true
            iconName: "trash"
            text: "Delete Tab"
            onClicked: dlg.remove()
        }
    }
}
