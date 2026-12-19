// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.FormLayout {
    id: root
    // Speed multiplier 0..4. The slider is quadratic in it, so the default (1x)
    // sits in the middle and the slow end has fine control.
    property real cfg_SimulationSpeed: 1
    property alias cfg_PulseSeconds: pulse.value
    property alias cfg_DustStrength: dust.value
    property alias cfg_Brightness: light.value
    property alias cfg_FrameRate: fps.value
    property alias cfg_CameraOrbitMinutes: camera.value
    property alias cfg_AudioReaction: audio.value
    property alias cfg_PauseWhenCovered: pause.checked
    property alias cfg_PauseDuringGames: pauseGames.checked
    property alias cfg_SpanScreens: span.checked
    property alias cfg_ConfluenceStreams: confluenceStreams.checked
    property alias cfg_WindowNebulae: nebulae.checked
    property alias cfg_WindowNebulaStrength: nebulaStrength.value
    property alias cfg_SoftDiscStars: softDiscs.value
    property alias cfg_GasGlow: gasGlow.value
    // Keep StarCount in the original units so existing cross-screen settings
    // survive upgrades. The controls use whole stars in the reference 4K view.
    property real cfg_StarCount: 1
    readonly property int defaultStars: 1250000
    property alias cfg_BrightStars: brightStars.value
    // The Confluence option only does something with the Confluence theme's
    // QML module installed, so it is hidden everywhere else.
    readonly property bool confluenceInstalled: {
        try {
            Qt.createQmlObject("import QtQuick; import org.saxon.confluence; QtObject {}", root).destroy();
            return true;
        } catch (e) {
            return false;
        }
    }
    RowLayout {
        Kirigami.FormData.label: i18n("Simulation speed:")
        C.Slider {
            id: speed
            from: 0; to: 1
            value: Math.sqrt(Math.max(0, root.cfg_SimulationSpeed) / 4)
            onMoved: root.cfg_SimulationSpeed = Math.round(4 * value * value * 100) / 100
        }
        C.Label { text: root.cfg_SimulationSpeed <= 0 ? i18n("stopped") : Math.round(root.cfg_SimulationSpeed * 100) + "%" }
    }
    RowLayout {
        Kirigami.FormData.label: i18n("Dust pulse:")
        C.Slider { id: pulse; from: 10; to: 60; stepSize: 1 }
        C.Label { text: Math.round(pulse.value) + i18n(" seconds") }
    }
    RowLayout {
        Kirigami.FormData.label: i18n("Pulse strength:")
        C.Slider { id: dust; from: 0; to: 2; stepSize: .1 }
        C.Label { text: Math.round(dust.value * 100) + "%" }
    }
    RowLayout {
        Kirigami.FormData.label: i18n("Brightness:")
        C.Slider { id: light; from: .3; to: 1.8; stepSize: .05 }
        C.Label { text: Math.round(light.value * 100) + "%" }
    }
    RowLayout {
        Kirigami.FormData.label: i18n("Camera orbit:")
        C.Slider { id: camera; from: 0; to: 60; stepSize: 1 }
        C.Label { text: camera.value < 1 ? i18n("fixed") : Math.round(camera.value) + i18n(" minutes") }
    }
    RowLayout {
        Kirigami.FormData.label: i18n("Pulse to sound:")
        C.Slider { id: audio; from: 0; to: 2; stepSize: .1 }
        C.Label { text: audio.value < .05 ? i18n("off") : Math.round(audio.value * 100) + "%" }
    }
    Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: i18n("Stars") }
    RowLayout {
        Kirigami.FormData.label: i18n("Soft glowing stars:")
        C.Slider { id: softDiscs; from: 0; to: 1; stepSize: .01 }
        C.Label { text: softDiscs.value < .005 ? i18n("none") : Math.round(softDiscs.value * 100) + "%" }
    }
    RowLayout {
        Kirigami.FormData.label: i18n("Glowing gas:")
        C.Slider { id: gasGlow; from: 0; to: 2; stepSize: .05 }
        C.Label { text: Math.round(gasGlow.value * 100) + "%" }
    }
    RowLayout {
        Kirigami.FormData.label: i18n("Number of stars:")
        C.Slider {
            id: starCount
            objectName: "starCountSlider"
            from: root.defaultStars / 4
            to: root.defaultStars * 10
            stepSize: root.defaultStars / 20
            snapMode: C.Slider.SnapAlways
            value: Math.round(root.cfg_StarCount * root.defaultStars)
            onMoved: root.cfg_StarCount = Math.round(value) / root.defaultStars
            Accessible.name: i18n("Number of stars")
        }
        C.SpinBox {
            objectName: "starCountField"
            from: starCount.from
            to: starCount.to
            stepSize: starCount.stepSize
            editable: true
            locale: Qt.locale().name === "C" ? Qt.locale("en_CA") : Qt.locale()
            textFromValue: (value, locale) => Number(value).toLocaleString(locale, "f", 0)
            valueFromText: (text, locale) => Number.fromLocaleString(locale, text)
            // KDE's editable SpinBox assigns value while typing, which
            // would break an inline binding on the first edit.
            Binding on value { value: starCount.value }
            onValueModified: root.cfg_StarCount = value / root.defaultStars
            Accessible.name: i18n("Number of stars")
            C.ToolTip.visible: hovered
            C.ToolTip.text: i18n("Target for the opening 4K view. The visible count varies with the camera, resolution and star settings.")
        }
    }
    RowLayout {
        Kirigami.FormData.label: i18n("Bright stars:")
        C.Slider { id: brightStars; from: 0; to: .5; stepSize: .01 }
        C.Label { text: Math.round(brightStars.value * 100) + "%" }
    }
    C.Button {
        objectName: "resetStars"
        text: i18n("Default star look")
        icon.name: "edit-undo"
        enabled: softDiscs.value !== 0 || gasGlow.value !== 1 || root.cfg_StarCount !== 1 || Math.abs(brightStars.value - .04) > .001
        onClicked: { softDiscs.value = 0; gasGlow.value = 1; root.cfg_StarCount = 1; brightStars.value = .04 }
    }
    Kirigami.Separator { Kirigami.FormData.isSection: true }
    C.CheckBox {
        id: confluenceStreams
        visible: root.confluenceInstalled
        Kirigami.FormData.label: i18n("Confluence:")
        text: i18n("Connect the taskbar and window nebulae")
    }
    C.CheckBox {
        id: nebulae
        Kirigami.FormData.label: i18n("Window nebulae:")
        text: i18n("Glowing gas around the top corners of windows")
    }
    RowLayout {
        Kirigami.FormData.label: i18n("Nebula strength:")
        enabled: nebulae.checked
        C.Slider { id: nebulaStrength; from: .1; to: 2; stepSize: .05 }
        C.Label { text: Math.round(nebulaStrength.value * 100) + "%" }
    }
    C.SpinBox { id: fps; Kirigami.FormData.label: i18n("Frames per second:"); from: 15; to: 60; stepSize: 15 }
    C.CheckBox {
        id: span
        Kirigami.FormData.label: i18n("Multiple screens:")
        text: i18n("Span one picture across all screens")
    }
    C.CheckBox { id: pause; text: i18n("Pause while a maximized or fullscreen window covers this screen") }
    C.CheckBox { id: pauseGames; text: i18n("Pause all screens while a 3D-accelerated game is running") }
}
