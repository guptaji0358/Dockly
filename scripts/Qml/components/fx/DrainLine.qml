import QtQuick

// A hairline under a status line that runs out over the time the message stays up (M4).
// Drawn only while it plays, and not at all without motion (the text still times out).
Item {
    id: root
    property int duration: 5000       // ms, the same as the message's display time
    property color tone: core.theme.accent
    property real length: 0           // full width of the line
    readonly property bool running: drain.running

    // restarts the drain from full; call it when a new message appears
    function restart() {
        if (Fx.motion)
            drain.restart()
    }
    function stop() {
        drain.stop()
    }

    property real remaining: 1        // share still to go, 1 at the start
    visible: drain.running
    width: length * remaining
    height: 1
    opacity: 0.7

    Rectangle {
        anchors.fill: parent
        color: root.tone
    }

    NumberAnimation { id: drain; target: root; property: "remaining"; from: 1; to: 0; duration: root.duration }
}
