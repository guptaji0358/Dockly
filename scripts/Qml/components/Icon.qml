import QtQuick

// A custom SVG icon from the app's icon pack, tinted with `color`.
Image {
    id: icon
    property string name
    property color color: "white"
    property int size: 20

    width: size
    height: size
    sourceSize: Qt.size(size * 2, size * 2)
    fillMode: Image.PreserveAspectFit
    smooth: true
    // QColor's hex string is #rrggbb or #aarrggbb; the provider wants it without the '#'.
    // a name with a path separator is an uploaded picture (a Deck tab's own icon), shown as it is
    readonly property bool isFile: name.indexOf("/") >= 0 || name.indexOf("\\") >= 0
    source: name === "" ? ""
        : name.startsWith("qrc:") ? name   // built-in colour art, not tinted
        : isFile ? "file:///" + name.split("\\").join("/")
        : "image://icon/" + name + "?c=" + color.toString().substring(1)
}
