import QtQuick

// A faint hexagon lattice behind the window (M9), painted once and redrawn only when the size changes.
// Static: it never animates, so it costs nothing per frame.
Canvas {
    id: root
    property color tone: core.theme.accent
    property real cell: 46            // hexagon width
    property real alpha: 0.07
    visible: Fx.glow

    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onToneChanged: requestPaint()
    onVisibleChanged: if (visible) requestPaint()

    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        if (width <= 0 || height <= 0)
            return
        ctx.strokeStyle = Qt.rgba(tone.r, tone.g, tone.b, alpha)
        ctx.lineWidth = 1
        const r = cell / 2
        const h = r * Math.sqrt(3)
        ctx.beginPath()
        for (let row = -1; row * h < height + h; ++row) {
            for (let col = -1; col * 1.5 * r < width + 2 * r; ++col) {
                const cx = col * 1.5 * r
                const cy = row * h + (col % 2 ? h / 2 : 0)
                for (let k = 0; k < 6; ++k) {
                    const a = Math.PI / 3 * k
                    const px = cx + r * Math.cos(a)
                    const py = cy + r * Math.sin(a)
                    if (k === 0) ctx.moveTo(px, py)
                    else ctx.lineTo(px, py)
                }
                ctx.closePath()
            }
        }
        ctx.stroke()
    }
}
