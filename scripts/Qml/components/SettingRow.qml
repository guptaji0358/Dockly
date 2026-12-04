import QtQuick
import QtQuick.Layouts

// "Label    controls" row. Every labelled setting uses it, so all controls start in one column.
// The controls wrap inside their column, and move under the label when the card gets narrow.
GridLayout {
    id: row
    property string label
    default property alias controls: box.data

    Layout.fillWidth: true
    columns: width < 440 ? 1 : 2
    columnSpacing: 16
    rowSpacing: 4

    property string iconName: ""

    RowLayout {
        spacing: 10
        Layout.fillWidth: false
        Layout.preferredWidth: 204
        Layout.maximumWidth: 204
        Icon {
            visible: row.iconName !== ""
            name: row.iconName
            color: core.theme.subtext
            size: 16
            Layout.preferredWidth: 16
            Layout.preferredHeight: 16
        }
        Text {
            textFormat: Text.PlainText
            text: row.label
            color: core.theme.text
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
    }
    Flow {
        id: box
        Layout.fillWidth: true
        spacing: 8
    }
}
