pragma Singleton
import QtQuick

// One place that decides which GPU effects are on, from Settings > Performance.
//   low       flat gradient background, no motion effects  (lightest)
//   balanced  animated aurora shader (30 fps) + tilt and floating tiles
//   high      aurora at full rate, star field, parallax, glow halos
QtObject {
    id: fx

    // set by Main.qml
    property bool windowActive: true
    property bool softwareRenderer: false

    readonly property var s: core.settings.values
    readonly property string level: s.gpuLevel
    // Lite mode (manual switch, or automatic while CPU / RAM / GPU is high): no animations, glow or shader backdrop
    readonly property bool lite: core.perf.lite
    readonly property bool animated: s.animations && !lite
    // the outcome effects (EdgeSweep, LaunchPulse, StatusMark): shown at all, and allowed to move.
    // Not tied to `live`: the dock and launcher never make the main window active.
    readonly property bool effects: s.motionGraphics
    readonly property bool motion: effects && animated && !core.reducedMotion
    // effects run only while the window is in front (when the user wants that)
    readonly property bool live: animated && (windowActive || !s.pauseWhenInactive)

    // never-ending decoration (pulse, floating, orbit turn): without a GPU every frame of it repaints
    // the window on the processor
    readonly property bool ambient: live && !softwareRenderer

    readonly property bool aurora: !softwareRenderer && level !== "low" && !lite
    readonly property bool auroraLive: aurora && live
    readonly property int auroraInterval: level === "high" ? 16 : 33
    readonly property bool stars: level === "high" && !softwareRenderer && !lite
    readonly property bool parallax: level === "high" && animated
    readonly property bool glow: level !== "low" && !lite
    readonly property bool haloGlow: level === "high" && !lite
    readonly property bool tilt: level !== "low" && animated
    readonly property bool floating: level !== "low" && animated && !softwareRenderer && s.floatingTiles
    readonly property bool spin: level === "high" && animated && !softwareRenderer   // orbit rings slowly turn
}
