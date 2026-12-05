import QtQuick
import LH

// The mark beside a status message: a check, a cross or an exclamation drawn stroke by stroke.
// Plain rectangles, so it draws with the software renderer too.
Item {
    id: root
    readonly property var th: core.theme
    property int kind: LH.InfoMessage
    readonly property bool good: kind === LH.SuccessMessage || kind === LH.DoneMessage
    readonly property color color: good ? th.accent
                                 : kind === LH.FailureMessage ? th.missing
                                 : kind === LH.AttentionMessage ? th.warning : th.subtext
    // 0..1: how much of the mark is drawn
    property real drawn: 1

    width: 14
    height: 14

    function replay() {
        if (Fx.motion)
            draw.restart()
        else
            drawn = 1
    }
    NumberAnimation { id: draw; target: root; property: "drawn"; from: 0; to: 1; duration: 280; easing.type: Easing.OutCubic }

    // strokes as [x1, y1, x2, y2] in the 14 x 14 box, drawn one after the other
    readonly property var strokes: good ? [[2, 7.5, 5.5, 11], [5.5, 11, 12, 3.5]]
                                 : kind === LH.FailureMessage ? [[3, 3, 11, 11], [11, 3, 3, 11]]
                                 : kind === LH.AttentionMessage ? [[7, 2, 7, 8.5], [7, 11.5, 7, 12]]
                                 : [[6, 7, 8, 7]]

    Repeater {
        model: root.strokes
        delegate: Rectangle {
            required property var modelData
            required property int index
            readonly property real dx: modelData[2] - modelData[0]
            readonly property real dy: modelData[3] - modelData[1]
            readonly property real share: Math.max(0, Math.min(1, root.drawn * root.strokes.length - index))
            x: modelData[0]
            y: modelData[1] - height / 2
            width: Math.hypot(dx, dy) * share
            height: 2
            radius: root.th.radius === 0 ? 0 : 1
            visible: share > 0
            antialiasing: true
            color: root.color
            transformOrigin: Item.Left
            rotation: Math.atan2(dy, dx) * 180 / Math.PI
        }
    }
}
