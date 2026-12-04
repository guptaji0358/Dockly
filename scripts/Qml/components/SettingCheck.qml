import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

CheckBox {
    id: box
    property string key
    property string iconName: ""
    readonly property var th: core.theme

    checked: core.settings.values[key] === true
    onToggled: core.settings.set(key, checked)
    Connections {
        target: core.settings
        function onValuesChanged() { box.checked = core.settings.values[box.key] === true }
    }

    spacing: 10
    // long labels wrap in a narrow card; the click area never grows past the label
    Layout.fillWidth: true
    Layout.maximumWidth: implicitWidth
    contentItem: Text {
        textFormat: Text.PlainText
        text: box.text
        color: box.th.text
        wrapMode: Text.Wrap
        verticalAlignment: Text.AlignVCenter
        leftPadding: box.indicator.width + box.spacing + (box.iconName !== "" ? 16 + box.spacing : 0)
        Icon {
            visible: box.iconName !== ""
            x: box.indicator.width + box.spacing
            anchors.verticalCenter: parent.verticalCenter
            name: box.iconName
            color: core.theme.subtext
            size: 16
        }
    }
    indicator: Rectangle {
        implicitWidth: 18
        implicitHeight: 18
        x: 0
        y: (box.height - height) / 2
        radius: 5
        color: box.checked ? box.th.accent : box.th.surface
        border.width: 1.5
        border.color: box.checked || box.hovered ? box.th.accent : box.th.subtext
        Text {
            textFormat: Text.PlainText
            anchors.centerIn: parent
            visible: box.checked
            text: "✓"
            color: "white"
            font.pixelSize: 13
            font.bold: true
        }
    }
}
