// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Window
import org.kde.plasma.plasmoid

WallpaperItem {
    id: root
    // Confluence streams need the Confluence theme's QML module; without it a
    // saved ConfluenceStreams=true is ignored.
    readonly property bool confluence: root.configuration.ConfluenceStreams && confluenceInstalled
    readonly property bool confluenceInstalled: {
        try {
            Qt.createQmlObject("import QtQuick; import org.saxon.confluence; QtObject {}", root).destroy();
            return true;
        } catch (e) {
            return false;
        }
    }
    readonly property bool covered: coverLoader.item ? coverLoader.item.covered : false

    // Bounding box of every screen, in this screen's coordinates. Screen
    // positions are logical pixels, the same units the wallpaper is laid out in.
    readonly property rect desktopCanvas: {
        const screens = Qt.application.screens;
        if (!screens || screens.length < 2) return Qt.rect(0, 0, 0, 0);
        let x0 = Infinity, y0 = Infinity, x1 = -Infinity, y1 = -Infinity;
        for (let i = 0; i < screens.length; ++i) {
            const s = screens[i];
            x0 = Math.min(x0, s.virtualX);
            y0 = Math.min(y0, s.virtualY);
            x1 = Math.max(x1, s.virtualX + s.width);
            y1 = Math.max(y1, s.virtualY + s.height);
        }
        return Qt.rect(x0 - Screen.virtualX, y0 - Screen.virtualY, x1 - x0, y1 - y0);
    }

    Loader {
        id: coverLoader
        active: root.configuration.PauseWhenCovered
        source: "CoverDetector.qml"
        onLoaded: item.screenGeometry = Qt.binding(() => Qt.rect(Screen.virtualX, Screen.virtualY, Screen.width, Screen.height))
    }
    // Window nebulae need to know where the windows are
    Loader {
        id: windowLoader
        active: root.confluence || (root.configuration.WindowNebulae && root.configuration.WindowNebulaStrength > 0)
        source: "WindowWatcher.qml"
        onLoaded: item.screenGeometry = Qt.binding(() => Qt.rect(Screen.virtualX, Screen.virtualY, Screen.width, Screen.height))
    }
    Galaxy {
        id: visuals
        anchors.fill: parent
        running: !root.covered
        speed: root.configuration.SimulationSpeed
        pulseSeconds: root.configuration.PulseSeconds
        dustStrength: root.configuration.DustStrength
        brightness: root.configuration.Brightness
        frameRate: root.configuration.FrameRate
        cameraOrbitMinutes: root.configuration.CameraOrbitMinutes
        span: root.configuration.SpanScreens
        audioReaction: root.configuration.AudioReaction
        windowNebula: root.configuration.WindowNebulae ? root.configuration.WindowNebulaStrength : 0
        windows: windowLoader.item ? windowLoader.item.windows : []
        pauseForGames: root.configuration.PauseDuringGames
        softDiscStars: root.configuration.SoftDiscStars
        gasGlow: root.configuration.GasGlow
        starCount: root.configuration.StarCount
        brightStars: root.configuration.BrightStars
        // Use the live value so every screen switches together
        canvas: visuals.simulation.span ? root.desktopCanvas : Qt.rect(0, 0, 0, 0)
    }

    Loader {
        id: confluenceLoader
        anchors.fill: parent
        active: root.confluence
        source: "ConfluenceWatcher.qml"
        onLoaded: {
            item.outputName = Qt.binding(() => root.Screen.name);
            item.windows = Qt.binding(() => windowLoader.item ? windowLoader.item.windows : []);
            item.paused = Qt.binding(() => root.covered);
        }
    }

    // All screens show one shared simulation, so speed, camera orbit, spanning,
    // the audio reaction and the star look are kept the same everywhere: when another screen's settings change, copy
    // the new values into this screen's config too.
    function saveShared(key, value) {
        if (root.configuration[key] !== value) root.configuration[key] = value;
        // Always save: the property map does not write to disk on its own, and a
        // screen whose saved value went stale would undo the setting at next login.
        root.configuration.writeConfig();
    }
    Connections {
        target: visuals.simulation
        function onSpeedChanged() {
            root.saveShared("SimulationSpeed", target.speed);
        }
        function onCameraOrbitMinutesChanged() {
            root.saveShared("CameraOrbitMinutes", target.cameraOrbitMinutes);
        }
        function onSpanChanged() {
            root.saveShared("SpanScreens", target.span);
        }
        function onAudioReactionChanged() {
            root.saveShared("AudioReaction", target.audioReaction);
        }
        function onStarLookChanged() {
            root.saveShared("SoftDiscStars", target.softDiscStars);
            root.saveShared("GasGlow", target.gasGlow);
            root.saveShared("StarCount", target.starCount);
            root.saveShared("BrightStars", target.brightStars);
        }
    }

    Timer {
        interval: 2500
        running: root.configuration.SnapshotPath !== ""
        onTriggered: {
            console.log("Tidal Encounter:", visuals.simulation.audioState());
            visuals.grabToImage(result => result.saveToFile(root.configuration.SnapshotPath));
        }
    }
}
