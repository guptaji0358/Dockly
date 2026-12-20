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

    function openCreate() {
        mode = "create"; tabId = ""; tabName = ""; nameField.text = ""; iconField.text = ""
        open()
    }
    function openRename(id, name, icon) {
        mode = "rename"; tabId = id; tabName = name; nameField.text = name; iconField.text = icon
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
            const id = core.createDeckTab(name, iconField.text.trim(), 0)
            if (id !== "") finished(id)
        } else if (core.updateDeckTab(tabId, name, iconField.text.trim(), 0)) {
            finished(tabId)
        }
        close()
    }
    function remove() {
        core.deleteDeckTab(tabId)
        finished("")
        close()
    }

    // edit form (create / rename)
    Text {
        visible: dlg.mode !== "delete"
        textFormat: Text.PlainText
        text: "Name"
        color: dlg.th.subtext
        font.pixelSize: 12
    }
    TextField {
        id: nameField
        visible: dlg.mode !== "delete"
        Layout.fillWidth: true
        implicitHeight: 38
        maximumLength: 40
        placeholderText: "e.g. Work, Music, Client A"
        color: dlg.th.text
        placeholderTextColor: dlg.th.subtext
        background: Rectangle {
            radius: 8
            color: dlg.th.bg
            border.color: nameField.activeFocus ? dlg.th.accent : dlg.th.border
        }
        onAccepted: dlg.save()
    }
    Text {
        visible: dlg.mode !== "delete"
        textFormat: Text.PlainText
        text: "Icon name (optional, e.g. collections)"
        color: dlg.th.subtext
        font.pixelSize: 12
    }
    TextField {
        id: iconField
        visible: dlg.mode !== "delete"
        Layout.fillWidth: true
        implicitHeight: 38
        maximumLength: 32
        placeholderText: "collections"
        color: dlg.th.text
        placeholderTextColor: dlg.th.subtext
        background: Rectangle {
            radius: 8
            color: dlg.th.bg
            border.color: iconField.activeFocus ? dlg.th.accent : dlg.th.border
        }
    }

    // confirmation (delete)
    Text {
        visible: dlg.mode === "delete"
        Layout.fillWidth: true
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: dlg.th.text
        font.pixelSize: 14
        text: "Delete the tab \"" + dlg.tabName + "\"?\n\n"
              + (dlg.placedCount > 0 ? dlg.placedCount + " item(s) return to their original categories. " : "")
              + "No item is deleted."
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: 6
        spacing: 8
        Item { Layout.fillWidth: true }
        AppButton { text: "Cancel"; onClicked: dlg.close() }
        AppButton {
            visible: dlg.mode !== "delete"
            primary: true
            iconName: "add"
            text: dlg.mode === "create" ? "Create" : "Save"
            enabled: nameField.text.trim() !== ""
            onClicked: dlg.save()
        }
        AppButton {
            visible: dlg.mode === "delete"
            danger: true
            text: "Delete Tab"
            onClicked: dlg.remove()
        }
    }
}
