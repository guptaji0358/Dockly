import QtQuick
import QtQuick.Layouts

// A titled card that holds a column of settings.
Rectangle {
    id: g
    property string title
    default property alias rows: col.data

    Layout.fillWidth: true
    implicitHeight: col.implicitHeight + 30
    radius: 12
    color: core.theme.surface
    border.color: core.theme.border

    ColumnLayout {
        id: col
        // not anchored to the bottom: a card taller than its rows must not spread them apart
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 18
        anchors.topMargin: 14
        spacing: 10
        Text {
            textFormat: Text.PlainText
            text: g.title
            color: core.theme.text
            font.pixelSize: 16
            font.weight: Font.DemiBold
        }
    }
}
