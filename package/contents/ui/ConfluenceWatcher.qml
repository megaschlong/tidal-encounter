// SPDX-License-Identifier: MIT
import QtQuick
import org.saxon.confluence
import "StreamRoutes.js" as Routes

Item {
    id: root
    property string outputName
    property var windows: []
    property bool paused: false
    readonly property var panel: Current.panels.find(p => p.screen === outputName && p.edge === "bottom")
    readonly property var star: Current.activeTaskInfo
    readonly property var active: windows.find(w => w.active && w.x + w.width / 2 >= 0 && w.x + w.width / 2 < width)
    readonly property real cutoff: panel ? Math.max(0, Math.min(height, panel.y)) : height
    readonly property var lanes: Routes.seams(windows, cutoff)
    readonly property bool showThreads: Settings.seamsEnabled && Settings.seamsInfluence > 0 && Settings.seamsGrains > 0
    readonly property var junctions: panel && showThreads
        ? lanes.filter(lane => Math.abs(lane.bottom - cutoff) <= 24)
               .map((lane, i) => ({screen: outputName, x: lane.x, colourPair: i % 2 ? "gold-pink" : "sea-vio"}))
        : []

    function publishJunctions() {
        if (outputName)
            Current.updateScreenJunctions(outputName, junctions);
    }
    onJunctionsChanged: publishJunctions()
    Component.onCompleted: publishJunctions()
    Component.onDestruction: {
        if (outputName)
            Current.updateScreenJunctions(outputName, []);
    }

    Item {
        width: parent.width
        height: root.cutoff
        clip: true

        StreamItem {
            anchors.fill: parent
            visible: Settings.ejectaWallpaperEnabled && !!root.panel && root.star.screen === root.outputName && !!root.active
            animated: !root.paused
            intensity: 0.65 * Settings.ejectaWallpaperIntensity
            fadeBottom: 5
            flowBase: 301
            scene: visible ? Routes.arcs(Routes.column(root.star, root.panel, root.active,
                root.lanes, Settings.ejectaWallpaperRouting), 9, 360, "sea", "vio") : []
        }

        StreamItem {
            anchors.fill: parent
            visible: root.showThreads && root.lanes.length > 0
            animated: !root.paused
            intensity: Settings.seamsInfluence / 100
            grainsPerPath: Settings.seamsGrains
            flowBase: 360
            scene: visible ? root.lanes.map((lane, i) => ({
                type: "arc", x: lane.x, y: lane.bottom, X: lane.x, Y: lane.top,
                w: 1.25, n: 0, fogs: 0, k: i % 2 ? "gold" : "sea", l: i % 2 ? "pink" : "vio"
            })) : []
        }
    }
}
