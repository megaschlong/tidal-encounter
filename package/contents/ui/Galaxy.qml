// SPDX-License-Identifier: MIT
import QtQuick
import "sim"

Item {
    id: root
    property bool running: true
    // 0 freezes the scene, 1 is the default pace, 4 is four times as fast
    property real speed: 1
    property real pulseSeconds: 26
    property real dustStrength: 1
    property real brightness: 1
    property int frameRate: 30
    // Minutes for the camera to circle the barycentre once at speed 1. 0 holds it still.
    property real cameraOrbitMinutes: 20
    // Draw one picture across the whole desktop instead of one per screen
    property bool span: false
    // The full picture's rectangle in this item's coordinates (empty = this item)
    property rect canvas: Qt.rect(0, 0, 0, 0)
    // How strongly the galaxies pulse to the sound being played: 0 is off, 1 the default
    property real audioReaction: 1
    // Preview only: at a fixed sampleTime, answer a made-up moving spectrum at this pace
    property real audioTestBpm: 0
    // Set a fixed elapsed time for reproducible renders. Negative means live.
    property real sampleTime: -1
    // Window nebulae: the windows in front of this screen ([{x, y, width, height,
    // active, stack, id}] in this item's pixels) and how strongly to draw the gas
    // around their top corners (0 is off, 1 the default)
    property var windows: []
    property real windowNebula: 0
    // Optional: pause all screens while another process is actively running a 3D game
    property bool pauseForGames: false
    // Star look: share of stars drawn as soft discs (0-1), smooth gas haze (0-2,
    // 1 the default), star count multiplier (0.25-10) and the share of bright stars (0-0.5)
    property real softDiscStars: 0
    property real gasGlow: 1
    property real starCount: 1
    property real brightStars: 0.04
    // Preview only: frame one galaxy (0-17) at this magnification. -1 is the normal view.
    property int focusGalaxy: -1
    property real focusZoom: 4
    // Live values, which follow whichever screen's settings changed last
    readonly property alias simulation: sim
    readonly property rect effectiveCanvas: canvas.width > 0 && canvas.height > 0 ? canvas : Qt.rect(0, 0, width, height)

    // Fallback background sky only when running against an older plugin before plasmashell restarts;
    // the current plugin renders the fast baked-haze + vertex-pull sky natively inside GalaxySimulation.
    Loader {
        anchors.fill: parent
        active: sim.renderLayer === undefined
        sourceComponent: ShaderEffect {
            blending: false
            property vector2d resolution: Qt.vector2d(width, height)
            property real brightness: root.brightness
            property real focal: sim.focalLength
            property matrix4x4 camBasis: sim.cameraBasis
            property rect canvas: root.effectiveCanvas
            fragmentShader: Qt.resolvedUrl("sky.frag.qsb")
        }
    }

    GalaxySimulation {
        id: sim
        anchors.fill: parent
        running: root.running
        speed: root.speed
        pulseSeconds: root.pulseSeconds
        dustStrength: root.dustStrength
        brightness: root.brightness
        frameRate: root.frameRate
        cameraOrbitMinutes: root.cameraOrbitMinutes
        span: root.span
        audioReaction: root.audioReaction
        audioTestBpm: root.audioTestBpm
        canvas: root.effectiveCanvas
        focusGalaxy: root.focusGalaxy
        focusZoom: root.focusZoom
        sampleTime: root.sampleTime
    }
    // Bound via Binding so this file still loads cleanly against an older plugin
    // until plasmashell restarts.
    Binding {
        target: sim
        property: "windowNebula"
        value: root.windowNebula
        when: sim.windowNebula !== undefined
    }
    Binding {
        target: sim
        property: "windows"
        value: root.windowNebula > 0 ? root.windows : []
        when: sim.windows !== undefined
    }
    Binding { target: sim; property: "softDiscStars"; value: root.softDiscStars; when: sim.softDiscStars !== undefined }
    Binding { target: sim; property: "gasGlow"; value: root.gasGlow; when: sim.gasGlow !== undefined }
    Binding { target: sim; property: "starCount"; value: root.starCount; when: sim.starCount !== undefined }
    Binding { target: sim; property: "brightStars"; value: root.brightStars; when: sim.brightStars !== undefined }
    Binding {
        target: sim
        property: "pauseForGames"
        value: root.pauseForGames
        when: sim.pauseForGames !== undefined
    }
}
