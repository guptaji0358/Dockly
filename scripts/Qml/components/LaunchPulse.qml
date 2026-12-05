import QtQuick
import QtQuick.Shapes
import LH

// An outline in the card's own shape that opens out and fades when that card is launched.
// Nothing is created until it happens.
Item {
    id: root
    required property string itemId
    property bool hex: false
    property real corner: 0           // card corner radius
    property color tone: core.theme.accent

    Connections {
        target: core
        function onLaunchResult(id, result, inWorkspace) {
            if (id !== root.itemId || !Fx.effects)
                return
            const th = core.theme
            root.tone = result === LH.Launched ? th.accent : result === LH.TargetMissing ? th.warning : th.missing
            ring.active = false
            ring.active = true
        }
    }

    Loader {
        id: ring
        anchors.fill: parent
        active: false
        sourceComponent: Item {
            id: pulse
            property real out: 0      // 0..1
            anchors.margins: 0

            SequentialAnimation {
                running: true
                NumberAnimation { target: pulse; property: "out"; from: 0; to: Fx.motion ? 1 : 0; duration: 320; easing.type: Easing.OutCubic }
                PauseAnimation { duration: Fx.motion ? 0 : 200 }
                ScriptAction { script: ring.active = false }
            }

            Rectangle {
                visible: !root.hex
                anchors.fill: parent
                anchors.margins: -4 * pulse.out
                radius: root.corner > 0 ? root.corner + 4 * pulse.out : 0
                color: "transparent"
                border.width: 2
                border.color: root.tone
                opacity: 1 - pulse.out
            }

            Shape {
                visible: root.hex
                anchors.fill: parent
                opacity: 1 - pulse.out
                scale: 1 + 0.08 * pulse.out
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeWidth: 2
                    strokeColor: root.tone
                    fillColor: "transparent"
                    joinStyle: ShapePath.RoundJoin
                    startX: pulse.width / 2; startY: 0
                    PathLine { x: pulse.width; y: pulse.height / 4 }
                    PathLine { x: pulse.width; y: pulse.height * 3 / 4 }
                    PathLine { x: pulse.width / 2; y: pulse.height }
                    PathLine { x: 0; y: pulse.height * 3 / 4 }
                    PathLine { x: 0; y: pulse.height / 4 }
                    PathLine { x: pulse.width / 2; y: 0 }
                }
            }
        }
    }
}
