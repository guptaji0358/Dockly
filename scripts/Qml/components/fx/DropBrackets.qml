import QtQuick

// Four corner brackets around the window while files are dragged over it (M5). They close inward
// over 400 ms; on drop they close fully, meeting the count shown in the middle.
// With no motion they are simply drawn closed while a drag is over the window.
Item {
    id: root
    property bool active: false       // a drag is over the window
    property color tone: core.theme.accent
    property real thickness: 3
    property real span: 36            // arm length
    property real reach: 44           // how far out the brackets start, in px

    // 0 = open at the corners' outer reach, 1 = closed in on the window
    property real pull: 0
    visible: active            // otherwise the open brackets sit on top of the title and the clock

    NumberAnimation on pull {
        id: closing
        running: false
        to: 1
        duration: 400
        easing.type: Easing.OutCubic
    }
    onActiveChanged: {
        if (active && Fx.motion) {
            pull = 0
            closing.restart()
        } else if (!active) {
            closing.stop()
            pull = 0
        } else {
            pull = 1
        }
    }

    readonly property real off: (1 - pull) * reach

    // top left
    Rectangle { x: root.off; y: root.off; width: root.span; height: root.thickness; color: root.tone }
    Rectangle { x: root.off; y: root.off; width: root.thickness; height: root.span; color: root.tone }
    // top right
    Rectangle { x: root.width - root.off - root.span; y: root.off; width: root.span; height: root.thickness; color: root.tone }
    Rectangle { x: root.width - root.off - root.thickness; y: root.off; width: root.thickness; height: root.span; color: root.tone }
    // bottom left
    Rectangle { x: root.off; y: root.height - root.off - root.thickness; width: root.span; height: root.thickness; color: root.tone }
    Rectangle { x: root.off; y: root.height - root.off - root.span; width: root.thickness; height: root.span; color: root.tone }
    // bottom right
    Rectangle { x: root.width - root.off - root.span; y: root.height - root.off - root.thickness; width: root.span; height: root.thickness; color: root.tone }
    Rectangle { x: root.width - root.off - root.thickness; y: root.height - root.off - root.span; width: root.thickness; height: root.span; color: root.tone }
}
