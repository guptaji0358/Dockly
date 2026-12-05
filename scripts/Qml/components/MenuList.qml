import QtQuick
import QtQuick.Controls

// The rows of a Menu, plus its Alt+key shortcuts. The keys are handled by the focused item of the open
// menu only, so they exist exactly as long as that menu does: nothing is registered or has to be undone.
// A row takes part by having a `key` property: one letter or digit, empty = none.
ListView {
    id: list
    required property var menu

    implicitWidth: contentWidth
    implicitHeight: contentHeight
    model: menu.contentModel
    currentIndex: menu.currentIndex
    interactive: Window.window ? contentHeight + menu.topPadding + menu.bottomPadding > menu.height : false
    keyNavigationEnabled: false // the Menu moves the highlight itself
    clip: true
    focus: true
    ScrollIndicator.vertical: ScrollIndicator {}

    function rowFor(event) {
        if (event.modifiers !== Qt.AltModifier)
            return -1
        for (let i = 0; i < menu.count; ++i) {
            const row = menu.itemAt(i)
            if (row && row.key && row.key.charCodeAt(0) === event.key)
                return row.visible && row.enabled ? i : -1
        }
        return -1
    }

    Keys.onShortcutOverride: event => event.accepted = rowFor(event) >= 0
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Alt) { // pressing Alt on its own must leave the menu open
            event.accepted = true
            return
        }
        const i = rowFor(event)
        if (i < 0)
            return
        event.accepted = true
        if (event.isAutoRepeat)
            return
        menu.currentIndex = i
        const row = menu.itemAt(i)
        row.click() // the same path as a mouse click: toggles, opens a submenu, or triggers and closes
    }
}
