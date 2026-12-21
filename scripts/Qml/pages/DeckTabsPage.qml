import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LH

// Custom Deck tabs: pick a tab, see what it holds, assign / return / reorder / rename / delete.
// Resources shown here are the same ones the Deck shows for the tab (ItemModel category DeckTabBase + n).
Item {
    id: page
    property var host
    property var tabList: core.deckTabs()
    property int sel: 0 // index into tabList
    readonly property var cur: sel >= 0 && sel < tabList.length ? tabList[sel] : null

    ItemModel { id: tabItems; category: page.cur ? page.cur.cat : LH.AllCategories }

    function refresh() {
        tabList = core.deckTabs()
        if (sel >= tabList.length) sel = tabList.length - 1
        if (sel < 0 && tabList.length > 0) sel = 0
    }
    Component.onCompleted: refresh()
    Connections {
        target: core
        function onItemsChanged() { Qt.callLater(page.refresh) }
    }

    function moveSel(delta) {
        const j = sel + delta
        if (j < 0 || j >= tabList.length) return
        const order = tabList.map(t => t.id)
        const t = order[sel]; order[sel] = order[j]; order[j] = t
        core.reorderDeckTabs(order)
        sel = j
    }

    DeckTabDialog {
        id: tabDialog
        onFinished: id => {
            if (id === "") { page.sel = 0; page.refresh(); return }
            page.refresh()
            for (let i = 0; i < page.tabList.length; ++i)
                if (page.tabList[i].id === id) page.sel = i
        }
    }
    DeckPickDialog { id: pickDialog }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                textFormat: Text.PlainText
                text: "Deck Tabs"
                color: core.theme.text
                font.pixelSize: 26
                font.weight: Font.DemiBold
                Layout.fillWidth: true
            }
            AppButton { primary: true; iconName: "add"; text: "New Tab"; onClicked: tabDialog.openCreate() }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            color: core.theme.subtext
            font.pixelSize: 12
            text: "A custom tab shows the programs, browsers and web links you put in it, in the Deck and here. "
                  + "They leave their usual list while they are in a tab. Nothing is copied or deleted."
        }

        // the tabs as a row of chips
        Flow {
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: page.tabList
                // each tab is shown by its icon; the name stays as the tooltip and the accessible label
                delegate: OrbButton {
                    required property var modelData
                    required property int index
                    diameter: 38
                    primary: index === page.sel
                    iconName: modelData.icon !== "" ? modelData.icon : "collections"
                    tip: modelData.name
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.name
                    Accessible.checkable: true
                    Accessible.checked: index === page.sel
                    onClicked: page.sel = index
                }
            }
            Text {
                visible: page.tabList.length === 0
                textFormat: Text.PlainText
                text: "No custom tabs yet."
                color: core.theme.subtext
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            visible: page.cur !== null
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                elide: Text.ElideRight
                color: core.theme.text
                font.pixelSize: 17
                font.weight: Font.DemiBold
                text: page.cur ? page.cur.name + "  ·  " + tabItems.count + " item(s)" : ""
            }
            AppButton { text: "Assign Items"; iconName: "add"; enabled: page.cur !== null
                onClicked: pickDialog.openFor(page.cur.id, page.cur.name) }
            AppButton { text: "Earlier"; enabled: page.sel > 0; onClicked: page.moveSel(-1) }
            AppButton { text: "Later"; enabled: page.cur !== null && page.sel < page.tabList.length - 1
                onClicked: page.moveSel(1) }
            OrbButton { diameter: 38; iconName: "edit"; tip: "Rename"; enabled: page.cur !== null
                onClicked: tabDialog.openRename(page.cur.id, page.cur.name, page.cur.icon) }
            OrbButton { diameter: 38; danger: true; iconName: "trash"; tip: "Delete tab"; enabled: page.cur !== null
                onClicked: tabDialog.openDelete(page.cur.id, page.cur.name, tabItems.count) }
        }

        // one fill item for the body (list or empty hint): stacked fill items shared out the spare height
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
        ListView {
            anchors.fill: parent
            clip: true
            visible: page.cur !== null
            model: tabItems
            spacing: 4
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                required property int index
                required property string name
                required property string categoryName
                required property string itemId
                required property string iconSource
                width: ListView.view.width
                height: 48
                radius: 8
                color: Qt.alpha(core.theme.text, 0.05)
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 8
                    spacing: 10
                    // the app's own icon (same source as the dock); the default icon while none loads
                    Item {
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: 28
                        Layout.alignment: Qt.AlignVCenter
                        Image {
                            id: rowIcon
                            anchors.fill: parent
                            source: iconSource
                            sourceSize: Qt.size(56, 56)
                            fillMode: Image.PreserveAspectFit
                            mipmap: true
                        }
                        Icon {
                            anchors.centerIn: parent
                            visible: rowIcon.status !== Image.Ready
                            name: "software"
                            size: 22
                            color: core.theme.subtext
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: name
                        color: core.theme.text
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignVCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: categoryName
                        color: core.theme.subtext
                        font.pixelSize: 11
                        Layout.preferredWidth: 84
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideRight
                        Layout.alignment: Qt.AlignVCenter
                    }
                    AppButton {
                        // the built-in list the item came from: its own category name; every row gets the same width
                        Layout.preferredWidth: 196
                        Layout.preferredHeight: 34
                        Layout.alignment: Qt.AlignVCenter
                        text: "Return to " + categoryName
                        onClicked: core.unplaceItem(itemId)
                    }
                }
            }
        }
        Text {
            anchors.fill: parent
            visible: page.cur !== null && tabItems.count === 0
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            textFormat: Text.PlainText
            color: core.theme.subtext
            text: "This tab is empty.\nUse \"Assign Items\" to add programs, browsers or single web links from your library."
        }
        }
    }
}
