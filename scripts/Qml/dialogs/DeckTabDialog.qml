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
        Field {
            id: iconField
            maximumLength: 32
            placeholderText: "collections"
        }
        Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: "A name from the app's icon set, such as collections or star."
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
