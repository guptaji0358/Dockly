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

    Text {
        textFormat: Text.PlainText
        text: row.label
        color: core.theme.text
        wrapMode: Text.Wrap
        Layout.preferredWidth: 180
        Layout.maximumWidth: 180
    }
    Flow {
        id: box
        Layout.fillWidth: true
        spacing: 8
    }
}
