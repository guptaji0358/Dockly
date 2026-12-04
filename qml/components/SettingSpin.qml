import QtQuick
import QtQuick.Controls

// Number box drawn like the settings drop-downs (same height, corners and border).
SpinBox {
    id: spin
    readonly property var th: core.theme

    editable: true
    implicitWidth: 140
    implicitHeight: 38
    leftPadding: 36
    rightPadding: 36

    contentItem: TextInput {
        text: spin.displayText
        font: spin.font
        color: spin.th.text
        selectionColor: spin.th.accent
        selectedTextColor: "white"
        selectByMouse: true
        horizontalAlignment: Qt.AlignHCenter
        verticalAlignment: Qt.AlignVCenter
        readOnly: !spin.editable
        validator: spin.validator
        inputMethodHints: Qt.ImhFormattedNumbersOnly
        clip: true
    }
    down.indicator: Rectangle {
        x: 1
        y: 1
        width: 34
        height: spin.height - 2
        radius: 7
        color: spin.down.hovered || spin.down.pressed ? spin.th.cardHover : "transparent"
        Text {
            textFormat: Text.PlainText
            anchors.centerIn: parent
            text: "−"
            color: spin.value > spin.from ? spin.th.text : spin.th.subtext
            font.pixelSize: 16
        }
    }
    up.indicator: Rectangle {
        x: spin.width - width - 1
        y: 1
        width: 34
        height: spin.height - 2
        radius: 7
        color: spin.up.hovered || spin.up.pressed ? spin.th.cardHover : "transparent"
        Text {
            textFormat: Text.PlainText
            anchors.centerIn: parent
            text: "+"
            color: spin.value < spin.to ? spin.th.text : spin.th.subtext
            font.pixelSize: 16
        }
    }
    background: Rectangle {
        radius: 8
        color: spin.th.bg
        border.color: spin.activeFocus || spin.hovered ? spin.th.accent : spin.th.border
    }
}
