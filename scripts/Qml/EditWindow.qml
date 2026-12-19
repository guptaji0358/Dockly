import QtQuick
import QtQuick.Controls
import QtQuick.Window

// Own top-level window for the item edit dialog: the dock's "Edit..." opens the dialog alone,
// so the main window is never shown or focused. Hosts the same ItemDialog the main window uses.
Window {
    id: ew
    color: core.theme.bg
    title: "Dockly"
    width: 560
    height: Math.max(240, dlg.implicitHeight + 40)
    x: screenRect.x + (screenRect.width - width) / 2
    y: screenRect.y + (screenRect.height - height) / 3

    function openEdit(id) {
        dlg.openEdit(id)
        ew.show()
        ew.raise()
        ew.requestActivate()
    }

    ItemDialog {
        id: dlg
        parent: ew.contentItem
        onClosed: ew.hide()
    }
}
