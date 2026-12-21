import QtQuick

// A thin light that travels across the window while a software scan runs (M6).
// It repeats only while `scanning` is true and motion is allowed; otherwise nothing is drawn.
Item {
    id: root
    property bool scanning: false
    property color tone: core.theme.accent

    visible: scanning && Fx.motion
    height: 2
    width: parent ? parent.width : 0

    Rectangle {
        id: light
        width: Math.max(60, root.width * 0.18)
        height: root.height
        x: -width
        color: root.tone
        opacity: 0.85
    }

    SequentialAnimation on x {
        running: root.visible
        loops: Animation.Infinite
        NumberAnimation { to: root.width; duration: 1600; easing.type: Easing.InOutSine }
    }
}
