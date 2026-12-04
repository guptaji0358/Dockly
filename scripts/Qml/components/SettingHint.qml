import QtQuick
import QtQuick.Layouts

// Small explanatory text under a setting.
Text {
    id: hint
    property string iconName: "info"
    textFormat: Text.PlainText
    color: core.theme.subtext
    font.pixelSize: 12
    wrapMode: Text.Wrap
    Layout.fillWidth: true
    leftPadding: iconName !== "" ? 22 : 0

    Icon {
        visible: hint.iconName !== ""
        y: 1
        name: hint.iconName
        color: hint.color
        size: 14
    }
}
