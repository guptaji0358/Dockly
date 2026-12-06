import QtQuick
import LH

// The dock's edge line reporting a launch: a light runs along it when something started; it turns
// the warning colour and holds when it did not. Drawn only while it plays.
Item {
    id: root
    property bool vert: true          // the line runs top to bottom
    property real thickness: 6
    readonly property var th: core.theme
    property color tone: th.accent
    property real run: 0              // 0..1 position of the travelling light
    property bool failed: false

    readonly property real span: vert ? height : width
    readonly property real light: Math.max(40, span * 0.28)

    visible: sweep.running || hold.running

    Connections {
        target: core
        function onLaunchResult(id, result, inWorkspace) {
            if (!Fx.effects)
                return
            sweep.stop()
            hold.stop()
            root.failed = result !== LH.Launched
            if (root.failed) {
                root.tone = result === LH.TargetMissing ? root.th.warning : root.th.missing
                hold.start()
            } else if (Fx.motion) {
                root.tone = root.th.accent
                sweep.start()
            }
        }
    }

    // waits for the open dock to slide away before the light runs
    SequentialAnimation {
        id: sweep
        PropertyAction { target: root; property: "run"; value: 0 }
        PauseAnimation { duration: 170 }
        NumberAnimation { target: root; property: "run"; to: 1; duration: 450; easing.type: Easing.InOutSine }
    }

    // failure: appears, stays, fades. Without motion it simply goes after the same time.
    SequentialAnimation {
        id: hold
        PropertyAction { target: bar; property: "opacity"; value: 1 }
        PauseAnimation { duration: 1000 }
        NumberAnimation { target: bar; property: "opacity"; to: Fx.motion ? 0 : 1; duration: 250 }
    }

    Rectangle {
        id: bar
        anchors.fill: parent
        visible: root.failed
        radius: root.th.radius === 0 ? 0 : 3
        color: root.tone
    }

    Item {
        visible: !root.failed && root.run > 0 && root.run < 1
        width: root.vert ? root.width : root.light
        height: root.vert ? root.light : root.height
        x: root.vert ? 0 : root.run * (root.span + root.light) - root.light
        y: root.vert ? root.run * (root.span + root.light) - root.light : 0

        Rectangle {
            anchors.fill: parent
            radius: root.th.radius === 0 ? 0 : 3
            // soft ends in the glowing and rounded skins, a flat bar in the hard-edged one
            gradient: Gradient {
                orientation: root.vert ? Gradient.Vertical : Gradient.Horizontal
                GradientStop { position: 0.0; color: root.th.hardShadow ? Qt.lighter(root.tone, 1.8) : Qt.alpha(root.tone, 0) }
                GradientStop { position: 0.5; color: Qt.lighter(root.tone, 1.8) }
                GradientStop { position: 1.0; color: root.th.hardShadow ? Qt.lighter(root.tone, 1.8) : Qt.alpha(root.tone, 0) }
            }
        }
    }
}
